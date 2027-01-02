/*
SoLoud audio engine - miniaudio's implementation, and everything that needs its private declarations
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

// miniaudio needs the POSIX functions, which some standard libraries otherwise hide in strict C++ mode
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#define MINIAUDIO_IMPLEMENTATION

#ifdef __linux__
#define MA_DEFAULT_PERIOD_SIZE_IN_MILLISECONDS_LOW_LATENCY 5 // smaller period size results in less crackling when auto-negotiated? idk why
#endif

#if defined(_WIN32) || defined(_WIN64) || defined(_MSC_VER)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#define MA_COINIT_VALUE \
	0x2 // apartment-threaded (there's some weird workaround that miniaudio does with multithreaded init which i'm not sure is required for our use case)
#define MA_DEFAULT_PERIOD_SIZE_IN_MILLISECONDS_LOW_LATENCY 1 // this seems to safely auto-renegotiate to the lowest period size anyways
#endif

#include "soloud_miniaudio_internal.h"

#include <algorithm>
#include <math.h>
#include <string.h>
#include <utility>

#if SL_MA_VERSION < 12 && defined(MA_HAS_WASAPI)
#include <audioclient.h>
#endif
#if SL_MA_VERSION < 12 && defined(MA_HAS_WINMM)
#include <mmsystem.h>
#endif
#if SL_MA_VERSION >= 12 && defined(MA_HAS_WEBAUDIO)
#include <emscripten/eventloop.h>
#endif

namespace SoLoud
{
namespace
{
constexpr unsigned int LATENCY_SAMPLES_PER_SECOND{10};
constexpr unsigned int LATENCY_SKIPPED_SAMPLES{5}; // wait for the buffers to fill up
constexpr unsigned int LATENCY_TRIMMED_SAMPLES{2}; // outliers to ignore on both ends

// when windows' audio engine misses a period, the clocks of all open wasapi streams count it as played anyway, and stay ahead by that much (a
// stream that's opened afterwards has the right one again, even though they are mixed together). so the latency can only be measured too low
bool is_highest_latency_right([[maybe_unused]] const ma_device &device)
{
#if SL_MA_VERSION < 12
	return device.pContext->backend == ma_backend_wasapi;
#else
	return false;
#endif
}

// the negotiated period at the backend sample rate, for the backends which always request exactly that much
[[maybe_unused]] ma_uint32 get_period_frames(const ma_device &device)
{
	return static_cast<ma_uint32>(lround(static_cast<double>(device.playback.internalPeriodSizeInFrames) * device.sampleRate / device.playback.internalSampleRate));
}

// the get_*_latency functions return seconds, or a negative value if the latency isn't available

#if SL_MA_VERSION >= 12

#ifdef MA_HAS_WEBAUDIO
constexpr unsigned int LATENCY_WEBAUDIO_TIMEOUT{5}; // seconds of audio to wait for browsers which might never report a latency

// on the thread that opened the device, since the audio worklet can't access its own context
double get_webaudio_latency(ma_device &device)
{
	double seconds = EM_ASM_DOUBLE(
	    {
		    var context = window.miniaudio.get_device_by_index($0).webaudio;
		    return (context.state == "running" && context.outputLatency > 0) ? context.baseLatency + context.outputLatency : -1;
	    },
	    ma_device_get_backend_state__webaudio(&device)->deviceIndex);

#ifndef MA_USE_AUDIO_WORKLETS
	// script processors are double-buffered
	if (seconds >= 0.)
		seconds += static_cast<double>(device.playback.internalPeriodSizeInFrames) / device.playback.internalSampleRate;
#endif
	return seconds;
}
#endif

#else // SL_MA_VERSION < 12

#if defined(MA_HAS_COREAUDIO) && defined(MA_APPLE_DESKTOP)
// the driver only reports constants, which don't have to be sampled (and asking for them could block the audio thread)
double get_coreaudio_latency(const ma_device &device)
{
	auto getProperty = [&](AudioObjectID object, AudioObjectPropertySelector selector, AudioObjectPropertyScope scope, UInt32 *pValue) {
		const AudioObjectPropertyAddress address{selector, scope, AUDIO_OBJECT_PROPERTY_ELEMENT};
		UInt32 size = sizeof(*pValue);
		return ((ma_AudioObjectGetPropertyData_proc)device.pContext->coreaudio.AudioObjectGetPropertyData)(object, &address, 0, nullptr, &size, pValue) == noErr;
	};

	const AudioObjectID deviceID = device.coreaudio.deviceObjectIDPlayback;
	UInt32 deviceLatency = 0, safetyOffset = 0, streamID = 0, streamLatency = 0;
	if (!getProperty(deviceID, kAudioDevicePropertyLatency, kAudioObjectPropertyScopeOutput, &deviceLatency) ||
	    !getProperty(deviceID, kAudioDevicePropertySafetyOffset, kAudioObjectPropertyScopeOutput, &safetyOffset))
		return -1.;
	if (getProperty(deviceID, kAudioDevicePropertyStreams, kAudioObjectPropertyScopeOutput, &streamID)) // only the first one
		getProperty(streamID, kAudioStreamPropertyLatency, kAudioObjectPropertyScopeGlobal, &streamLatency);

	// a callback fills the buffer after the one that's playing
	const UInt32 frames = device.playback.internalPeriodSizeInFrames + safetyOffset + deviceLatency + streamLatency;
	return static_cast<double>(frames) / device.playback.internalSampleRate;
}
#endif

#ifdef MA_HAS_PULSEAUDIO
// miniaudio loads libpulse at runtime and doesn't declare these
struct pulse_timing_info
{
	struct timeval timestamp;
	int synchronized_clocks;
	ma_uint64 sink_usec, source_usec, transport_usec;
	int playing;
	int write_index_corrupt;
	ma_int64 write_index;
	int read_index_corrupt;
	ma_int64 read_index;
	// the remaining fields aren't needed
};
using pulse_success_cb = void (*)(ma_pa_stream *, int, void *);
using pulse_update_timing_info_proc = ma_pa_operation *(*)(ma_pa_stream *, pulse_success_cb, void *);
using pulse_get_timing_info_proc = const pulse_timing_info *(*)(ma_pa_stream *);

struct pulse_server_info
{
	const char *user_name, *host_name, *server_version, *server_name;
	// the remaining fields aren't needed
};
using pulse_server_info_cb = void (*)(ma_pa_context *, const pulse_server_info *, void *);
using pulse_context_get_server_info_proc = ma_pa_operation *(*)(ma_pa_context *, pulse_server_info_cb, void *);

// framesSinceRequest are the ones written from the callback which requested the info on, up to now
double get_pulse_latency(const ma_device &device, const pulse_timing_info *info, ma_uint64 framesSinceRequest, ma_uint32 callbackFrames, bool isPipeWire)
{
	if (!info || info->write_index_corrupt || info->read_index_corrupt)
		return -1.;

	// libpulse adds everything that was written since the request to the write index, but only what came before the callback delays it.
	// pipewire's server additionally holds the data back for one graph cycle, which the timing info doesn't include, and which is how much
	// it requests at once (capturing the sink's monitor can't confirm any of this, since it's another cycle late)
	const auto &playback = device.playback;
	const double written = static_cast<double>(info->write_index - info->read_index) / ma_get_bytes_per_frame(playback.internalFormat, playback.internalChannels);
	const double queued = written / playback.internalSampleRate - static_cast<double>(framesSinceRequest) / device.sampleRate;
	const double cycle = isPipeWire ? static_cast<double>(callbackFrames) / device.sampleRate : 0.;
	return std::max(queued + cycle, 0.) + static_cast<double>(info->sink_usec) / 1e6;
}
#endif

#ifdef MA_HAS_ALSA
using alsa_pcm_delay_proc = int (*)(ma_snd_pcm_t *, ma_snd_pcm_sframes_t *);

double get_alsa_latency(const ma_device &device, ma_proc pcmDelay)
{
	ma_snd_pcm_sframes_t delay = 0;
	if (!pcmDelay || reinterpret_cast<alsa_pcm_delay_proc>(pcmDelay)((ma_snd_pcm_t *)device.alsa.pPCMPlayback, &delay) != 0)
		return -1.;
	return std::max(static_cast<double>(delay), 0.) / device.playback.internalSampleRate; // negative after an underrun
}
#endif

#ifdef MA_HAS_JACK
struct jack_port_latency_range
{
	ma_jack_nframes_t min, max;
};
constexpr int JACK_PLAYBACK_LATENCY{1}; // JackPlaybackLatency
using jack_port_get_latency_range_proc = void (*)(ma_jack_port_t *, int, jack_port_latency_range *);

double get_jack_latency(const ma_device &device, ma_proc portGetLatencyRange)
{
	if (!portGetLatencyRange || device.playback.internalChannels == 0)
		return -1.;

	jack_port_latency_range range{};
	reinterpret_cast<jack_port_get_latency_range_proc>(portGetLatencyRange)((ma_jack_port_t *)device.jack.ppPortsPlayback[0], JACK_PLAYBACK_LATENCY, &range);
	return static_cast<double>(range.max) / device.playback.internalSampleRate;
}
#endif

#ifdef MA_HAS_WASAPI
double get_wasapi_latency(const ma_device &device, double secondsWritten)
{
	const auto &wasapi = device.wasapi;
	const auto &playback = device.playback;
	auto *client = (ma_IAudioClient *)wasapi.pAudioClientPlayback;

	constexpr double referenceTimeUnit = 1e-7;
	double latency = -1.;
	if (playback.shareMode != ma_share_mode_exclusive) // the stream latency of exclusive streams already contains the buffer
	{
		ma_uint32 queued = 0;
		if (FAILED(ma_IAudioClient_GetCurrentPadding(client, &queued)))
			return -1.;
		queued += wasapi.mappedBufferPlaybackLen; // earlier parts of the same period, if it didn't fit into a single callback

		MA_REFERENCE_TIME streamLatency = 0;
		ma_IAudioClient_GetStreamLatency(client, &streamLatency);
		latency = static_cast<double>(queued) / playback.internalSampleRate + static_cast<double>(streamLatency) * referenceTimeUnit;
	}

	// the stream latency of shared streams is always 0 since windows 10, but the clock knows which position is audible (wine's clock leaves
	// the stream latency out)
	IAudioClock *clock = nullptr;
	if (SUCCEEDED(ma_IAudioClient_GetService(client, &__uuidof(IAudioClock), (void **)&clock)))
	{
		UINT64 frequency = 0, position = 0, positionTime = 0;
		if (clock->GetFrequency(&frequency) == S_OK && frequency > 0 && clock->GetPosition(&position, &positionTime) == S_OK)
		{
			if (position == 0) // nothing is audible yet
			{
				clock->Release();
				return -1.;
			}
			LARGE_INTEGER now, counterFrequency;
			QueryPerformanceCounter(&now);
			QueryPerformanceFrequency(&counterFrequency);
			const double positionAge =
			    static_cast<double>(now.QuadPart) / static_cast<double>(counterFrequency.QuadPart) - static_cast<double>(positionTime) * referenceTimeUnit;
			latency = std::max(latency, secondsWritten - static_cast<double>(position) / static_cast<double>(frequency) - positionAge);
		}
		clock->Release();
	}
	return latency;
}
#endif

#ifdef MA_HAS_DSOUND
constexpr double DSOUND_ENGINE_LATENCY{0.01}; // it runs on top of shared mode wasapi since vista, and its play cursor doesn't include that

double get_dsound_latency(const ma_device &device, double secondsWritten)
{
	const auto &playback = device.playback;
	DWORD playCursor = 0;
	if (FAILED(ma_IDirectSoundBuffer_GetCurrentPosition((ma_IDirectSoundBuffer *)device.dsound.pPlaybackBuffer, &playCursor, nullptr)))
		return -1.;

	// both cursors start at the beginning of the ring buffer
	const double bufferSeconds = static_cast<double>(playback.internalPeriodSizeInFrames) * playback.internalPeriods / playback.internalSampleRate;
	const double playSeconds =
	    static_cast<double>(playCursor) / ma_get_bytes_per_frame(playback.internalFormat, playback.internalChannels) / playback.internalSampleRate;
	return fmod(secondsWritten - playSeconds + bufferSeconds, bufferSeconds) + DSOUND_ENGINE_LATENCY;
}
#endif

#ifdef MA_HAS_WINMM
double get_winmm_latency(const ma_device &device, double secondsWritten, ma_proc getPosition)
{
	const auto &winmm = device.winmm;
	const auto &playback = device.playback;

	ma_uint32 queued = winmm.headerFramesConsumedPlayback;
	const auto *headers = (const MA_WAVEHDR *)winmm.pWAVEHDRPlayback;
	for (ma_uint32 i = 0; i < playback.internalPeriods; i++)
	{
		if (headers[i].dwUser == 1 /* submitted */ && !(headers[i].dwFlags & MA_WHDR_DONE))
			queued += playback.internalPeriodSizeInFrames;
	}
	double latency = static_cast<double>(queued) / playback.internalSampleRate;

	// the position also covers what comes after the headers (except on wine, where it's ahead of what is audible)
	MMTIME position{};
	position.wType = TIME_SAMPLES;
	if (getPosition &&
	    reinterpret_cast<decltype(&::waveOutGetPosition)>(getPosition)((HWAVEOUT)winmm.hDevicePlayback, &position, sizeof(position)) == MMSYSERR_NOERROR &&
	    position.wType == TIME_SAMPLES)
		latency = std::max(latency, secondsWritten - static_cast<double>(position.u.sample) / playback.internalSampleRate);
	return latency;
}
#endif

