/*
SoLoud audio engine - ffmpeg library loader/unloader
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

#if defined(WITH_FFMPEG) && __has_include(<libavcodec/avcodec.h>) && (defined(WITH_SDL3) || ((defined(_WIN32) || defined(_WIN64)) || defined(__linux__)))
#pragma message("building with ffmpeg support")

#include <array>
#include <cstddef>
#include <mutex>
#include <new>
#include <string>

#if defined(_WIN32) || defined(_WIN64)
#define LNAME(x, ver) #x "-" #ver ".dll"
#define LNAMESTR(x, ver) x + "-" + std::to_string(ver) + ".dll"
#elif defined(__APPLE__)
#define LNAME(x, ver) "lib" #x "." #ver ".dylib"
#define LNAMESTR(x, ver) "lib" + x + "." + std::to_string(ver) + ".dylib"
#else
#define LNAME(x, ver) "lib" #x ".so." #ver
#define LNAMESTR(x, ver) "lib" + x + ".so." + std::to_string(ver)
#endif

#ifdef WITH_SDL3
#include <SDL3/SDL_loadso.h>
typedef SDL_SharedObject(*OBJHANDLE);
#define LIBLOAD(x) SDL_LoadObject(x)
#define LIBFUNC(x, y) SDL_LoadFunction(x, y)
#define LIBFREE(x) SDL_UnloadObject(x)
#define LIBGETERROR() std::string(SDL_GetError())
#elif defined(_WIN32) || defined(_WIN64)

#define VC_EXTRALEAN
#define WIN32_LEAN_AND_MEAN
#include <windows.h>

typedef HMODULE OBJHANDLE;
#define LIBLOAD(x) LoadLibraryA(x)
#define LIBFUNC(x, y) (void *)GetProcAddress(x, y)
#define LIBFREE(x) FreeLibrary(x)
// clang-format off
#define LIBGETERROR() \
	([]() -> std::string { \
		DWORD errorCode = GetLastError(); \
		if (errorCode == 0) return std::string("No error"); \
		LPSTR messageBuffer = nullptr; \
		DWORD size = FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS, \
		                            NULL, errorCode, MAKELANGID(LANG_NEUTRAL, SUBLANG_DEFAULT), (LPSTR)&messageBuffer, 0, NULL); \
		if (size == 0) return std::string("Unknown error (code: ") + std::to_string(errorCode) + ")"; \
		std::string result(messageBuffer, size); \
		LocalFree(messageBuffer); \
		while (!result.empty() && (result.back() == '\n' || result.back() == '\r')) result.pop_back(); \
		return result; \
	}())
// clang-format on
#else
#include <dlfcn.h>
typedef void(*OBJHANDLE);
#define LIBLOAD(x) dlopen(x, RTLD_NOW)
#define LIBFUNC(x, y) dlsym(x, y)
#define LIBFREE(x) dlclose(x)
#define LIBGETERROR() std::string(dlerror())
#endif

#include "soloud_config.h" // for SoLoud::logStderr user-customizable output macro

#include "soloud_ffmpeg.h"
#include "soloud_ffmpeg_load.h"

#ifdef _MSC_VER
#include <string.h>
#ifndef strncasecmp
#define strncasecmp _strnicmp
#endif
#endif

namespace SoLoud::FFmpeg::FFmpegLoader
{
namespace FFmpegFuncs
{
// generate function pointer definitions
#define DEFINE_FFMPEG_FUNCTION(name) name##_t name{nullptr};
ALL_FFMPEG_FUNCTIONS(DEFINE_FFMPEG_FUNCTION)
} // namespace FFmpegFuncs

using namespace FFmpegFuncs;

namespace
{ // anon

// library handles
OBJHANDLE s_libavutil{nullptr};
OBJHANDLE s_libswresample{nullptr};
OBJHANDLE s_libavcodec{nullptr};
OBJHANDLE s_libavformat{nullptr};

struct LoaderState
{
	std::mutex mutex; // protects everything up to loadFailed, the library handles, and (while not loaded) the function pointers
	unsigned int refs{0};
	bool loaded{false};
	bool loadFailed{false}; // so that it's not attempted (and logged) again for each file

	// The log callback must be thread-safe, according to the ffmpeg docs
	std::mutex logMutex;
	int logPrintPrefix{0}; // this makes no sense but is required
};

// never destroyed, because sources may still be around during static destruction
LoaderState &state()
{
	alignas(LoaderState) static std::byte storage[sizeof(LoaderState)];
	static LoaderState *const instance = new (storage) LoaderState;
	return *instance;
}

// TODO: This should probably be consolidated and documented instead of duplicating it everywhere, but probably good enough for now.
int parse_log_level_from_env()
{
	static const bool is_debug =
#ifdef _DEBUG
	    true
#else
	    false
#endif
	    ;

	// default for debug builds, 0 (effectively disabled besides crashes) otherwise
	const int default_level = is_debug ? av_log_get_level() : 0;

	const char *env = getenv("SOLOUD_DEBUG");
	if (!env || !*env || *env == '0')
		return default_level;

	// TODO: check if this down-shifting makes any sense in practice
	if (strncasecmp(env, "debug", sizeof("debug") - 1) == 0)
		return is_debug ? AV_LOG_VERBOSE : AV_LOG_INFO;
	if (strncasecmp(env, "info", sizeof("info") - 1) == 0)
		return is_debug ? AV_LOG_INFO : AV_LOG_WARNING;
	if (strncasecmp(env, "warn", sizeof("warn") - 1) == 0)
		return is_debug ? AV_LOG_WARNING : AV_LOG_ERROR;
	if (strncasecmp(env, "error", sizeof("error") - 1) == 0)
		return is_debug ? AV_LOG_ERROR : AV_LOG_FATAL;
	if (strncasecmp(env, "none", sizeof("none") - 1) == 0)
		return 0;

	// unknown
	return default_level;
}

void ff_log_callback(void *avcl, int level, const char *fmt, va_list vl)
{
	if (level >= 0)
		level &= 0xff; // mask off "tint"

	if (level > av_log_get_level())
		return;

	std::array<char, 1024> log_line;
	LoaderState &s = state();
	std::lock_guard<std::mutex> lk(s.logMutex);

	int written = av_log_format_line2(avcl, level, fmt, vl, log_line.data(), static_cast<int>(log_line.size()), &s.logPrintPrefix);
	if (written <= 0)
		return;

	// sanitize control characters that could mess with terminal
	for (char *p = log_line.data(); *p; ++p)
	{
		auto c = static_cast<unsigned char>(*p);
		if (c < 0x08 || (c > 0x0D && c < 0x20))
			*p = '?';
	}

	log_line.back() = '\0';
	SoLoud::logStderr("%s", log_line.data());
}

// assumes that the state mutex is held
void cleanup_internal()
{
	// libavutil stays loaded if something else in the process uses it too, so don't leave our callback in there
	if (av_log_set_callback && av_log_default_callback)
		av_log_set_callback(av_log_default_callback);

#define RESET_LIB(libname) \
	if (!!(s_lib##libname)) \
	{ \
		LIBFREE(s_lib##libname); \
		s_lib##libname = nullptr; \
	}
	RESET_LIB(avformat);
	RESET_LIB(avcodec);
	RESET_LIB(swresample);
	RESET_LIB(avutil);
#undef RESET_LIB

// set function pointers back to null
#define RESET_FUNCTION(name) name = nullptr;
	ALL_FFMPEG_FUNCTIONS(RESET_FUNCTION)
#undef RESET_FUNCTION
}

struct FFmpegFuncset
{
	std::string bare_libname; // e.g. avformat
	OBJHANDLE *libhandle_ref; // e.g. &s_libavformat
	int libversion;           // e.g. 61
};

bool load_full_ff_lib(const std::array<FFmpegFuncset, 4> &ffmpeg_funcsets, std::string &errorDetails)
{
	for (auto &funcset : ffmpeg_funcsets)
	{
		const std::string trypath2 = LNAMESTR(funcset.bare_libname, funcset.libversion);
		const std::string trypath1 = std::string("./") + trypath2;

		if (!(*funcset.libhandle_ref = LIBLOAD(trypath1.c_str())) && !(*funcset.libhandle_ref = LIBLOAD(trypath2.c_str())))
		{
			errorDetails += "Failed to load " + funcset.bare_libname + "-" + std::to_string(funcset.libversion) + " (error: " + LIBGETERROR() + ")\n";
			return false;
		}

#define LOAD_LIB_FUNCS_BODY(fname) \
	failed_count += !((fname) = reinterpret_cast<fname##_t>(LIBFUNC(current_library_outer_macro, #fname))); \
	if (!(fname)) \
		errorDetails += missing_prefix_outer_macro + #fname + "\n";

		/* then load the functions using the x-macro list for the current lib */
		const std::string missing_prefix_outer_macro = "Missing " + funcset.bare_libname + " function: "; /* for passing into the x-macro expansion */
		OBJHANDLE current_library_outer_macro = *funcset.libhandle_ref;
		int failed_count = 0;

		if (funcset.bare_libname == "avutil")
		{
			AVUTIL_FUNCTIONS(LOAD_LIB_FUNCS_BODY);
		}
		else if (funcset.bare_libname == "swresample")
		{
			SWRESAMPLE_FUNCTIONS(LOAD_LIB_FUNCS_BODY);
		}
		else if (funcset.bare_libname == "avcodec")
		{
			AVCODEC_FUNCTIONS(LOAD_LIB_FUNCS_BODY);
		}
		else if (funcset.bare_libname == "avformat")
		{
			AVFORMAT_FUNCTIONS(LOAD_LIB_FUNCS_BODY);
		}

