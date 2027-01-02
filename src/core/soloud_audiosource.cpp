/*
SoLoud audio engine
Copyright (c) 2013-2014 Jari Komppa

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
#include "soloud.h"
#include "soloud_timestretch.h"

#include <climits>
#include <string.h>

namespace SoLoud
{

AudioSourceInstance3dData::AudioSourceInstance3dData()
    : m3dPosition(),
      m3dVelocity(),
      m3dMinDistance(0.0f),
      m3dMaxDistance(1000000.0f),
      m3dAttenuationRolloff(1),
      m3dAttenuationModel(0),
      m3dDopplerFactor(1.0),
      mCollider(nullptr),
      mAttenuator(nullptr),
      mColliderData(0),
      mDopplerValue(0),
      m3dVolume(0),
      mChannelVolume(),
      mFlags(0),
      mHandle(0)
{
}

void AudioSourceInstance3dData::init(AudioSource &aSource)
{
	m3dAttenuationModel = aSource.m3dAttenuationModel;
	m3dAttenuationRolloff = aSource.m3dAttenuationRolloff;
	m3dDopplerFactor = aSource.m3dDopplerFactor;
	m3dMaxDistance = aSource.m3dMaxDistance;
	m3dMinDistance = aSource.m3dMinDistance;
	mCollider = aSource.mCollider;
	mColliderData = aSource.mColliderData;
	mAttenuator = aSource.mAttenuator;
	m3dVolume = 1.0f;
	mDopplerValue = 1.0f;
}

// NOLINTNEXTLINE(cppcoreguidelines-pro-type-member-init)
AudioSourceInstance::AudioSourceInstance()
    : mPlayIndex(0),
      mLoopCount(0),
      mFlags(0),
      mPan(0),
      mSetVolume(1.0f),
      mOverallVolume(0),
      mBaseSamplerate(44100.0f),
      mSamplerate(44100.0f),
      mChannels(1),
      mSetRelativePlaySpeed(1.0f),
      mOverallRelativePlaySpeed(1),
      mStreamTime(0.0f),
      mStreamPosition(0.0f),
      mActiveFader(0),
      mCurrentChannelVolume(),
      mAudioSourceID(0),
      mBusHandle(UINT_MAX),
      mFilter(),
      mOutOfMemory(false),
      mDelaySamples(0),
      mLoopPoint(0),
      mResampleBufferFill(RESAMPLE_HISTORY),
      mResampleBufferPos(RESAMPLE_HISTORY),
      mPreciseSrcPosition(0.0),
      mLoopWrapPending(false),
      mLoopWrapIndex(0),
      mLoopWrapFrame(0.0)
{
	// Default all volumes to 1.0 so sound behind N mix busses isn't super quiet.
	mChannelVolume.fill(1.f);
}

AudioSourceInstance::~AudioSourceInstance()
{
	for (int i = 0; i < FILTERS_PER_STREAM; i++)
	{
		delete mFilter[i];
	}
}

result AudioSourceInstance::init(AudioSource &aSource, int aPlayIndex)
{
	if (mOutOfMemory)
		return OUT_OF_MEMORY;

	mPlayIndex = aPlayIndex;
	mBaseSamplerate = aSource.mBaseSamplerate;
	mSamplerate = mBaseSamplerate;
	mChannels = aSource.mChannels;
	mStreamTime = 0.0f;
	mStreamPosition = 0.0f;
	mLoopPoint = aSource.mLoopPoint;

	// Grow the resample buffer to cover this source's channel count (only heap-allocates for >INLINE_CHANNELS channels)
	if (mResampleBuffer.ensureCapacity(mChannels * RESAMPLE_BUFFER_SIZE) != SO_NO_ERROR)
		return OUT_OF_MEMORY;
	clearResampleBuffer();

	if (aSource.mFlags & AudioSource::SHOULD_LOOP)
	{
		mFlags |= AudioSourceInstance::LOOPING;
	}
	if (aSource.mFlags & AudioSource::PROCESS_3D)
	{
		mFlags |= AudioSourceInstance::PROCESS_3D;
	}
	if (aSource.mFlags & AudioSource::LISTENER_RELATIVE)
	{
		mFlags |= AudioSourceInstance::LISTENER_RELATIVE;
	}
	if (aSource.mFlags & AudioSource::INAUDIBLE_KILL)
	{
		mFlags |= AudioSourceInstance::INAUDIBLE_KILL;
	}
	if (aSource.mFlags & AudioSource::INAUDIBLE_TICK)
	{
		mFlags |= AudioSourceInstance::INAUDIBLE_TICK;
	}
	if (aSource.mFlags & AudioSource::DISABLE_AUTOSTOP)
	{
		mFlags |= AudioSourceInstance::DISABLE_AUTOSTOP;
	}
	return SO_NO_ERROR;
}

result AudioSourceInstance::rewind()
{
	return NOT_IMPLEMENTED;
}

result AudioSourceInstance::seek(double aSeconds, float *mScratch, unsigned int mScratchSize)
{
	// mStreamPosition is where the next frame comes from (the engine points it at the source's read cursor for this call)
	int targetFrame = (int)floor(aSeconds * mBaseSamplerate);
	int samples_to_discard = targetFrame - (int)lround(mStreamPosition * mBaseSamplerate);
	if (samples_to_discard < 0)
	{
		if (rewind() != SO_NO_ERROR)
		{
			// can't do generic seek backwards unless we can rewind.
			return NOT_IMPLEMENTED;
		}
		samples_to_discard = targetFrame;
	}

	while (samples_to_discard)
	{
		int samples = mScratchSize / mChannels;
		if (samples > samples_to_discard)
			samples = samples_to_discard;
		getAudio(mScratch, samples, samples);
		samples_to_discard -= samples;
	}
	mStreamPosition = targetFrame / mBaseSamplerate;
	return SO_NO_ERROR;
}

AudioSource::AudioSource()
    : AudioSourceLink(),
      mFlags(0),
      mBaseSamplerate(44100),
      mVolume(1),
      mChannels(1),
      mAudioSourceID(0),
      m3dMinDistance(1),
      m3dMaxDistance(1000000.0f),
      m3dAttenuationRolloff(1.0f),
      m3dAttenuationModel(NO_ATTENUATION),
      m3dDopplerFactor(1.0f),
      mFilter(),
      mSoloud(nullptr),
      mCollider(nullptr),
      mAttenuator(nullptr),
      mColliderData(0),
      mLoopPoint(0)
{
}

AudioSource::~AudioSource()
{
	setSoloud_internal(nullptr);
}

void AudioSource::setVolume(float aVolume)
{
	mVolume = aVolume;
}

void AudioSource::setLoopPoint(time aLoopPoint)
{
	mLoopPoint = aLoopPoint;
}

time AudioSource::getLoopPoint()
{
	return mLoopPoint;
}

unsigned int AudioSource::getChannels() const
{
	return mChannels;
}

float AudioSource::getBaseSamplerate() const
{
	return mBaseSamplerate;
}

void AudioSource::setLooping(bool aLoop)
{
	if (aLoop)
	{
		mFlags |= SHOULD_LOOP;
	}
	else
	{
		mFlags &= ~SHOULD_LOOP;
	}
}

void AudioSource::setSingleInstance(bool aSingleInstance)
{
	if (aSingleInstance)
	{
		mFlags |= SINGLE_INSTANCE;
	}
	else
	{
		mFlags &= ~SINGLE_INSTANCE;
	}
}

void AudioSource::setAutoStop(bool aAutoStop)
{
	if (aAutoStop)
	{
		mFlags &= ~DISABLE_AUTOSTOP;
	}
	else
	{
		mFlags |= DISABLE_AUTOSTOP;
	}
}

result AudioSource::setFilter(unsigned int aFilterId, Filter *aFilter)
{
	if (aFilterId >= FILTERS_PER_STREAM)
		return INVALID_PARAMETER;
	mFilter[aFilterId] = aFilter;
	return SO_NO_ERROR;
}

void AudioSource::stop()
{
	if (mSoloud)
	{
		mSoloud->stopAudioSource(*this);
	}
}

void AudioSource::setSoloud_internal(Soloud *aSoloud)
{
	if (mSoloud)
	{
		stop();
		mSoloud->lockAudioMutex_internal();
		if (mPrev)
			mPrev->mNext = mNext;
		else
			mSoloud->mFirstAudioSource = mNext;
		if (mNext)
			mNext->mPrev = mPrev;
		mSoloud->unlockAudioMutex_internal();
		mSoloud = nullptr;
		// only unique within a Soloud object
		mAudioSourceID = 0;
	}
	if (aSoloud)
	{
		aSoloud->lockAudioMutex_internal();
		// unless another thread started playing this at the same time
		if (mSoloud != aSoloud)
		{
			mSoloud = aSoloud;
			mPrev = nullptr;
			mNext = aSoloud->mFirstAudioSource;
			if (mNext)
				mNext->mPrev = this;
			aSoloud->mFirstAudioSource = this;
		}
		aSoloud->unlockAudioMutex_internal();
	}
}

void AudioSource::set3dMinMaxDistance(float aMinDistance, float aMaxDistance)
{
	m3dMinDistance = aMinDistance;
	m3dMaxDistance = aMaxDistance;
}

void AudioSource::set3dAttenuation(unsigned int aAttenuationModel, float aAttenuationRolloffFactor)
{
	m3dAttenuationModel = aAttenuationModel;
	m3dAttenuationRolloff = aAttenuationRolloffFactor;
}

void AudioSource::set3dDopplerFactor(float aDopplerFactor)
{
	m3dDopplerFactor = aDopplerFactor;
}

void AudioSource::set3dListenerRelative(bool aListenerRelative)
{
	if (aListenerRelative)
	{
		mFlags |= LISTENER_RELATIVE;
	}
	else
	{
		mFlags &= ~LISTENER_RELATIVE;
	}
}

void AudioSource::set3dDistanceDelay(bool aDistanceDelay)
{
	if (aDistanceDelay)
	{
		mFlags |= DISTANCE_DELAY;
	}
	else
	{
		mFlags &= ~DISTANCE_DELAY;
	}
}

void AudioSource::set3dCollider(AudioCollider *aCollider, int aUserData)
{
	mCollider = aCollider;
	mColliderData = aUserData;
}

void AudioSource::set3dAttenuator(AudioAttenuator *aAttenuator)
{
	mAttenuator = aAttenuator;
}

void AudioSource::setInaudibleBehavior(bool aMustTick, bool aKill)
{
	mFlags &= ~(AudioSource::INAUDIBLE_KILL | AudioSource::INAUDIBLE_TICK);
	if (aMustTick)
	{
		mFlags |= AudioSource::INAUDIBLE_TICK;
	}
	if (aKill)
	{
		mFlags |= AudioSource::INAUDIBLE_KILL;
	}
}

float AudioSourceInstance::getInfo(unsigned int /*aInfoKey*/)
{
	return 0;
}