#endif // SL_MA_VERSION < 12

} // namespace

void miniaudio_wait_for_room([[maybe_unused]] ma_device &aDevice)
{
#if SL_MA_VERSION < 12 && defined(MA_HAS_WASAPI)
	const auto &wasapi = aDevice.wasapi;
	if (aDevice.pContext->backend != ma_backend_wasapi || aDevice.playback.shareMode == ma_share_mode_exclusive ||
	    wasapi.pMappedBufferPlayback) // in the middle of a period
		return;

	// low latency streams have a fixed buffer size, so the number of periods has to be limited here
	const ma_uint32 period = wasapi.periodSizeInFramesPlayback;
	const ma_uint32 maxQueued = std::min((aDevice.playback.internalPeriods - 1) * period, wasapi.actualBufferSizeInFramesPlayback - period);
	ma_uint32 queued = 0;
	while (ma_device_get_state(&aDevice) == ma_device_state_started &&
	       SUCCEEDED(ma_IAudioClient_GetCurrentPadding((ma_IAudioClient *)wasapi.pAudioClientPlayback, &queued)) && queued > maxQueued)
	{
		if (WaitForSingleObject((HANDLE)wasapi.hEventPlayback, MA_WASAPI_WAIT_TIMEOUT_MILLISECONDS) != WAIT_OBJECT_0)
			return; // miniaudio handles it when writing
	}
#endif
}

