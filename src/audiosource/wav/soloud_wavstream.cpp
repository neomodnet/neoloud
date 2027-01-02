/*
SoLoud audio engine
Copyright (c) 2013-2018 Jari Komppa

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

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <new>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dr_flac.h"
#include "dr_mp3.h"
#include "dr_wav.h"
#include "stb_vorbis.h"

#include "soloud_drlib.h"
#include "soloud_mpg123.h"

#include "soloud_ffmpeg.h"

#include "soloud_stb.h"

#include "soloud.h"
#include "soloud_file.h"
#include "soloud_wavstream.h"

namespace SoLoud
{

namespace // static
{

// All dr_* libraries use the same seek origin values: 0=SET, 1=CUR, 2=END
// These are duplicated to avoid UBSan warnings, even though the underlying types are the same
size_t drlib_read_func(void *pUserData, void *pBufferOut, size_t bytesToRead)
{
	File *fp = (File *)pUserData;
	return fp->read((unsigned char *)pBufferOut, (unsigned int)bytesToRead);
}

template <typename Return, typename Origin>
Return drlib_seek_func(void *pUserData, int offset, Origin origin)
{
	File *fp = (File *)pUserData;

	if (origin == 1) // CUR
		offset += fp->pos();
	else if (origin == 2) // END
		offset += fp->length();

	fp->seek(offset);
	return 1;
}

template <typename Return, typename Cursor>
Return drlib_tell_func(void *pUserData, Cursor *pCursor)
{
	File *fp = (File *)pUserData;
	*pCursor = (drwav_int64)fp->pos();
	return 1;
}

} // namespace

void WavStreamInstance::FileInstanceHandle::fileDeleter(File *rawFile)
{
	delete rawFile;
}

WavStreamInstance::WavStreamInstance(WavStream *aParent)
    : mParent(aParent),
      mOffset(0),
      /* don't delete the parent's stream file! */
      mFile(nullptr, mParent->mStreamFile ? &WavStreamInstance::FileInstanceHandle::noopFileDeleter : &WavStreamInstance::FileInstanceHandle::fileDeleter)
{
	if (mParent->mMemFile)
	{
		MemoryFile *mf = new (std::nothrow) MemoryFile();
		if (!mf)
		{
			mOutOfMemory = true;
			return;
		}
		mf->openMem(mParent->mMemFile->getMemPtr(), mParent->mMemFile->length(), false, false);
		mFile.reset(mf);
	}
	else if (mParent->mFilename)
	{
		std::unique_ptr<DiskFile> df(new (std::nothrow) DiskFile());
		const result res = df ? df->open(mParent->mFilename.get()) : OUT_OF_MEMORY;
		if (res != SO_NO_ERROR)
		{
			// otherwise it was there when the parent loaded it, but isn't anymore
			mOutOfMemory = res == OUT_OF_MEMORY;
			return;
		}
		mFile.reset(df.release());
	}
	else if (mParent->mStreamFile)
	{
		mFile.reset(mParent->mStreamFile);
		mFile->seek(0); // stb_vorbis assumes file offset to be at start of ogg
	}
	else
	{
		return;
	}

	// TODO: allow re-using handle from initial parse (to avoid redundant initialization)
	switch (mParent->mFiletype)
	{
	case WAVSTREAM_WAV: {
		const auto callbacks = drlibAllocationCallbacks<drwav_allocation_callbacks>(mOutOfMemory);
		std::unique_ptr<drwav> drwavTemp(new (std::nothrow) drwav());
		if (!drwavTemp)
			mOutOfMemory = true;
		else if (drwav_init(drwavTemp.get(), drlib_read_func, drlib_seek_func, drlib_tell_func, (void *)mFile, &callbacks))
			mWav = drwavTemp.release();
	}
	break;
	case WAVSTREAM_OGG: {
		int e = VORBIS__no_error;
		std::unique_ptr<STBDecoder> stbTemp(new (std::nothrow) STBDecoder());
		if (!stbTemp)
			mOutOfMemory = true;
		else if ((stbTemp->vorbis = stb_vorbis_open_file((Soloud_Filehack *)mFile.get(), 0, &e, nullptr)))
			mOgg = stbTemp.release();
		else
			mOutOfMemory = e == VORBIS_outofmem;
	}
	break;
	case WAVSTREAM_FLAC: {
		const auto callbacks = drlibAllocationCallbacks<drflac_allocation_callbacks>(mOutOfMemory);
		mFlac = drflac_open(drlib_read_func, drlib_seek_func, drlib_tell_func, (void *)mFile, &callbacks);
	}
	break;
	case WAVSTREAM_MPG123: {
		mMpg123 = MPG123::open(mFile, mOutOfMemory);
	}
	break;
	case WAVSTREAM_DRMP3: {
		const auto callbacks = drlibAllocationCallbacks<drmp3_allocation_callbacks>(mOutOfMemory);
		std::unique_ptr<drmp3> drmp3Temp(new (std::nothrow) drmp3());
		if (!drmp3Temp)
			mOutOfMemory = true;
		else if (drmp3_init(drmp3Temp.get(), drlib_read_func, drlib_seek_func, drlib_tell_func, nullptr, (void *)mFile, &callbacks))
		{
			mDrmp3 = drmp3Temp.release();
			if (mParent->mMp3SeekPointCount > 0)
				drmp3_bind_seek_table(mDrmp3, mParent->mMp3SeekPointCount, mParent->mMp3SeekPoints.get());
		}
	}
	break;
	case WAVSTREAM_FFMPEG: {
		mFfmpeg = FFmpeg::open(mFile, mOutOfMemory);
	}
	break;
	}

	if (!haveCodec())
	{
		// we initialized nothing, close the file
		mFile.reset();
	}
}