float *AudioSourceInstance::getResampleBuffer(unsigned int ch)
{
	SOLOUD_ASSERT(ch < mChannels && (ch + 1) * RESAMPLE_BUFFER_SIZE <= mResampleBuffer.capacity());
	return mResampleBuffer.get() + ch * RESAMPLE_BUFFER_SIZE;
}

void AudioSourceInstance::clearResampleBuffer(bool aKeepHistory)
{
	for (unsigned int ch = 0; ch < mChannels; ch++)
	{
		float *buffer = getResampleBuffer(ch);
		if (aKeepHistory)
			memmove(buffer, buffer + mResampleBufferPos - RESAMPLE_HISTORY, RESAMPLE_HISTORY * sizeof(float));
		else
			memset(buffer, 0, RESAMPLE_HISTORY * sizeof(float));
		memset(buffer + RESAMPLE_HISTORY, 0, (RESAMPLE_BUFFER_SIZE - RESAMPLE_HISTORY) * sizeof(float));
	}
	mResampleBufferFill = RESAMPLE_HISTORY;
	mResampleBufferPos = RESAMPLE_HISTORY;
	mPreciseSrcPosition = 0.0;
	mLoopWrapPending = false;
}

double AudioSourceInstance::getReadCursor(unsigned int aRead) const
{
	double queueEnd = (double)mResampleBufferFill + aRead;
	if (mStretcher && mStretcher->isPrimed())
	{
		// what's queued is stretched output spanning tempo source frames each, and the stretcher holds more source frames in flight
		if (mLoopWrapPending)
			return mLoopWrapFrame + mStretcher->fedSinceWrap() + aRead;
		return mStreamPosition * mBaseSamplerate + mStretcher->queuedSpan(mResampleBufferFill, mResampleBufferPos + mPreciseSrcPosition, mResampleBufferFill) +
		       mStretcher->inFlightSourceFrames() + aRead;
	}
	if (mLoopWrapPending)
		return mLoopWrapFrame + (queueEnd - mLoopWrapIndex);
	return mStreamPosition * mBaseSamplerate + (queueEnd - mResampleBufferPos - mPreciseSrcPosition);
}

}; // namespace SoLoud