bool MiniaudioLatency::get(unsigned int *aLatencyFrames, unsigned int *aCallbackFrames) const
{
	const Result result = mResult.load(std::memory_order_relaxed);
	if (result.callbackFrames == 0)
		return false;
	*aLatencyFrames = result.latencyFrames;
	*aCallbackFrames = result.callbackFrames;
	return true;
}

void MiniaudioLatency::addSample(double aSeconds, double aCallbackFrames)
{
	if (aSeconds < 0. || mSampleCount == mSamples.size())
		return;
	mSamples[mSampleCount++] = {aSeconds, aCallbackFrames};
	if (mSampleCount < mSamples.size())
		return;

	// this has to average instead of picking a single sample: if miniaudio splits a period into several callbacks, or if the server's requests
	// vary in size, then the latency depends on which callback is sampled
	std::sort(mSamples.begin(), mSamples.end(), [](const Sample &a, const Sample &b) { return a.seconds < b.seconds; });
	const bool useHighest = is_highest_latency_right(mDevice);
	const size_t first = useHighest ? mSamples.size() - 1 : LATENCY_TRIMMED_SAMPLES;
	const size_t last = useHighest ? mSamples.size() : mSamples.size() - LATENCY_TRIMMED_SAMPLES;
	double seconds = 0., callbackFrames = 0.;
	for (size_t i = first; i < last; i++)
	{
		seconds += mSamples[i].seconds;
		callbackFrames += mSamples[i].callbackFrames;
	}
	const auto count = static_cast<double>(last - first);
	mResult.store({static_cast<ma_uint32>(lround(seconds / count * mDevice.sampleRate)), static_cast<ma_uint32>(lround(callbackFrames / count))},
	              std::memory_order_relaxed);
}