WavStreamInstance::~WavStreamInstance()
{
	if (!haveCodec())
		return;
	switch (mParent->mFiletype)
	{
	case WAVSTREAM_WAV: {
		drwav_uninit(mWav);
		delete mWav;
	}
	break;
	case WAVSTREAM_OGG: {
		stb_vorbis_close(mOgg->vorbis);
		delete mOgg;
	}
	break;
	case WAVSTREAM_FLAC: {
		drflac_close(mFlac);
	}
	break;
	case WAVSTREAM_MPG123: {
		MPG123::close(mMpg123);
	}
	break;
	case WAVSTREAM_DRMP3: {
		drmp3_uninit(mDrmp3);
		delete mDrmp3;
	}
	break;
	case WAVSTREAM_FFMPEG: {
		FFmpeg::close(mFfmpeg);
	}
	break;
	}
};

unsigned int WavStreamInstance::getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int /* aBufferSize */)
{
	unsigned int offset = 0;
	float tmp[SAMPLE_GRANULARITY * MAX_CHANNELS];
	if (!haveCodec())
		return 0;
	switch (mParent->mFiletype)
	{
	case WAVSTREAM_FLAC: {
		unsigned int i, j, k;

		for (i = 0; i < aSamplesToRead; i += SAMPLE_GRANULARITY)
		{
			unsigned int blockSize = (aSamplesToRead - i) > SAMPLE_GRANULARITY ? SAMPLE_GRANULARITY : aSamplesToRead - i;
			offset += (unsigned int)drflac_read_pcm_frames_f32(mFlac, blockSize, tmp);

			for (j = 0; j < blockSize; j++)
			{
				for (k = 0; k < mChannels; k++)
				{
					aBuffer[k * aSamplesToRead + i + j] = tmp[j * mFlac->channels + k];
				}
			}
		}
		mOffset += offset;
		return offset;
	}
	break;
	case WAVSTREAM_MPG123: {
		const int mpg123Channels = MPG123::getChannels(mMpg123);
		unsigned int i, j, k;

		for (i = 0; i < aSamplesToRead; i += SAMPLE_GRANULARITY)
		{
			unsigned int blockSize = (aSamplesToRead - i) > SAMPLE_GRANULARITY ? SAMPLE_GRANULARITY : aSamplesToRead - i;
			size_t framesRead = MPG123::readFrames(mMpg123, blockSize, tmp);
			offset += (unsigned int)framesRead;

			for (j = 0; j < framesRead; j++)
			{
				for (k = 0; k < mChannels; k++)
				{
					aBuffer[k * aSamplesToRead + i + j] = tmp[j * mpg123Channels + k];
				}
			}

			if (framesRead < blockSize)
				break;
		}
		mOffset += offset;
		return offset;
	}
	break;
	case WAVSTREAM_DRMP3: {
		unsigned int i, j, k;

		for (i = 0; i < aSamplesToRead; i += SAMPLE_GRANULARITY)
		{
			unsigned int blockSize = (aSamplesToRead - i) > SAMPLE_GRANULARITY ? SAMPLE_GRANULARITY : aSamplesToRead - i;
			offset += (unsigned int)drmp3_read_pcm_frames_f32(mDrmp3, blockSize, tmp);

			for (j = 0; j < blockSize; j++)
			{
				for (k = 0; k < mChannels; k++)
				{
					aBuffer[k * aSamplesToRead + i + j] = tmp[j * mDrmp3->channels + k];
				}
			}
		}
		mOffset += offset;
		return offset;
	}
	break;
	case WAVSTREAM_OGG: {
		unsigned int i;

		for (i = 0; i < aSamplesToRead; i += SAMPLE_GRANULARITY)
		{
			unsigned int blockSize = (aSamplesToRead - i) > SAMPLE_GRANULARITY ? SAMPLE_GRANULARITY : aSamplesToRead - i;
			unsigned int samplesRead = mOgg->decodeOggFrames(aBuffer + i, blockSize, aSamplesToRead, mChannels);
			offset += samplesRead;

			if (samplesRead < blockSize)
			{
				mOgg->mEnded = true;
				break; // end of stream
			}
		}

		mOffset += offset;
		return offset;
	}
	break;
	case WAVSTREAM_WAV: {
		unsigned int i, j, k;
		// WAV files can have more than MAX_CHANNELS, and all of them are decoded
		const unsigned int maxBlockSize = std::min<unsigned int>(SAMPLE_GRANULARITY, (unsigned int)(sizeof(tmp) / sizeof(float)) / mWav->channels);

		for (i = 0; i < aSamplesToRead; i += maxBlockSize)
		{
			unsigned int blockSize = (aSamplesToRead - i) > maxBlockSize ? maxBlockSize : aSamplesToRead - i;
			offset += (unsigned int)drwav_read_pcm_frames_f32(mWav, blockSize, tmp);

			for (j = 0; j < blockSize; j++)
			{
				for (k = 0; k < mChannels; k++)
				{
					aBuffer[k * aSamplesToRead + i + j] = tmp[j * mWav->channels + k];
				}
			}
		}
		mOffset += offset;
		return offset;
	}
	break;
	case WAVSTREAM_FFMPEG: {
		offset = (unsigned int)FFmpeg::readFrames(mFfmpeg, aSamplesToRead, aBuffer);
		mOffset += offset;
		return offset;
	}
	break;
	}
	return aSamplesToRead;
}

