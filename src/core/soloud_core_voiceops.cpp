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
#include "soloud_timestretch.h"

#include <cmath>
#include <memory>
#include <new>
#include <utility>

// Direct voice operations (no mutexes - called from other functions)

namespace SoLoud
{
void Soloud::publishVoice_internal(unsigned int aVoice)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	VoiceState &state = mVoiceState[aVoice];
	const AudioSourceInstance *voice = mVoice[aVoice];
	if (voice)
	{
		state.mFlags.store(voice->mFlags, std::memory_order_release);
		state.mLoopCount.store(voice->mLoopCount, std::memory_order_release);
		state.mAudioSourceID.store(voice->mAudioSourceID, std::memory_order_release);
		state.mBusHandle.store(voice->mBusHandle, std::memory_order_release);
		state.mPan.store(voice->mPan, std::memory_order_release);
		state.mSetVolume.store(voice->mSetVolume, std::memory_order_release);
		state.mOverallVolume.store(voice->mOverallVolume, std::memory_order_release);
		state.mBaseSamplerate.store(voice->mBaseSamplerate, std::memory_order_release);
		state.mSetRelativePlaySpeed.store(voice->mSetRelativePlaySpeed, std::memory_order_release);
		state.mTempo.store(voice->mStretcher ? (float)voice->mStretcher->getTempo() : 1.0f, std::memory_order_release);
		state.mPitchShift.store(voice->mStretcher ? voice->mStretcher->getPitch() : 1.0f, std::memory_order_release);
		state.mStreamTime.store(voice->mStreamTime, std::memory_order_release);
		state.mStreamPosition.store(voice->mStreamPosition, std::memory_order_release);
		state.mLoopPoint.store(voice->mLoopPoint, std::memory_order_release);
	}
	// last, so whoever sees the handle also sees its state
	state.mHandle.store(getHandleFromVoice_internal(aVoice), std::memory_order_release);
}

result Soloud::setVoiceRelativePlaySpeed_internal(unsigned int aVoice, float aSpeed)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	if (aSpeed <= 0.0f)
	{
		return INVALID_PARAMETER;
	}

	mVoice[aVoice]->mSetRelativePlaySpeed = aSpeed;
	updateVoiceRelativePlaySpeed_internal(aVoice);

	return 0;
}

result Soloud::setVoiceTempo_internal(unsigned int aVoice, float aTempo)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	if (aTempo <= 0.0f)
	{
		return INVALID_PARAMETER;
	}

	AudioSourceInstance *voice = mVoice[aVoice];
	if (!voice->mStretcher && aTempo == 1.0f)
		return SO_NO_ERROR;
	if (engageVoiceTimeStretch_internal(voice, aTempo) != SO_NO_ERROR)
		return OUT_OF_MEMORY;
	voice->mStretcher->setTempo(aTempo);
	settleVoiceTimeStretch_internal(voice);
	return SO_NO_ERROR;
}

result Soloud::setVoicePitchShift_internal(unsigned int aVoice, float aFactor)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	if (aFactor <= 0.0f)
	{
		return INVALID_PARAMETER;
	}

	AudioSourceInstance *voice = mVoice[aVoice];
	if (!voice->mStretcher && aFactor == 1.0f)
		return SO_NO_ERROR;
	if (engageVoiceTimeStretch_internal(voice) != SO_NO_ERROR)
		return OUT_OF_MEMORY;
	voice->mStretcher->setPitch(aFactor);
	settleVoiceTimeStretch_internal(voice);
	return SO_NO_ERROR;
}

result Soloud::engageVoiceTimeStretch_internal(AudioSourceInstance *voice, float aTempo)
{
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	if (voice->mStretcher)
		return voice->mStretcher->reserve(aTempo) ? SO_NO_ERROR : OUT_OF_MEMORY;

	std::unique_ptr<TimeStretcher> stretcher(new (std::nothrow) TimeStretcher(voice->mChannels, voice->mBaseSamplerate));
	if (!stretcher || !stretcher->init() || !stretcher->reserve(aTempo))
		return OUT_OF_MEMORY;
	voice->mStretcher = std::move(stretcher);
	return SO_NO_ERROR;
}

void Soloud::settleVoiceTimeStretch_internal(AudioSourceInstance *voice)
{
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	bool unity = voice->mStretcher->getTempo() == 1.0 && voice->mStretcher->getPitch() == 1.0f;
	if (!unity && !voice->mStretcher->enginePending())
		return;
	// the source audio the stage holds in flight can't be handed back, so the source is seeked back to the play position; a source that
	// can't seek backwards keeps its stage as it is, which is transparent at unity. a stage that hasn't primed yet holds nothing
	if (voice->mStretcher->isPrimed())
	{
		time playPosition = voice->mStreamPosition;
		voice->mStreamPosition = voice->getReadCursor(0) / voice->mBaseSamplerate;
		if (voice->seek(playPosition, mScratch.mData, mScratchSize) != SO_NO_ERROR)
		{
			voice->mStreamPosition = playPosition;
			return;
		}
		voice->clearResampleBuffer(true);
		voice->mStretcher->invalidate();
	}
	if (unity)
		voice->mStretcher.reset();
}

