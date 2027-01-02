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

#include "soloud_bus.h"

#include <cmath>
#include <utility>
#include <new>
#include "soloud_audiosource.h"
#include "soloud_fft.h"
#include "soloud_internal.h"
#include "soloud_mixing_internal.h"

namespace SoLoud
{
BusInstance::BusInstance(Bus *aParent)
{
	mParent = aParent;
	mFlags |= PROTECTED | INAUDIBLE_TICK;
	for (int i = 0; i < MAX_CHANNELS; i++)
		mVisualizationChannelVolume[i] = 0;
	for (int i = 0; i < 256; i++)
		mVisualizationWaveData[i] = 0;
	// the mixer reads at most VoiceScratch::READ_BUFFER_SIZE floats from a voice at a time, which bounds the buffers this is asked to fill from
	// the audio thread. getAudio() grows the scratch if something asks for more, like seek() discarding through it from the main thread.
	if (mScratch.init(mixing::VoiceScratch::size(mixing::VoiceScratch::READ_BUFFER_SIZE / aParent->mChannels, aParent->mChannels)) != SO_NO_ERROR)
		mOutOfMemory = true;
}

unsigned int BusInstance::getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize)
{
	int handle = mParent->mChannelHandle;
	const unsigned int scratchSize = mixing::VoiceScratch::size(aBufferSize, mChannels);
	if (handle == 0 || (mScratch.mFloats < scratchSize && mScratch.init(scratchSize) != SO_NO_ERROR))
	{
		// Avoid reuse of scratch data if this bus hasn't played anything yet (or can't)
		unsigned int i;
		for (i = 0; i < aBufferSize * mChannels; i++)
			aBuffer[i] = 0;
		return aSamplesToRead;
	}

	Soloud *s = mParent->mSoloud;

	s->mixBus_internal(aBuffer, aSamplesToRead, aBufferSize, mScratch.mData, handle, mSamplerate, mChannels, mParent->mResampler);

	int i;
	if (mParent->mFlags & AudioSource::VISUALIZATION_DATA)
	{
		for (i = 0; i < MAX_CHANNELS; i++)
			mVisualizationChannelVolume[i] = 0;

		if (aSamplesToRead > 255)
		{
			for (i = 0; i < 256; i++)
			{
				int j;
				mVisualizationWaveData[i] = 0;
				for (j = 0; j < (signed)mChannels; j++)
				{
					float sample = aBuffer[i + aBufferSize * j];
					float absvol = (float)std::fabs(sample);
					if (absvol > mVisualizationChannelVolume[j])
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
					float sample = aBuffer[(i % aSamplesToRead) + aBufferSize * j];
					float absvol = (float)std::fabs(sample);
					if (absvol > mVisualizationChannelVolume[j])
						mVisualizationChannelVolume[j] = absvol;
					mVisualizationWaveData[i] += sample;
				}
			}
		}
	}
	return aSamplesToRead;
}

bool BusInstance::hasEnded()
{
	// Busses never stop for fear of going under 50mph.
	return 0;
}

BusInstance::~BusInstance()
{
	// already replaced by another instance
	if (mParent->mInstance != this)
		return;

	const handle bus = mParent->mChannelHandle;
	mParent->mInstance = nullptr;
	mParent->mChannelHandle = 0;
	// nothing has been played on it yet (and 0 is what the voices that aren't on any bus have)
	if (bus == 0)
		return;

	Soloud *s = mParent->mSoloud;
	int i;
	for (i = 0; i < (signed)s->mHighestVoice; i++)
	{
		if (s->mVoice[i] && s->mVoice[i]->mBusHandle == bus)
		{
			s->stopVoice_internal(i);
		}
	}
}

Bus::Bus()
{
	mChannelHandle = 0;
	mInstance = nullptr;
	mChannels = 2;
	mResampler = SOLOUD_DEFAULT_RESAMPLER;
	for (int i = 0; i < 256; i++)
	{
		mFFTData[i] = 0;
		mWaveData[i] = 0;
	}
}

Bus::~Bus()
{
	stop();
}

BusInstance *Bus::createInstance()
{
	stop();
	mInstance = new (std::nothrow) BusInstance(this);
	return mInstance;
}

handle Bus::findBusHandle()
{
	if (!mSoloud)
		return 0;

	mSoloud->lockAudioMutex_internal();
	if (mInstance && mChannelHandle == 0)
	{
		// Find the channel the bus is playing on to calculate handle..
		int i;
		for (i = 0; mChannelHandle == 0 && i < (signed)mSoloud->mHighestVoice; i++)
		{
			if (mSoloud->mVoice[i] == mInstance)
			{
				mChannelHandle = mSoloud->getHandleFromVoice_internal(i);
			}
		}
	}
	const handle bus = mChannelHandle;
	mSoloud->unlockAudioMutex_internal();
	return bus;
}

handle Bus::play(AudioSource &aSound, float aVolume, float aPan, bool aPaused)
{
	const handle bus = findBusHandle();
	if (bus == 0)
	{
		return 0;
	}
	return mSoloud->play(aSound, aVolume, aPan, aPaused, bus);
}