result WavStreamInstance::seek(double aSeconds, float *mScratch, unsigned int mScratchSize)
{
	if (!haveCodec())
		return AudioSourceInstance::seek(aSeconds, mScratch, mScratchSize);

	switch (mParent->mFiletype)
	{
	case WAVSTREAM_DRMP3: {
		drmp3_uint64 targetFrame = (drmp3_uint64)floor(aSeconds * mDrmp3->sampleRate);
		if (drmp3_seek_to_pcm_frame(mDrmp3, targetFrame))
		{
			// Since the position that we just sought to might not be *exactly*
			// the position we asked for, we're re-calculating the position just
			// for the sake of correctness.
			mOffset = (unsigned int)mDrmp3->currentPCMFrame;
			double newPosition = static_cast<double>(mOffset) / mBaseSamplerate;
			mStreamPosition = newPosition;
			return SO_NO_ERROR;
		}
		return UNKNOWN_ERROR;
	}
	case WAVSTREAM_MPG123: {
		off_t targetFrame = (off_t)floor(aSeconds * mBaseSamplerate);
		off_t seekResult = MPG123::seekToFrame(mMpg123, targetFrame);
		if (seekResult >= 0)
		{
			mOffset = (unsigned int)seekResult; // libmpg123 helpfully returns the actual position seeked to
			double newPosition = static_cast<double>(mOffset) / mBaseSamplerate;
			mStreamPosition = newPosition;
			return SO_NO_ERROR;
		}
		return UNKNOWN_ERROR;
	}
	case WAVSTREAM_OGG: {
		unsigned int pos = (unsigned int)floor(mBaseSamplerate * aSeconds);

		if (stb_vorbis_seek(mOgg->vorbis, pos) == 1)
		{
			// sample-exact: the next sample out is the target (stb_vorbis_get_sample_offset() is the end of the frame it decoded to get there)
			mOffset = pos;
			double newPosition = static_cast<double>(mOffset) / mBaseSamplerate;
			mStreamPosition = newPosition;

			mOgg->mEnded = mOffset >= mParent->mSampleCount;

			return SO_NO_ERROR;
		}
		return UNKNOWN_ERROR;
	}
	case WAVSTREAM_WAV: {
		drwav_uint64 targetFrame = (drwav_uint64)floor(aSeconds * mWav->sampleRate);

		if (drwav_seek_to_pcm_frame(mWav, targetFrame))
		{
			/* Same as above */
			mOffset = (unsigned int)mWav->readCursorInPCMFrames;
			double newPosition = static_cast<double>(mOffset) / mBaseSamplerate;
			mStreamPosition = newPosition;
			return SO_NO_ERROR;
		}
		return UNKNOWN_ERROR;
	}
	case WAVSTREAM_FLAC: {
		drflac_uint64 targetFrame = (drflac_uint64)floor(aSeconds * mFlac->sampleRate);

		if (drflac_seek_to_pcm_frame(mFlac, targetFrame))
		{
			/* Same as above */
			mOffset = (unsigned int)mFlac->currentPCMFrame;
			double newPosition = static_cast<double>(mOffset) / mBaseSamplerate;
			mStreamPosition = newPosition;
			return SO_NO_ERROR;
		}
		return UNKNOWN_ERROR;
	}
	case WAVSTREAM_FFMPEG: {
		unsigned long long targetFrame = (unsigned long long)floor(aSeconds * mBaseSamplerate);

		if (FFmpeg::seekToFrame(mFfmpeg, targetFrame))
		{
			mOffset = (unsigned int)FFmpeg::getCurrentFrame(mFfmpeg);
			mStreamPosition = static_cast<double>(mOffset) / mBaseSamplerate;
			return SO_NO_ERROR;
		}
		return UNKNOWN_ERROR;
	}
	}

	return AudioSourceInstance::seek(aSeconds, mScratch, mScratchSize);
}