void MiniaudioLatency::stop()
{
#if SL_MA_VERSION >= 12 && defined(MA_HAS_WEBAUDIO)
	if (mTimer)
		emscripten_clear_interval(std::exchange(mTimer, 0));
#endif
}

void MiniaudioLatency::reset()
{
#if SL_MA_VERSION < 12 && defined(MA_HAS_COREAUDIO) && defined(MA_APPLE_DESKTOP)
	if (mDevice.pContext->backend == ma_backend_coreaudio)
	{
		// the callback can already be running again after a reroute, so leave everything else alone
		Result result{0, 0};
		if (const double seconds = get_coreaudio_latency(mDevice); seconds >= 0.)
			result = {static_cast<ma_uint32>(lround(seconds * mDevice.sampleRate)), get_period_frames(mDevice)};
		mResult.store(result, std::memory_order_relaxed);
		return;
	}
#endif
	stop();
	mResult.store({0, 0}, std::memory_order_relaxed);
	mSampleCount = 0;
	mWindow = {};
	mFramesSinceStart.store(0, std::memory_order_relaxed);
	mTimingInfoRequested = false;

#if SL_MA_VERSION >= 12
#ifdef MA_HAS_WEBAUDIO
	if (mDevice.pContext->pVTable == ma_device_backend_webaudio)
	{
		auto onTimer = [](void *pUserData) {
			auto *latency = static_cast<MiniaudioLatency *>(pUserData);
			// only advances once the context is really running, which can take until the first user interaction
			const double secondsWritten = static_cast<double>(latency->mFramesSinceStart.load(std::memory_order_relaxed)) / latency->mDevice.sampleRate;
			if (secondsWritten * LATENCY_SAMPLES_PER_SECOND < LATENCY_SKIPPED_SAMPLES)
				return;
			latency->addSample(get_webaudio_latency(latency->mDevice), get_period_frames(latency->mDevice));
			if (latency->mSampleCount == latency->mSamples.size() || secondsWritten > LATENCY_WEBAUDIO_TIMEOUT)
				latency->stop();
		};
		mTimer = emscripten_set_interval(onTimer, 1000. / LATENCY_SAMPLES_PER_SECOND, this);
	}
#endif
#else
	[[maybe_unused]] auto &context = *mDevice.pContext;
	[[maybe_unused]] auto loadProc = [&](ma_handle library, const char *name) -> ma_proc {
		return library ? ma_dlsym(ma_context_get_log(&context), library, name) : nullptr;
	};
	switch (context.backend)
	{
#ifdef MA_HAS_PULSEAUDIO
	case ma_backend_pulseaudio:
		mPaUpdateTimingInfo = loadProc(context.pulse.pulseSO, "pa_stream_update_timing_info");
		mPaGetTimingInfo = loadProc(context.pulse.pulseSO, "pa_stream_get_timing_info");
		mPaContextGetServerInfo = loadProc(context.pulse.pulseSO, "pa_context_get_server_info");

		// a reroute can't change the server, and it's reported on the audio thread, which mustn't use the context's main loop
		if (mPaContextGetServerInfo && ma_device_get_state(&mDevice) == ma_device_state_stopped)
		{
			auto onServerInfo = [](ma_pa_context *, const pulse_server_info *pInfo, void *pUserData) {
				if (pInfo && pInfo->server_name)
					static_cast<MiniaudioLatency *>(pUserData)->mServerIsPipeWire = strstr(pInfo->server_name, "PipeWire") != nullptr;
			};
			auto getServerInfo = reinterpret_cast<pulse_context_get_server_info_proc>(mPaContextGetServerInfo);
			ma_wait_for_operation_and_unref__pulse(&context, context.pulse.pMainLoop,
			                                       getServerInfo((ma_pa_context *)context.pulse.pPulseContext, onServerInfo, this));
		}
		break;
#endif
#ifdef MA_HAS_ALSA
	case ma_backend_alsa:
		mSndPcmDelay = loadProc(context.alsa.asoundSO, "snd_pcm_delay");
		break;
#endif
#ifdef MA_HAS_JACK
	case ma_backend_jack:
		mJackPortGetLatencyRange = loadProc(context.jack.jackSO, "jack_port_get_latency_range");
		break;
#endif
#ifdef MA_HAS_WINMM
	case ma_backend_winmm:
		mWaveOutGetPosition = loadProc(context.winmm.hWinMM, "waveOutGetPosition");
		break;
#endif
	default:
		break;
	}
#endif
}

