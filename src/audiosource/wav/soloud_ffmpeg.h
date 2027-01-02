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

#ifndef SOLOUD_FFMPEG_H
#define SOLOUD_FFMPEG_H

#include <memory>

namespace SoLoud::FFmpeg
{
// Keeps the dynamically loaded FFmpeg libraries loaded: they are unloaded along with the last one of these.
// Needed for as long as any decoder is open. Wavs/WavStreams hold on to one from the first time they need FFmpeg until they are destroyed,
// which covers their instances too, since those can't outlive them. Every Soloud instance also has one, so that the libraries aren't loaded
// again for each source while there is an engine.
class LibraryRef final
{
public:
	// doesn't load anything by itself, see acquire()
	LibraryRef();
	~LibraryRef();

	LibraryRef(const LibraryRef &) = delete;
	LibraryRef &operator=(const LibraryRef &) = delete;
	LibraryRef(LibraryRef &&) = delete;
	LibraryRef &operator=(LibraryRef &&) = delete;

	// also loads the libraries if nothing else has already, returns nullptr if they are unavailable (or if compiled without ffmpeg support), or if
	// there isn't enough memory, which sets aOutOfMemory
	static std::unique_ptr<LibraryRef> acquire(bool &aOutOfMemory);
};
} // namespace SoLoud::FFmpeg

// CMake only defines WITH_FFMPEG if:
//   - we want the feature
//   - we have compatible ffmpeg headers (see soloud_ffmpeg_load.h)
//   - we're either building with SDL3 support (for a generic dynamic loading implementation), or windows/linux (custom dynamic loading implementation)
#if defined(WITH_FFMPEG)

#include "soloud_config.h"

namespace SoLoud
{
class File;

namespace FFmpeg
{

// ffmpeg decoder handle (opaque)
struct FFmpegDecoder;

// load audio data to memory using ffmpeg, the caller must hold a LibraryRef
result loadToMemory(File *aFile, float **aData, unsigned int *aSampleCount, unsigned int *aChannels, float *aSampleRate);

// direct decoder interface (similar to dr_* decoders), the caller must hold a LibraryRef for as long as the decoder is open
// Returns null on failure. aOutOfMemory is set if the reason is a lack of memory, here or later while decoding, so it has to outlive the decoder.
FFmpegDecoder *open(File *aFile, bool &aOutOfMemory, bool oneshot = false);
void close(FFmpegDecoder *decoder);
unsigned int getChannels(FFmpegDecoder *decoder);
unsigned int getSampleRate(FFmpegDecoder *decoder);
unsigned long long getTotalFrameCount(FFmpegDecoder *decoder);
unsigned long long getCurrentFrame(FFmpegDecoder *decoder);
bool seekToFrame(FFmpegDecoder *decoder, unsigned long long frameIndex);
// buffer can be null to skip the frames
unsigned long long readFrames(FFmpegDecoder *decoder, unsigned long long framesToRead, float *buffer);
bool isEndOfStream(FFmpegDecoder *decoder);

} // namespace FFmpeg

} // namespace SoLoud

#else

namespace SoLoud
{
class File;
typedef unsigned int result;
// clang-format off
namespace FFmpeg
{
struct FFmpegDecoder{};
inline result loadToMemory(File *, float **, unsigned int *, unsigned int *, float *) { return 7; }
inline FFmpegDecoder *open(File *, bool &, bool = false) { return nullptr; }
inline void close(FFmpegDecoder *) { ; }
inline unsigned int getChannels(FFmpegDecoder *) { return 0; }
inline unsigned int getSampleRate(FFmpegDecoder *) { return 0; }
inline unsigned long long getTotalFrameCount(FFmpegDecoder *) { return 0; }
inline unsigned long long getCurrentFrame(FFmpegDecoder *) { return 0; }
inline bool seekToFrame(FFmpegDecoder *, unsigned long long) { return false; }
inline unsigned long long readFrames(FFmpegDecoder *, unsigned long long, float *) { return 0; }
inline bool isEndOfStream(FFmpegDecoder *) { return true; }
//clang-format on
} // namespace FFmpeg
} // namespace SoLoud

#endif
#endif // SOLOUD_FFMPEG_H