result WavStreamInstance::rewind()
{
	mOffset = 0;
	mStreamPosition = 0.0f;
	if (!haveCodec())
		return 0;

	switch (mParent->mFiletype)
	{
	case WAVSTREAM_OGG: {
		if (stb_vorbis_seek_start(mOgg->vorbis) == 1)
			mOgg->mEnded = false;
	}
	break;
	case WAVSTREAM_FLAC:
		drflac_seek_to_pcm_frame(mFlac, 0);
		break;
	case WAVSTREAM_MPG123:
		MPG123::seekToFrame(mMpg123, 0);
		break;
	case WAVSTREAM_DRMP3:
		drmp3_seek_to_pcm_frame(mDrmp3, 0);
		break;
	case WAVSTREAM_WAV:
		drwav_seek_to_pcm_frame(mWav, 0);
		break;
	case WAVSTREAM_FFMPEG:
		FFmpeg::seekToFrame(mFfmpeg, 0);
		break;
	}
	return 0;
}

bool WavStreamInstance::hasEnded()
{
	// check if we've reached the estimated sample count
	if (mOffset >= mParent->mSampleCount)
		return true;

	// the file couldn't be opened (or decoded) again, so there is nothing to wait for
	if (!haveCodec())
		return true;

	// for codecs that have reliable end-of-stream indicators, check those too
	switch (mParent->mFiletype)
	{
	case WAVSTREAM_OGG:
		return mOgg->mEnded;
	case WAVSTREAM_MPG123:
		return MPG123::isAtEnd(mMpg123);
	case WAVSTREAM_DRMP3:
		return mDrmp3->atEnd;
	case WAVSTREAM_FFMPEG:
		return FFmpeg::isEndOfStream(mFfmpeg);
	case WAVSTREAM_FLAC:
	case WAVSTREAM_WAV:
		break;
	}

	return false;
}

WavStream::WavStream(bool preferFFmpeg)
    : mMp3SeekPointCount(0),
      mPreferFFmpeg(preferFFmpeg),
      mFiletype(WAVSTREAM_WAV),
      mStreamFile(nullptr),
      mSampleCount(0)
{
}

