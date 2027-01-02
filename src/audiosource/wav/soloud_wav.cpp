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
#include <climits>
#include <cstddef>
#include <memory>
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

#include "soloud.h"
#include "soloud_file.h"
#include "soloud_wav.h"

namespace SoLoud
{

namespace // static
{

// Channel-separated samples while they are being decoded
struct PlanarBuffer
{
	std::unique_ptr<float[]> mData;
	size_t mFrames{0}; // per channel
	unsigned int mChannels;

	// makes space for aFrames frames per channel, and keeps the first aKeep of them
	result resize(size_t aFrames, size_t aKeep)
	{
		if (aFrames > SIZE_MAX / sizeof(float) / mChannels)
			return OUT_OF_MEMORY;
		std::unique_ptr<float[]> data(new (std::nothrow) float[aFrames * mChannels]);
		if (!data)
			return OUT_OF_MEMORY;
		for (unsigned int ch = 0; aKeep > 0 && ch < mChannels; ch++)
			memcpy(data.get() + ch * aFrames, mData.get() + ch * mFrames, aKeep * sizeof(float));
		mData = std::move(data);
		mFrames = aFrames;
		return SO_NO_ERROR;
	}
};

// Decodes a whole file into aWav. aReadFrames(frames, buffer) writes interleaved samples in aFileChannels channels, and returns how many frames it
// got, which are fewer than it was asked for only at the end. aFrames is what the file claims to hold: it may hold less, and if the claim is only
// an estimate also more, so nothing but aReadFrames decides how much there is. aOutOfMemory is
// what the decoder sets if it stopped early because of that.
template <typename ReadFrames>
result decodeFile(Wav &aWav, uint64_t aFrames, bool aEstimated, unsigned int aFileChannels, const bool &aOutOfMemory, ReadFrames aReadFrames)
{
	float interleaved[SAMPLE_GRANULARITY * MAX_CHANNELS];
	const size_t interleavedSize = sizeof(interleaved) / sizeof(float);
	if (aFrames > UINT_MAX || aFileChannels == 0 || aFileChannels > interleavedSize)
		return FILE_LOAD_FAILED;
	const size_t blockFrames = std::min<size_t>(SAMPLE_GRANULARITY, interleavedSize / aFileChannels);

	PlanarBuffer planar{.mData = nullptr, .mFrames = 0, .mChannels = std::min<unsigned int>(aFileChannels, MAX_CHANNELS)};
	result res = planar.resize(std::max<size_t>((size_t)aFrames, blockFrames), 0);
	if (res != SO_NO_ERROR)
		return res;

	size_t decoded = 0;
	while (aEstimated || decoded < aFrames)
	{
		const size_t wanted = aEstimated ? blockFrames : std::min<size_t>(blockFrames, (size_t)aFrames - decoded);
		const size_t got = aReadFrames(wanted, interleaved);
		if (got > UINT_MAX - decoded)
			return FILE_LOAD_FAILED;
		if (got > planar.mFrames - decoded && (res = planar.resize(planar.mFrames + std::max(planar.mFrames, got), decoded)) != SO_NO_ERROR)
			return res;
		for (unsigned int ch = 0; ch < planar.mChannels; ch++)
		{
			float *dest = planar.mData.get() + ch * planar.mFrames + decoded;
			for (size_t i = 0; i < got; i++)
				dest[i] = interleaved[i * aFileChannels + ch];
		}
		decoded += got;
		if (got < wanted)
			break;
	}

	if (aOutOfMemory)
		return OUT_OF_MEMORY;
	if (decoded == 0)
		return FILE_LOAD_FAILED;
	// the channels have to follow each other without a gap
	if (decoded != planar.mFrames && (res = planar.resize(decoded, decoded)) != SO_NO_ERROR)
		return res;

	aWav.mChannels = planar.mChannels;
	aWav.mSampleCount = (unsigned int)decoded;
	aWav.mData = planar.mData.release();
	return SO_NO_ERROR;
}

} // namespace

unsigned int WavInstance::getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize)
{
	if (mParent->mData == nullptr)
		return 0;

	unsigned int dataleft = mParent->mSampleCount - mOffset;
	unsigned int copylen = dataleft;
	if (copylen > aSamplesToRead)
		copylen = aSamplesToRead;

	unsigned int i;
	for (i = 0; i < mChannels; i++)
	{
		memcpy(aBuffer + i * aBufferSize, mParent->mData + mOffset + (size_t)i * mParent->mSampleCount, sizeof(float) * copylen);
	}

	mOffset += copylen;
	return copylen;
}

