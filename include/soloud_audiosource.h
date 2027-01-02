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

#ifndef SOLOUD_AUDIOSOURCE_H
#define SOLOUD_AUDIOSOURCE_H

#include <string.h>
#include <array>
#include <memory>

#include "soloud_audiosource3d.h"
#include "soloud_fader.h"
#include "soloud_filter.h"
#include "soloud_containers.h"

namespace SoLoud
{
class AudioSource;
class AudioSourceInstance;
class AudioSourceInstance3dData;
class TimeStretcher;

class AudioCollider
{
public:
	// Calculate volume multiplier. Assumed to return value between 0 and 1.
	virtual float collide(Soloud *aSoloud, AudioSourceInstance3dData *aAudioInstance3dData, int aUserData) = 0;
};

class AudioAttenuator
{
public:
	virtual float attenuate(float aDistance, float aMinDistance, float aMaxDistance, float aRolloffFactor) = 0;
};

class Soloud;

// Base class for audio instances
class AudioSourceInstance
{
public:
	enum FLAGS
	{
		// This audio instance loops (if supported)
		LOOPING = 1,
		// This audio instance is protected - won't get stopped if we run out of voices
		PROTECTED = 2,
		// This audio instance is paused
		PAUSED = 4,
		// This audio instance is affected by 3d processing
		PROCESS_3D = 8,
		// This audio instance has listener-relative 3d coordinates
		LISTENER_RELATIVE = 16,
		// Currently inaudible
		INAUDIBLE = 32,
		// If inaudible, should be killed (default = don't kill kill)
		INAUDIBLE_KILL = 64,
		// If inaudible, should still be ticked (default = pause)
		INAUDIBLE_TICK = 128,
		// Don't auto-stop sound
		DISABLE_AUTOSTOP = 256
	};
	// Ctor
	AudioSourceInstance();
	// Dtor
	virtual ~AudioSourceInstance();
	// Play index; used to identify instances from handles
	unsigned int mPlayIndex;
	// Loop count
	unsigned int mLoopCount;
	// Flags; see AudioSourceInstance::FLAGS
	unsigned int mFlags;
	// Pan value, for getPan()
	float mPan;
	// Volume for each channel (panning)
	std::array<float, MAX_CHANNELS> mChannelVolume;
	// Set volume
	float mSetVolume;
	// Overall volume overall = set * 3d
	float mOverallVolume;
	// Base samplerate; samplerate = base samplerate * relative play speed
	float mBaseSamplerate;
	// Samplerate; samplerate = base samplerate * relative play speed
	float mSamplerate;
	// Number of channels this audio source produces
	unsigned int mChannels;
	// Relative play speed; samplerate = base samplerate * relative play speed
	float mSetRelativePlaySpeed;
	// Overall relative plays peed; overall = set * 3d
	float mOverallRelativePlaySpeed;
	// How long this stream has played, in seconds.
	time mStreamTime;
	// Position of this stream, in seconds of source audio. Follows what the resampler has consumed, so it tracks what is actually playing.
	time mStreamPosition;
	// Fader for the audio panning
	Fader mPanFader;
	// Fader for the audio volume
	Fader mVolumeFader;
	// Fader for the relative play speed
	Fader mRelativePlaySpeedFader;
	// Fader for the tempo
	Fader mTempoFader;
	// Fader used to schedule pausing of the stream
	Fader mPauseScheduler;
	// Fader used to schedule stopping of the stream
	Fader mStopScheduler;
	// Changed by a fader or the pause scheduler in the current mix, so all of its state has to be published at the end
	int mActiveFader;
	// Current channel volumes, used to ramp the volume changes to avoid clicks
	std::array<float, MAX_CHANNELS> mCurrentChannelVolume;
	// Mixed the last time it was due, so it has to fade out if it is left out now
	bool mMixed;
	// ID of the sound source that generated this instance
	unsigned int mAudioSourceID;
	// Handle of the bus this audio instance is playing on. 0 for root.
	unsigned int mBusHandle;
	// Filter pointer
	std::array<FilterInstance *, FILTERS_PER_STREAM> mFilter;
	// Set by constructors that couldn't allocate what the instance needs to play. It is deleted without being used then, and playing it fails.
	bool mOutOfMemory;
	// Initialize instance. Mostly internal use. Returns OUT_OF_MEMORY if it can't be played, see mOutOfMemory.
	[[nodiscard]] result init(AudioSource &aSource, int aPlayIndex);
	// Number of samples to delay streaming
	unsigned int mDelaySamples;
	// When looping, start playing from this time
	time mLoopPoint;