void MiniaudioLatency::requestPulseTiming([[maybe_unused]] ma_uint64 aFramesWritten, [[maybe_unused]] ma_uint32 aCallbackFrames)
{
#if SL_MA_VERSION < 12 && defined(MA_HAS_PULSEAUDIO)
	if (!mPaUpdateTimingInfo || !mPaGetTimingInfo || mTimingInfoRequested)
		return;

	auto onTiming = [](ma_pa_stream *pStream, int success, void *pUserData) {
		auto *latency = static_cast<MiniaudioLatency *>(pUserData);
		if (!std::exchange(latency->mTimingInfoRequested, false))
			return; // requested before a reroute
		const ma_uint64 framesWritten = latency->mFramesSinceStart.load(std::memory_order_relaxed);
		if (!success || framesWritten < latency->mFramesBeforeRequest /* restarted since then */)
			return;
		const auto *info = reinterpret_cast<pulse_get_timing_info_proc>(latency->mPaGetTimingInfo)(pStream);
		latency->addSample(
		    get_pulse_latency(latency->mDevice, info, framesWritten - latency->mFramesBeforeRequest, latency->mRequestCallbackFrames, latency->mServerIsPipeWire),
		    latency->mRequestCallbackFrames);
	};
	auto updateTimingInfo = reinterpret_cast<pulse_update_timing_info_proc>(mPaUpdateTimingInfo);
	if (auto *operation = updateTimingInfo((ma_pa_stream *)mDevice.pulse.pStreamPlayback, onTiming, this))
	{
		mTimingInfoRequested = true;
		mFramesBeforeRequest = aFramesWritten;
		mRequestCallbackFrames = aCallbackFrames;
		((ma_pa_operation_unref_proc)mDevice.pContext->pulse.pa_operation_unref)(operation);
	}
#endif
}

