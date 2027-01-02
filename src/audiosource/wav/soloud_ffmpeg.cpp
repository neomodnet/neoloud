/*
SoLoud audio engine - ffmpeg interface
Copyright (c) 2025 William Horvath

This software is provided 'as-is', without any express or implied
warranty. In no event will the authors be held liable for any damages
arising from the use of this software.

Permission is granted to anyone to use this software for any purpose,
including commercial applications, and to alter it and redistribute it
freely, subject to the following restrictions:

   1. The origin of this software must not be misrepresented; you must not
   claim that you wrote the original software. If you use this software
   in a product, an acknowledgment in the product documentation would be
   appreciated but is not required.

   2. Altered source versions must be plainly marked as such, and must not be
   misrepresented as being the original software.

   3. This notice may not be removed or altered from any source
   distribution.
*/

#if defined(WITH_FFMPEG)

#include <algorithm>
#include <errno.h>
#include <new>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "soloud_file.h"
#include "soloud_error.h"

#include "soloud_ffmpeg.h"
#include "soloud_ffmpeg_load.h"

namespace SoLoud::FFmpeg
{

using namespace FFmpegLoader::FFmpegFuncs;

static const unsigned int IO_BUFFER_SIZE = 65536;
// how many packets in a row can be unreadable before giving up on the rest of the file
static const unsigned int MAX_UNREADABLE_PACKETS = 1000;
// how far before the target of a seek to start decoding, because decoders need some packets before their output is right
static const unsigned int SEEK_WARMUP_MS = 100;
// how much further back to go if that wasn't enough
static const unsigned int SEEK_WARMUP_GROWTH = 4;

namespace
{
struct FFmpegIOContext final
{
	File *file;
	int pos;
};
} // namespace

struct FFmpegDecoder
{
	AVFormatContext *formatContext;
	AVCodecContext *codecContext;
	SwrContext *swrContext;
	AVFrame *frame;
	AVPacket *packet;
	FFmpegIOContext *ioContext;
	AVIOContext *avioContext;
	unsigned char *ioBuffer;

	int audioStreamIndex;
	unsigned int channels;
	unsigned int sampleRate;
	unsigned long long totalFrames;
	long long currentFrame; // of the next one to read, only negative while seeking
	int64_t startPts;       // timestamp of frame 0
	int64_t firstPacketPts; // can be before that, the decoder needs these packets but there is no output for them
	AVChannelLayout channelLayout;
	AVSampleFormat sampleFormat;

	// frame buffering for partial reads
	float *frameBuffer;
	unsigned int frameBufferSize;
	unsigned int frameBufferOffset;
	unsigned int frameBufferValidSamples;

	bool endOfStream;
	bool seekable;
	bool *outOfMemory;

