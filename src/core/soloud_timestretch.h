/*
SoLoud audio engine - per-voice time-stretch stage (internal)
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

#ifndef SOLOUD_TIMESTRETCH_H
#define SOLOUD_TIMESTRETCH_H

#include "soloud_containers.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <memory>

namespace SoLoud
{
class AudioSourceInstance;

// Plays a voice's source back at mTempo with the pitch preserved (and optionally shifted by mPitch), between the loop-aware source read and the
// voice's filters, so that the filters, resampler and position tracking all see the stretched stream: every frame it queues for resampling
// spans mTempo source frames. Engaged lazily by Soloud::setTempo and setPitchShift, see there for the threading contract.
//
// Two engines do the stretching: a tempo above 1.0 with no pitch shift uses a time-domain one (WSOLA, which copies stretches of the waveform
// intact and anchors the source's distinct onsets to their nominal output time), everything else a phase vocoder (smooth when slowing down,
// and the one that shifts pitch). At a tempo of 1.0 with no pitch shift the source passes through untouched. Each engine only exists once
// reserve() was called for a tempo and pitch that need it.
//
// Before it produces anything an engine is primed with primeLength() source frames, which aligns its first output frame with the first
// primed frame, so the voice's position needs no latency term. That happens in the audio thread's first produce() after the stage is engaged
// or invalidated by a seek, so that it runs with the tempo in force then, and again whenever the tempo and pitch call for another engine.
//
// Changing engines is seamless: the stage keeps the source frames that are still in flight, so the next engine is primed from where the
// previous one's output has got to, without seeking the source, and crossfaded with it over JOIN_SECONDS. The join may move by up to
// JOIN_SLACK_SECONDS to where the source best continues the previous engine's output, and the position follows it there over the crossfade.
// The raw source audio queued when the stage engages on a playing voice counts as the output of an engine that passes the source through.
//
// The source frames in flight are those read minus those the output produced so far spans. The position the stage reports is the nominal one,
// mTempo source frames per output frame: the phase vocoder's output sits within a few frames of it, the time-domain engine's anchored onsets
// sit on it to within the slack it may move them by to keep the join before them in phase (WsolaEngine::ANCHOR_SLACK_SECONDS) and the material
// between them within its search window of it.
class TimeStretcher
{
public:
	TimeStretcher(unsigned int aChannels, float aSamplerate);
	~TimeStretcher();

	TimeStretcher(const TimeStretcher &) = delete;
	TimeStretcher &operator=(const TimeStretcher &) = delete;
	TimeStretcher(TimeStretcher &&) = delete;
	TimeStretcher &operator=(TimeStretcher &&) = delete;

	// Fill aBuffer (channel-separated at stride aStride) with aFrames stretched frames of aVoice's source, priming first when needed. Returns
	// the frames produced: fewer than asked only once the source has ended and its last audio has come out, 0 from then on.
	unsigned int produce(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aFrames, unsigned int aStride);
	// Forget the audio in flight: the source was seeked, so the next produce() primes again from its new position
	void invalidate();

	// Allocate what the stage needs for any tempo between 1.0 and the ones this was called for, with a pitch shift of aPitch, so that nothing
	// else has to allocate. Has to be called before anything else, and before changing the tempo or pitch to what it wasn't called for. Returns
	// false and changes nothing if there isn't enough memory.
	[[nodiscard]] bool reserve(double aLowestTempo, double aHighestTempo, float aPitch);
	// Whether reserve() would have to make an engine, which takes much longer than the rest of what it does
	[[nodiscard]] bool lacksPhaseVocoder(double aLowestTempo, float aPitch) const;
	[[nodiscard]] bool lacksWsola(double aHighestTempo, float aPitch) const;
	// Take over the engines this one doesn't have from aOther, a stage for the same source that hasn't been used. reserve() still has to be called.
	void takeEngines(TimeStretcher &aOther);
	// Both take effect in the next produce() that isn't in the middle of a crossfade between engines. A new tempo then reaches the output
	// the engine's outputLatency() later; the frames until then keep the old spacing. The tempo stays within what was reserved, which the
	// rounding of a fader may miss.
	void setTempo(double aTempo) { mTempo = std::clamp(aTempo, mLowestTempo, mHighestTempo); }
	void setPitch(float aPitch) { mPitch = aPitch; }
	[[nodiscard]] double getTempo() const { return mTempo; }
	[[nodiscard]] float getPitch() const { return mPitch; }
	// The highest tempo reserved
	[[nodiscard]] double getHighestTempo() const { return mHighestTempo; }

	// Whether the stage has produced anything since it was engaged or invalidated, and accounts for the frames queued for resampling
	[[nodiscard]] bool isPrimed() const { return mPrimed; }
	// Whether the stage is primed with the time-domain engine
	[[nodiscard]] bool isTimeDomain() const;
	// Source frames spanned by the stretched frames between queue indices aFrom and aTo of a queue filled to aFill
	[[nodiscard]] double queuedSpan(unsigned int aFill, double aFrom, double aTo) const;
	// Source frames read that haven't come out yet
	[[nodiscard]] double inFlightSourceFrames() const { return (double)mRead - mSpanProduced; }
	// Source frames read since the voice's pending loop wrap
	[[nodiscard]] unsigned int readSinceWrap() const { return (unsigned int)(mRead - mReadAtWrap); }
	// Whether the source has ended and its last audio has been produced
	[[nodiscard]] bool drained() const { return mDrained; }

	// The phase vocoder's analysis block length and the interval between blocks. The block sets how finely the spectrum is resolved and how
	// much time each block averages (longer blocks warble on moving pitch), the interval how often a block is taken (the input is walked at
	// interval * tempo, so higher tempos see fewer blocks per source frame); the cost scales with block / interval
	static constexpr double BLOCK_SECONDS = 0.12;
	static constexpr double INTERVAL_SECONDS = 0.03;
	// The crossfade between two engines, and how far from its nominal position the next one may start to join the previous one in phase
	static constexpr double JOIN_SECONDS = 0.01;
	static constexpr double JOIN_SLACK_SECONDS = 0.0025;

private:
	class Engine;
	class PassThroughEngine;
	class PhaseVocoderEngine;
	class WsolaEngine;

	// The source frames an output frame spans, from an output frame index on
	struct Segment
	{
		double mStart;
		double mTempo;
	};
	// as many as a fader changing the tempo every mix can have in flight; changes closer together than SEGMENT_MERGE_FRAMES share a segment
	static constexpr unsigned int MAX_SEGMENTS = 64;
	static constexpr double SEGMENT_MERGE_FRAMES = 128.0;
	// source frames per getAudio() call
	static constexpr unsigned int READ_CHUNK = SAMPLE_GRANULARITY;
	// output frames per engine process() call: the phase vocoder places transients within a few frames of where they belong when each call
	// covers this little, and within tens of them when a call covers a whole mix chunk, at the same total cost
	static constexpr unsigned int PROCESS_CHUNK = 64;

	// The engine the tempo and pitch now set call for
	[[nodiscard]] Engine *wantedEngine() const;
	// Take up the voice where it is: at the raw source audio queued for resampling, or at the source's next frame when there is none
	void start(AudioSourceInstance *aVoice);
	// Prime the wanted engine from source frame aStart on, and make it the current one
	void prime(AudioSourceInstance *aVoice, int64_t aStart);
	// Change over to the wanted engine
	void join(AudioSourceInstance *aVoice);
	// The source frame within the slack around aNominal from which the source best continues the previous engine's output in mTail
	[[nodiscard]] int64_t joinPoint(int64_t aNominal);
	// Have the current engine fill aBuffer with its next aFrames output frames
	void render(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aFrames, unsigned int aStride);
	// Read the source up to frame aEnd, zero-filling past the end of a source that has ended
	void readUpTo(AudioSourceInstance *aVoice, int64_t aEnd);
	[[nodiscard]] float *sourceAt(unsigned int aChannel, int64_t aIndex) const;
	void placeWrap(AudioSourceInstance *aVoice) const;
	void addSegment(double aStart, double aTempo);
	// Source frames spanned by the output frames aFrom to aTo
	[[nodiscard]] double outputSpan(double aFrom, double aTo) const;
	// Output frame index at which the source frame aIndex comes out (for frames still in flight)
	[[nodiscard]] double outputIndexOf(double aIndex) const;

	std::unique_ptr<PassThroughEngine> mPassThrough;
	std::unique_ptr<PhaseVocoderEngine> mPhaseVocoder;
	std::unique_ptr<WsolaEngine> mWsola;
	Engine *mEngine = nullptr; // the current one, null until the stage starts
	const unsigned int mChannels;
	const float mSamplerate;
	double mLowestTempo = 1.0;
	double mHighestTempo = 1.0;
	// what was asked for, and what the current engine runs at
	double mTempo = 1.0;
	float mPitch = 1.0f;
	double mEngineTempo = 1.0;
	float mEnginePitch = 1.0f;
	// source and output frames are counted from where the stage started, and keep counting across changes of engine
	AlignedFloatBuffer mInput;  // the source frames of one read, followed by the loop path's scratch
	AlignedFloatBuffer mSource; // the source frames from mSourceStart to mRead: those in flight, and the slack of a join before them
	unsigned int mSourceFrames = 0;
	int64_t mSourceStart = 0;
	int64_t mRead = 0;
	int64_t mFed = 0;                              // the next source frame the engine is fed
	int64_t mEngineStart = 0;                      // the source frame it was primed from
	int64_t mSourceEnd = 0;                        // where the source ended, if it has; what follows is padding
	int64_t mReadAtWrap = 0;                       // the first source frame after the voice's pending loop wrap
	double mCarry = 0.0;                           // fraction of a source frame owed to the engine, so that the frames fed add up to produced * tempo
	int64_t mProduced = 0;                         // output frames produced
	double mSpanProduced = 0.0;                    // the source frame they reach up to
	std::array<Segment, MAX_SEGMENTS> mSegments{}; // in order of mStart; the first one also covers everything before it
	unsigned int mSegmentCount = 0;
	// the crossfade between engines: the previous one's continuation, and how much of it has been played
	const unsigned int mJoinFrames;
	const unsigned int mJoinSlack;
	AlignedFloatBuffer mTail;
	AlignedFloatBuffer mJoinScore; // per candidate, the correlations, then the energies
	float mJoinCorrelation = 0.0f; // between the two sides
	unsigned int mJoined;
	bool mPrimed = false;
	bool mEnded = false;   // the source ran out
	bool mDrained = false; // and its last audio has come out
};
} // namespace SoLoud

#endif