#undef LOAD_LIB_FUNCS_BODY

		if (failed_count > 0)
		{
			errorDetails += "Failed to load " + std::to_string(failed_count) + " " + funcset.bare_libname + " functions\n";
			return false;
		}
		// else continue to loading the next library
	}

	return true;
}

// assumes that the state mutex is held
bool init_internal(std::string &errorDetails)
{
#define FUNCSETDEF(libname, ver) \
	FFmpegFuncset \
	{ \
		.bare_libname = #libname, .libhandle_ref = &s_lib##libname, .libversion = (ver) \
	}
	// Versions of FFmpeg libraries which expose an API that's compatible with what we actually need (tested working),
	const std::array<std::array<FFmpegFuncset, 4>, 3> supported_ffmpeg_version_sets{
	    {{
	         // FFmpeg 9.0
	         FUNCSETDEF(avutil, 61),    //
	         FUNCSETDEF(swresample, 7), //
	         FUNCSETDEF(avcodec, 63),   //
	         FUNCSETDEF(avformat, 63),  //
	     }, {
	         // FFmpeg 8.0
	         FUNCSETDEF(avutil, 60),    //
	         FUNCSETDEF(swresample, 6), //
	         FUNCSETDEF(avcodec, 62),   //
	         FUNCSETDEF(avformat, 62),  //
	     }, {
	         // FFmpeg 7.1
	         FUNCSETDEF(avutil, 59),    //
	         FUNCSETDEF(swresample, 5), //
	         FUNCSETDEF(avcodec, 61),   //
	         FUNCSETDEF(avformat, 61),  //
	     }}
    };
#undef FUNCSETDEF

	bool succeeded = false;
	for (const auto &set : supported_ffmpeg_version_sets)
	{
		if (!load_full_ff_lib(set, errorDetails))
		{
			// try the next set of versions
			cleanup_internal();
		}
		else
		{
			succeeded = true;
			break;
		}
	}

	if (!succeeded)
		return false;

	// we would have bailed at this point if any functions/lib failed to load

	// sanity check
	void *test_ptr = av_malloc(64);
	if (test_ptr)
	{
		av_free(test_ptr);
	}
	else
	{
		errorDetails += "Dysfunctional av_malloc\n";
		cleanup_internal();
		return false;
	}

	// set up log level + callback
	av_log_set_level(parse_log_level_from_env());
	av_log_set_callback(ff_log_callback);

	return true;
}
} // namespace
} // namespace SoLoud::FFmpeg::FFmpegLoader

