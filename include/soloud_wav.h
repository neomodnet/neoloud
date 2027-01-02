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

#ifndef SOLOUD_WAV_H
#define SOLOUD_WAV_H

#include <memory>

#include "soloud_audiosource.h"

struct stb_vorbis;

namespace SoLoud
{
namespace FFmpeg
{
class LibraryRef;
}
class Wav;
class File;
class MemoryFile;

class WavInstance : public AudioSourceInstance
{
	Wav *mParent;
	unsigned int mOffset{0};

public:
	WavInstance(Wav *aParent)
	    : AudioSourceInstance(),
	      mParent(aParent)
	{
	}
	unsigned int getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize) override;
	bool skip(unsigned int aSamples) override;
	result rewind() override;
	bool hasEnded() override;
};

class Wav : public AudioSource
{
	result loadwav(MemoryFile *aReader);
	result loadogg(MemoryFile *aReader);
	result loadmpg123(MemoryFile *aReader);
	result loaddrmp3(MemoryFile *aReader);
	result loadflac(MemoryFile *aReader);
	result loadffmpeg(MemoryFile *aReader);
	result testAndLoadFile(MemoryFile *aReader);

	bool mPreferFFmpeg;
	std::unique_ptr<FFmpeg::LibraryRef> mFFmpegRef; // set once a load has needed FFmpeg, and kept so that the next one doesn't have to load it again

public:
	float *mData{nullptr};
	unsigned int mSampleCount{0};

	// Decodes everything at load time, which suits short sounds. Use WavStream for music.
	// preferFFmpeg tries FFmpeg (if it is available) before the other decoders, rather than after them.
	Wav(bool preferFFmpeg = false);
	~Wav() override;

	Wav(const Wav &) = delete;
	Wav &operator=(const Wav &) = delete;
	Wav(Wav &&) = delete;
	Wav &operator=(Wav &&) = delete;

	// Load a WAV, Ogg Vorbis, FLAC or MP3 file (path in UTF-8), or anything else that FFmpeg can decode, if it is available.
	result load(const char *aFilename);
	// Load from a file in memory. With aTakeOwnership (and without aCopy), the memory is freed with delete[] afterwards.
	result loadMem(const unsigned char *aMem, unsigned int aLength, bool aCopy = false, bool aTakeOwnership = true);
	result loadFile(File *aFile);
	// Load unsigned 8-bit samples. See loadRawWave for the layout; the samples are always copied.
	result loadRawWave8(const unsigned char *aMem, unsigned int aLength, float aSamplerate = 44100.0f, unsigned int aChannels = 1);
	// Load signed 16-bit samples. See loadRawWave for the layout; the samples are always copied.
	result loadRawWave16(const short *aMem, unsigned int aLength, float aSamplerate = 44100.0f, unsigned int aChannels = 1);
	// Load float samples. aLength is the total number of samples in all channels together. Channels are not interleaved: all samples of the first
	// channel come first, then all of the second, and so on. The samples are copied, unless aTakeOwnership is set and aCopy is not, in which case
	// they are freed with delete[] later.
	result loadRawWave(float *aMem, unsigned int aLength, float aSamplerate = 44100.0f, unsigned int aChannels = 1, bool aCopy = false, bool aTakeOwnership = true);

	AudioSourceInstance *createInstance() override;
	// Get the length, in seconds.
	time getLength();
};
}; // namespace SoLoud

#endif