result WavInstance::rewind()
{
	mOffset = 0;
	mStreamPosition = 0.0f;
	return 0;
}

bool WavInstance::hasEnded()
{
	if (!(mFlags & AudioSourceInstance::LOOPING) && mOffset >= mParent->mSampleCount)
	{
		return true;
	}
	return false;
}

Wav::Wav(bool preferFFmpeg)
    : AudioSource(),
      mPreferFFmpeg(preferFFmpeg)
{
}

Wav::~Wav()
{
	stop();
	delete[] mData;
}

#define MAKEDWORD(a, b, c, d) (((d) << 24) | ((c) << 16) | ((b) << 8) | (a))

result Wav::loadwav(MemoryFile *aReader)
{
	bool outOfMemory = false;
	const auto callbacks = drlibAllocationCallbacks<drwav_allocation_callbacks>(outOfMemory);
	drwav decoder;

	if (!drwav_init_memory(&decoder, aReader->getMemPtr(), aReader->length(), &callbacks))
	{
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	mBaseSamplerate = (float)decoder.sampleRate;
	const result res = decodeFile(*this, decoder.totalPCMFrameCount, false, decoder.channels, outOfMemory,
	                              [&](size_t aFrames, float *aBuffer) { return (size_t)drwav_read_pcm_frames_f32(&decoder, aFrames, aBuffer); });
	drwav_uninit(&decoder);

	return res;
}

result Wav::loadogg(MemoryFile *aReader)
{
	int e = 0;
	stb_vorbis *vorbis = nullptr;
	vorbis = stb_vorbis_open_memory(aReader->getMemPtr(), aReader->length(), &e, nullptr);

	if (nullptr == vorbis)
	{
		return e == VORBIS_outofmem ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	stb_vorbis_comment comment = stb_vorbis_get_comment(vorbis);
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
				stb_vorbis_close(vorbis);
				return FILE_LOAD_FAILED;
			}
			else
			{
				// we got "encoder=" something other than avc[...], so allow this file
				break;
			}
		}
	}

	stb_vorbis_info info = stb_vorbis_get_info(vorbis);

	mBaseSamplerate = (float)info.sample_rate;
	const bool outOfMemory = false; // it only allocates when it's opened
	// stb_vorbis_stream_length_in_samples does not add up to what can be decoded, in some edge cases
	const result res =
	    decodeFile(*this, stb_vorbis_stream_length_in_samples(vorbis), true, (unsigned int)info.channels, outOfMemory, [&](size_t aFrames, float *aBuffer) {
		    return (size_t)stb_vorbis_get_samples_float_interleaved(vorbis, info.channels, aBuffer, (int)aFrames * info.channels);
	    });
	stb_vorbis_close(vorbis);

	return res;
}

result Wav::loadmpg123(MemoryFile *aReader)
{
	bool outOfMemory = false;
	MPG123::MPG123Decoder *decoder = MPG123::open(aReader, outOfMemory);

	if (!decoder)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	int channels = MPG123::getChannels(decoder);
	int sampleRate = MPG123::getSampleRate(decoder);
	off_t totalFrames = MPG123::getTotalFrameCount(decoder);

	if (channels <= 0 || sampleRate <= 0 || totalFrames <= 0)
	{
		MPG123::close(decoder);
		return FILE_LOAD_FAILED;
	}

	mBaseSamplerate = (float)sampleRate;
	const result res = decodeFile(*this, (uint64_t)totalFrames, false, (unsigned int)channels, outOfMemory,
	                              [&](size_t aFrames, float *aBuffer) { return MPG123::readFrames(decoder, aFrames, aBuffer); });
	MPG123::close(decoder);

	return res;
}