namespace SoLoud::FFmpeg
{
using namespace FFmpegLoader;

LibraryRef::LibraryRef()
{
	LoaderState &s = state();
	std::lock_guard<std::mutex> lk(s.mutex);

	s.refs++;
}

std::unique_ptr<LibraryRef> LibraryRef::acquire()
{
	auto ref = std::make_unique<LibraryRef>();

	LoaderState &s = state();
	std::lock_guard<std::mutex> lk(s.mutex);

	if (!s.loaded)
	{
		if (s.loadFailed)
			return nullptr;

		std::string errorDetails;
		if (!init_internal(errorDetails))
		{
			s.loadFailed = true;
			SoLoud::logStderr("Failed to load FFmpeg %s\n", errorDetails.c_str());
			return nullptr;
		}
		s.loaded = true;
	}

	return ref;
}

LibraryRef::~LibraryRef()
{
	LoaderState &s = state();
	std::lock_guard<std::mutex> lk(s.mutex);

	if (--s.refs == 0 && s.loaded)
	{
		cleanup_internal();
		s.loaded = false;
	}
}
} // namespace SoLoud::FFmpeg

#else
#pragma message("building without ffmpeg support")

#include "soloud_ffmpeg.h"

// dummy implementation to avoid ifdefs elsewhere
namespace SoLoud::FFmpeg
{
std::unique_ptr<LibraryRef> LibraryRef::acquire()
{
	return nullptr;
}

LibraryRef::LibraryRef() = default;
LibraryRef::~LibraryRef() = default;
} // namespace SoLoud::FFmpeg

#endif