	// Frames per channel. What is left in the buffer when more is read is at most a mix chunk and what the interpolation needs around it, for
	// which there are the spare frames, and a read is at most another mix chunk.
	static constexpr const size_t RESAMPLE_BUFFER_SPARE{64};
	static constexpr const size_t RESAMPLE_BUFFER_SIZE{(size_t)SAMPLE_GRANULARITY * 2 + RESAMPLE_BUFFER_SPARE};
	// if this fires, update InlineFloatArray::INLINE_FLOATS to match, so <=INLINE_CHANNELS sources keep avoiding heap allocation
	static_assert(InlineFloatArray::INLINE_FLOATS == InlineFloatArray::INLINE_CHANNELS * RESAMPLE_BUFFER_SIZE);

	// Frames kept in the resample buffer before the read position, for interpolation that looks back. Silence at the start and after a seek.
	static constexpr const unsigned int RESAMPLE_HISTORY{3};

	InlineFloatArray mResampleBuffer; // Per-channel resample buffers
	unsigned int mResampleBufferFill; // How many samples currently in buffer
	unsigned int mResampleBufferPos;  // Current read position in buffer, never less than RESAMPLE_HISTORY
	double mPreciseSrcPosition;       // Exact fractional position in source stream

	// A loop wrap the read position hasn't reached yet: the source was sent back to the loop point while pre-loop audio was
	// still queued. The samples landing at mLoopWrapIndex start at source frame mLoopWrapFrame, and mStreamPosition continues
	// from there once the read position gets that far. One slot: loops shorter than the queue may fold several wraps into it.
	bool mLoopWrapPending;
	unsigned int mLoopWrapIndex;
	double mLoopWrapFrame;

	// What it takes to loop without a click. The source's last sample so far, and the largest step between the samples up to it, say how far
	// the sample at the loop point may be from it. The rest of that step, the jump, fades out after the loop point.
	struct LoopSeam
	{
		float mLastSample;
		float mLargestStep;
		float mJump;
	};
	std::array<LoopSeam, MAX_CHANNELS> mLoopSeam;
	bool mLoopSeamValid;              // Whether the last sample is the one before the next read
	unsigned int mLoopSeamFadeFrames; // How many frames the jump is still fading for

	// Time-stretch stage, engaged by the first tempo or pitch shift other than 1.0 (see Soloud::setTempo and soloud_timestretch.h)
	std::unique_ptr<TimeStretcher> mStretcher;

	// Access a given channel of the resample buffer (mostly internal use).
	[[nodiscard]] float *getResampleBuffer(unsigned int ch);

	// Get N samples from the stream to the buffer. Report samples written.
	virtual unsigned int getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize) = 0;
	// Move ahead by this many samples without producing them. Returns false, without having moved, if fewer are left or if it wouldn't be a lot
	// cheaper than getAudio, like in the base implementation.
	virtual bool skip(unsigned int aSamples);
	// Has the stream ended?
	virtual bool hasEnded() = 0;
	// Seek to certain place in the stream. Base implementation is generic "tape" seek (and slow).
	virtual result seek(time aSeconds, float *mScratch, unsigned int mScratchSize);
	// Rewind stream. Base implementation returns NOT_IMPLEMENTED, meaning it can't rewind.
	virtual result rewind();
	// Get information. Returns 0 by default.
	virtual float getInfo(unsigned int aInfoKey);

private:
	friend class Soloud;
	friend class TimeStretcher;
	// Internal helper to empty the resample buffer: drops any queued source data, silences the history before it and resets the read/fill positions.
	void clearResampleBuffer();
	// Source frame the next getAudio() call will produce, given aRead frames pulled by a read still in progress
	[[nodiscard]] double getReadCursor(unsigned int aRead) const;
};

// Links an audio source to its neighbors in the list of sources that belong to a Soloud object, see Soloud::mFirstAudioSource.
// Without virtual functions, because a neighbor may be in the middle of being destroyed by another thread, which changes its vtable pointer
// without a lock. UBSan reads that pointer for every access to a member of a polymorphic class.
struct AudioSourceLink
{
	AudioSourceLink *mPrev;
	AudioSourceLink *mNext;
};