	// checks what an FFmpeg function returned, returns whether it succeeded
	bool succeeded(int ret) const
	{
		if (ret == AVERROR(ENOMEM))
			*outOfMemory = true;
		return ret >= 0;
	}
	// the same for the ones that allocate something
	bool allocated(const void *data) const
	{
		if (!data)
			*outOfMemory = true;
		return data != nullptr;
	}
};

static int ffmpeg_read_func(void *opaque, unsigned char *buf, int buf_size)
{
	FFmpegIOContext *ctx = (FFmpegIOContext *)opaque;
	if (buf_size <= 0)
		return AVERROR_EOF;

	int remaining = ctx->file->length() - ctx->pos;
	if (remaining <= 0)
		return AVERROR_EOF;

	int toRead = (buf_size < remaining) ? buf_size : remaining;
	ctx->file->seek(ctx->pos);
	int read = ctx->file->read(buf, toRead);
	if (read > 0)
		ctx->pos += read;

	return read > 0 ? read : AVERROR_EOF;
}

static int64_t ffmpeg_seek_func(void *opaque, int64_t offset, int whence)
{
	FFmpegIOContext *ctx = (FFmpegIOContext *)opaque;

	switch (whence)
	{
	case SEEK_SET:
		ctx->pos = (int)offset;
		break;
	case SEEK_CUR:
		ctx->pos += (int)offset;
		break;
	case SEEK_END:
		ctx->pos = ctx->file->length() + (int)offset;
		break;
	case AVSEEK_SIZE:
		return ctx->file->length();
	}

	ctx->pos = std::max(0, std::min<int>(ctx->pos, ctx->file->length()));
	return ctx->pos;
}

// reads and sends a packet, returns false if there are no more
static bool sendNextPacket(FFmpegDecoder *decoder)
{
	unsigned int unreadablePackets = 0;
	while (true)
	{
		int ret = av_read_frame(decoder->formatContext, decoder->packet);

		// skip what can't be read, there can be more after it (FFmpeg 9.1 returns an error for each empty packet in an Ogg file)
		if (ret < 0 && ret != AVERROR_EOF && ret != AVERROR(ENOMEM) && ++unreadablePackets <= MAX_UNREADABLE_PACKETS)
			continue;

		if (!decoder->succeeded(ret))
			return false;
		unreadablePackets = 0;

		if (decoder->firstPacketPts == AV_NOPTS_VALUE && decoder->packet->stream_index == decoder->audioStreamIndex)
			decoder->firstPacketPts = decoder->packet->pts;

		const bool sent =
		    decoder->packet->stream_index == decoder->audioStreamIndex && decoder->succeeded(avcodec_send_packet(decoder->codecContext, decoder->packet));
		av_packet_unref(decoder->packet);
		if (sent)
			return true;
	}
}

static bool decodeNextFrame(FFmpegDecoder *decoder)
{
	if (decoder->endOfStream)
		return false;

	bool flushing = false;
	while (true)
	{
		// a packet can contain several frames, and the decoder doesn't take the next one before all of them are received
		if (decoder->succeeded(avcodec_receive_frame(decoder->codecContext, decoder->frame)))
		{
			if (decoder->frame->nb_samples > 0)
				return true;
			av_frame_unref(decoder->frame);
			continue;
		}

		if (flushing)
		{
			decoder->endOfStream = true;
			return false;
		}

		if (!sendNextPacket(decoder))
		{
			// get what is left in the decoder
			avcodec_send_packet(decoder->codecContext, nullptr);
			flushing = true;
		}
	}
}

static void convertFrameToBuffer(FFmpegDecoder *decoder)
{
	if (decoder->frame->nb_samples <= 0)
		return;

	unsigned int samples = decoder->frame->nb_samples;
	unsigned int channels = decoder->channels;

	// ensure frame buffer is large enough
	unsigned int requiredSize = samples * channels;
	if (decoder->frameBufferSize < requiredSize)
	{
		float *frameBuffer = new (std::nothrow) float[requiredSize];
		if (!decoder->allocated(frameBuffer))
		{
			// nothing can be decoded anymore
			decoder->frameBufferOffset = 0;
			decoder->frameBufferValidSamples = 0;
			decoder->endOfStream = true;
			return;
		}
		delete[] decoder->frameBuffer;
		decoder->frameBuffer = frameBuffer;
		decoder->frameBufferSize = requiredSize;
	}

	// the format can change in the middle of a (damaged) file. missing channels are filled with the last one
	const unsigned int frameChannels = (unsigned int)decoder->frame->ch_layout.nb_channels;
	const bool planar = av_sample_fmt_is_planar(decoder->sampleFormat);
	if (decoder->frame->format != decoder->sampleFormat || frameChannels == 0 || (!planar && frameChannels != channels))
	{
		memset(decoder->frameBuffer, 0, requiredSize * sizeof(float));
	}
	else if (decoder->sampleFormat == AV_SAMPLE_FMT_FLTP)
	{
		// direct copy from planar float data
		for (unsigned int ch = 0; ch < channels; ch++)
		{
			float *src = (float *)decoder->frame->data[std::min(ch, frameChannels - 1)];
			float *dst = decoder->frameBuffer + ch * samples;
			memcpy(dst, src, samples * sizeof(float));
		}
	}
	else
	{
		// convert via resampler
		const uint8_t *inputData[MAX_CHANNELS];
		if (planar)
		{
			for (unsigned int ch = 0; ch < channels; ch++)
			{
				inputData[ch] = decoder->frame->data[std::min(ch, frameChannels - 1)];
			}
		}
		else
		{
			inputData[0] = decoder->frame->data[0];
		}

		uint8_t *outputPtrs[MAX_CHANNELS];
		for (unsigned int ch = 0; ch < channels; ch++)
		{
			outputPtrs[ch] = (uint8_t *)(decoder->frameBuffer + ch * samples);
		}

		int converted = swr_convert(decoder->swrContext, outputPtrs, samples, inputData, samples);
		if (converted > 0)
			samples = converted;
		else
			samples = 0;
	}

	decoder->frameBufferValidSamples = samples;
	decoder->frameBufferOffset = 0;
}

FFmpegDecoder *open(File *aFile, bool &aOutOfMemory, bool oneshot)
{
	auto *decoder = new (std::nothrow) FFmpegDecoder();
	if (!decoder)
	{
		aOutOfMemory = true;
		return nullptr;
	}
	decoder->outOfMemory = &aOutOfMemory;
	decoder->firstPacketPts = AV_NOPTS_VALUE;

	AVStream *stream = nullptr;
	AVCodecParameters *codecpar = nullptr;
	const AVCodec *codec = nullptr;
	AVDictionary *format_opts = nullptr;
	double duration = 0.0;
	unsigned long long totalFrames = 0;
	unsigned int encoderDelaySamples = 0;

	// setup io context
	decoder->ioContext = new (std::nothrow) FFmpegIOContext();
	if (!decoder->allocated(decoder->ioContext))
		goto cleanup;
	decoder->ioContext->file = aFile;
	decoder->ioContext->pos = 0;

	decoder->ioBuffer = (unsigned char *)av_malloc(IO_BUFFER_SIZE);
	if (!decoder->allocated(decoder->ioBuffer))
		goto cleanup;

	decoder->avioContext = avio_alloc_context(decoder->ioBuffer, IO_BUFFER_SIZE, 0, decoder->ioContext, ffmpeg_read_func, nullptr, ffmpeg_seek_func);
	if (!decoder->allocated(decoder->avioContext))
		goto cleanup;

	decoder->formatContext = avformat_alloc_context();
	if (!decoder->allocated(decoder->formatContext))
		goto cleanup;

	decoder->formatContext->pb = decoder->avioContext;

	if (!oneshot)
	{
		av_dict_set(&format_opts, "flags", "low_delay", 0);
		av_dict_set(&format_opts, "seek2any", "1", 0);
		av_dict_set(&format_opts, "accurate_seek", "1", 0);
	}

	if (!decoder->succeeded(avformat_open_input(&decoder->formatContext, nullptr, nullptr, &format_opts)))
	{
		av_dict_free(&format_opts);
		goto cleanup;
	}
	av_dict_free(&format_opts);

	if (!decoder->succeeded(avformat_find_stream_info(decoder->formatContext, nullptr)))
		goto cleanup;

	// find audio stream
	decoder->audioStreamIndex = -1;
	for (unsigned int i = 0; i < decoder->formatContext->nb_streams; i++)
	{
		if (decoder->formatContext->streams[i]->codecpar->codec_type == AVMEDIA_TYPE_AUDIO)
		{
			decoder->audioStreamIndex = i;
			break;
		}
	}

	if (decoder->audioStreamIndex == -1)
		goto cleanup;

	// setup decoder
	stream = decoder->formatContext->streams[decoder->audioStreamIndex];
	codecpar = stream->codecpar;
	codec = avcodec_find_decoder(codecpar->codec_id);
	if (!codec)
		goto cleanup;

	decoder->codecContext = avcodec_alloc_context3(codec);
	if (!decoder->allocated(decoder->codecContext))
		goto cleanup;

	if (!decoder->succeeded(avcodec_parameters_to_context(decoder->codecContext, codecpar)))
		goto cleanup;

	decoder->codecContext->pkt_timebase = stream->time_base;
	decoder->codecContext->thread_count = 1; // we're already a thread, it's not worth spawning yet more threads and keeping track of that synchronization as well
	decoder->codecContext->thread_type = 0;

	if (codec->capabilities & AV_CODEC_CAP_VARIABLE_FRAME_SIZE)
		decoder->codecContext->flags2 |= AV_CODEC_FLAG2_CHUNKS;

	if (!decoder->succeeded(avcodec_open2(decoder->codecContext, codec, nullptr)))
		goto cleanup;

	// setup resampler if needed (must check codecContext->sample_fmt, not codecpar->format,
	// because avcodec_open2 may negotiate a different output format than what the container advertised)
	if (decoder->codecContext->sample_fmt != AV_SAMPLE_FMT_FLTP)
	{
		decoder->swrContext = swr_alloc();
		if (!decoder->allocated(decoder->swrContext))
			goto cleanup;

		if (!decoder->succeeded(av_channel_layout_copy(&decoder->channelLayout, &codecpar->ch_layout)))
			goto cleanup;

		if (decoder->channelLayout.nb_channels == 0)
		{
			av_channel_layout_uninit(&decoder->channelLayout);
			av_channel_layout_default(&decoder->channelLayout, codecpar->ch_layout.nb_channels);
		}

		av_opt_set_chlayout(decoder->swrContext, "in_chlayout", &decoder->channelLayout, 0);
		av_opt_set_chlayout(decoder->swrContext, "out_chlayout", &decoder->channelLayout, 0);
		av_opt_set_int(decoder->swrContext, "in_sample_rate", codecpar->sample_rate, 0);
		av_opt_set_int(decoder->swrContext, "out_sample_rate", codecpar->sample_rate, 0);
		av_opt_set_sample_fmt(decoder->swrContext, "in_sample_fmt", decoder->codecContext->sample_fmt, 0);
		av_opt_set_sample_fmt(decoder->swrContext, "out_sample_fmt", AV_SAMPLE_FMT_FLTP, 0);

		if (!decoder->succeeded(swr_init(decoder->swrContext)))
			goto cleanup;
	}
	else
	{
		if (!decoder->succeeded(av_channel_layout_copy(&decoder->channelLayout, &codecpar->ch_layout)))
			goto cleanup;

		if (decoder->channelLayout.nb_channels == 0)
		{
			av_channel_layout_uninit(&decoder->channelLayout);
			av_channel_layout_default(&decoder->channelLayout, codecpar->ch_layout.nb_channels);
		}
	}

	decoder->frame = av_frame_alloc();
	decoder->packet = av_packet_alloc();
	if (!decoder->allocated(decoder->frame) || !decoder->allocated(decoder->packet))
		goto cleanup;

	if (decoder->channelLayout.nb_channels <= 0 || decoder->channelLayout.nb_channels > MAX_CHANNELS)
		goto cleanup;

	decoder->channels = decoder->channelLayout.nb_channels;
	decoder->sampleRate = codecpar->sample_rate;
	decoder->sampleFormat = decoder->codecContext->sample_fmt;
	decoder->currentFrame = 0;
	decoder->endOfStream = false;
	decoder->seekable = (decoder->formatContext->pb && decoder->formatContext->pb->seekable);

	// get encoder delay from the stream we just opened
	if (stream->start_time != AV_NOPTS_VALUE && stream->start_time > 0)
	{
		double startTimeSeconds = (double)stream->start_time * stream->time_base.num / stream->time_base.den;
		encoderDelaySamples = (unsigned int)floor(startTimeSeconds * decoder->sampleRate);
	}

	// calculate total frames - subtract encoder delay for BASS-like behavior
	if (stream->duration > 0 && stream->time_base.den > 0)
		duration = (double)stream->duration * stream->time_base.num / stream->time_base.den;
	else if (decoder->formatContext->duration > 0)
		duration = (double)decoder->formatContext->duration / AV_TIME_BASE;
	else
		duration = 300.0; // fallback

	totalFrames = (unsigned int)floor(duration * decoder->sampleRate);
	decoder->totalFrames = totalFrames > encoderDelaySamples ? totalFrames - encoderDelaySamples : totalFrames;

	decoder->frameBuffer = nullptr;
	decoder->frameBufferSize = 0;
	decoder->frameBufferOffset = 0;
	decoder->frameBufferValidSamples = 0;

	// positions are relative to the first frame that can be decoded, which isn't always at the start time of the container
	if (!decodeNextFrame(decoder))
		goto cleanup;
	if (decoder->frame->pts != AV_NOPTS_VALUE)
		decoder->startPts = decoder->frame->pts;
	else if (stream->start_time != AV_NOPTS_VALUE)
		decoder->startPts = stream->start_time;
	convertFrameToBuffer(decoder);
	av_frame_unref(decoder->frame);

	if (aOutOfMemory)
		goto cleanup;

	return decoder;

cleanup:
	close(decoder);
	return nullptr;
}

void close(FFmpegDecoder *decoder)
{
	// these do nothing for whatever open() didn't get to
	avformat_close_input(&decoder->formatContext);
	avcodec_free_context(&decoder->codecContext);
	swr_free(&decoder->swrContext);
	av_frame_free(&decoder->frame);
	av_packet_free(&decoder->packet);

	// cleanup channel layout
	av_channel_layout_uninit(&decoder->channelLayout);

	// cleanup io context
	if (decoder->avioContext)
	{
		unsigned char *bufferToFree = decoder->avioContext->buffer;
		avio_context_free(&decoder->avioContext);
		av_free(bufferToFree);
	}
	else
	{
		av_free(decoder->ioBuffer);
	}

	delete decoder->ioContext;
	delete[] decoder->frameBuffer;
	delete decoder;
}

bool seekToFrame(FFmpegDecoder *decoder, unsigned long long frameIndex)
{
	if (!decoder->seekable)
	{
#ifdef _DEBUG
		SoLoud::logStdout("ffmpeg: seek rejected - not seekable\n");
#endif
		return false;
	}

	unsigned long long currentPos = getCurrentFrame(decoder);
	if (frameIndex == currentPos)
	{
#ifdef _DEBUG
		SoLoud::logStdout("ffmpeg: seek skipped - already at frame %llu\n", frameIndex);
#endif
		return true;
	}

	AVStream *stream = decoder->formatContext->streams[decoder->audioStreamIndex];
	const AVRational frameTime = {1, (int)decoder->sampleRate};
	unsigned long long warmup =
	    std::max<unsigned long long>((unsigned long long)decoder->sampleRate * SEEK_WARMUP_MS / 1000, std::max(stream->codecpar->seek_preroll, 0));

	while (true)
	{
		int64_t timestamp = decoder->startPts + av_rescale_q((int64_t)frameIndex - (int64_t)warmup, frameTime, stream->time_base);
		const int64_t firstTimestamp = decoder->firstPacketPts != AV_NOPTS_VALUE ? decoder->firstPacketPts : decoder->startPts;
		const bool fromStart = timestamp <= firstTimestamp;
		if (fromStart)
			timestamp = firstTimestamp;

#ifdef _DEBUG
		SoLoud::logStdout("ffmpeg: seeking from frame=%llu (%.3fs) to frame %llu (%.3fs), warmup=%llu, timestamp=%lld\n", currentPos,
		                  (double)currentPos / decoder->sampleRate, frameIndex, (double)frameIndex / decoder->sampleRate, warmup, (long long)timestamp);
#endif

		// seek to keyframe at or before that
		int ret = avformat_seek_file(decoder->formatContext, decoder->audioStreamIndex, INT64_MIN, timestamp, timestamp, AVSEEK_FLAG_BACKWARD);
		if (ret < 0)
		{
#ifdef _DEBUG
			SoLoud::logStdout("ffmpeg: seek failed with error %d\n", ret);
#endif
			return false;
		}

		// reset decoder state
		avcodec_flush_buffers(decoder->codecContext);

		// flush resampler buffers
		if (decoder->swrContext)
		{
			long long delay = swr_get_delay(decoder->swrContext, decoder->sampleRate);
			if (delay > 0)
			{
#ifdef _DEBUG
				SoLoud::logStdout("ffmpeg: flushing %lld samples from resampler\n", delay);
#endif
				swr_drop_output(decoder->swrContext, (int)delay);
			}
		}

		// invalidate frame buffer
		decoder->frameBufferOffset = 0;
		decoder->frameBufferValidSamples = 0;
		decoder->endOfStream = false;
		decoder->currentFrame = 0;

		// decode first frame to establish where we actually landed
		const bool decoded = decodeNextFrame(decoder);
		const bool positionKnown = decoded && decoder->frame->pts != AV_NOPTS_VALUE;
		if (positionKnown)
			decoder->currentFrame = av_rescale_q(decoder->frame->pts - decoder->startPts, stream->time_base, frameTime);

#ifdef _DEBUG
		SoLoud::logStdout("ffmpeg: landed at frame %lld (decoded %d, position known %d), target is frame %llu\n", decoder->currentFrame, decoded, positionKnown,
		                  frameIndex);
#endif

		if (decoded && (fromStart || (positionKnown && decoder->currentFrame <= (long long)frameIndex)))
			break;

		av_frame_unref(decoder->frame);
		if (fromStart)
			return false;
		warmup *= SEEK_WARMUP_GROWTH;
	}
	convertFrameToBuffer(decoder); // frame is now in buffer, ready to be consumed
	av_frame_unref(decoder->frame);

	// read forward to the target (discarding audio)
	if (decoder->currentFrame < (long long)frameIndex)
		readFrames(decoder, (unsigned long long)((long long)frameIndex - decoder->currentFrame), nullptr);

#ifdef _DEBUG
	SoLoud::logStdout("ffmpeg: seek completed - target frame %llu (%.3fs), actual frame %llu (%.3fs)\n", frameIndex, (double)frameIndex / decoder->sampleRate,
	                  getCurrentFrame(decoder), (double)getCurrentFrame(decoder) / decoder->sampleRate);
#endif

	return true;
}

unsigned long long readFrames(FFmpegDecoder *decoder, unsigned long long framesToRead, float *buffer)
{
	if (framesToRead == 0)
		return 0;

	unsigned long long framesRead = 0;
	unsigned int channels = decoder->channels;

	while (framesRead < framesToRead && !decoder->endOfStream)
	{
		// use buffered frame data if available
		if (decoder->frameBufferValidSamples > decoder->frameBufferOffset)
		{
			unsigned long long available = decoder->frameBufferValidSamples - decoder->frameBufferOffset;
			unsigned long long toCopy = std::min(available, framesToRead - framesRead);

			if (toCopy > 0)
			{
				// copy frame data in planar format
				for (unsigned int ch = 0; buffer && ch < channels; ch++)
				{
					float *src = decoder->frameBuffer + ch * decoder->frameBufferValidSamples + decoder->frameBufferOffset;
					float *dst = buffer + ch * framesToRead + framesRead;
					memcpy(dst, src, toCopy * sizeof(float));
				}

				decoder->frameBufferOffset += (unsigned int)toCopy;
				framesRead += toCopy;
				decoder->currentFrame += (long long)toCopy;
			}
		}
		else
		{
			// need to decode next frame
			if (!decodeNextFrame(decoder))
				break;

			convertFrameToBuffer(decoder);
			av_frame_unref(decoder->frame);
		}
	}

	return framesRead;
}

result loadToMemory(File *aFile, float **aData, unsigned int *aSampleCount, unsigned int *aChannels, float *aSampleRate)
{
	constexpr bool oneshot = true;
	bool outOfMemory = false;
	FFmpegDecoder *decoder = open(aFile, outOfMemory, oneshot);
	if (!decoder)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	*aChannels = getChannels(decoder);
	*aSampleRate = (float)getSampleRate(decoder);
	unsigned long long totalFrames = getTotalFrameCount(decoder);

	if (totalFrames == 0)
	{
		close(decoder);
		return FILE_LOAD_FAILED;
	}

	*aSampleCount = (unsigned int)totalFrames;
	// the number of frames has 32 bits, so this can only overflow if size_t does too
	*aData = totalFrames <= SIZE_MAX / sizeof(float) / *aChannels ? new (std::nothrow) float[(size_t)totalFrames * *aChannels] : nullptr;
	if (!*aData)
	{
		close(decoder);
		return OUT_OF_MEMORY;
	}

	unsigned long long framesRead = readFrames(decoder, totalFrames, *aData);
	close(decoder);

	if (framesRead == 0 || outOfMemory)
	{
		delete[] *aData;
		*aData = nullptr;
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	// the length from the container can be too long, the channels have to follow each other without a gap
	if (framesRead < totalFrames)
	{
		for (unsigned int ch = 1; ch < *aChannels; ch++)
			memmove(*aData + ch * framesRead, *aData + ch * totalFrames, (size_t)framesRead * sizeof(float));
		*aSampleCount = (unsigned int)framesRead;
	}

	return SO_NO_ERROR;
}

unsigned int getChannels(FFmpegDecoder *decoder)
{
	return decoder->channels;
}

unsigned int getSampleRate(FFmpegDecoder *decoder)
{
	return decoder->sampleRate;
}

unsigned long long getTotalFrameCount(FFmpegDecoder *decoder)
{
	return decoder->totalFrames;
}

unsigned long long getCurrentFrame(FFmpegDecoder *decoder)
{
	return decoder->currentFrame > 0 ? (unsigned long long)decoder->currentFrame : 0;
}

bool isEndOfStream(FFmpegDecoder *decoder)
{
	return decoder->endOfStream && decoder->frameBufferOffset >= decoder->frameBufferValidSamples;
}

} // namespace SoLoud::FFmpeg
#endif