void MiniaudioLatency::update(ma_uint32 aFrameCount)
{
	const ma_uint64 framesWritten = mFramesSinceStart.fetch_add(aFrameCount, std::memory_order_relaxed);
#if SL_MA_VERSION < 12
	const ma_uint64 sampleIndex = framesWritten * LATENCY_SAMPLES_PER_SECOND / mDevice.sampleRate;
	const ma_uint64 nextSampleIndex = (framesWritten + aFrameCount) * LATENCY_SAMPLES_PER_SECOND / mDevice.sampleRate;
	// the sooner the better if the highest latency is the right one
	if ((sampleIndex < LATENCY_SKIPPED_SAMPLES && !is_highest_latency_right(mDevice)) || mSampleCount == mSamples.size())
		return;

	[[maybe_unused]] const double secondsWritten = static_cast<double>(framesWritten) / mDevice.sampleRate;
	double seconds = -1.;
	switch (mDevice.pContext->backend)
	{
#ifdef MA_HAS_PULSEAUDIO
	case ma_backend_pulseaudio:
		if (sampleIndex != nextSampleIndex)
			requestPulseTiming(framesWritten, aFrameCount);
		return;
#endif
#ifdef MA_HAS_ALSA
	case ma_backend_alsa:
		seconds = get_alsa_latency(mDevice, mSndPcmDelay);
		break;
#endif
#ifdef MA_HAS_JACK
	case ma_backend_jack:
		seconds = get_jack_latency(mDevice, mJackPortGetLatencyRange);
		break;
#endif
#ifdef MA_HAS_WASAPI
	case ma_backend_wasapi:
		seconds = get_wasapi_latency(mDevice, secondsWritten);
		break;
#endif
#ifdef MA_HAS_DSOUND
	case ma_backend_dsound:
		seconds = get_dsound_latency(mDevice, secondsWritten);
		break;
#endif
#ifdef MA_HAS_WINMM
	case ma_backend_winmm:
		seconds = get_winmm_latency(mDevice, secondsWritten, mWaveOutGetPosition);
		break;
#endif
	default:
		return;
	}

	// a sample is the average over every callback in its time, because single ones aren't representative when miniaudio splits a period into
	// several callbacks. weighted by their size, since that's how much of the stream each one stands for
	if (seconds >= 0.)
	{
		mWindow.frames += aFrameCount;
		mWindow.seconds += seconds * aFrameCount;
		mWindow.callbackFrames += static_cast<double>(aFrameCount) * aFrameCount;
	}
	if (sampleIndex != nextSampleIndex)
	{
		if (mWindow.frames > 0.)
			addSample(mWindow.seconds / mWindow.frames, mWindow.callbackFrames / mWindow.frames);
		mWindow = {};
	}
#endif
}

} // namespace SoLoud