handle Bus::playClocked(time aSoundTime, AudioSource &aSound, float aVolume, float aPan)
{
	const handle bus = findBusHandle();
	if (bus == 0)
	{
		return 0;
	}
	return mSoloud->playClocked(aSoundTime, aSound, aVolume, aPan, bus);
}

handle Bus::play3d(AudioSource &aSound, float aPosX, float aPosY, float aPosZ, float aVelX, float aVelY, float aVelZ, float aVolume, bool aPaused)
{
	const handle bus = findBusHandle();
	if (bus == 0)
	{
		return 0;
	}
	return mSoloud->play3d(aSound, aPosX, aPosY, aPosZ, aVelX, aVelY, aVelZ, aVolume, aPaused, bus);
}

handle Bus::play3dClocked(time aSoundTime, AudioSource &aSound, float aPosX, float aPosY, float aPosZ, float aVelX, float aVelY, float aVelZ, float aVolume)
{
	const handle bus = findBusHandle();
	if (bus == 0)
	{
		return 0;
	}
	return mSoloud->play3dClocked(aSoundTime, aSound, aPosX, aPosY, aPosZ, aVelX, aVelY, aVelZ, aVolume, bus);
}

void Bus::annexSound(handle aVoiceHandle)
{
	const handle bus = findBusHandle();
	if (bus == 0)
		return;
	FOR_ALL_VOICES_PRE_EXT
	mSoloud->mVoice[ch]->mBusHandle = bus;
	FOR_ALL_VOICES_POST_EXT
}

result Bus::setFilter(unsigned int aFilterId, Filter *aFilter)
{
	if (aFilterId >= FILTERS_PER_STREAM)
		return INVALID_PARAMETER;

	if (mSoloud)
	{
		FilterInstance *instance = aFilter ? createFilterInstance_internal(*aFilter) : nullptr;
		if (aFilter && !instance)
			return OUT_OF_MEMORY;

		mSoloud->lockAudioMutex_internal();
		if (mInstance)
			std::swap(mInstance->mFilter[aFilterId], instance);
		mSoloud->unlockAudioMutex_internal();
		// the one before, or the new one if the bus isn't playing
		delete instance;
	}

	mFilter[aFilterId] = aFilter;
	return SO_NO_ERROR;
}

result Bus::setChannels(unsigned int aChannels)
{
	if (aChannels == 0 || aChannels == 3 || aChannels == 5 || aChannels == 7 || aChannels > MAX_CHANNELS)
		return INVALID_PARAMETER;
	mChannels = aChannels;
	return SO_NO_ERROR;
}

void Bus::setVisualizationEnable(bool aEnable)
{
	if (aEnable)
	{
		mFlags |= AudioSource::VISUALIZATION_DATA;
	}
	else
	{
		mFlags &= ~AudioSource::VISUALIZATION_DATA;
	}
}

float *Bus::calcFFT()
{
	if (mSoloud)
	{
		mSoloud->lockAudioMutex_internal();
		float temp[1024];
		int i;
		for (i = 0; i < 256; i++)
		{
			temp[i * 2] = mInstance ? mInstance->mVisualizationWaveData[i] : 0;
			temp[i * 2 + 1] = 0;
			temp[i + 512] = 0;
			temp[i + 768] = 0;
		}
		mSoloud->unlockAudioMutex_internal();

		SoLoud::FFT::fft1024(temp);

		for (i = 0; i < 256; i++)
		{
			float real = temp[i * 2];
			float imag = temp[i * 2 + 1];
			mFFTData[i] = (float)std::sqrt(real * real + imag * imag);
		}
	}

	return mFFTData.data();
}

float *Bus::getWave()
{
	if (mSoloud)
	{
		int i;
		mSoloud->lockAudioMutex_internal();
		for (i = 0; i < 256; i++)
			mWaveData[i] = mInstance ? mInstance->mVisualizationWaveData[i] : 0;
		mSoloud->unlockAudioMutex_internal();
	}
	return mWaveData.data();
}

float Bus::getApproximateVolume(unsigned int aChannel)
{
	if (aChannel >= mChannels)
		return 0;
	float vol = 0;
	if (mSoloud)
	{
		mSoloud->lockAudioMutex_internal();
		if (mInstance)
			vol = mInstance->mVisualizationChannelVolume[aChannel];
		mSoloud->unlockAudioMutex_internal();
	}
	return vol;
}

unsigned int Bus::getActiveVoiceCount()
{
	int i;
	unsigned int count = 0;
	const handle bus = findBusHandle();
	if (bus == 0)
		return 0;
	for (i = 0; i < (signed)mSoloud->mHighestVoice; i++)
	{
		if (mSoloud->mVoiceState[i].mHandle && mSoloud->mVoiceState[i].mBusHandle == bus)
			count++;
	}
	return count;
}

unsigned int Bus::getResampler()
{
	return mResampler;
}

void Bus::setResampler(unsigned int aResampler)
{
	if (aResampler <= Soloud::RESAMPLER_CATMULLROM)
		mResampler = aResampler;
}

}; // namespace SoLoud
