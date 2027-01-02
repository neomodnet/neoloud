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

#include "soloud_audiosource.h"
#include "soloud_cpu.h"
#include "soloud_fft.h"
#include "soloud_internal.h"
#include "soloud_mixing_internal.h"
#include "soloud_thread.h"
#include "soloud_timestretch.h"

#include "audiosource/wav/soloud_ffmpeg.h"

#include <algorithm>
#include <climits>
#include <cmath> // sin
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// #define FLOATING_POINT_DEBUG

#ifdef FLOATING_POINT_DEBUG
#include <cfloat> // _controlfp
#endif

namespace SoLoud
{

using namespace mixing;

Soloud::Soloud()
{
	// Initialize alignment masks and such.
	initCPUFeatures();
#ifdef FLOATING_POINT_DEBUG
	unsigned int u;
	u = _controlfp(0, 0);
	u = u & ~(_EM_INVALID | /*_EM_DENORMAL |*/ _EM_ZERODIVIDE | _EM_OVERFLOW /*| _EM_UNDERFLOW  | _EM_INEXACT*/);
	_controlfp(u, _MCW_EM);
#endif
	mMixer = &Mixer::get();
	// This is just to avoid FFmpeg load/unload churn while a Soloud instance is still alive,
	// but it doesn't load it immediately.
	mFFmpegRef.reset(new (std::nothrow) FFmpeg::LibraryRef());

	mResampler = SOLOUD_DEFAULT_RESAMPLER;
	mInsideAudioThreadMutex = false;
#ifdef __EMSCRIPTEN__
	mInAudioCallback = false;
	mDeferredDeleteCount = 0;
	mDeferredDeletes = {};
#endif
	mScratchSize = 0;
	mSamplerate = 0;
	mBufferSize = 0;
	mFlags = 0;
	mGlobalVolume = 0;
	mPlayIndex = 0;
	mBackendData = nullptr;
	mAudioThreadMutex = nullptr;
	mPostClipScaler = 0;
	mBackendCleanupFunc = nullptr;
	mBackendPauseFunc = nullptr;
	mBackendResumeFunc = nullptr;
	mEnumerateDevicesFunc = nullptr;
	mGetCurrentDeviceFunc = nullptr;
	mSetDeviceFunc = nullptr;
	mGetDeviceLatencyFunc = nullptr;
	mGetBufferSizeLimitsFunc = nullptr;
	mOpenControlPanelFunc = nullptr;
	mIsDeviceLostFunc = nullptr;
	mDeviceList = nullptr;
	mDeviceCount = 0;
	mChannels = 2;
	mStreamTime = 0;
	mLastClockedTime = 0;
	mAudioSourceID = 1;
	mFirstAudioSource = nullptr;
	mBackendString = nullptr;
	mBackendID = 0;
	mActiveVoiceDirty = true;
	mActiveVoiceCount = 0;
	mSilentVoiceCount = 0;
	mActiveVoice = {};
	mFilter = {};
	mFilterInstance = {};
	mFFTData = {};
	mVisualizationWaveData = {};
	mWaveData = {};
	mVisualizationChannelVolume = {};
	mVoiceGroup = nullptr;
	mVoiceGroupCount = 0;
	mVoice = {};

	m3dPosition[0] = 0;
	m3dPosition[1] = 0;
	m3dPosition[2] = 0;
	m3dAt[0] = 0;
	m3dAt[1] = 0;
	m3dAt[2] = -1;
	m3dUp[0] = 0;
	m3dUp[1] = 1;
	m3dUp[2] = 0;
	m3dVelocity[0] = 0;
	m3dVelocity[1] = 0;
	m3dVelocity[2] = 0;
	m3dSoundSpeed = 343.3f;
	mMaxActiveVoices = 16;
	mHighestVoice = 0;
	m3dSpeakerPosition = {};
}

Soloud::~Soloud()
{
	deinit();
	for (AudioSourceLink *link = mFirstAudioSource; link; link = link->mNext)
	{
		AudioSource *source = static_cast<AudioSource *>(link);
		source->mSoloud = nullptr;
		source->mAudioSourceID = 0;
	}
	unsigned int i;
	for (i = 0; i < FILTERS_PER_STREAM; i++)
	{
		delete mFilterInstance[i];
	}
	for (i = 0; i < mVoiceGroupCount; i++)
		delete[] mVoiceGroup[i];
	delete[] mVoiceGroup;
}

void Soloud::deinit()
{
	// Shut the backend down first, so that no mix can run alongside the rest of the teardown. Don't hold the audio mutex around this:
	// the cleanup waits for the audio callback to finish, and the callback may be waiting for the mutex.
	if (mBackendCleanupFunc)
		mBackendCleanupFunc(this);
	mBackendCleanupFunc = nullptr;
	mBackendPauseFunc = nullptr;
	mBackendResumeFunc = nullptr;
	mBackendID = 0;
	mBackendString = nullptr;
	stopAll();
#ifdef __EMSCRIPTEN__
	for (int i = 0; i < mDeferredDeleteCount; i++)
		delete mDeferredDeletes[i];
	mDeferredDeleteCount = 0;
#endif
	if (mAudioThreadMutex)
		Thread::destroyMutex(mAudioThreadMutex);
	mAudioThreadMutex = nullptr;
	mEnumerateDevicesFunc = nullptr;
	mGetCurrentDeviceFunc = nullptr;
	mSetDeviceFunc = nullptr;
	mGetDeviceLatencyFunc = nullptr;
	mGetBufferSizeLimitsFunc = nullptr;
	mOpenControlPanelFunc = nullptr;
	mIsDeviceLostFunc = nullptr;
	delete[] mDeviceList;
	mDeviceList = nullptr;
	mDeviceCount = 0;
}

result Soloud::init(unsigned int aFlags, unsigned int aBackend, unsigned int aSamplerate, unsigned int aBufferSize, unsigned int aChannels,
                    const char *aDeviceIdentifier)
{
	if (aBackend >= BACKEND_MAX || aChannels == 3 || aChannels == 5 || aChannels == 7 || aChannels > MAX_CHANNELS)
		return INVALID_PARAMETER;

	deinit();

	mAudioThreadMutex = Thread::createMutex();
	if (!mAudioThreadMutex)
		return OUT_OF_MEMORY;

	mBackendID = 0;
	mBackendString = nullptr;
	mGlobalVolume = 1;
	mPostClipScaler = 0.95f;
	mFlags = aFlags;
	mChannels = 0; // so that the backend's postinit_internal lays out the speakers

	int samplerate = 44100;
	int buffersize = 2048;
	int inited = 0;
	int failed = 0;

	if (aSamplerate != Soloud::AUTO)
		samplerate = aSamplerate;
	else
		samplerate = Soloud::AUTO;

	if (aBufferSize != Soloud::AUTO)
		buffersize = aBufferSize;
	else
		buffersize = Soloud::AUTO;

	if (!inited && (aBackend == Soloud::MINIAUDIO || aBackend == Soloud::AUTO))
	{
		failed = miniaudio_init(this, aFlags, samplerate, buffersize, aChannels);
		if (failed == 0)
		{
			inited = 1;
			mBackendID = Soloud::MINIAUDIO;
		}
	}

#if defined(WITH_SDL3)
	if (!inited && (aBackend == Soloud::SDL3 || aBackend == Soloud::AUTO || failed))
	{
		failed = sdl3_init(this, aFlags, samplerate, buffersize, aChannels);
		if (failed == 0)
		{
			inited = 1;
			mBackendID = Soloud::SDL3;
		}
	}
#endif

#if defined(WITH_ASIO)
	if (!inited && aBackend == Soloud::ASIO)
	{
		failed = asio_init(this, aFlags, samplerate, buffersize, aChannels, aDeviceIdentifier);
		if (failed == 0)
		{
			inited = 1;
			mBackendID = Soloud::ASIO;
		}
	}
#endif

	// not a reason to go on without sound
	if (failed == OUT_OF_MEMORY)
	{
		deinit();
		return OUT_OF_MEMORY;
	}
	if (failed != 0 && aBackend != Soloud::AUTO)
		return failed;

	if (!inited && (aBackend == Soloud::NOSOUND || aBackend == Soloud::AUTO))
	{
		if (aBufferSize == Soloud::AUTO)
			buffersize = 2048;
		if (aSamplerate == Soloud::AUTO)
			samplerate = 44100;

		int ret = nosound_init(this, aFlags, samplerate, buffersize, aChannels);
		if (ret == 0)
		{
			inited = 1;
			mBackendID = Soloud::NOSOUND;
		}

		if (ret == OUT_OF_MEMORY || (ret != 0 && aBackend != Soloud::AUTO))
		{
			deinit();
			return ret;
		}
	}

	if (!inited && (aBackend == Soloud::NULLDRIVER))
	{
		if (aBufferSize == Soloud::AUTO)
			buffersize = 2048;
		if (aSamplerate == Soloud::AUTO)
			samplerate = 44100;

		int ret = null_init(this, aFlags, samplerate, buffersize, aChannels);
		if (ret == 0)
		{
			inited = 1;
			mBackendID = Soloud::NULLDRIVER;
		}

		if (ret != 0)
		{
			deinit();
			return ret;
		}
	}

	if (!inited && aBackend != Soloud::AUTO)
		return NOT_IMPLEMENTED;
	if (!inited)
		return UNKNOWN_ERROR;

	if (aDeviceIdentifier)
	{
		// backends that couldn't open the requested device directly switch to it now (a no-op for the ones that did)
		result deviceResult = setDevice(aDeviceIdentifier);
		if (deviceResult != SO_NO_ERROR && deviceResult != NOT_IMPLEMENTED)
		{
			deinit();
			return deviceResult;
		}
	}
	return 0;
}

result Soloud::pause()
{
	if (mBackendPauseFunc)
		return mBackendPauseFunc(this);

	return NOT_IMPLEMENTED;
}

result Soloud::resume()
{
	if (mBackendResumeFunc)
		return mBackendResumeFunc(this);

	return NOT_IMPLEMENTED;
}

result Soloud::openDeviceControlPanel()
{
	if (mOpenControlPanelFunc)
		return mOpenControlPanelFunc(this);

	return NOT_IMPLEMENTED;
}

// also called by backends when a device switch changes the stream configuration, so only the stream configuration (and the speaker layout that
// follows from the channel count) is set here, not the state the application controls. no callback runs at this point (the device is stopped, or
// not started yet), so the lock only waits out engine calls from other threads, never the audio thread
result Soloud::postinit_internal(unsigned int aSamplerate, unsigned int aBufferSize, unsigned int aChannels)
{
	unsigned int scratchSize = (aBufferSize + CPU_ALIGNMENT_MASK()) & ~CPU_ALIGNMENT_MASK();
	if (scratchSize < SAMPLE_GRANULARITY * 4) // 4096
		scratchSize = SAMPLE_GRANULARITY * 4;

	lockAudioMutex_internal();
	// mix() never mixes more than mScratchSize samples at once, and mixBus_internal mixes one voice at a time (see VoiceScratch).
	// also, keep old buffers if they're big enough for the new configuration to avoid unnecessary reallocation
	if ((mScratch.mFloats < VoiceScratch::size(scratchSize, aChannels) && mScratch.init(VoiceScratch::size(scratchSize, aChannels)) != SO_NO_ERROR) ||
	    (mOutputScratch.mFloats < scratchSize * MAX_CHANNELS && mOutputScratch.init(scratchSize * MAX_CHANNELS) != SO_NO_ERROR))
	{
		unlockAudioMutex_internal();
		return OUT_OF_MEMORY;
	}

	bool channelsChanged = (aChannels != mChannels);
	mChannels = aChannels;
	mSamplerate = aSamplerate;
	mBufferSize = aBufferSize;
	mScratchSize = scratchSize;

	// the layout is the default one for the channel count, so the positions the application set stay while the count doesn't change
	if (channelsChanged)
	{
		switch (mChannels)
		{
		case 1:
			m3dSpeakerPosition[0 * 3 + 0] = 0;
			m3dSpeakerPosition[0 * 3 + 1] = 0;
			m3dSpeakerPosition[0 * 3 + 2] = 1;
			break;
		case 2:
			m3dSpeakerPosition[0 * 3 + 0] = 2;
			m3dSpeakerPosition[0 * 3 + 1] = 0;
			m3dSpeakerPosition[0 * 3 + 2] = 1;
			m3dSpeakerPosition[1 * 3 + 0] = -2;
			m3dSpeakerPosition[1 * 3 + 1] = 0;
			m3dSpeakerPosition[1 * 3 + 2] = 1;
			break;
		case 4:
			m3dSpeakerPosition[0 * 3 + 0] = 2;
			m3dSpeakerPosition[0 * 3 + 1] = 0;
			m3dSpeakerPosition[0 * 3 + 2] = 1;
			m3dSpeakerPosition[1 * 3 + 0] = -2;
			m3dSpeakerPosition[1 * 3 + 1] = 0;
			m3dSpeakerPosition[1 * 3 + 2] = 1;
			// I suppose technically the second pair should be straight left & right,
			// but I prefer moving them a bit back to mirror the front speakers.
			m3dSpeakerPosition[2 * 3 + 0] = 2;
			m3dSpeakerPosition[2 * 3 + 1] = 0;
			m3dSpeakerPosition[2 * 3 + 2] = -1;
			m3dSpeakerPosition[3 * 3 + 0] = -2;
			m3dSpeakerPosition[3 * 3 + 1] = 0;
			m3dSpeakerPosition[3 * 3 + 2] = -1;
			break;
		case 6:
			m3dSpeakerPosition[0 * 3 + 0] = 2;
			m3dSpeakerPosition[0 * 3 + 1] = 0;
			m3dSpeakerPosition[0 * 3 + 2] = 1;
			m3dSpeakerPosition[1 * 3 + 0] = -2;
			m3dSpeakerPosition[1 * 3 + 1] = 0;
			m3dSpeakerPosition[1 * 3 + 2] = 1;

			// center and subwoofer.
			m3dSpeakerPosition[2 * 3 + 0] = 0;
			m3dSpeakerPosition[2 * 3 + 1] = 0;
			m3dSpeakerPosition[2 * 3 + 2] = 1;
			// Sub should be "mix of everything". We'll handle it as a special case and make it a null vector.
			m3dSpeakerPosition[3 * 3 + 0] = 0;
			m3dSpeakerPosition[3 * 3 + 1] = 0;
			m3dSpeakerPosition[3 * 3 + 2] = 0;

			// I suppose technically the second pair should be straight left & right,
			// but I prefer moving them a bit back to mirror the front speakers.
			m3dSpeakerPosition[4 * 3 + 0] = 2;
			m3dSpeakerPosition[4 * 3 + 1] = 0;
			m3dSpeakerPosition[4 * 3 + 2] = -1;
			m3dSpeakerPosition[5 * 3 + 0] = -2;
			m3dSpeakerPosition[5 * 3 + 1] = 0;
			m3dSpeakerPosition[5 * 3 + 2] = -1;
			break;
		case 8:
			m3dSpeakerPosition[0 * 3 + 0] = 2;
			m3dSpeakerPosition[0 * 3 + 1] = 0;
			m3dSpeakerPosition[0 * 3 + 2] = 1;
			m3dSpeakerPosition[1 * 3 + 0] = -2;
			m3dSpeakerPosition[1 * 3 + 1] = 0;
			m3dSpeakerPosition[1 * 3 + 2] = 1;

			// center and subwoofer.
			m3dSpeakerPosition[2 * 3 + 0] = 0;
			m3dSpeakerPosition[2 * 3 + 1] = 0;
			m3dSpeakerPosition[2 * 3 + 2] = 1;
			// Sub should be "mix of everything". We'll handle it as a special case and make it a null vector.
			m3dSpeakerPosition[3 * 3 + 0] = 0;
			m3dSpeakerPosition[3 * 3 + 1] = 0;
			m3dSpeakerPosition[3 * 3 + 2] = 0;

			// side
			m3dSpeakerPosition[4 * 3 + 0] = 2;
			m3dSpeakerPosition[4 * 3 + 1] = 0;
			m3dSpeakerPosition[4 * 3 + 2] = 0;
			m3dSpeakerPosition[5 * 3 + 0] = -2;
			m3dSpeakerPosition[5 * 3 + 1] = 0;
			m3dSpeakerPosition[5 * 3 + 2] = 0;

			// back
			m3dSpeakerPosition[6 * 3 + 0] = 2;
			m3dSpeakerPosition[6 * 3 + 1] = 0;
			m3dSpeakerPosition[6 * 3 + 2] = -1;
			m3dSpeakerPosition[7 * 3 + 0] = -2;
			m3dSpeakerPosition[7 * 3 + 1] = 0;
			m3dSpeakerPosition[7 * 3 + 2] = -1;
			break;
		}
	}
	unlockAudioMutex_internal();
	return SO_NO_ERROR;
}

const char *Soloud::getErrorString(result aErrorCode) const
{
	switch (aErrorCode)
	{
	case SO_NO_ERROR:
		return "No error";
	case INVALID_PARAMETER:
		return "Some parameter is invalid";
	case FILE_NOT_FOUND:
		return "File not found";
	case FILE_LOAD_FAILED:
		return "File found, but could not be loaded";
	case DLL_NOT_FOUND:
		return "DLL not found, or wrong DLL";
	case OUT_OF_MEMORY:
		return "Out of memory";
	case NOT_IMPLEMENTED:
		return "Feature not implemented";
		/*case UNKNOWN_ERROR: return "Other error";*/
	}
	return "Other error";
}

float *Soloud::getWave()
{
	int i;
	lockAudioMutex_internal();
	for (i = 0; i < 256; i++)
		mWaveData[i] = mVisualizationWaveData[i];
	unlockAudioMutex_internal();
	return mWaveData.data();
}

float Soloud::getApproximateVolume(unsigned int aChannel)
{
	if (aChannel >= mChannels)
		return 0;
	float vol = 0;
	lockAudioMutex_internal();
	vol = mVisualizationChannelVolume[aChannel];
	unlockAudioMutex_internal();
	return vol;
}

float *Soloud::calcFFT()
{
	lockAudioMutex_internal();
	float temp[1024];
	int i;
	for (i = 0; i < 256; i++)
	{
		temp[i * 2] = mVisualizationWaveData[i];
		temp[i * 2 + 1] = 0;
		temp[i + 512] = 0;
		temp[i + 768] = 0;
	}
	unlockAudioMutex_internal();

	SoLoud::FFT::fft1024(temp);

	for (i = 0; i < 256; i++)
	{
		float real = temp[i * 2];
		float imag = temp[i * 2 + 1];
		mFFTData[i] = (float)std::sqrt(real * real + imag * imag);
	}

	return mFFTData.data();
}

namespace
{
// ~1.5ms at 44.1kHz, long enough to eliminate clicks, but short enough to not be noticeable
constexpr unsigned int LOOP_SEAM_FADE_FRAMES = 64;
// how many steps between samples on each side of a loop seam tell what is normal there
constexpr unsigned int LOOP_SEAM_STEPS = 16;

// The largest step between neighbors among these samples
float largestStep(const float *aSamples, unsigned int aCount)
{
	float largest = 0.0f;
	for (unsigned int i = 1; i < aCount; i++)
		largest = std::max(largest, std::abs(aSamples[i] - aSamples[i - 1]));
	return largest;
}

// The same for the last of aCount samples
float largestFinalStep(const float *aSamples, unsigned int aCount)
{
	const unsigned int count = std::min(aCount, LOOP_SEAM_STEPS + 1);
	return largestStep(aSamples + aCount - count, count);
}

// Go on fading out the jump at the last loop seam
void fadeLoopJump(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aFrames, unsigned int aStride)
{
	const unsigned int frames = std::min(aFrames, aVoice->mLoopSeamFadeFrames);
	for (size_t ch = 0; frames > 0 && ch < aVoice->mChannels; ch++)
	{
		const float step = aVoice->mLoopSeam[ch].mJump / LOOP_SEAM_FADE_FRAMES;
		if (step == 0.0f)
			continue;
		for (unsigned int i = 0; i < frames; i++)
			aBuffer[ch * aStride + i] -= step * (float)(aVoice->mLoopSeamFadeFrames - i);
	}
	aVoice->mLoopSeamFadeFrames -= frames;
}

// The source went back to its loop point after aSeam of the aFrames frames in aBuffer: find out how much of the step there is a jump, which
// wouldn't fit in with the steps around it, and start to fade it out. A loop that continues smoothly stays as it is.
void joinLoopSeam(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aSeam, unsigned int aFrames, unsigned int aStride)
{
	if (aSeam == 0 && !aVoice->mLoopSeamValid)
		return; // nothing came before it

	for (size_t ch = 0; ch < aVoice->mChannels; ch++)
	{
		AudioSourceInstance::LoopSeam &seam = aVoice->mLoopSeam[ch];
		const float *start = aBuffer + ch * aStride + aSeam;
		float last = seam.mLastSample;
		float usual = largestStep(start, std::min(aFrames - aSeam, LOOP_SEAM_STEPS + 1));
		if (aSeam > 0)
		{
			last = start[-1];
			usual = std::max(usual, largestFinalStep(start - aSeam, aSeam));
		}
		if (aSeam <= LOOP_SEAM_STEPS && aVoice->mLoopSeamValid)
			usual = std::max(usual, seam.mLargestStep);
		const float step = start[0] - last;
		seam.mJump = step - std::clamp(step, -usual, usual);
	}
	aVoice->mLoopSeamFadeFrames = LOOP_SEAM_FADE_FRAMES;
	fadeLoopJump(aVoice, aBuffer + aSeam, aFrames - aSeam, aStride);
}
} // namespace

unsigned int Soloud::readSourceFrames_internal(AudioSourceInstance *voice, float *aBuffer, unsigned int aFrames, unsigned int aStride, float *aScratch,
                                               unsigned int aScratchSize, unsigned int &aWrapOffset, double &aWrapFrame)
{
	aWrapOffset = UINT_MAX;
	unsigned int samplesRead = voice->getAudio(aBuffer, aFrames, aStride);
	fadeLoopJump(voice, aBuffer, samplesRead, aStride);

	// Handle looping: continue reading from loop point if we reach the end
	if (samplesRead < aFrames && (voice->mFlags & AudioSourceInstance::LOOPING))
	{
		// the generic tape seek discards audio into the scratch it is given, so hand it the scratch rather than the buffer holding the
		// pre-loop samples (when there is such space)
		float *seekScratch = aScratchSize >= voice->mChannels ? aScratch : aBuffer;
		unsigned int seekScratchSize = aScratchSize >= voice->mChannels ? aScratchSize : aStride * voice->mChannels;

		// the instance's seek measures from mStreamPosition, so point it at the source's next frame for each call, then put the play
		// position back: the loop point only takes effect once the read position gets through the queued pre-loop audio, so the caller
		// records where its frames will land instead
		time playPosition = voice->mStreamPosition;
		double cursorBase = voice->getReadCursor(0); // source frame of aBuffer[cursorOffset]
		unsigned int cursorOffset = 0;
		while (samplesRead < aFrames)
		{
			voice->mStreamPosition = (cursorBase + (samplesRead - cursorOffset)) / voice->mBaseSamplerate;
			result seekResult = voice->seek(voice->mLoopPoint, seekScratch, seekScratchSize);
			if (seekResult == SO_NO_ERROR)
			{
				aWrapOffset = samplesRead;
				aWrapFrame = voice->mStreamPosition * voice->mBaseSamplerate;
				cursorBase = aWrapFrame;
				cursorOffset = samplesRead;
			}
			voice->mStreamPosition = playPosition;
			if (seekResult != SO_NO_ERROR)
				break;

			voice->mLoopCount++;
			unsigned int remaining = aFrames - samplesRead;

			// getAudio implementations use aSamplesToRead as the channel stride,
			// so we need remaining * channels floats of space.
			if (remaining * voice->mChannels > aScratchSize)
			{
				remaining = aScratchSize / voice->mChannels;
			}

			if (remaining == 0)
				break;

			unsigned int loopSamples = voice->getAudio(aScratch, remaining, remaining);

			if (loopSamples == 0)
				break;

			// Copy loop samples to aBuffer (using remaining as source stride
			// since that's what getAudio uses internally)
			for (size_t ch = 0; ch < voice->mChannels; ch++)
			{
				memcpy(aBuffer + ch * aStride + samplesRead, aScratch + ch * remaining, loopSamples * sizeof(float));
			}

			joinLoopSeam(voice, aBuffer, samplesRead, samplesRead + loopSamples, aStride);
			samplesRead += loopSamples;
		}
	}

	// the next read may begin at the loop point
	voice->mLoopSeamValid = samplesRead > 0 && (voice->mFlags & AudioSourceInstance::LOOPING);
	for (size_t ch = 0; voice->mLoopSeamValid && ch < voice->mChannels; ch++)
	{
		const float *samples = aBuffer + ch * aStride;
		voice->mLoopSeam[ch].mLastSample = samples[samplesRead - 1];
		voice->mLoopSeam[ch].mLargestStep = largestFinalStep(samples, samplesRead);
	}

	return samplesRead;
}

// Helper function to ensure we have enough source data in the resample buffer
unsigned int Soloud::ensureSourceData_internal(AudioSourceInstance *voice, unsigned int samplesNeeded, float *scratchBuffer, unsigned int scratchSize)
{
	// Calculate how many samples we currently have available
	unsigned int availableSamples = voice->mResampleBufferFill - voice->mResampleBufferPos;

	// If we have enough samples, return early
	if (availableSamples >= samplesNeeded)
	{
		return availableSamples;
	}

	// Read only as much data is necessary (rounded to a power of 2, and with a reasonable minimum), up to SAMPLE_GRANULARITY, to maintain low latency
	unsigned int samplesToRead = samplesNeeded < 64U ? 64U : samplesNeeded;
	if (samplesToRead & (samplesToRead - 1))
	{
		unsigned int i = 1;
		while (i < samplesToRead)
			i *= 2;
		samplesToRead = i;
	}
	if (samplesToRead > SAMPLE_GRANULARITY)
		samplesToRead = SAMPLE_GRANULARITY;
	if (samplesToRead > scratchSize / voice->mChannels)
		samplesToRead = scratchSize / voice->mChannels;

	// Compact the buffer when the new data wouldn't fit behind what is in it, or when there is nothing left to read
	if (voice->mResampleBufferFill + samplesToRead > AudioSourceInstance::RESAMPLE_BUFFER_SIZE || availableSamples == 0)
	{
		// the history before the read position moves down with the data, and so does the wrap
		const unsigned int shift = voice->mResampleBufferPos - AudioSourceInstance::RESAMPLE_HISTORY;
		for (unsigned int ch = 0; ch < voice->mChannels; ch++)
		{
			memmove(voice->getResampleBuffer(ch), voice->getResampleBuffer(ch) + shift, (voice->mResampleBufferFill - shift) * sizeof(float));
		}
		if (voice->mLoopWrapPending)
			voice->mLoopWrapIndex -= shift;
		voice->mResampleBufferFill -= shift;
		voice->mResampleBufferPos -= shift;
	}

	// Determine how much space we have for new data
	unsigned int spaceAvailable = AudioSourceInstance::RESAMPLE_BUFFER_SIZE - voice->mResampleBufferFill;
	if (samplesToRead > spaceAvailable)
		samplesToRead = spaceAvailable;

	if (samplesToRead == 0)
		return availableSamples;

	unsigned int samplesRead = 0;
	bool shouldTryToRead = !voice->hasEnded() || (voice->mFlags & AudioSourceInstance::LOOPING) || availableSamples < samplesNeeded;

	if (shouldTryToRead)
	{
		// Use scratch buffer for reading - this buffer is channel-interleaved
		float *channelBuffer = scratchBuffer;
		unsigned int channelBufferSize = samplesToRead * voice->mChannels;

		if (channelBufferSize <= scratchSize)
		{
			// Keep aligned for optimal intrinsics perf
			unsigned int alignedBufferSize = (samplesToRead + CPU_ALIGNMENT_MASK()) & ~CPU_ALIGNMENT_MASK();
			// Make sure we don't exceed scratch space
			if (alignedBufferSize * voice->mChannels > scratchSize)
			{
				alignedBufferSize = (scratchSize / voice->mChannels) & ~CPU_ALIGNMENT_MASK();
				if (alignedBufferSize < samplesToRead)
					samplesToRead = alignedBufferSize;
			}

			if (voice->mStretcher)
			{
				samplesRead = voice->mStretcher->produce(voice, channelBuffer, samplesToRead, alignedBufferSize);
			}
			else
			{
				// the scratch past the main buffer is the loop path's
				unsigned int mainBufferEnd = alignedBufferSize * voice->mChannels;
				unsigned int wrapOffset = UINT_MAX;
				double wrapFrame = 0.0;
				samplesRead = readSourceFrames_internal(voice, channelBuffer, samplesToRead, alignedBufferSize, channelBuffer + mainBufferEnd,
				                                        scratchSize - mainBufferEnd, wrapOffset, wrapFrame);
				if (wrapOffset != UINT_MAX)
				{
					voice->mLoopWrapPending = true;
					voice->mLoopWrapIndex = voice->mResampleBufferFill + wrapOffset;
					voice->mLoopWrapFrame = wrapFrame;
				}
			}

			// Apply per-voice filters to source data before resampling
			if (samplesRead > 0)
			{
				for (unsigned int filterIdx = 0; filterIdx < FILTERS_PER_STREAM; filterIdx++)
				{
					if (voice->mFilter[filterIdx])
					{
						voice->mFilter[filterIdx]->filter(channelBuffer, samplesRead, alignedBufferSize, voice->mChannels, voice->mSamplerate, voice->mStreamTime);
					}
				}
			}

			// Copy from channel-interleaved scratch buffer to channel-separated resample buffers
			for (unsigned int ch = 0; ch < voice->mChannels; ch++)
			{
				float *srcChannel = channelBuffer + ch * alignedBufferSize;
				float *dstChannel = voice->getResampleBuffer(ch) + voice->mResampleBufferFill;
				memcpy(dstChannel, srcChannel, samplesRead * sizeof(float));

				// Clear remaining space if we read fewer samples than requested
				if (samplesRead < samplesToRead)
				{
					memset(dstChannel + samplesRead, 0, (samplesToRead - samplesRead) * sizeof(float));
				}
			}
		}
	}

	voice->mResampleBufferFill += samplesRead;
	return voice->mResampleBufferFill - voice->mResampleBufferPos;
}

// High-precision resampling function that handles arbitrary sample rate ratios
unsigned int Soloud::resampleVoicePrecise_internal(AudioSourceInstance *voice,
                                                   float *outputBuffer,
                                                   unsigned int outputSamples,
                                                   unsigned int outputStride,
                                                   double outputSampleRate,
                                                   unsigned int resampler,
                                                   float *scratchBuffer,
                                                   unsigned int scratchSize)
{
	using namespace ResamplingConstants;

	if (outputSamples == 0)
		return 0;

	// Calculate step size: how much we advance in source per output sample
	double stepSize = voice->mSamplerate / outputSampleRate;

	// Determine lookahead requirements based on interpolation algorithm
	unsigned int lookaheadSamples = LINEAR_LOOKAHEAD; // Default fallback
	switch (resampler)
	{
	case RESAMPLER_POINT:
		lookaheadSamples = POINT_LOOKAHEAD;
		break;
	case RESAMPLER_LINEAR:
		lookaheadSamples = LINEAR_LOOKAHEAD;
		break;
	case RESAMPLER_CATMULLROM:
		lookaheadSamples = CATMULLROM_LOOKAHEAD;
		break;
	case RESAMPLER_SINC:
		lookaheadSamples = SINC_LOOKAHEAD;
		break;
	}

	// For chunked processing, we may not be able to produce all requested samples
	// if we run out of source data. This is normal and prevents excessive buffering.
	unsigned int samplesToProcess = outputSamples;

	// Limit processing to one chunk worth of output to maintain low latency
	// This prevents excessive buffering for high sample rate ratios
	if (samplesToProcess > SAMPLE_GRANULARITY)
	{
		samplesToProcess = SAMPLE_GRANULARITY;
	}

	// Calculate how much input we need for this chunk of output
	unsigned int inputNeeded = (unsigned int)ceil(samplesToProcess * stepSize) + lookaheadSamples + LOOKAHEAD_SAFETY_MARGIN;
	unsigned int availableInput = ensureSourceData_internal(voice, inputNeeded, scratchBuffer, scratchSize);

	if (availableInput < lookaheadSamples)
		return 0; // Not enough input data available for interpolation

	// Calculate maximum output samples we can safely produce without overrunning input buffer.
	// Use floor() to ensure we never consume more input than available.
	double maxSrcAdvance = (double)(availableInput - lookaheadSamples) - voice->mPreciseSrcPosition;
	unsigned int safeOutputCount = 0;
	if (maxSrcAdvance > 0)
	{
		safeOutputCount = (unsigned int)floor(maxSrcAdvance / stepSize);

		// At end-of-stream, squeeze out remaining samples: if there's valid interpolation
		// data but floor() gives 0, allow 1 more sample to avoid losing the tail
		if (safeOutputCount == 0 && voice->hasEnded())
		{
			safeOutputCount = 1;
		}
	}
	if (safeOutputCount > samplesToProcess)
		safeOutputCount = samplesToProcess;

	if (safeOutputCount == 0)
		return 0;

	// With no output buffer (tick-only mode) only the position advances
	if (outputBuffer)
	{
		// Create offset pointers for each channel (accounting for current read position)
		float *srcChannelsOffset[MAX_CHANNELS];
		for (unsigned int ch = 0; ch < voice->mChannels; ch++)
		{
			srcChannelsOffset[ch] = voice->getResampleBuffer(ch) + voice->mResampleBufferPos;
		}

		if (stepSize == 1.0 && voice->mPreciseSrcPosition == 0.0)
		{
			// Every output sample falls on a source sample, which all resamplers leave as it is. A voice that an earlier rate left between two
			// samples stays there, and keeps being interpolated.
			for (unsigned int ch = 0; ch < voice->mChannels; ch++)
			{
				memcpy(outputBuffer + (size_t)ch * outputStride, srcChannelsOffset[ch], safeOutputCount * sizeof(float));
			}
		}
		else
		{
			// Resample all channels using SIMD-optimized implementation
			mMixer->resample_channels(srcChannelsOffset, outputBuffer, outputStride, voice->mChannels, safeOutputCount, voice->mPreciseSrcPosition, stepSize,
			                          availableInput, lookaheadSamples);
		}
	}

	// Update position tracking with precise accumulation
	double totalAdvance = safeOutputCount * stepSize;
	voice->mPreciseSrcPosition += totalAdvance;

	// Update buffer position for consumed integer samples while preserving fractional part
	unsigned int integralConsumed = (unsigned int)floor(voice->mPreciseSrcPosition);
	if (integralConsumed > 0 && integralConsumed <= availableInput)
	{
		voice->mResampleBufferPos += integralConsumed;
		voice->mPreciseSrcPosition -= integralConsumed; // Keep fractional part for precise positioning
	}

	// the stream position follows what was consumed (each queued frame spans one source frame, or the tempo's worth of them when the
	// time-stretch stage produced it), and continues from the loop point once the read position reaches a queued loop wrap
	double readPos = voice->mResampleBufferPos + voice->mPreciseSrcPosition;
	bool stretched = voice->mStretcher && voice->mStretcher->isPrimed();
	if (voice->mLoopWrapPending && readPos >= voice->mLoopWrapIndex)
	{
		double sinceWrap = readPos - voice->mLoopWrapIndex;
		if (stretched)
			sinceWrap = voice->mStretcher->queuedSpan(voice->mResampleBufferFill, voice->mLoopWrapIndex, readPos);
		voice->mStreamPosition = (voice->mLoopWrapFrame + sinceWrap) / voice->mBaseSamplerate;
		voice->mLoopWrapPending = false;
	}
	else
	{
		double advance = totalAdvance;
		if (stretched)
			advance = voice->mStretcher->queuedSpan(voice->mResampleBufferFill, readPos - totalAdvance, readPos);
		voice->mStreamPosition += advance / voice->mBaseSamplerate;
	}

	return safeOutputCount;
}

// Advance a silent voice by this much output without reading the source audio in between. Returns false, with nothing changed, if that isn't
// possible: it has to go through resampleVoicePrecise_internal then, which also takes care of everything that happens at the end of a source.
bool Soloud::skipVoice_internal(AudioSourceInstance *voice, unsigned int outputSamples, double outputSampleRate)
{
	// these depend on all of the audio, or on where it is in the queue
	if (voice->mStretcher || voice->mLoopWrapPending)
		return false;
	for (const FilterInstance *filter : voice->mFilter)
	{
		if (filter)
			return false;
	}

	const double advance = outputSamples * (voice->mSamplerate / outputSampleRate);
	const double position = voice->mPreciseSrcPosition + advance;
	const unsigned int consumed = (unsigned int)floor(position);
	const unsigned int queued = voice->mResampleBufferFill - voice->mResampleBufferPos;
	if (consumed <= queued)
	{
		voice->mResampleBufferPos += consumed;
	}
	else
	{
		if (!voice->skip(consumed - queued))
			return false;
		for (unsigned int ch = 0; ch < voice->mChannels; ch++)
			memset(voice->getResampleBuffer(ch), 0, AudioSourceInstance::RESAMPLE_HISTORY * sizeof(float));
		voice->mResampleBufferFill = AudioSourceInstance::RESAMPLE_HISTORY;
		voice->mResampleBufferPos = AudioSourceInstance::RESAMPLE_HISTORY;
		voice->mLoopSeamValid = false;
		voice->mLoopSeamFadeFrames = 0;
	}
	voice->mPreciseSrcPosition = position - consumed;
	voice->mStreamPosition += advance / voice->mBaseSamplerate;
	return true;
}

// High-performance audio mixing with dynamic resampling and chunked processing
void Soloud::mixBus_internal(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize, float *aScratch, unsigned int aBus, float aSamplerate,
                             unsigned int aChannels, unsigned int aResampler)
{
	// Clear accumulation buffer - this is where all voices will be mixed together
	for (unsigned int sample = 0; sample < aSamplesToRead; sample++)
	{
		for (unsigned int channel = 0; channel < aChannels; channel++)
		{
			aBuffer[sample + channel * aBufferSize] = 0;
		}
	}

	// Voices are mixed one after another, so the scratch holds a single voice's block, laid out as described at VoiceScratch. Whoever owns
	// the scratch sized it for the largest aBufferSize it gets mixed with.
	float *voiceScratch = aScratch;
	float *tempScratch = voiceScratch + MAX_CHANNELS * aBufferSize;
	float *delayScratch = tempScratch + VoiceScratch::READ_BUFFER_SIZE;

	// Process each active voice using chunk-based approach for consistent latency, and then the ones which only have to keep time
	for (unsigned int voiceIdx = 0; voiceIdx < mActiveVoiceCount + mSilentVoiceCount; voiceIdx++)
	{
		AudioSourceInstance *voice = mVoice[mActiveVoice[voiceIdx]];
		if (!voice || voice->mBusHandle != aBus)
			continue;

		// Determine voice processing requirements
		bool isPaused = (voice->mFlags & AudioSourceInstance::PAUSED) != 0;
		bool isInaudible = (voice->mFlags & AudioSourceInstance::INAUDIBLE) != 0;
		bool isAboveLimit = voiceIdx >= mActiveVoiceCount;
		bool mustTick = isAboveLimit || (voice->mFlags & AudioSourceInstance::INAUDIBLE_TICK) != 0;

		// one that was mixed until now is mixed once more to fade it out
		bool isFadingOut = isAboveLimit && !isInaudible && voice->mMixed;
		bool isAudible = !isPaused && !isInaudible && (!isAboveLimit || isFadingOut);
		bool shouldProcess = isAudible || (!isPaused && mustTick);

		if (!shouldProcess)
			continue;

		unsigned int outputSamples = aSamplesToRead;
		unsigned int outputOffset = 0;

		// Handle delay samples: sounds can be scheduled to start later
		if (voice->mDelaySamples > 0)
		{
			if (voice->mDelaySamples >= aSamplesToRead)
			{
				// Entire buffer is still in delay period
				voice->mDelaySamples -= aSamplesToRead;
				continue;
			}
			else
			{
				// Partial delay: sound starts partway through buffer
				outputOffset = voice->mDelaySamples;
				outputSamples = aSamplesToRead - voice->mDelaySamples;
				voice->mDelaySamples = 0;
			}
		}

		if (outputSamples == 0)
			continue;

		// Process in chunks to maintain consistent latency and prevent buffer overflow
		// Large sample rate differences might require multiple iterations
		unsigned int totalProduced = 0;
		while (totalProduced < outputSamples)
		{
			unsigned int remainingSamples = outputSamples - totalProduced;
			unsigned int chunkOutput = remainingSamples;

			// Limit chunk size to maintain low latency and predictable performance
			if (chunkOutput > SAMPLE_GRANULARITY)
				chunkOutput = SAMPLE_GRANULARITY;

			if (isAudible)
			{
				// Resample this chunk from source sample rate to output sample rate
				unsigned int samplesProduced = resampleVoicePrecise_internal(voice,
				                                                             voiceScratch + totalProduced, // Offset into scratch buffer
				                                                             chunkOutput,
				                                                             aBufferSize,
				                                                             aSamplerate,
				                                                             aResampler,
				                                                             tempScratch,
				                                                             VoiceScratch::READ_BUFFER_SIZE);

				if (samplesProduced == 0)
				{
					// No more samples available from source
					break;
				}

				totalProduced += samplesProduced;
			}
			else if (mustTick && !isPaused)
			{
				// Inaudible but must tick: advance voice position without producing audio
				// This keeps the voice synchronized for when it becomes audible again
				unsigned int samplesAdvanced = chunkOutput;
				if (!skipVoice_internal(voice, chunkOutput, aSamplerate))
				{
					samplesAdvanced =
					    resampleVoicePrecise_internal(voice, nullptr, chunkOutput, 0, aSamplerate, aResampler, tempScratch, VoiceScratch::READ_BUFFER_SIZE);
				}

				if (samplesAdvanced == 0)
					break;

				totalProduced += samplesAdvanced;
				// so that it fades in when it can be heard again
				voice->mCurrentChannelVolume.fill(0.0f);
			}
			else
			{
				break;
			}
		}

		// Mix the accumulated samples into the output buffer
		if (isAudible && totalProduced > 0)
		{
			const float overallVolume = voice->mOverallVolume;
			if (isFadingOut)
				voice->mOverallVolume = 0.0f;
			if (outputOffset == 0)
			{
				// No delay offset: mix directly into output buffer
				mMixer->panAndExpand(voice, aBuffer, totalProduced, aBufferSize, voiceScratch, aChannels);
			}
			else
			{
				// Handle delay offset using temporary buffer
				memset(delayScratch, 0, aChannels * aBufferSize * sizeof(float));
				mMixer->panAndExpand(voice, delayScratch, totalProduced, aBufferSize, voiceScratch, aChannels);

				// Mix delayed content into output buffer at correct offset
				for (unsigned int ch = 0; ch < aChannels; ch++)
				{
					for (unsigned int sample = 0; sample < totalProduced; sample++)
					{
						if (sample + outputOffset < aSamplesToRead)
						{
							aBuffer[(sample + outputOffset) + ch * aBufferSize] += delayScratch[sample + ch * aBufferSize];
						}
					}
				}
			}
			voice->mOverallVolume = overallVolume;
		}

		voice->mMixed = isAudible && !isFadingOut;

		// Check if voice should be automatically stopped
		// Stop conditions:
		// 1. Source has ended AND buffer nearly empty (normal case)
		// 2. Source has ended AND we couldn't produce any output (high ratio case where
		//    remaining samples < stepSize, making further progress impossible)
		const unsigned int remainingSamples = voice->mResampleBufferFill - voice->mResampleBufferPos;
		const unsigned int lookaheadSamples = (aResampler == RESAMPLER_SINC)         ? ResamplingConstants::SINC_LOOKAHEAD
		                                      : (aResampler == RESAMPLER_CATMULLROM) ? ResamplingConstants::CATMULLROM_LOOKAHEAD
		                                                                             : ResamplingConstants::LINEAR_LOOKAHEAD;
		const bool bufferNearEmpty = remainingSamples <= lookaheadSamples;
		// a time-stretch stage still holds the source's last audio for a while after the source has ended
		const bool sourceDone = voice->hasEnded() && (!voice->mStretcher || voice->mStretcher->drained());
		const bool stuckNoProgress = (totalProduced == 0) && sourceDone;

		if (!(voice->mFlags & (AudioSourceInstance::LOOPING | AudioSourceInstance::DISABLE_AUTOSTOP)) && sourceDone && (bufferNearEmpty || stuckNoProgress))
		{
			stopVoice_internal(mActiveVoice[voiceIdx]);
		}
	}
}

void Soloud::calcActiveVoices_internal()
{
	// TODO: consider whether we need to re-evaluate the active voices all the time.
	// It is a must when new voices are started, but otherwise we could get away
	// with postponing it sometimes..

	mActiveVoiceDirty = false;

	// Populate
	unsigned int candidates = 0;
	for (unsigned int i = 0; i < mHighestVoice; i++)
	{
		if (mVoice[i] && !(mVoice[i]->mFlags & AudioSourceInstance::PAUSED) &&
		    (!(mVoice[i]->mFlags & AudioSourceInstance::INAUDIBLE) || (mVoice[i]->mFlags & AudioSourceInstance::INAUDIBLE_TICK)))
		{
			mActiveVoice[candidates] = i;
			candidates++;
		}
		else if (mVoice[i])
		{
			mVoice[i]->mMixed = false;
		}
	}

	// Check for early out
	if (candidates <= mMaxActiveVoices)
	{
		// everything is audible, early out
		mActiveVoiceCount = candidates;
		mSilentVoiceCount = 0;
		return;
	}

	mActiveVoiceCount = mMaxActiveVoices;
	mSilentVoiceCount = candidates - mActiveVoiceCount;

	// If we get this far, there's nothing to it: we'll have to find the most important voices. Protected ones come first, then the ones that
	// have to tick, then the rest, and the louder ones first among each. Equally loud ones are told apart by their index, so that the same ones
	// are picked every time.
	const auto priority = [this](unsigned int aVoice) {
		const unsigned int flags = mVoice[aVoice]->mFlags;
		return flags & AudioSourceInstance::PROTECTED ? 2 : flags & AudioSourceInstance::INAUDIBLE_TICK ? 1 : 0;
	};
	const auto volume = [this](unsigned int aVoice) {
		// a NaN would break the ordering
		return mVoice[aVoice]->mOverallVolume > 0 ? mVoice[aVoice]->mOverallVolume : 0.0f;
	};
	std::nth_element(mActiveVoice.begin(), mActiveVoice.begin() + mActiveVoiceCount, mActiveVoice.begin() + candidates,
	                 [&](unsigned int aLeft, unsigned int aRight) {
		                 if (priority(aLeft) != priority(aRight))
			                 return priority(aLeft) > priority(aRight);
		                 if (volume(aLeft) != volume(aRight))
			                 return volume(aLeft) > volume(aRight);
		                 return aLeft < aRight;
	                 });
}

void Soloud::mix_internal(unsigned int aSamples, unsigned int aStride)
{
#ifdef FLOATING_POINT_DEBUG
	// This needs to be done in the audio thread as well..
	{
		static thread_local bool once = false;
		if (!once)
		{
			once = true;
			unsigned int u;
			u = _controlfp(0, 0);
			u = u & ~(_EM_INVALID | /*_EM_DENORMAL |*/ _EM_ZERODIVIDE | _EM_OVERFLOW /*| _EM_UNDERFLOW  | _EM_INEXACT*/);
			_controlfp(u, _MCW_EM);
		}
	}
#endif

	lockAudioMutex_internal();

	{
		// setFPUOptimizedRegs does some things that causes all math to consider really tiny values as zero, which
		// helps performance.
		static thread_local bool once = false;
		if (!once)
		{
			once = true;
			if (!(mFlags & NO_FPU_REGISTER_CHANGE))
				setFPUOptimizedRegs();
		}
	}

	time buffertime = (time)aSamples / mSamplerate;
	float globalVolume[2];
	mStreamTime += buffertime;
	mLastClockedTime = 0;

	// Read and update global volume inside mutex
	globalVolume[0] = mGlobalVolume;
	if (mGlobalVolumeFader.mActive)
	{
		mGlobalVolume = mGlobalVolumeFader.get(mStreamTime);
	}
	globalVolume[1] = mGlobalVolume;

	// Process faders. May change scratch size.
	int i;
	for (i = 0; i < (signed)mHighestVoice; i++)
	{
		const auto &currentVoice = mVoice[i];
		if (!currentVoice || (currentVoice->mFlags & AudioSourceInstance::PAUSED))
		{
			continue;
		}

		float volume[2];

		currentVoice->mStreamTime += buffertime;

		// TODO: this is actually unstable, because mStreamTime depends on the relative
		// play speed.
		if (currentVoice->mRelativePlaySpeedFader.mActive > 0)
		{
			float speed = currentVoice->mRelativePlaySpeedFader.get(currentVoice->mStreamTime);
			setVoiceRelativePlaySpeed_internal(i, speed);
			currentVoice->mActiveFader = 1;
		}

		if (currentVoice->mTempoFader.mActive > 0)
		{
			float tempo = currentVoice->mTempoFader.get(currentVoice->mStreamTime);
			// not setVoiceTempo_internal(), which may allocate. Without a stage, the fade doesn't go anywhere
			if (currentVoice->mStretcher)
			{
				currentVoice->mStretcher->setTempo(tempo);
				settleVoiceTimeStretch_internal(currentVoice);
			}
			currentVoice->mActiveFader = 1;
		}

		volume[0] = currentVoice->mOverallVolume;
		if (currentVoice->mVolumeFader.mActive > 0)
		{
			currentVoice->mSetVolume = currentVoice->mVolumeFader.get(currentVoice->mStreamTime);
			currentVoice->mActiveFader = 1;
			updateVoiceVolume_internal(i);
			mActiveVoiceDirty = true;
		}
		volume[1] = currentVoice->mOverallVolume;

		if (currentVoice->mPanFader.mActive > 0)
		{
			float pan = currentVoice->mPanFader.get(currentVoice->mStreamTime);
			setVoicePan_internal(i, pan);
			currentVoice->mActiveFader = 1;
		}

		if (currentVoice->mPauseScheduler.mActive)
		{
			currentVoice->mPauseScheduler.get(currentVoice->mStreamTime);
			if (currentVoice->mPauseScheduler.mActive == -1)
			{
				currentVoice->mPauseScheduler.mActive = 0;
				setVoicePause_internal(i, 1);
				currentVoice->mActiveFader = 1;
			}
		}

		if (currentVoice->mStopScheduler.mActive)
		{
			currentVoice->mStopScheduler.get(currentVoice->mStreamTime);
			if (currentVoice->mStopScheduler.mActive == -1)
			{
				currentVoice->mStopScheduler.mActive = 0;
				stopVoice_internal(i);
			}
		}
	}

	if (mActiveVoiceDirty)
		calcActiveVoices_internal();

	mixBus_internal(mOutputScratch.mData, aSamples, aStride, mScratch.mData, 0, (float)mSamplerate, mChannels, mResampler);

	for (i = 0; i < FILTERS_PER_STREAM; i++)
	{
		if (mFilterInstance[i])
		{
			mFilterInstance[i]->filter(mOutputScratch.mData, aSamples, aStride, mChannels, (float)mSamplerate, mStreamTime);
		}
	}

	// Note: clipping channels*aStride, not channels*aSamples, so we're possibly clipping some unused data.
	// The buffers should be large enough for it, we just may do a few bytes of unneccessary work.
	mMixer->clip_samples(mOutputScratch.mData, mOutputScratch.mData, aStride, mChannels, globalVolume[0], globalVolume[1], mPostClipScaler, mFlags & CLIP_ROUNDOFF);

	if (mFlags & ENABLE_VISUALIZATION)
	{
		for (i = 0; i < MAX_CHANNELS; i++)
		{
			mVisualizationChannelVolume[i] = 0;
		}
		if (aSamples > 255)
		{
			for (i = 0; i < 256; i++)
			{
				int j;
				mVisualizationWaveData[i] = 0;
				for (j = 0; j < (signed)mChannels; j++)
				{
					float sample = mOutputScratch.mData[i + j * aStride];
					float absvol = (float)std::fabs(sample);
					if (mVisualizationChannelVolume[j] < absvol)
						mVisualizationChannelVolume[j] = absvol;
					mVisualizationWaveData[i] += sample;
				}
			}
		}
		else
		{
			// Very unlikely failsafe branch
			for (i = 0; i < 256; i++)
			{
				int j;
				mVisualizationWaveData[i] = 0;
				for (j = 0; j < (signed)mChannels; j++)
				{
					float sample = mOutputScratch.mData[(i % aSamples) + j * aStride];
					float absvol = (float)std::fabs(sample);
					if (mVisualizationChannelVolume[j] < absvol)
						mVisualizationChannelVolume[j] = absvol;
					mVisualizationWaveData[i] += sample;
				}
			}
		}
	}

	// only publish what this mix has changed, because there can be a lot more voices than active ones
	for (i = 0; i < (signed)mHighestVoice; i++)
	{
		AudioSourceInstance *voice = mVoice[i];
		if (!voice)
			continue;
		if (voice->mActiveFader)
		{
			publishVoice_internal(i);
			voice->mActiveFader = 0;
		}
		else if (!(voice->mFlags & AudioSourceInstance::PAUSED))
		{
			mVoiceState[i].mStreamTime.store(voice->mStreamTime, std::memory_order_release);
		}
	}
	for (unsigned int voiceIdx = 0; voiceIdx < mActiveVoiceCount + mSilentVoiceCount; voiceIdx++)
	{
		if (mVoice[mActiveVoice[voiceIdx]])
			publishVoice_internal(mActiveVoice[voiceIdx]);
	}

	unlockAudioMutex_internal();
}

void Soloud::mix(void *aBuffer, unsigned int aSamples, SAMPLE_FORMAT aFormat)
{
#ifdef __EMSCRIPTEN__
	mInAudioCallback = true;
#endif
	// the scratch buffers are sized for mScratchSize samples, so anything larger is mixed in pieces
	while (aSamples > 0)
	{
		unsigned int samples = aSamples < mScratchSize ? aSamples : mScratchSize;
		unsigned int stride = (samples + CPU_ALIGNMENT_MASK()) & ~CPU_ALIGNMENT_MASK();
		mix_internal(samples, stride);

		mMixer->interlace_samples(aBuffer, mOutputScratch.mData, samples, stride, mChannels, aFormat);
		aBuffer = static_cast<unsigned char *>(aBuffer) + (size_t)samples * mChannels * sampleSize(aFormat);
		aSamples -= samples;
	}
#ifdef __EMSCRIPTEN__
	mInAudioCallback = false;
#endif
}

void Soloud::mixPlanar(void *const *aBuffers, unsigned int aSamples, SAMPLE_FORMAT aFormat)
{
#ifdef __EMSCRIPTEN__
	mInAudioCallback = true;
#endif
	// as in mix()
	void *buffers[MAX_CHANNELS];
	for (unsigned int i = 0; i < mChannels; i++)
		buffers[i] = aBuffers[i];
	while (aSamples > 0)
	{
		unsigned int samples = aSamples < mScratchSize ? aSamples : mScratchSize;
		unsigned int stride = (samples + CPU_ALIGNMENT_MASK()) & ~CPU_ALIGNMENT_MASK();
		mix_internal(samples, stride);

		Mixer::convert_samples(buffers, mOutputScratch.mData, samples, stride, mChannels, aFormat);
		for (unsigned int i = 0; i < mChannels; i++)
			buffers[i] = static_cast<unsigned char *>(buffers[i]) + (size_t)samples * sampleSize(aFormat);
		aSamples -= samples;
	}
#ifdef __EMSCRIPTEN__
	mInAudioCallback = false;
#endif
}

void Soloud::lockAudioMutex_internal()
{
	if (mAudioThreadMutex)
	{
		Thread::lockMutex(mAudioThreadMutex);
	}
	SOLOUD_ASSERT(!mInsideAudioThreadMutex);
	mInsideAudioThreadMutex = true;
}

void Soloud::unlockAudioMutex_internal()
{
#ifdef __EMSCRIPTEN__
	// Grab deferred deletes while we still hold the lock, but only if we're
	// not in the audio callback (where free() is broken on Emscripten).
	int deleteCount = 0;
	AudioSourceInstance *toDelete[VOICE_COUNT];
	if (!mInAudioCallback && mDeferredDeleteCount > 0)
	{
		deleteCount = mDeferredDeleteCount;
		for (int i = 0; i < deleteCount; i++)
			toDelete[i] = mDeferredDeletes[i];
		mDeferredDeleteCount = 0;
	}
#endif

	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mInsideAudioThreadMutex = false;
	if (mAudioThreadMutex)
	{
		Thread::unlockMutex(mAudioThreadMutex);
	}

#ifdef __EMSCRIPTEN__
	for (int i = 0; i < deleteCount; i++)
		delete toDelete[i];
#endif
}

}; // namespace SoLoud