result Wav::loaddrmp3(MemoryFile *aReader)
{
	bool outOfMemory = false;
	const auto callbacks = drlibAllocationCallbacks<drmp3_allocation_callbacks>(outOfMemory);
	drmp3 decoder;

	if (!drmp3_init_memory(&decoder, aReader->getMemPtr(), aReader->length(), &callbacks))
	{
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	const drmp3_uint64 samples = drmp3_get_pcm_frame_count(&decoder);
	drmp3_seek_to_pcm_frame(&decoder, 0);

	mBaseSamplerate = (float)decoder.sampleRate;
	const result res = decodeFile(*this, samples, false, decoder.channels, outOfMemory,
	                              [&](size_t aFrames, float *aBuffer) { return (size_t)drmp3_read_pcm_frames_f32(&decoder, aFrames, aBuffer); });
	drmp3_uninit(&decoder);

	return res;
}

result Wav::loadflac(MemoryFile *aReader)
{
	bool outOfMemory = false;
	const auto callbacks = drlibAllocationCallbacks<drflac_allocation_callbacks>(outOfMemory);
	drflac *decoder = drflac_open_memory(aReader->getMemPtr(), aReader->length(), &callbacks);

	if (!decoder)
	{
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	mBaseSamplerate = (float)decoder->sampleRate;
	const result res = decodeFile(*this, decoder->totalPCMFrameCount, false, decoder->channels, outOfMemory,
	                              [&](size_t aFrames, float *aBuffer) { return (size_t)drflac_read_pcm_frames_f32(decoder, aFrames, aBuffer); });
	drflac_close(decoder);

	return res;
}

result Wav::loadffmpeg(MemoryFile *aReader)
{
	bool outOfMemory = false;
	if (!mFFmpegRef)
		mFFmpegRef = FFmpeg::LibraryRef::acquire(outOfMemory);
	if (!mFFmpegRef)
		return outOfMemory ? OUT_OF_MEMORY : FILE_LOAD_FAILED;

	float *data = nullptr;
	unsigned int channels = 2, sampleCount = 0;
	float sampleRate = 44100.0f;

	result res = FFmpeg::loadToMemory(aReader, &data, &sampleCount, &channels, &sampleRate);
	if (res != SO_NO_ERROR || sampleCount == 0)
	{
		delete[] data;
		return res == OUT_OF_MEMORY ? OUT_OF_MEMORY : FILE_LOAD_FAILED;
	}

	mData = data;
	mSampleCount = sampleCount;
	mChannels = channels;
	mBaseSamplerate = sampleRate;

	return SO_NO_ERROR;
}

result Wav::testAndLoadFile(MemoryFile *aReader)
{
	delete[] mData;
	mData = nullptr;
	mSampleCount = 0;
	mChannels = 1;

	// the next decoder is only tried if the one before couldn't make sense of the file, not if there wasn't enough memory
	result res = FILE_LOAD_FAILED;
	if (mPreferFFmpeg && (res = loadffmpeg(aReader)) != FILE_LOAD_FAILED)
		return res;

	int tag = aReader->read32();
	if (tag == MAKEDWORD('O', 'g', 'g', 'S'))
	{
		res = loadogg(aReader);
	}
	else if (tag == MAKEDWORD('R', 'I', 'F', 'F'))
	{
		res = loadwav(aReader);
	}
	else if (tag == MAKEDWORD('f', 'L', 'a', 'C'))
	{
		res = loadflac(aReader);
	}
	if (res != FILE_LOAD_FAILED)
		return res;

	// the MP3 decoders skip anything until something looks like a frame, so they "open" Ogg and FLAC files as noise
	const bool tryMp3 = tag != MAKEDWORD('O', 'g', 'g', 'S') && tag != MAKEDWORD('f', 'L', 'a', 'C');
	aReader->seek(0);
	if (tryMp3 && (res = loadmpg123(aReader)) != FILE_LOAD_FAILED)
		return res;
	if (tryMp3 && (res = loaddrmp3(aReader)) != FILE_LOAD_FAILED)
		return res;
	if (!mPreferFFmpeg)
		res = loadffmpeg(aReader);
	return res;
}

result Wav::load(const char *aFilename)
{
	if (aFilename == nullptr)
		return INVALID_PARAMETER;
	stop();
	DiskFile dr;
	result res = dr.open(aFilename);
	if (res == SO_NO_ERROR)
		return loadFile(&dr);
	return res;
}

result Wav::loadMem(const unsigned char *aMem, unsigned int aLength, bool aCopy, bool aTakeOwnership)
{
	if (aMem == nullptr || aLength == 0)
		return INVALID_PARAMETER;
	stop();

	MemoryFile dr;
	result res = dr.openMem(aMem, aLength, aCopy, aTakeOwnership);
	if (res != SO_NO_ERROR)
		return res;
	return testAndLoadFile(&dr);
}

result Wav::loadFile(File *aFile)
{
	if (!aFile)
		return INVALID_PARAMETER;
	stop();

	MemoryFile mr;
	result res = mr.openFileToMem(aFile);

	if (res != SO_NO_ERROR)
	{
		return res;
	}
	return testAndLoadFile(&mr);
}

AudioSourceInstance *Wav::createInstance()
{
	return new (std::nothrow) WavInstance(this);
}

double Wav::getLength()
{
	if (mBaseSamplerate == 0)
		return 0;
	return mSampleCount / mBaseSamplerate;
}

result Wav::loadRawWave8(const unsigned char *aMem, unsigned int aLength, float aSamplerate, unsigned int aChannels)
{
	if (aMem == nullptr || aLength == 0 || aSamplerate <= 0 || aChannels < 1 || aChannels > MAX_CHANNELS)
		return INVALID_PARAMETER;
	float *data = new (std::nothrow) float[aLength];
	if (!data)
		return OUT_OF_MEMORY;
	stop();
	delete[] mData;
	mData = data;
	mSampleCount = aLength / aChannels;
	mChannels = aChannels;
	mBaseSamplerate = aSamplerate;
	unsigned int i;
	for (i = 0; i < aLength; i++)
		mData[i] = ((signed)aMem[i] - 128) / (float)0x80;
	return SO_NO_ERROR;
}

result Wav::loadRawWave16(const short *aMem, unsigned int aLength, float aSamplerate, unsigned int aChannels)
{
	if (aMem == nullptr || aLength == 0 || aSamplerate <= 0 || aChannels < 1 || aChannels > MAX_CHANNELS)
		return INVALID_PARAMETER;
	float *data = new (std::nothrow) float[aLength];
	if (!data)
		return OUT_OF_MEMORY;
	stop();
	delete[] mData;
	mData = data;
	mSampleCount = aLength / aChannels;
	mChannels = aChannels;
	mBaseSamplerate = aSamplerate;
	unsigned int i;
	for (i = 0; i < aLength; i++)
		mData[i] = ((signed short)aMem[i]) / (float)0x8000;
	return SO_NO_ERROR;
}

result Wav::loadRawWave(float *aMem, unsigned int aLength, float aSamplerate, unsigned int aChannels, bool aCopy, bool aTakeOwndership)
{
	if (aMem == nullptr || aLength == 0 || aSamplerate <= 0 || aChannels < 1 || aChannels > MAX_CHANNELS)
		return INVALID_PARAMETER;
	float *data = aMem;
	if (aCopy == true || aTakeOwndership == false)
	{
		data = new (std::nothrow) float[aLength];
		if (!data)
			return OUT_OF_MEMORY;
		memcpy(data, aMem, sizeof(float) * aLength);
	}
	stop();
	delete[] mData;
	mData = data;
	mSampleCount = aLength / aChannels;
	mChannels = aChannels;
	mBaseSamplerate = aSamplerate;
	return SO_NO_ERROR;
}
}; // namespace SoLoud
