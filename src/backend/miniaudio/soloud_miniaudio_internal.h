/*
SoLoud audio engine - miniaudio configuration and device latency (internal)
Copyright (c) 2013-2020 Jari Komppa
Copyright (c) 2026 William Horvath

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

#ifndef SOLOUD_MINIAUDIO_INTERNAL_H
#define SOLOUD_MINIAUDIO_INTERNAL_H

// disable unneeded miniaudio features, we just want playback functionality
#define MA_NO_DECODING
#define MA_NO_ENCODING
#define MA_NO_WAV
#define MA_NO_FLAC
#define MA_NO_MP3
#define MA_NO_RESOURCE_MANAGER
#define MA_NO_NODE_GRAPH
#define MA_NO_ENGINE

// platforms without dynamic libraries, such as game consoles (the vita only has the header by default)
#if !defined(_WIN32) && (defined(__vita__) || !__has_include(<dlfcn.h>))
#define MA_NO_RUNTIME_LINKING
// these would have to be linked directly
#define MA_NO_PULSEAUDIO
#define MA_NO_JACK
// miniaudio has no other backend for them, and initializing its null device would keep SoLoud from trying SDL3
#define MA_NO_NULL
#endif

#ifdef __EMSCRIPTEN__
#include "miniaudio-dev-0_12.h"
#define SL_MA_VERSION 12
#define SL_MA_BACKEND(x) ma_device_backend_##x
#define SL_MA_BACKEND_TYPE ma_device_backend_vtable *
#define SL_MA_CONTEXT_INIT_TYPE ma_device_backend_config
#define SL_MA_GET_BACKEND_NAME(backend) \
	[&]() -> const char * { \
		ma_device_backend_info info; \
		ma_get_device_backend_info(backend.pVTable, &info); \
		return info.pName; \
	}()
#define SL_MA_GET_BACKEND_FROM_CONFIG(backend) backend.pVTable
#define SL_MA_MAX_BACKENDS MA_MAX_STOCK_DEVICE_BACKENDS
#define SL_MA_MAKE_CONTEXT_INIT(backend) ma_device_backend_config_init(backend, nullptr)
#define SL_MA_MAKE_NULL_CONTEXT \
	ma_device_backend_config {}
#define SL_MA_BACKEND_UNDEFINED nullptr
#define SL_MA_CONTEXT_BACKEND(context) (context).pVTable
#define SL_MA_DEVICE_STOPPED(device) (ma_device_get_status(&(device)) == ma_device_status_stopped)
#else
#include "miniaudio.h"
#define SL_MA_VERSION 11
#define SL_MA_BACKEND(x) ma_backend_##x
#define SL_MA_BACKEND_TYPE ma_backend
#define SL_MA_CONTEXT_INIT_TYPE ma_backend
#define SL_MA_GET_BACKEND_NAME(backend) ma_get_backend_name(backend)
#define SL_MA_GET_BACKEND_FROM_CONFIG(backend) backend
#define SL_MA_MAX_BACKENDS MA_BACKEND_COUNT
#define SL_MA_MAKE_CONTEXT_INIT(backend) (backend)
#define SL_MA_MAKE_NULL_CONTEXT (SL_MA_BACKEND_TYPE)(ma_backend_null + 1)
#define SL_MA_BACKEND_UNDEFINED (SL_MA_BACKEND_TYPE)(ma_backend_null + 1)
#define SL_MA_CONTEXT_BACKEND(context) (context).backend
#define SL_MA_DEVICE_STOPPED(device) (ma_device_get_state(&(device)) == ma_device_state_stopped)
#endif

#include <array>
#include <atomic>

namespace SoLoud
{
// Blocks until the device has room for the next period, so that it isn't mixed earlier than necessary. Call this at the start of every data
// callback. Only does something for shared mode WASAPI.
void miniaudio_wait_for_room(ma_device &aDevice);

// Time between a mix callback and its first frame becoming audible, and the size of the callbacks, see Soloud::getDeviceLatency. Only measured
// once after opening or rerouting a device, so that both stay constant until the device changes.
//
// Lives next to miniaudio's implementation, because most backends can only be asked through what miniaudio keeps private.
class MiniaudioLatency
{
public:
	// aDevice doesn't have to be initialized yet
	explicit MiniaudioLatency(ma_device &aDevice)
	    : mDevice(aDevice)
	{
	}

	// Call this after opening or rerouting the device
	void reset();
	// Call this before closing the device
	void stop();
	// Call this whenever the device was started, before its first callback
	void deviceStarted() { mFramesSinceStart.store(0, std::memory_order_relaxed); }
	// Collects samples until there are enough of them. This has to be called at the start of every data callback, because pulseaudio streams
	// can't be used from other threads, and because the result depends on when in the cycle it's sampled
	void update(ma_uint32 aFrameCount);

	// Returns false while it's unknown
	bool get(unsigned int *aLatencyFrames, unsigned int *aCallbackFrames) const;

private:
	struct Sample
	{
		double seconds;
		double callbackFrames;
	};
	struct Window
	{
		double frames, seconds, callbackFrames; // the latter two are sums, weighted by the size of each callback
	};
	struct Result
	{
		ma_uint32 latencyFrames;
		ma_uint32 callbackFrames; // 0 while it's unknown
	};

	// Ignores negative latencies, which mean that the backend didn't have an answer
	void addSample(double aSeconds, double aCallbackFrames);
	void requestPulseTiming(ma_uint64 aFramesWritten, ma_uint32 aCallbackFrames);

	// the members can't depend on MA_HAS_*, which miniaudio only defines for its implementation in some versions
	ma_device &mDevice;
	std::atomic<Result> mResult{
	    Result{0, 0}
    };
	std::array<Sample, 9> mSamples{};
	unsigned int mSampleCount{0};
	Window mWindow{};
	std::atomic<ma_uint64> mFramesSinceStart{0}; // requested by the callbacks since the device was last started
	// pulseaudio
	bool mServerIsPipeWire{false};
	bool mTimingInfoRequested{false};    // set while waiting for the answer
	ma_uint64 mFramesBeforeRequest{0};   // mFramesSinceStart before the callback which sent the request
	ma_uint32 mRequestCallbackFrames{0}; // size of that callback
	// web audio
	int mTimer{0}; // 0 if it isn't running
	// functions which miniaudio doesn't load by itself
	ma_proc mPaUpdateTimingInfo{nullptr}, mPaGetTimingInfo{nullptr}, mPaContextGetServerInfo{nullptr};
	ma_proc mSndPcmDelay{nullptr};
	ma_proc mJackPortGetLatencyRange{nullptr};
	ma_proc mWaveOutGetPosition{nullptr};
};
} // namespace SoLoud

#endif