void Soloud::setVoicePause_internal(unsigned int aVoice, int aPause)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mActiveVoiceDirty = true;
	if (mVoice[aVoice])
	{
		mVoice[aVoice]->mPauseScheduler.mActive = 0;

		if (aPause)
		{
			mVoice[aVoice]->mFlags |= AudioSourceInstance::PAUSED;
		}
		else
		{
			mVoice[aVoice]->mFlags &= ~AudioSourceInstance::PAUSED;
		}
	}
}

void Soloud::setVoicePan_internal(unsigned int aVoice, float aPan)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mVoice[aVoice]->mPan = aPan;
	float l = (float)cos((aPan + 1) * M_PI / 4);
	float r = (float)sin((aPan + 1) * M_PI / 4);
	mVoice[aVoice]->mChannelVolume[0] = l;
	mVoice[aVoice]->mChannelVolume[1] = r;
	if (mVoice[aVoice]->mChannels == 4)
	{
		mVoice[aVoice]->mChannelVolume[2] = l;
		mVoice[aVoice]->mChannelVolume[3] = r;
	}
	if (mVoice[aVoice]->mChannels == 6)
	{
		mVoice[aVoice]->mChannelVolume[2] = 1.0f / (float)std::sqrt(2.0f);
		mVoice[aVoice]->mChannelVolume[3] = 1;
		mVoice[aVoice]->mChannelVolume[4] = l;
		mVoice[aVoice]->mChannelVolume[5] = r;
	}
	if (mVoice[aVoice]->mChannels == 8)
	{
		mVoice[aVoice]->mChannelVolume[2] = 1.0f / (float)std::sqrt(2.0f);
		mVoice[aVoice]->mChannelVolume[3] = 1;
		mVoice[aVoice]->mChannelVolume[4] = l;
		mVoice[aVoice]->mChannelVolume[5] = r;
		mVoice[aVoice]->mChannelVolume[6] = l;
		mVoice[aVoice]->mChannelVolume[7] = r;
	}
}

void Soloud::setVoiceVolume_internal(unsigned int aVoice, float aVolume)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mActiveVoiceDirty = true;
	mVoice[aVoice]->mSetVolume = aVolume;
	updateVoiceVolume_internal(aVoice);
}

void Soloud::stopVoice_internal(unsigned int aVoice)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mActiveVoiceDirty = true;
	if (mVoice[aVoice])
	{
		// Delete via temporary variable to avoid recursion
		AudioSourceInstance *v = mVoice[aVoice];
		mVoice[aVoice] = nullptr;

#ifdef __EMSCRIPTEN__
		// On Emscripten, the audio callback runs on an AudioWorklet thread which
		// is not a proper pthread. Calling free() from it crashes because dlmalloc's
		// internal mutex goes through emscripten_futex_wait, which doesn't work on
		// non-pthread threads. Defer deletion to the next main-thread unlock.
		if (mInAudioCallback)
		{
			SOLOUD_ASSERT(mDeferredDeleteCount < VOICE_COUNT);
			mDeferredDeletes[mDeferredDeleteCount++] = v;
		}
		else
#endif
		{
			delete v;
		}
		// only now, so a handle that reads as invalid means the instance is gone
		publishVoice_internal(aVoice);
	}
}

void Soloud::updateVoiceRelativePlaySpeed_internal(unsigned int aVoice)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mVoice[aVoice]->mOverallRelativePlaySpeed = m3dData[aVoice].mDopplerValue * mVoice[aVoice]->mSetRelativePlaySpeed;
	mVoice[aVoice]->mSamplerate = mVoice[aVoice]->mBaseSamplerate * mVoice[aVoice]->mOverallRelativePlaySpeed;
}

void Soloud::updateVoiceVolume_internal(unsigned int aVoice)
{
	SOLOUD_ASSERT(aVoice < VOICE_COUNT);
	SOLOUD_ASSERT(mInsideAudioThreadMutex);
	mVoice[aVoice]->mOverallVolume = mVoice[aVoice]->mSetVolume * m3dData[aVoice].m3dVolume;
	if (mVoice[aVoice]->mFlags & AudioSourceInstance::PAUSED)
	{
		int i;
		for (i = 0; i < MAX_CHANNELS; i++)
		{
			mVoice[aVoice]->mCurrentChannelVolume[i] = mVoice[aVoice]->mChannelVolume[i] * mVoice[aVoice]->mOverallVolume;
		}
	}
}
} // namespace SoLoud
