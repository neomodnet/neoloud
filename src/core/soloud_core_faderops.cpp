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

#include "soloud_audiosource.h"
#include "soloud_internal.h"
#include "soloud_timestretch.h"

#include <cmath>

// Core operations related to faders (not including filters)

namespace SoLoud
{
void Soloud::schedulePause(handle aVoiceHandle, time aTime)
{
	if (aTime <= 0)
	{
		setPause(aVoiceHandle, 1);
		return;
	}
	FOR_ALL_VOICES_PRE
	mVoice[ch]->mPauseScheduler.set(1, 0, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

void Soloud::scheduleStop(handle aVoiceHandle, time aTime)
{
	if (aTime <= 0)
	{
		stop(aVoiceHandle);
		return;
	}
	FOR_ALL_VOICES_PRE
	mVoice[ch]->mStopScheduler.set(1, 0, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

void Soloud::fadeVolume(handle aVoiceHandle, float aTo, time aTime)
{
	if (aTime <= 0)
	{
		setVolume(aVoiceHandle, aTo);
		return;
	}

	FOR_ALL_VOICES_PRE
	// not from the getter, which lags behind a mix in progress
	float from = mVoice[ch]->mSetVolume;
	mVoice[ch]->mVolumeFader.set(from, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

void Soloud::fadePan(handle aVoiceHandle, float aTo, time aTime)
{
	if (aTime <= 0)
	{
		setPan(aVoiceHandle, aTo);
		return;
	}

	FOR_ALL_VOICES_PRE
	float from = mVoice[ch]->mPan;
	mVoice[ch]->mPanFader.set(from, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

void Soloud::fadeRelativePlaySpeed(handle aVoiceHandle, float aTo, time aTime)
{
	if (aTime <= 0)
	{
		setRelativePlaySpeed(aVoiceHandle, aTo);
		return;
	}

	FOR_ALL_VOICES_PRE
	float from = mVoice[ch]->mSetRelativePlaySpeed;
	mVoice[ch]->mRelativePlaySpeedFader.set(from, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

result Soloud::fadeTempo(handle aVoiceHandle, float aTo, time aTime)
{
	if (aTime <= 0 || aTo <= 0)
		return setTempo(aVoiceHandle, aTo);

	if (prepareTimeStretch_internal(aVoiceHandle, aTo, aTo, 0.0f) != SO_NO_ERROR)
		return OUT_OF_MEMORY;
	result res = SO_NO_ERROR;
	FOR_ALL_VOICES_PRE
	const TimeStretcher *stretcher = mVoice[ch]->mStretcher.get();
	float from = stretcher ? (float)stretcher->getTempo() : 1.0f;
	// engaged here, because the audio thread's steps of the fade don't allocate anything
	if (aTo != from && engageVoiceTimeStretch_internal(mVoice[ch], aTo, aTo, stretcher ? stretcher->getPitch() : 1.0f) != SO_NO_ERROR)
		res = OUT_OF_MEMORY;
	else
		mVoice[ch]->mTempoFader.set(from, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
	return res;
}

void Soloud::fadeGlobalVolume(float aTo, time aTime)
{
	lockAudioMutex_internal();
	float from = getGlobalVolume();
	if (aTime <= 0 || aTo == from)
	{
		unlockAudioMutex_internal();
		setGlobalVolume(aTo);
		return;
	}
	mGlobalVolumeFader.set(from, aTo, aTime, mStreamTime);
	unlockAudioMutex_internal();
}

void Soloud::oscillateVolume(handle aVoiceHandle, float aFrom, float aTo, time aTime)
{
	if (aTime <= 0 || aTo == aFrom)
	{
		setVolume(aVoiceHandle, aTo);
		return;
	}

	FOR_ALL_VOICES_PRE
	mVoice[ch]->mVolumeFader.setLFO(aFrom, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

void Soloud::oscillatePan(handle aVoiceHandle, float aFrom, float aTo, time aTime)
{
	if (aTime <= 0 || aTo == aFrom)
	{
		setPan(aVoiceHandle, aTo);
		return;
	}

	FOR_ALL_VOICES_PRE
	mVoice[ch]->mPanFader.setLFO(aFrom, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

result Soloud::oscillateTempo(handle aVoiceHandle, float aFrom, float aTo, time aTime)
{
	if (aTime <= 0 || aTo == aFrom || aFrom <= 0 || aTo <= 0)
		return setTempo(aVoiceHandle, aTo);

	// the oscillator always goes up from aFrom, see Fader::setLFO
	const float highest = aFrom + std::abs(aTo - aFrom);
	if (prepareTimeStretch_internal(aVoiceHandle, aFrom, highest, 0.0f) != SO_NO_ERROR)
		return OUT_OF_MEMORY;
	result res = SO_NO_ERROR;
	FOR_ALL_VOICES_PRE
	const TimeStretcher *stretcher = mVoice[ch]->mStretcher.get();
	if (engageVoiceTimeStretch_internal(mVoice[ch], aFrom, highest, stretcher ? stretcher->getPitch() : 1.0f) != SO_NO_ERROR)
		res = OUT_OF_MEMORY;
	else
		mVoice[ch]->mTempoFader.setLFO(aFrom, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
	return res;
}

void Soloud::oscillateRelativePlaySpeed(handle aVoiceHandle, float aFrom, float aTo, time aTime)
{
	if (aTime <= 0 || aTo == aFrom)
	{
		setRelativePlaySpeed(aVoiceHandle, aTo);
		return;
	}

	FOR_ALL_VOICES_PRE
	mVoice[ch]->mRelativePlaySpeedFader.setLFO(aFrom, aTo, aTime, mVoice[ch]->mStreamTime);
	FOR_ALL_VOICES_POST
}

void Soloud::oscillateGlobalVolume(float aFrom, float aTo, time aTime)
{
	if (aTime <= 0 || aTo == aFrom)
	{
		setGlobalVolume(aTo);
		return;
	}
	lockAudioMutex_internal();
	mGlobalVolumeFader.setLFO(aFrom, aTo, aTime, mStreamTime);
	unlockAudioMutex_internal();
}
} // namespace SoLoud
