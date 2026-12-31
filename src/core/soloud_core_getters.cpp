/*
SoLoud audio engine
Copyright (c) 2013-2015 Jari Komppa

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

#include "soloud.h"
#include "soloud_audiosource.h"
#include "soloud_internal.h"

#include <algorithm>

// Getters - return information about SoLoud state

namespace SoLoud
{
unsigned int Soloud::getVersion() const
{
	return SOLOUD_VERSION;
}

float Soloud::getPostClipScaler() const
{
	return mPostClipScaler;
}

unsigned int Soloud::getMainResampler() const
{
	return mResampler;
}

float Soloud::getGlobalVolume() const
{
	return mGlobalVolume;
}

handle Soloud::getHandleFromVoice_internal(unsigned int aVoice) const
{
	if (mVoice[aVoice] == nullptr)
		return 0;
	return (aVoice + 1) | (mVoice[aVoice]->mPlayIndex << 12);
}

int Soloud::getVoiceFromHandle_internal(handle aVoiceHandle) const
{
	// If this is a voice group handle, pick the first handle from the group
	int ret = -1;
	handle *h = voiceGroupHandleToArray_internal(aVoiceHandle);
	if (h != nullptr)
		aVoiceHandle = *h;

	if (aVoiceHandle == 0)
	{
		return ret;
	}

	int ch = (aVoiceHandle & 0xfff) - 1;
	if (ch < 0 || ch >= VOICE_COUNT)
		return ret;
	const AudioSourceInstance *voice = mVoice[ch];

	if (!voice)
	{
		return ret;
	}

	unsigned int idx = aVoiceHandle >> 12;
	if ((voice->mPlayIndex & 0xfffff) == idx)
	{
		ret = ch;
	}
	return ret;
}

unsigned int Soloud::getMaxActiveVoiceCount() const
{
	return mMaxActiveVoices;
}

unsigned int Soloud::getActiveVoiceCount()
{
	// what calcActiveVoices_internal would pick
	unsigned int c = 0;
	for (unsigned int i = 0; i < mHighestVoice; i++)
	{
		if (!mVoiceState[i].mHandle)
			continue;
		unsigned int flags = mVoiceState[i].mFlags;
		if (!(flags & AudioSourceInstance::PAUSED) && (!(flags & AudioSourceInstance::INAUDIBLE) || (flags & AudioSourceInstance::INAUDIBLE_TICK)))
			c++;
	}
	return std::min<unsigned int>(c, mMaxActiveVoices);
}

unsigned int Soloud::getVoiceCount()
{
	int i;
	int c = 0;
	for (i = 0; i < (signed)mHighestVoice; i++)
	{
		if (mVoiceState[i].mHandle)
		{
			c++;
		}
	}
	return c;
}

template <typename T>
T Soloud::readVoiceState_internal(handle aVoiceHandle, std::atomic<T> VoiceState::*aMember, T aDefault)
{
	// If this is a voice group handle, pick the first handle from the group
	if ((aVoiceHandle & 0xfffff000) == 0xfffff000)
	{
		lockAudioMutex_internal();
		const handle *h = voiceGroupHandleToArray_internal(aVoiceHandle);
		aVoiceHandle = h ? *h : 0;
		unlockAudioMutex_internal();
	}

	unsigned int ch = (aVoiceHandle & 0xfff) - 1;
	if (ch >= VOICE_COUNT)
		return aDefault;

	const VoiceState &state = mVoiceState[ch];
	if (state.mHandle.load(std::memory_order_acquire) != aVoiceHandle)
		return aDefault;
	T v = (state.*aMember).load(std::memory_order_acquire);
	// the slot may have gone to another voice in between
	return state.mHandle.load(std::memory_order_acquire) == aVoiceHandle ? v : aDefault;
}

bool Soloud::isValidVoiceHandle(handle aVoiceHandle)
{
	// voice groups are not valid voice handles
	if ((aVoiceHandle & 0xfffff000) == 0xfffff000)
		return false;

	unsigned int ch = (aVoiceHandle & 0xfff) - 1;
	return ch < VOICE_COUNT && mVoiceState[ch].mHandle.load(std::memory_order_acquire) == aVoiceHandle;
}

time Soloud::getLoopPoint(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mLoopPoint, 0.0);
}

bool Soloud::getLooping(handle aVoiceHandle)
{
	return (readVoiceState_internal(aVoiceHandle, &VoiceState::mFlags, 0u) & AudioSourceInstance::LOOPING) != 0;
}

bool Soloud::getAutoStop(handle aVoiceHandle)
{
	const unsigned int disabled = AudioSourceInstance::DISABLE_AUTOSTOP;
	return (readVoiceState_internal(aVoiceHandle, &VoiceState::mFlags, disabled) & disabled) == 0;
}

float Soloud::getInfo(handle aVoiceHandle, unsigned int mInfoKey)
{
	lockAudioMutex_internal();
	int ch = getVoiceFromHandle_internal(aVoiceHandle);
	if (ch == -1)
	{
		unlockAudioMutex_internal();
		return 0;
	}
	float v = mVoice[ch]->getInfo(mInfoKey);
	unlockAudioMutex_internal();
	return v;
}

float Soloud::getVolume(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mSetVolume, 0.0f);
}

float Soloud::getOverallVolume(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mOverallVolume, 0.0f);
}

float Soloud::getPan(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mPan, 0.0f);
}

time Soloud::getStreamTime(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mStreamTime, 0.0);
}

time Soloud::getStreamPosition(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mStreamPosition, 0.0);
}

float Soloud::getRelativePlaySpeed(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mSetRelativePlaySpeed, 1.0f);
}

float Soloud::getTempo(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mTempo, 1.0f);
}

float Soloud::getPitchShift(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mPitchShift, 1.0f);
}

float Soloud::getSamplerate(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mBaseSamplerate, 0.0f);
}

bool Soloud::getPause(handle aVoiceHandle)
{
	return (readVoiceState_internal(aVoiceHandle, &VoiceState::mFlags, 0u) & AudioSourceInstance::PAUSED) != 0;
}

bool Soloud::getProtectVoice(handle aVoiceHandle)
{
	return (readVoiceState_internal(aVoiceHandle, &VoiceState::mFlags, 0u) & AudioSourceInstance::PROTECTED) != 0;
}

int Soloud::findFreeVoice_internal()
{
	// (slowly) drag the highest active voice index down
	if (mHighestVoice > 0 && mVoice[mHighestVoice - 1] == nullptr)
		mHighestVoice--;

	unsigned int lowest_play_index_value = 0xffffffff;
	int lowest_play_index = -1;

	int i = -1;
	for (const AudioSourceInstance *instance : mVoice)
	{
		i++;
		if (!instance)
		{
			if (i + 1 > (signed)mHighestVoice)
			{
				mHighestVoice = i + 1;
			}
			return i;
		}
		if (((instance->mFlags & AudioSourceInstance::PROTECTED) == 0) && instance->mPlayIndex < lowest_play_index_value)
		{
			lowest_play_index_value = instance->mPlayIndex;
			lowest_play_index = i;
		}
	}
	if (lowest_play_index >= 0)
		stopVoice_internal(lowest_play_index);
	return lowest_play_index;
}

unsigned int Soloud::getLoopCount(handle aVoiceHandle)
{
	return readVoiceState_internal(aVoiceHandle, &VoiceState::mLoopCount, 0u);
}

// Returns current backend ID
unsigned int Soloud::getBackendId()
{
	return mBackendID;
}

// Returns current backend string
const char *Soloud::getBackendString()
{
	return mBackendString;
}

// Returns current backend channel count (1 mono, 2 stereo, etc)
unsigned int Soloud::getBackendChannels()
{
	return mChannels;
}

// Returns current backend sample rate
unsigned int Soloud::getBackendSamplerate()
{
	return mSamplerate;
}

// Returns current backend buffer size
unsigned int Soloud::getBackendBufferSize()
{
	return mBufferSize;
}

result Soloud::enumerateDevices(DeviceInfo **ppDevices, unsigned int *pDeviceCount, unsigned int aBackend)
{
	if (!ppDevices || !pDeviceCount)
		return INVALID_PARAMETER;

	*ppDevices = nullptr;
	*pDeviceCount = 0;

	// backends that aren't active enumerate through a temporary context of their own
	enumerateDevicesFunc enumerate = nullptr;
	if (aBackend == Soloud::AUTO || aBackend == mBackendID)
		enumerate = mEnumerateDevicesFunc;
	else if (aBackend == Soloud::MINIAUDIO)
		enumerate = miniaudio_enumerate_devices;
#if defined(WITH_SDL3)
	else if (aBackend == Soloud::SDL3)
		enumerate = sdl3_enumerate_devices;
#endif
#if defined(WITH_ASIO)
	else if (aBackend == Soloud::ASIO)
		enumerate = asio_enumerate_devices;
#endif

	if (!enumerate)
		return NOT_IMPLEMENTED;

	// free previous device list
	delete[] mDeviceList;
	mDeviceList = nullptr;
	mDeviceCount = 0;

	// enumerate devices (backend will populate mDeviceList and mDeviceCount)
	result enumResult = enumerate(this);
	if (enumResult != SO_NO_ERROR)
		return enumResult;

	*ppDevices = mDeviceList;
	*pDeviceCount = mDeviceCount;
	return SO_NO_ERROR;
}

result Soloud::getCurrentDevice(DeviceInfo *pDeviceInfo)
{
	if (!pDeviceInfo)
		return INVALID_PARAMETER;

	if (!mGetCurrentDeviceFunc)
		return NOT_IMPLEMENTED;

	return mGetCurrentDeviceFunc(this, pDeviceInfo);
}

result Soloud::getDeviceLatency(unsigned int *pLatencyFrames, unsigned int *pCallbackFrames)
{
	if (!pLatencyFrames)
		return INVALID_PARAMETER;

	if (!mGetDeviceLatencyFunc)
		return NOT_IMPLEMENTED;

	unsigned int unused = 0;
	return mGetDeviceLatencyFunc(this, pLatencyFrames, pCallbackFrames ? pCallbackFrames : &unused);
}

result Soloud::getBufferSizeLimits(unsigned int *pMinSize, unsigned int *pMaxSize, unsigned int *pPreferredSize, int *pGranularity)
{
	if (!pMinSize || !pMaxSize || !pPreferredSize || !pGranularity)
		return INVALID_PARAMETER;

	if (!mGetBufferSizeLimitsFunc)
		return NOT_IMPLEMENTED;

	return mGetBufferSizeLimitsFunc(this, pMinSize, pMaxSize, pPreferredSize, pGranularity);
}

bool Soloud::isDeviceLost()
{
	if (!mIsDeviceLostFunc)
		return false;

	return mIsDeviceLostFunc(this);
}

// Get speaker position in 3d space
result Soloud::getSpeakerPosition(unsigned int aChannel, float &aX, float &aY, float &aZ)
{
	if (aChannel >= mChannels)
		return INVALID_PARAMETER;
	aX = m3dSpeakerPosition[3 * aChannel + 0];
	aY = m3dSpeakerPosition[3 * aChannel + 1];
	aZ = m3dSpeakerPosition[3 * aChannel + 2];
	return SO_NO_ERROR;
}
} // namespace SoLoud