WavStream::~WavStream()
{
	stop();
}

#define MAKEDWORD(a, b, c, d) (((d) << 24) | ((c) << 16) | ((b) << 8) | (a))

result WavStream::loadwav(File *fp)
{
	fp->seek(0);
	bool outOfMemory = false;
	const auto callbacks = drlibAllocationCallbacks<drwav_allocation_callbacks>(outOfMemory);
	drwav decoder;

	if (!drwav_init(&decoder, drlib_read_func, drlib_seek_func, drlib_tell_func, (void *)fp, &callbacks))
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	mChannels = decoder.channels;
	if (mChannels > MAX_CHANNELS)
	{
		mChannels = MAX_CHANNELS;
	}

	mBaseSamplerate = (float)decoder.sampleRate;
	mSampleCount = (unsigned int)decoder.totalPCMFrameCount;
	mFiletype = WAVSTREAM_WAV;
	drwav_uninit(&decoder);

	return SO_NO_ERROR;
}

result WavStream::loadogg(File *fp)
{
	fp->seek(0);
	int e = VORBIS__no_error;
	stb_vorbis *v;
	v = stb_vorbis_open_file((Soloud_Filehack *)fp, 0, &e, nullptr);
	if (v == nullptr)
		return e == VORBIS_outofmem ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	stb_vorbis_comment comment = stb_vorbis_get_comment(v);
	// skip broken "avc[...]"-encoded vorbis files, ffmpeg handles it correctly, stb_vorbis doesn't
	for (int i = 0; i < comment.comment_list_length; i++)
	{
		const char *currcom = nullptr;
		// no comment, allow this file
		if (!(comment.comment_list && (currcom = comment.comment_list[i]) && (*currcom != '\0')))
		{
			break;
		}

		if (strncmp("encoder=", currcom, (sizeof("encoder=") - 1)) == 0)
		{
			currcom += (sizeof("encoder=") - 1);
			if (*currcom != '\0' && (strncmp("avc", currcom, (sizeof("avc") - 1)) == 0))
			{
				stb_vorbis_close(v);
				return FILE_LOAD_FAILED;
			}
			else
			{
				// we got "encoder=" something other than avc[...], so allow this file
				break;
			}
		}
	}

	stb_vorbis_info info = stb_vorbis_get_info(v);
	mChannels = info.channels;
	if (info.channels > MAX_CHANNELS)
	{
		mChannels = MAX_CHANNELS;
	}
	mBaseSamplerate = (float)info.sample_rate;
	unsigned int samples = stb_vorbis_stream_length_in_samples(v);
	stb_vorbis_close(v);
	mFiletype = WAVSTREAM_OGG;

	// NOTE: stb_vorbis_stream_length_in_samples may be inaccurate for some files
	// we handle this gracefully in hasEnded() and getAudio()
	mSampleCount = samples;

	return 0;
}

result WavStream::loadflac(File *fp)
{
	fp->seek(0);
	bool outOfMemory = false;
	const auto callbacks = drlibAllocationCallbacks<drflac_allocation_callbacks>(outOfMemory);
	drflac *decoder = drflac_open(drlib_read_func, drlib_seek_func, drlib_tell_func, (void *)fp, &callbacks);

	if (decoder == nullptr)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	mChannels = decoder->channels;
	if (mChannels > MAX_CHANNELS)
	{
		mChannels = MAX_CHANNELS;
	}

	mBaseSamplerate = (float)decoder->sampleRate;
	mSampleCount = (unsigned int)decoder->totalPCMFrameCount;
	mFiletype = WAVSTREAM_FLAC;
	drflac_close(decoder);

	return SO_NO_ERROR;
}

result WavStream::loadmpg123(File *fp)
{
	fp->seek(0);
	bool outOfMemory = false;
	MPG123::MPG123Decoder *decoder = MPG123::open(fp, outOfMemory);

	if (!decoder)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	mChannels = MPG123::getChannels(decoder);
	if (mChannels > MAX_CHANNELS)
	{
		mChannels = MAX_CHANNELS;
	}

	mBaseSamplerate = (float)MPG123::getSampleRate(decoder);
	off_t totalFrames = MPG123::getTotalFrameCount(decoder);

	if (totalFrames <= 0)
	{
		MPG123::close(decoder);
		return FILE_LOAD_FAILED;
	}

	mSampleCount = (unsigned int)totalFrames;
	mFiletype = WAVSTREAM_MPG123;

	MPG123::close(decoder);
	return SO_NO_ERROR;
}

