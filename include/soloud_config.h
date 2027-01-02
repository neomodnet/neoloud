/*
SoLoud audio engine
Copyright (c) 2013-2020 Jari Komppa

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

#ifndef SOLOUD_CONFIG_H
#define SOLOUD_CONFIG_H

#ifndef ENABLE_ASSERTS
#define SOLOUD_ASSERT(x)
#else
#ifdef WINDOWS_VERSION
#include <stdio.h> // for sprintf in asserts
extern "C" __declspec(dllimport) void __stdcall OutputDebugStringA(const char *str); // avoid including windows.h here
#define SOLOUD_ASSERT(x) \
	if (!(x)) \
	{ \
		char temp[200]; \
		sprintf(temp, "%s(%d): assert(%s) failed.\n", __FILE__, __LINE__, #x); \
		OutputDebugStringA(temp); \
		__debugbreak(); \
	}
#else
#include <assert.h> // assert
#define SOLOUD_ASSERT(x) assert(x)
#endif
#endif

#ifndef M_PI
#define M_PI 3.14159265359
#endif

#define SOLOUD_VERSION 202609 // TODO: consolidate with CMake versioning

/////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////
// Configuration defines

// Maximum number of filters per stream
#ifndef FILTERS_PER_STREAM
#define FILTERS_PER_STREAM 8
#endif

// Number of samples to process on one go
#ifndef SAMPLE_GRANULARITY
#define SAMPLE_GRANULARITY 512
#endif

// Maximum number of concurrent voices (hard limit is 4095)
#ifndef VOICE_COUNT
#define VOICE_COUNT 1024
#endif

// 1)mono, 2)stereo 4)quad 6)5.1 8)7.1
#ifndef MAX_CHANNELS
#define MAX_CHANNELS 8
#endif

// Default resampler for both main and bus mixers. The sinc resampler is a lot slower than the others without SIMD.
// The SIMD macros are only defined while building the library, so ask getMainResampler() or Bus::getResampler() for the default elsewhere.
#ifndef SOLOUD_DEFAULT_RESAMPLER
#if defined(SOLOUD_SUPPORT_SSE2) || defined(SOLOUD_SUPPORT_AVX2) || defined(SOLOUD_SUPPORT_NEON)
#define SOLOUD_DEFAULT_RESAMPLER SoLoud::Soloud::RESAMPLER_SINC
#else
#define SOLOUD_DEFAULT_RESAMPLER SoLoud::Soloud::RESAMPLER_LINEAR
#endif
#endif

//
/////////////////////////////////////////////////////////////////////
/////////////////////////////////////////////////////////////////////

// Lets the compiler check printf-style arguments against the format string (parameter indices are 1-based)
#if defined(__GNUC__) || defined(__clang__)
#define SOLOUD_PRINTF_FORMAT(aFormatIndex, aFirstArgIndex) __attribute__((format(printf, aFormatIndex, aFirstArgIndex)))
#else
#define SOLOUD_PRINTF_FORMAT(aFormatIndex, aFirstArgIndex)
#endif

// Typedefs have to be made before the includes, as the
// includes depend on them.
namespace SoLoud
{
class Soloud;
typedef void (*mutexCallFunction)(void *aMutexPtr);
typedef void (*soloudCallFunction)(Soloud *aSoloud);
typedef unsigned int result;
typedef result (*soloudResultFunction)(Soloud *aSoloud);
typedef unsigned int handle;
typedef double time;

// API to set a custom log output function instead of printf() and fprintf(stderr).
// SoLoud will not try to synchronize calls to these functions (the log itself or the setter functions), so plan accordingly.
// NOTE: The SDL3 output backend will use the SDL_Log facilities instead of this, which can be customized with the SDL3 API directly.
// NOTE: There is currently no way to distinguish "log levels" in the callback, or have a guaranteed prefix/prefixless string.
//       Log levels can be set with the SOLOUD_DEBUG={debug|info|warn|error|none} environment variable.
typedef void (*logFunctionType)(const char *aOutputString, void *aUserdata);

// Whatever is passed in aUserdata will be saved and passed into the log callbacks (can be NULL).
void setStdoutLogFunction(logFunctionType aCustomStdout, void *aUserdata);
void setStderrLogFunction(logFunctionType aCustomStderr, void *aUserdata);

// Internal logging functions, declared here for convenience.
// (TODO: clean up includes to properly separate public/private)
void logStdout(const char *fmt, ...) SOLOUD_PRINTF_FORMAT(1, 2);
void logStderr(const char *fmt, ...) SOLOUD_PRINTF_FORMAT(1, 2);

}; // namespace SoLoud

#endif