// Base class for audio sources. A source belongs to one Soloud object at a time: playing it on another one stops it on the first.
class AudioSource : public AudioSourceLink
{
public:
	enum FLAGS
	{
		// The instances from this audio source should loop
		SHOULD_LOOP = 1,
		// Only one instance of this audio source should play at the same time
		SINGLE_INSTANCE = 2,
		// Visualization data gathering enabled. Only for busses.
		VISUALIZATION_DATA = 4,
		// Audio instances created from this source are affected by 3d processing
		PROCESS_3D = 8,
		// Audio instances created from this source have listener-relative 3d coordinates
		LISTENER_RELATIVE = 16,
		// Delay start of sound by the distance from listener
		DISTANCE_DELAY = 32,
		// If inaudible, should be killed (default)
		INAUDIBLE_KILL = 64,
		// If inaudible, should still be ticked (default = pause)
		INAUDIBLE_TICK = 128,
		// Disable auto-stop
		DISABLE_AUTOSTOP = 256
	};
	enum ATTENUATION_MODELS
	{
		// No attenuation
		NO_ATTENUATION = 0,
		// Inverse distance attenuation model
		INVERSE_DISTANCE = 1,
		// Linear distance attenuation model
		LINEAR_DISTANCE = 2,
		// Exponential distance attenuation model
		EXPONENTIAL_DISTANCE = 3
	};

	// Flags. See AudioSource::FLAGS
	unsigned int mFlags;
	// Base sample rate, used to initialize instances
	float mBaseSamplerate;
	// Default volume for created instances
	float mVolume;
	// Number of channels this audio source produces
	unsigned int mChannels;
	// Sound source ID. Assigned by SoLoud the first time it's played.
	unsigned int mAudioSourceID;
	// 3d min distance
	float m3dMinDistance;
	// 3d max distance
	float m3dMaxDistance;
	// 3d attenuation rolloff factor
	float m3dAttenuationRolloff;
	// 3d attenuation model
	unsigned int m3dAttenuationModel;
	// 3d doppler factor
	float m3dDopplerFactor;
	// Filter pointer
	std::array<Filter *, FILTERS_PER_STREAM> mFilter;
	// Pointer to the Soloud object this was last played on. Needed to stop all instances in dtor. Cleared if the Soloud object is destroyed first.
	Soloud *mSoloud;
	// Pointer to a custom audio collider object
	AudioCollider *mCollider;
	// Pointer to custom attenuator object
	AudioAttenuator *mAttenuator;
	// User data related to audio collider
	int mColliderData;
	// When looping, start playing from this time
	time mLoopPoint;

	// CTor
	AudioSource();
	AudioSource(const AudioSource &) = delete;
	AudioSource &operator=(const AudioSource &) = delete;
	// Set default volume for instances
	void setVolume(float aVolume);
	// Set the looping of the instances created from this audio source
	void setLooping(bool aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void setSingleInstance(bool aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void setAutoStop(bool aAutoStop);

	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void set3dMinMaxDistance(float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void set3dAttenuation(unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void set3dDopplerFactor(float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void set3dListenerRelative(bool aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void set3dDistanceDelay(bool aDistanceDelay);

	// Set a custom 3d audio collider. Set to NULL to disable.
	void set3dCollider(AudioCollider *aCollider, int aUserData = 0);
	// Set a custom attenuator. Set to NULL to disable.
	void set3dAttenuator(AudioAttenuator *aAttenuator);

	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void setInaudibleBehavior(bool aMustTick, bool aKill);

	// Set time to jump to when looping
	void setLoopPoint(time aLoopPoint);
	// Get current loop point value
	time getLoopPoint();

	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int getChannels() const;
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float getBaseSamplerate() const;

	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	virtual result setFilter(unsigned int aFilterId, Filter *aFilter);
	// DTor
	virtual ~AudioSource();
	// Create instance from the audio source. Called from within Soloud class. Returns NULL if there isn't enough memory.
	virtual AudioSourceInstance *createInstance() = 0;
	// Stop all voices which are playing this audio source
	void stop();
	// Change which Soloud object this belongs to (can be NULL), stopping what is playing on the one before
	void setSoloud_internal(Soloud *aSoloud);
};
}; // namespace SoLoud

#endif