result WavStream::loaddrmp3(File *fp)
{
	fp->seek(0);
	bool outOfMemory = false;
	const auto callbacks = drlibAllocationCallbacks<drmp3_allocation_callbacks>(outOfMemory);
	drmp3 decoder;
	if (!drmp3_init(&decoder, drlib_read_func, drlib_seek_func, drlib_tell_func, nullptr, (void *)fp, &callbacks))
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	mChannels = decoder.channels;
	if (mChannels > MAX_CHANNELS)
	{
		mChannels = MAX_CHANNELS;
	}

	drmp3_uint64 samples = drmp3_get_pcm_frame_count(&decoder);

	if (!samples)
	{
		drmp3_uninit(&decoder);
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	// validate by trying to decode a couple (2) frames, so that we can actually report an error and fall back to ffmpeg if it fails
	float temp_buffer[2304 * 2];
	drmp3_seek_to_pcm_frame(&decoder, 0);

	int successful_frames = 0;
	for (int i = 0; i < 2; i++)
	{
		if (drmp3_read_pcm_frames_f32(&decoder, 1152, &temp_buffer[0]) > 0)
			successful_frames++;
	}

	if (successful_frames < 2)
	{
		drmp3_uninit(&decoder);
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	mBaseSamplerate = (float)decoder.sampleRate;
	mSampleCount = (unsigned int)samples;
	mFiletype = WAVSTREAM_DRMP3;

	mMp3SeekPoints.reset();
	mMp3SeekPointCount = 0;

	double fileLengthSeconds = static_cast<double>(mSampleCount) / mBaseSamplerate;
	double seekPointIntervalSeconds = 5.0; // 1 seek point every 5 seconds

	// cap seek points to avoid memory blowup
	mMp3SeekPointCount = (drmp3_uint32)((fileLengthSeconds / seekPointIntervalSeconds) + 1);
	mMp3SeekPointCount = mMp3SeekPointCount < 16 ? 16 : mMp3SeekPointCount;
	mMp3SeekPointCount = mMp3SeekPointCount > 1000 ? 1000 : mMp3SeekPointCount;

	// seeking also works without them, just slower
	mMp3SeekPoints.reset(new (std::nothrow) drmp3_seek_point[mMp3SeekPointCount]);
	if (!mMp3SeekPoints || !drmp3_calculate_seek_points(&decoder, &mMp3SeekPointCount, mMp3SeekPoints.get()))
	{
		mMp3SeekPoints.reset();
		mMp3SeekPointCount = 0;
	}

	drmp3_uninit(&decoder);

	return SO_NO_ERROR;
}

result WavStream::loadffmpeg(File *fp)
{
	bool outOfMemory = false;
	if (!mFFmpegRef)
		mFFmpegRef = FFmpeg::LibraryRef::acquire(outOfMemory);
	if (!mFFmpegRef)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	fp->seek(0);
	FFmpeg::FFmpegDecoder *decoder = FFmpeg::open(fp, outOfMemory);
	if (!decoder)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	mChannels = FFmpeg::getChannels(decoder);
	if (mChannels > MAX_CHANNELS)
	{
		mChannels = MAX_CHANNELS;
	}
	mBaseSamplerate = (float)FFmpeg::getSampleRate(decoder);
	mSampleCount = (unsigned int)FFmpeg::getTotalFrameCount(decoder);
	mFiletype = WAVSTREAM_FFMPEG;

	FFmpeg::close(decoder);
	return SO_NO_ERROR;
}

result WavStream::load(const char *aFilename)
{
	stop();
	mFilename.reset();
	mMemFile.reset();
	mMp3SeekPoints.reset();
	mMp3SeekPointCount = 0;
	mSampleCount = 0;
	mStreamFile = nullptr;

	DiskFile fp;
	result res = fp.open(aFilename);
	if (res != SO_NO_ERROR)
		return res;

	int len = (int)strlen(aFilename);
	mFilename.reset(new (std::nothrow) char[len + 1]);
	if (!mFilename)
		return OUT_OF_MEMORY;
	memcpy(mFilename.get(), aFilename, len);
	mFilename[len] = 0;

	res = parse(&fp);

	if (res != SO_NO_ERROR)
	{
		mFilename.reset();
		return res;
	}

	return res;
}

result WavStream::loadMem(const unsigned char *aData, unsigned int aDataLen, bool aCopy, bool aTakeOwnership)
{
	stop();
	mFilename.reset();
	mMemFile.reset();
	mMp3SeekPoints.reset();
	mMp3SeekPointCount = 0;
	mSampleCount = 0;
	mStreamFile = nullptr;

	if (aData == nullptr || aDataLen == 0)
		return INVALID_PARAMETER;

	MemoryFile *mf = new (std::nothrow) MemoryFile();
	if (!mf)
	{
		if (aTakeOwnership && !aCopy)
			delete[] aData;
		return OUT_OF_MEMORY;
	}
	result res = mf->openMem(aData, aDataLen, aCopy, aTakeOwnership);
	if (res != SO_NO_ERROR)
	{
		delete mf;
		return res;
	}

	res = parse(mf);

	if (res != SO_NO_ERROR)
	{
		delete mf;
		return res;
	}

	mMemFile.reset(mf);

	return 0;
}

result WavStream::loadToMem(const char *aFilename)
{
	DiskFile df;
	result res = df.open(aFilename);
	if (res == SO_NO_ERROR)
	{
		res = loadFileToMem(&df);
	}
	return res;
}

result WavStream::loadFile(File *aFile)
{
	stop();
	mFilename.reset();
	mMemFile.reset();
	mMp3SeekPoints.reset();
	mMp3SeekPointCount = 0;
	mSampleCount = 0;
	mStreamFile = nullptr;

	result res = parse(aFile);

	if (res != SO_NO_ERROR)
	{
		return res;
	}

	mStreamFile = aFile;

	return 0;
}

result WavStream::loadFileToMem(File *aFile)
{
	stop();
	mFilename.reset();
	mMemFile.reset();
	mMp3SeekPoints.reset();
	mMp3SeekPointCount = 0;
	mSampleCount = 0;
	mStreamFile = nullptr;

	MemoryFile *mf = new (std::nothrow) MemoryFile();
	if (!mf)
		return OUT_OF_MEMORY;
	result res = mf->openFileToMem(aFile);
	if (res != SO_NO_ERROR)
	{
		delete mf;
		return res;
	}

	res = parse(mf);

	if (res != SO_NO_ERROR)
	{
		delete mf;
		return res;
	}

	mMemFile.reset(mf);

	return res;
}

result WavStream::parse(File *aFile)
{
	// the next decoder is only tried if the one before couldn't make sense of the file, not if there wasn't enough memory
	result res = FILE_LOAD_FAILED;
	if (mPreferFFmpeg && (res = loadffmpeg(aFile)) != FILE_LOAD_FAILED)
		return res;

	int tag = aFile->read32();

	if (tag == MAKEDWORD('O', 'g', 'g', 'S'))
	{
		res = loadogg(aFile);
	}
	else if (tag == MAKEDWORD('R', 'I', 'F', 'F'))
	{
		res = loadwav(aFile);
	}
	else if (tag == MAKEDWORD('f', 'L', 'a', 'C'))
	{
		res = loadflac(aFile);
	}
	if (res != FILE_LOAD_FAILED)
		return res;

	// the MP3 decoders skip anything until something looks like a frame, so they "open" Ogg and FLAC files as noise
	const bool tryMp3 = tag != MAKEDWORD('O', 'g', 'g', 'S') && tag != MAKEDWORD('f', 'L', 'a', 'C');
	aFile->seek(0);
	if (tryMp3 && (res = loadmpg123(aFile)) != FILE_LOAD_FAILED)
		return res;
	if (tryMp3 && (res = loaddrmp3(aFile)) != FILE_LOAD_FAILED)
		return res;
	if (!mPreferFFmpeg)
		res = loadffmpeg(aFile);
	return res;
}

AudioSourceInstance *WavStream::createInstance()
{
	return new (std::nothrow) WavStreamInstance(this);
}

double WavStream::getLength()
{
	if (mBaseSamplerate == 0)
		return 0;
	return static_cast<double>(mSampleCount) / mBaseSamplerate;
}
}; // namespace SoLoud
