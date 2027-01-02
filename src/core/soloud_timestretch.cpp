/*
SoLoud audio engine - per-voice time-stretch stage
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

#include "soloud_timestretch.h"

#include "soloud.h"
#include "soloud_audiosource.h"
#include "soloud_config.h"
#include "soloud_containers.h"

#include <algorithm>
#include <climits>
#include <cmath>
#include <cstdint>
#include <cstring> // the vendored fft.h uses std::memcpy without including it
#include <limits>
#include <new>
#include <random>
#include <utility>
#include "signalsmith-stretch/signalsmith-linear/fft.h"
#include "signalsmith-stretch/signalsmith-stretch.h"

namespace SoLoud
{
namespace
{
// a frame position or length on a source or output timeline, counted since priming for an engine's
using idx = int64_t;

unsigned int frames(double aSeconds, float aSamplerate)
{
	return (unsigned int)std::lround(aSeconds * aSamplerate);
}

// past this, a buffer's size in frames would not fit into the types used for it
constexpr double MAX_BUFFER_FRAMES = 1 << 24;

unsigned int nextPowerOfTwo(unsigned int aValue)
{
	unsigned int v = 1;
	while (v < aValue)
		v *= 2;
	return v;
}

// channel aChannel of a buffer laid out channel by channel, aFrames per channel
float *lane(const AlignedFloatBuffer &aBuffer, unsigned int aChannel, unsigned int aFrames)
{
	return aBuffer.mData + (size_t)aChannel * aFrames;
}

// reference frames accumulated into the candidates' correlations per pass over them: a pass loads and stores every correlation once, so the
// block sets how many multiply-adds that traffic is spread over; past this the vector registers run out
constexpr unsigned int CORRELATION_BLOCK = 8;

// aScore[j] += the correlation of aReference (aOverlap frames) with aWindow from its frame j on, for aCount candidates j. the loops run across
// candidates for a block of reference frames at a time, which vectorises and keeps each candidate's sum in a register across the block; the
// frames go in the same order as one at a time, so the sums come out the same.
// also note that size_t indices are intentional since it helps GCC vectorize (the addition won't overflow)
void correlate(const float *aWindow, const float *aReference, float *aScore, unsigned int aOverlap, unsigned int aCount)
{
	unsigned int i = 0;
	for (; i + CORRELATION_BLOCK <= aOverlap; i += CORRELATION_BLOCK)
	{
		float r[CORRELATION_BLOCK];
		for (unsigned int k = 0; k < CORRELATION_BLOCK; k++)
			r[k] = aReference[i + k];
		const float *w = aWindow + i;
		for (size_t j = 0; j < aCount; j++)
		{
			float s = aScore[j];
			for (size_t k = 0; k < CORRELATION_BLOCK; k++)
				s += r[k] * w[j + k];
			aScore[j] = s;
		}
	}
	for (; i < aOverlap; i++)
	{
		const float r = aReference[i];
		const float *w = aWindow + i;
		for (size_t j = 0; j < aCount; j++)
			aScore[j] += r * w[j];
	}
}

// for aCount candidates, the one at j starting at frame j of aWindow: the correlation of their first aOverlap frames with aReference, and the
// energy of those frames, both summed over the channels
void scoreCandidates(const float *aWindow,
                     size_t aWindowStride,
                     const float *aReference,
                     size_t aReferenceStride,
                     unsigned int aChannels,
                     unsigned int aOverlap,
                     unsigned int aCount,
                     float *aScore,
                     float *aEnergy)
{
	std::fill(aScore, aScore + aCount, 0.0f);
	std::fill(aEnergy, aEnergy + aCount, 0.0f);
	for (unsigned int ch = 0; ch < aChannels; ch++)
	{
		const float *window = aWindow + ch * aWindowStride;
		correlate(window, aReference + ch * aReferenceStride, aScore, aOverlap, aCount);
		double sum = 0.0;
		for (unsigned int i = 0; i < aOverlap; i++)
			sum += (double)window[i] * window[i];
		aEnergy[0] += (float)sum;
		for (unsigned int j = 1; j < aCount; j++)
		{
			sum += (double)window[j + aOverlap - 1] * window[j + aOverlap - 1] - (double)window[j - 1] * window[j - 1];
			aEnergy[j] += (float)sum;
		}
	}
}

// keeps the energy under the square root above zero in silence
constexpr double ENERGY_EPSILON = 1e-9;
} // namespace

// What the stage asks of an engine. Source and output frames are counted since priming, and the stage feeds source in proportion to the
// output it asks for (tempo source frames per output frame, tracked to the fraction).
class TimeStretcher::Engine
{
public:
	Engine() = default;
	virtual ~Engine() = default;
	Engine(const Engine &) = delete;
	Engine &operator=(const Engine &) = delete;
	Engine(Engine &&) = delete;
	Engine &operator=(Engine &&) = delete;

	// Source frames to prime with at aTempo
	[[nodiscard]] virtual unsigned int primeLength(double aTempo) const = 0;
	// Start afresh from aFrames source frames (channel-separated): the first output frame produced after this is the first of them
	virtual void prime(float **aChannels, unsigned int aFrames) = 0;
	virtual void setTempo(double aTempo) = 0;
	virtual void setPitch(float aPitch) = 0;
	virtual void process(float **aInputs, unsigned int aIn, float **aOutputs, unsigned int aOut) = 0;
	// Output frames between a tempo change and the first output frame that reflects it
	[[nodiscard]] virtual unsigned int outputLatency() const = 0;
	// Source frames wanted on top of the tempo's worth before the next output (after a tempo change raised what the engine reads ahead), negative
	// if it should get fewer (after changes of tempo left it with more than it has room for)
	[[nodiscard]] virtual int inputDeficit() const { return 0; }
	// The source is discontinuous at its aIndex-th frame since priming: a loop wrap, or the padding after its end
	virtual void anchor(idx /*aIndex*/) {}
};

// The source as it is, which is what a tempo of 1.0 with no pitch shift gets
class TimeStretcher::PassThroughEngine final : public TimeStretcher::Engine
{
public:
	explicit PassThroughEngine(unsigned int aChannels)
	    : mChannels(aChannels)
	{
	}
	[[nodiscard]] unsigned int primeLength(double /*aTempo*/) const override { return 0; }
	void prime(float ** /*aChannels*/, unsigned int /*aFrames*/) override {}
	void setTempo(double /*aTempo*/) override {}
	void setPitch(float /*aPitch*/) override {}
	void process(float **aInputs, [[maybe_unused]] unsigned int aIn, float **aOutputs, unsigned int aOut) override
	{
		SOLOUD_ASSERT(aIn == aOut);
		for (unsigned int ch = 0; ch < mChannels; ch++)
			memcpy(aOutputs[ch], aInputs[ch], aOut * sizeof(float));
	}
	[[nodiscard]] unsigned int outputLatency() const override { return 0; }

private:
	const unsigned int mChannels;
};

// The vendored Signalsmith Stretch. Transparent at unity; the pre-roll its outputSeek() priming synthesises only approximates the source for
// the first outputLatency() frames. The tempo is implicit in the ratio of frames fed to frames asked for.
class TimeStretcher::PhaseVocoderEngine final : public TimeStretcher::Engine
{
public:
	// this allocates everything, returns false if there isn't enough memory
	[[nodiscard]] bool init(unsigned int aChannels, float aSamplerate)
	{
		return mStretch.configure((int)aChannels, (int)(aSamplerate * BLOCK_SECONDS), (int)(aSamplerate * INTERVAL_SECONDS), /*splitComputation=*/true);
	}
	[[nodiscard]] unsigned int primeLength(double aTempo) const override { return (unsigned int)mStretch.outputSeekLength((float)aTempo); }
	void prime(float **aChannels, unsigned int aFrames) override { mStretch.outputSeek(aChannels, (int)aFrames); }
	void setTempo(double /*aTempo*/) override {}
	void setPitch(float aPitch) override { mStretch.setTransposeFactor(aPitch); }
	void process(float **aInputs, unsigned int aIn, float **aOutputs, unsigned int aOut) override { mStretch.process(aInputs, (int)aIn, aOutputs, (int)aOut); }
	[[nodiscard]] unsigned int outputLatency() const override { return (unsigned int)mStretch.outputLatency(); }

private:
	// the library only draws random phases at extreme ratios, but a fixed seed keeps the output deterministic either way
	static constexpr long RANDOM_SEED = 0x5010;

	signalsmith::stretch::SignalsmithStretch<float, std::mt19937> mStretch{RANDOM_SEED};
};

// WSOLA with the source's onsets anchored. The output is a chain of source sequences crossfaded into each other. A normal sequence starts at
// whichever source position within the search window around the nominal one best continues the previous sequence's waveform, so what plays
// between seams is the source's own waveform. The sequence holding an onset is played 1:1 and placed so that the onset lands on its nominal
// output time, its start searched the same way within a small slack of that; onsets come from the detector, and from the loop wraps and the
// end the stage announces. Sequences are scheduled on the engine's own output timeline, so the output doesn't depend on how it is pulled.
// Everything is allocated by the constructor and init(), except for the source ring, which reserve() sizes for the tempos to come and which has
// to be called before the engine is used.
class TimeStretcher::WsolaEngine final : public TimeStretcher::Engine
{
public:
	WsolaEngine(unsigned int aChannels, float aSamplerate);
	// returns false if there isn't enough memory
	[[nodiscard]] bool init();
	// grows the source ring to what the tempos up to aTempo need, returns false and changes nothing if there isn't enough memory
	[[nodiscard]] bool reserve(double aTempo);
	[[nodiscard]] unsigned int primeLength(double aTempo) const override { return lookahead(aTempo); }
	void prime(float **aChannels, unsigned int aFrames) override;
	void setTempo(double aTempo) override { mTempo = aTempo; }
	void setPitch(float /*aPitch*/) override {} // never primed with a pitch shift
	void process(float **aInputs, unsigned int aIn, float **aOutputs, unsigned int aOut) override;
	// the frames between what was pulled and the next sequence's start are complete and keep the tempo they were made at
	[[nodiscard]] unsigned int outputLatency() const override { return (unsigned int)(mStart - mPulled); }
	[[nodiscard]] int inputDeficit() const override;
	void anchor(idx aIndex) override { addOnset(aIndex); }

private:
	// a normal sequence advances the output by HOP and is crossfaded into the next over OVERLAP, its source start searched within SEEK of the
	// nominal position
	static constexpr double HOP_SECONDS = 0.009;
	static constexpr double OVERLAP_SECONDS = 0.006;
	static constexpr double SEEK_SECONDS = 0.030;
	// a candidate scores (correlation + SCORE_BIAS) * (1 - CENTRE_BIAS * t^2), t running from -1 to 1 across the window, so that the middle of
	// the window wins ties and the content doesn't drift
	static constexpr double CENTRE_BIAS = 0.25;
	static constexpr double SCORE_BIAS = 0.1;
	// an anchored sequence runs 1:1 from PRE before its onset (at least the crossfade, so that the crossfade is over before the onset) to POST
	// after it, cut short only to hand over to the next onset's own sequence; the sequence before it takes a hop of up to MAX_HOP so as to start
	// it PRE_TARGET before the onset; the time the 1:1 region puts the content off the nominal position is worked off over REPAY
	static constexpr double PRE_TARGET_SECONDS = 0.010;
	static constexpr double PRE_MAX_SECONDS = 0.014;
	static constexpr double POST_SECONDS = 0.025;
	static constexpr double POST_MIN_SECONDS = 0.004;
	static constexpr double MAX_HOP_SECONDS = 0.0135;
	static constexpr double REPAY_SECONDS = 0.1;
	// an anchored sequence starts wherever within ANCHOR_SLACK of putting its onset on time best continues the previous sequence (but no later
	// than leaves the crossfade before the onset): a sustained tone can only be joined in phase if the join may move by half its period
	static constexpr double ANCHOR_SLACK_SECONDS = 0.0025;
	// no sequence plays this close to an onset it doesn't hold
	static constexpr double ONSET_MARGIN_SECONDS = 0.001;
	// source frames fed beyond what can be needed, for the rounding of the stage's feeds
	static constexpr unsigned int LOOKAHEAD_SLACK = 16;
	// onsets kept: the ones a search may still reach behind the nominal position, and the ones known ahead of it
	static constexpr unsigned int MAX_ONSETS = 64;
	// onset detection: an STFT with a window of about WINDOW (rounded up to a power of two) hopped by a quarter of it, over the bins below
	// MAX_HZ. A frame's flux is how much louder its bins are than two hops earlier, on a log scale, ignoring what a slight shift in frequency
	// explains. A flux peak (over PEAK_FRAMES either side) that stands above the mean of the PAST_FRAMES before it and the PEAK_FRAMES after
	// by THRESHOLD of the flux's recent maximum (decaying over SCALE_SECONDS) is an onset, placed at the sample where the level of the audio
	// up to it is halfway through its steepest rise (ENVELOPE and SLOPE long respectively). Onsets closer than MIN_GAP count as one. Every
	// anchor costs a join that can't be searched as freely as the others, so the threshold only lets through the onsets worth one (in a dense
	// mix the drums, not every syllable).
	static constexpr double WINDOW_SECONDS = 0.018;
	static constexpr double MAX_HZ = 16000.0;
	static constexpr float LOG_GAIN = 500.0f;
	static constexpr unsigned int PEAK_FRAMES = 3;
	static constexpr unsigned int PAST_FRAMES = 8;
	static constexpr unsigned int FLUX_FRAMES = PAST_FRAMES + PEAK_FRAMES + 1;
	static constexpr double THRESHOLD = 0.3;
	static constexpr double SCALE_SECONDS = 2.0;
	static constexpr double MIN_GAP_SECONDS = 0.02;
	static constexpr double ENVELOPE_SECONDS = 0.001;
	static constexpr double SLOPE_SECONDS = 0.002;

	// source frames the engine reads ahead of the nominal position of the sequence it places, and keeps behind it
	[[nodiscard]] unsigned int lookahead(double aTempo) const;
	[[nodiscard]] unsigned int retention(double aTempo) const;
	[[nodiscard]] unsigned int detectorDelay() const { return mWindow + (PEAK_FRAMES + 1) * mAnalysisHop; }
	[[nodiscard]] float *ring(unsigned int aChannel) { return lane(mRing, aChannel, mRingFrames); }
	[[nodiscard]] size_t ringSlot(idx aIndex) const { return (size_t)(aIndex & (mRingFrames - 1)); }
	[[nodiscard]] size_t outSlot(idx aIndex) const { return (size_t)(aIndex & (mOutFrames - 1)); }
	[[nodiscard]] float sourceAt(unsigned int aChannel, idx aIndex) const;
	[[nodiscard]] float monoAt(idx aIndex) const;
	void feed(float **aInputs, unsigned int aFrames);
	void analyse();
	void refine(idx aFrame);
	void addOnset(idx aSource);
	[[nodiscard]] bool onsetIn(idx aFrom, idx aTo) const;
	void commit();
	// the source start from aFrom to aTo for a sequence aLength long that best continues the previous one, aCentre being the middle of the
	// window (which aTo may cut short); it may play no onset but aHeld (none when negative)
	[[nodiscard]] idx search(idx aFrom, idx aCentre, idx aTo, idx aLength, idx aHeld);
	void write(idx aStart, idx aSource, idx aLength, bool aFadeHead);

	const unsigned int mChannels;
	// geometry, in frames
	const idx mHop;
	const idx mOverlap;
	const idx mHalfSeek;
	const idx mPreTarget;
	const idx mPreMax;
	const idx mPost;
	const idx mPostMin;
	const idx mMaxHop;
	const idx mRepay;
	const idx mSlack;
	const idx mMargin;
	const idx mMaxLength; // of a sequence
	const idx mMinGap;
	AlignedFloatBuffer mFadeIn;
	AlignedFloatBuffer mFadeOut;
	double mTempo = 1.0;
	// the source since priming, the last mRingFrames of it, by frame
	unsigned int mRingFrames = 0;
	AlignedFloatBuffer mRing;
	unsigned int mMaxAhead = 0; // source frames that may be fed ahead of the nominal position of the next frame to be pulled
	idx mFed = 0;
	// the output since priming: complete up to mStart, the next sequence's start, with the previous sequence's fading tail written past it
	const unsigned int mOutFrames;
	AlignedFloatBuffer mOut;
	idx mPulled = 0;
	idx mStart = 0;
	double mNominal = 0.0; // source position of output frame mStart
	bool mFirst = true;
	idx mPrevSource = 0;
	idx mPrevLength = 0;
	double mDebt = 0.0; // content position minus nominal position where the last anchored sequence ended, worked off from mDebtFrom on
	idx mDebtFrom = 0;
	std::array<idx, MAX_ONSETS> mOnsets{}; // source frames, ascending; those before mNextOnset have had their sequence
	unsigned int mOnsetCount = 0;
	unsigned int mNextOnset = 0;
	// detector
	const unsigned int mWindow;
	const unsigned int mAnalysisHop;
	const unsigned int mBins;
	AlignedFloatBuffer mHann;
	AlignedFloatBuffer mFrame;
	AlignedFloatBuffer mSpectrum;     // real parts, then imaginary parts
	AlignedFloatBuffer mLogMagnitude; // the last three frames
	signalsmith::linear::Pow2RealFFT<float> mFft;
	std::array<double, FLUX_FRAMES> mFlux{};
	idx mAnalysed = 0;        // STFT frames analysed
	double mScale = 0.0;      // the flux's recent maximum
	const double mScaleDecay; // per frame
	const unsigned int mEnvelopeFrames;
	const unsigned int mSlopeFrames;
	AlignedFloatBuffer mMono;
	AlignedFloatBuffer mEnvelope;
	// search scratch: the candidates' heads, contiguous per channel, the previous sequence's tail, and the per-candidate correlations and
	// energies
	const unsigned int mSearchFrames;
	AlignedFloatBuffer mSearch;
	AlignedFloatBuffer mReference;
	AlignedFloatBuffer mScore;
	AlignedFloatBuffer mEnergy;
};

TimeStretcher::WsolaEngine::WsolaEngine(unsigned int aChannels, float aSamplerate)
    : mChannels(aChannels),
      mHop(frames(HOP_SECONDS, aSamplerate)),
      mOverlap(frames(OVERLAP_SECONDS, aSamplerate)),
      mHalfSeek(frames(SEEK_SECONDS, aSamplerate) / 2),
      mPreTarget(frames(PRE_TARGET_SECONDS, aSamplerate)),
      mPreMax(frames(PRE_MAX_SECONDS, aSamplerate)),
      mPost(frames(POST_SECONDS, aSamplerate)),
      mPostMin(frames(POST_MIN_SECONDS, aSamplerate)),
      mMaxHop(frames(MAX_HOP_SECONDS, aSamplerate)),
      mRepay(frames(REPAY_SECONDS, aSamplerate)),
      mSlack(frames(ANCHOR_SLACK_SECONDS, aSamplerate)),
      mMargin(frames(ONSET_MARGIN_SECONDS, aSamplerate)),
      mMaxLength(mPreMax + mPost + mHop + mOverlap),
      mMinGap(frames(MIN_GAP_SECONDS, aSamplerate)),
      mFadeIn((unsigned int)mOverlap),
      mFadeOut((unsigned int)mOverlap),
      mOutFrames(nextPowerOfTwo((unsigned int)mMaxLength + 2 * SAMPLE_GRANULARITY)),
      mOut(mOutFrames * aChannels),
      mWindow(nextPowerOfTwo(frames(WINDOW_SECONDS, aSamplerate))),
      mAnalysisHop(mWindow / 4),
      mBins(std::min(mWindow / 2, (unsigned int)(MAX_HZ * mWindow / aSamplerate))),
      mHann(mWindow),
      mFrame(mWindow),
      mSpectrum(mWindow),
      mLogMagnitude(3 * mBins),
      mScaleDecay(std::exp(-(double)mAnalysisHop / (aSamplerate * SCALE_SECONDS))),
      mEnvelopeFrames(frames(ENVELOPE_SECONDS, aSamplerate)),
      mSlopeFrames(frames(SLOPE_SECONDS, aSamplerate)),
      mMono(mWindow / 2 + 2 * mAnalysisHop + mSlopeFrames + mEnvelopeFrames + 1),
      mEnvelope(mWindow / 2 + 2 * mAnalysisHop + mSlopeFrames + 1),
      mSearchFrames(2 * (unsigned int)mHalfSeek + (unsigned int)mOverlap),
      mSearch(mSearchFrames * aChannels),
      mReference((unsigned int)mOverlap * aChannels),
      mScore(2 * (unsigned int)mHalfSeek + 1),
      mEnergy(2 * (unsigned int)mHalfSeek + 1)
{
}

bool TimeStretcher::WsolaEngine::init()
{
	for (const AlignedFloatBuffer *buffer :
	     {&mFadeIn, &mFadeOut, &mOut, &mHann, &mFrame, &mSpectrum, &mLogMagnitude, &mMono, &mEnvelope, &mSearch, &mReference, &mScore, &mEnergy})
	{
		if (!buffer->mData)
			return false;
	}
	if (!mFft.resize(mWindow))
		return false;

	mLogMagnitude.clear();
	for (unsigned int j = 0; j < mOverlap; j++)
	{
		// raised cosine: keeps the level where the two sides carry the same waveform, which is what the search aims for
		mFadeIn.mData[j] = (float)(0.5 - 0.5 * std::cos(M_PI * (j + 0.5) / (double)mOverlap));
		mFadeOut.mData[j] = 1.0f - mFadeIn.mData[j];
	}
	for (unsigned int i = 0; i < mWindow; i++)
		mHann.mData[i] = (float)(0.5 - 0.5 * std::cos(2.0 * M_PI * i / mWindow));
	return true;
}

unsigned int TimeStretcher::WsolaEngine::lookahead(double aTempo) const
{
	// the onsets consulted when placing a sequence reach to the one after the next anchored one, and the detector reports an onset its delay
	// after it; the search reads candidates up to half the window past the nominal position, each a sequence long, plus the debt an anchored
	// sequence leaves when slowing down
	const double horizon = aTempo * (double)(mPreMax + mPost + mHop + mPreMax) + detectorDelay();
	const double reach = std::max(0.0, 1.0 - aTempo) * (double)(mPreMax + mPost) + (double)(mHalfSeek + mMaxLength);
	return (unsigned int)std::ceil(std::max(horizon, reach)) + LOOKAHEAD_SLACK;
}

unsigned int TimeStretcher::WsolaEngine::retention(double aTempo) const
{
	// a search reads back to half the window behind the nominal position, less the debt an anchored sequence leaves when speeding up, and
	// takes its reference from the previous sequence, up to the longest sequence's worth of source earlier
	return (unsigned int)std::ceil((double)mHalfSeek + std::max(0.0, aTempo - 1.0) * (double)(mPreMax + mPost) + aTempo * (double)mMaxLength) + LOOKAHEAD_SLACK;
}

bool TimeStretcher::WsolaEngine::reserve(double aTempo)
{
	// what the ring holds at most: the retention, what inputDeficit() lets in ahead, and a mix chunk's worth of source on top of it
	const unsigned int maxAhead = std::max(mMaxAhead, lookahead(aTempo) + LOOKAHEAD_SLACK);
	const unsigned int needed = nextPowerOfTwo(retention(aTempo) + maxAhead + (unsigned int)std::ceil(aTempo * SAMPLE_GRANULARITY));
	if (needed <= mRingFrames)
	{
		mMaxAhead = maxAhead;
		return true;
	}
	AlignedFloatBuffer bigger(needed * mChannels);
	if (!bigger.mData)
		return false;
	for (unsigned int ch = 0; ch < mChannels; ch++)
		for (idx i = std::max(mFed - mRingFrames, idx(0)); i < mFed; i++)
			lane(bigger, ch, needed)[(size_t)(i & (needed - 1))] = ring(ch)[ringSlot(i)];
	mRing.swap(bigger);
	mRingFrames = needed;
	mMaxAhead = maxAhead;
	return true;
}

float TimeStretcher::WsolaEngine::sourceAt(unsigned int aChannel, idx aIndex) const
{
	if (aIndex < 0)
		return 0.0f; // before the priming point
	SOLOUD_ASSERT(aIndex < mFed && aIndex + mRingFrames >= mFed);
	return mRing.mData[(size_t)aChannel * mRingFrames + ringSlot(aIndex)];
}

float TimeStretcher::WsolaEngine::monoAt(idx aIndex) const
{
	float sum = 0.0f;
	for (unsigned int ch = 0; ch < mChannels; ch++)
		sum += sourceAt(ch, aIndex);
	return sum / (float)mChannels;
}

void TimeStretcher::WsolaEngine::prime(float **aChannels, unsigned int aFrames)
{
	mFed = 0;
	mPulled = 0;
	mStart = 0;
	mNominal = 0.0;
	mFirst = true;
	mPrevSource = 0;
	mPrevLength = 0;
	mDebt = 0.0;
	mDebtFrom = 0;
	mOnsetCount = 0;
	mNextOnset = 0;
	mAnalysed = 0;
	mScale = 0.0;
	mFlux.fill(0.0);
	mLogMagnitude.clear();
	feed(aChannels, aFrames);
}

int TimeStretcher::WsolaEngine::inputDeficit() const
{
	// what is fed ahead of the nominal position of the next frame to be pulled, against what placing sequences from there needs
	const double ahead = (double)mFed - (mNominal - mTempo * (double)(mStart - mPulled));
	const double needed = lookahead(mTempo);
	if (ahead < needed)
		return (int)std::ceil(needed - ahead);
	// the output between what was pulled and the next sequence spans what the tempo was when it was made, and the source fed for it what it is
	// when it is pulled, so changing the tempo over and over could pile up any amount of source
	return ahead > mMaxAhead ? -(int)(ahead - mMaxAhead) : 0;
}

void TimeStretcher::WsolaEngine::process(float **aInputs, unsigned int aIn, float **aOutputs, unsigned int aOut)
{
	feed(aInputs, aIn);
	while (mStart < mPulled + aOut)
		commit();
	for (unsigned int ch = 0; ch < mChannels; ch++)
	{
		const float *out = lane(mOut, ch, mOutFrames);
		for (unsigned int j = 0; j < aOut; j++)
			aOutputs[ch][j] = out[outSlot(mPulled + j)];
	}
	mPulled += aOut;
}

void TimeStretcher::WsolaEngine::feed(float **aInputs, unsigned int aFrames)
{
	SOLOUD_ASSERT(aFrames <= mRingFrames);
	for (unsigned int ch = 0; ch < mChannels; ch++)
	{
		float *dest = ring(ch);
		for (unsigned int i = 0; i < aFrames; i++)
			dest[ringSlot(mFed + i)] = aInputs[ch][i];
	}
	mFed += aFrames;
	analyse();
}

void TimeStretcher::WsolaEngine::analyse()
{
	while (mAnalysed * mAnalysisHop + mWindow <= mFed)
	{
		const idx n = mAnalysed;
		const idx from = n * mAnalysisHop;
		for (unsigned int i = 0; i < mWindow; i++)
			mFrame.mData[i] = monoAt(from + i) * mHann.mData[i];
		float *real = mSpectrum.mData;
		float *imaginary = mSpectrum.mData + mWindow / 2;
		mFft.fft(mFrame.mData, real, imaginary);
		float *current = lane(mLogMagnitude, (unsigned int)(n % 3), mBins);
		current[0] = std::log1p(LOG_GAIN * std::abs(real[0]) * 2.0f / (float)mWindow); // imaginary[0] is the Nyquist bin
		for (unsigned int k = 1; k < mBins; k++)
			current[k] = std::log1p(LOG_GAIN * std::hypot(real[k], imaginary[k]) * 2.0f / (float)mWindow);
		double flux = 0.0;
		if (n >= 2)
		{
			const float *earlier = lane(mLogMagnitude, (unsigned int)((n - 2) % 3), mBins);
			for (unsigned int k = 0; k < mBins; k++)
			{
				float reference = earlier[k];
				if (k > 0)
					reference = std::max(reference, earlier[k - 1]);
				if (k + 1 < mBins)
					reference = std::max(reference, earlier[k + 1]);
				flux += std::max(0.0f, current[k] - reference);
			}
		}
		mFlux[(size_t)(n % FLUX_FRAMES)] = flux;
		mScale = std::max(flux, mScale * mScaleDecay);
		mAnalysed++;

		// with PEAK_FRAMES frames after it in, the frame that many back can be judged
		const idx m = n - PEAK_FRAMES;
		if (m < PAST_FRAMES)
			continue;
		const double candidate = mFlux[(size_t)(m % FLUX_FRAMES)];
		bool peak = true;
		for (idx q = m - PEAK_FRAMES; q <= m + PEAK_FRAMES && peak; q++)
			peak = mFlux[(size_t)(q % FLUX_FRAMES)] <= candidate;
		if (!peak)
			continue;
		double mean = 0.0;
		for (idx q = m - PAST_FRAMES; q <= m + PEAK_FRAMES; q++)
			mean += mFlux[(size_t)(q % FLUX_FRAMES)];
		mean /= FLUX_FRAMES;
		if (candidate >= mean + THRESHOLD * mScale)
			refine(m);
	}
}

void TimeStretcher::WsolaEngine::refine(idx aFrame)
{
	// the onset is somewhere in the frame's window or the hop before it; find the steepest rise of the level there
	const idx lo = std::max(aFrame * mAnalysisHop - mAnalysisHop, idx(0));
	const idx hi = aFrame * mAnalysisHop + mWindow / 2 + mAnalysisHop;
	const unsigned int span = (unsigned int)(hi - lo);
	float *mono = mMono.mData;
	float *envelope = mEnvelope.mData;
	for (unsigned int i = 0; i < span + mSlopeFrames + mEnvelopeFrames; i++)
		mono[i] = monoAt(lo + i);
	double sum = 0.0;
	for (unsigned int i = 0; i < mEnvelopeFrames; i++)
		sum += (double)mono[i] * mono[i];
	envelope[0] = (float)std::sqrt(sum / mEnvelopeFrames);
	for (unsigned int i = 1; i <= span + mSlopeFrames; i++)
	{
		sum += (double)mono[i + mEnvelopeFrames - 1] * mono[i + mEnvelopeFrames - 1] - (double)mono[i - 1] * mono[i - 1];
		envelope[i] = (float)std::sqrt(std::max(sum, 0.0) / mEnvelopeFrames);
	}
	unsigned int best = 0;
	float bestSlope = -1.0f;
	for (unsigned int i = 0; i <= span; i++)
	{
		const float slope = envelope[i + mSlopeFrames] - envelope[i];
		if (slope > bestSlope)
		{
			bestSlope = slope;
			best = i;
		}
	}
	const float mid = 0.5f * (envelope[best] + envelope[best + mSlopeFrames]);
	unsigned int at = best;
	while (at < best + mSlopeFrames && envelope[at] < mid)
		at++;
	// envelope[at] is the level of the audio up to, and including, the sample mEnvelopeFrames past its index: a lone impulse lands exactly
	addOnset(lo + at + mEnvelopeFrames - 1);
}

void TimeStretcher::WsolaEngine::addOnset(idx aSource)
{
	idx *begin = mOnsets.data();
	idx *end = begin + mOnsetCount;
	idx *at = std::lower_bound(begin, end, aSource);
	if ((at != end && *at - aSource < mMinGap) || (at != begin && aSource - *(at - 1) < mMinGap))
		return;
	if (mOnsetCount == MAX_ONSETS)
	{
		// full: the oldest goes, or this one if it would be the oldest
		if (at == begin)
			return;
		memmove(begin, begin + 1, (size_t)(end - begin - 1) * sizeof(idx));
		at--;
		end--;
		mOnsetCount--;
		if (mNextOnset > 0)
			mNextOnset--;
	}
	memmove(at + 1, at, (size_t)(end - at) * sizeof(idx));
	*at = aSource;
	mOnsetCount++;
	if ((unsigned int)(at - begin) < mNextOnset)
		mNextOnset++; // behind the scheduler already: it plays where it falls
}

bool TimeStretcher::WsolaEngine::onsetIn(idx aFrom, idx aTo) const
{
	const idx *end = mOnsets.data() + mOnsetCount;
	const idx *at = std::lower_bound(mOnsets.data(), end, aFrom);
	return at != end && *at < aTo;
}

void TimeStretcher::WsolaEngine::commit()
{
	// onsets no search can reach any more are forgotten
	const double keepFrom = mNominal - retention(mTempo);
	while (mNextOnset > 0 && (double)mOnsets[0] < keepFrom)
	{
		memmove(mOnsets.data(), mOnsets.data() + 1, (size_t)(mOnsetCount - 1) * sizeof(idx));
		mOnsetCount--;
		mNextOnset--;
	}

	const idx start = mStart;
	auto outputTimeOf = [&](idx aSource) { return start + std::llround(((double)aSource - mNominal) / mTempo); };
	bool anchored = false;
	idx source = 0;
	idx length = 0;
	while (mNextOnset < mOnsetCount)
	{
		const idx onset = mOnsets[mNextOnset];
		const idx distance = outputTimeOf(onset) - start;
		if (distance < mOverlap)
		{
			// too close for a sequence of its own: it plays where it falls
			mNextOnset++;
			continue;
		}
		if (distance > mPreMax)
			break;
		const idx pre = distance;
		length = pre + mPost + mOverlap;
		if (mNextOnset + 1 < mOnsetCount)
		{
			// hand over to the next onset's own sequence where it can still get a pre-roll of at least the crossfade
			const idx next = outputTimeOf(mOnsets[mNextOnset + 1]);
			const idx lo = std::max(start + pre + mPostMin, next - mPreMax);
			const idx hi = std::min(start + pre + mPost + mHop, next - mOverlap);
			if (lo <= hi)
				length = std::clamp(next - mPreTarget, lo, hi) - start + mOverlap;
		}
		const idx onTime = onset - pre;
		source = mFirst ? onTime : search(onTime - mSlack, onTime, std::min(onTime + mSlack, onset - mOverlap), length, onset);
		anchored = true;
		mNextOnset++;
		break;
	}
	if (!anchored)
	{
		// a normal sequence, its hop chosen so that the next sequence starts where the next onset wants its anchored one to
		idx hop = mHop;
		if (mNextOnset < mOnsetCount)
		{
			const idx want = outputTimeOf(mOnsets[mNextOnset]) - mPreTarget - start;
			if (want <= mMaxHop)
				hop = std::clamp(want, mOverlap, mMaxHop);
		}
		length = hop + mOverlap;
		const double debt = mDebt * std::max(0.0, 1.0 - (double)(start - mDebtFrom) / (double)mRepay);
		const idx centre = std::llround(mNominal + debt);
		source = mFirst ? 0 : search(centre - mHalfSeek, centre, centre + mHalfSeek, length, -1);
	}
	write(start, source, length, !mFirst);
	const idx advance = length - mOverlap;
	if (anchored)
	{
		mDebtFrom = start + advance;
		mDebt = (double)(source + advance) - (mNominal + mTempo * (double)advance);
	}
	mNominal += mTempo * (double)advance;
	mStart += advance;
	mPrevSource = source;
	mPrevLength = length;
	mFirst = false;
}

idx TimeStretcher::WsolaEngine::search(idx aFrom, idx aCentre, idx aTo, idx aLength, idx aHeld)
{
	const unsigned int count = (unsigned int)(aTo - aFrom) + 1;
	const unsigned int overlap = (unsigned int)mOverlap;
	const unsigned int span = count - 1 + overlap;
	SOLOUD_ASSERT(span <= mSearchFrames);
	for (unsigned int ch = 0; ch < mChannels; ch++)
	{
		float *window = lane(mSearch, ch, mSearchFrames);
		for (unsigned int i = 0; i < span; i++)
			window[i] = sourceAt(ch, aFrom + i);
		float *reference = lane(mReference, ch, overlap);
		for (unsigned int i = 0; i < overlap; i++)
			reference[i] = sourceAt(ch, mPrevSource + mPrevLength - overlap + i);
	}
	// each candidate's correlation with the previous sequence's continuation over its first overlap frames, normalised by the candidate's
	// energy there (the reference's is the same for all)
	float *score = mScore.mData;
	float *energy = mEnergy.mData;
	scoreCandidates(mSearch.mData, mSearchFrames, mReference.mData, overlap, mChannels, overlap, count, score, energy);
	double best = -std::numeric_limits<double>::infinity();
	double bestAny = best;
	unsigned int bestAt = (unsigned int)(aCentre - aFrom);
	unsigned int bestAnyAt = bestAt;
	for (unsigned int j = 0; j < count; j++)
	{
		const idx candidate = aFrom + j;
		const double t = (double)(candidate - aCentre) / (double)(aCentre - aFrom);
		const double s = (score[j] / std::sqrt(energy[j] + ENERGY_EPSILON) + SCORE_BIAS) * (1.0 - CENTRE_BIAS * t * t);
		if (s > bestAny)
		{
			bestAny = s;
			bestAnyAt = j;
		}
		// a candidate may not play an onset it doesn't hold (replaying one, or pre-playing the next), unless none can avoid it
		const idx playFrom = candidate + overlap / 2 - mMargin;
		const idx playTo = candidate + aLength - overlap / 2 + mMargin;
		const bool clear = aHeld < 0 ? !onsetIn(playFrom, playTo) : !onsetIn(playFrom, aHeld) && !onsetIn(aHeld + 1, playTo);
		if (s > best && clear)
		{
			best = s;
			bestAt = j;
		}
	}
	return aFrom + (best > -std::numeric_limits<double>::infinity() ? bestAt : bestAnyAt);
}

void TimeStretcher::WsolaEngine::write(idx aStart, idx aSource, idx aLength, bool aFadeHead)
{
	const idx tail = aLength - mOverlap;
	for (unsigned int ch = 0; ch < mChannels; ch++)
	{
		float *out = lane(mOut, ch, mOutFrames);
		for (idx j = 0; j < aLength; j++)
		{
			const float v = sourceAt(ch, aSource + j);
			float &slot = out[outSlot(aStart + j)];
			if (j < mOverlap && aFadeHead)
				slot += v * mFadeIn.mData[j]; // onto the previous sequence's fading tail
			else if (j >= tail)
				slot = v * mFadeOut.mData[j - tail];
			else
				slot = v;
		}
	}
}

TimeStretcher::TimeStretcher(unsigned int aChannels, float aSamplerate)
    : mPassThrough(new (std::nothrow) PassThroughEngine(aChannels)),
      mChannels(aChannels),
      mSamplerate(aSamplerate),
      mInput(2 * READ_CHUNK * aChannels),
      mJoinFrames(std::max(frames(JOIN_SECONDS, aSamplerate), 1u)),
      mJoinSlack(frames(JOIN_SLACK_SECONDS, aSamplerate)),
      mTail(mJoinFrames * aChannels),
      mJoinScore(2 * (2 * mJoinSlack + 1)),
      mJoined(mJoinFrames)
{
}

TimeStretcher::~TimeStretcher() = default;

bool TimeStretcher::lacksPhaseVocoder(double aLowestTempo, float aPitch) const
{
	return !mPhaseVocoder && (aPitch != 1.0f || std::min(aLowestTempo, mLowestTempo) < 1.0);
}

bool TimeStretcher::lacksWsola(double aHighestTempo, float aPitch) const
{
	return !mWsola && aPitch == 1.0f && std::max(aHighestTempo, mHighestTempo) > 1.0;
}

void TimeStretcher::takeEngines(TimeStretcher &aOther)
{
	if (!mPhaseVocoder)
		mPhaseVocoder = std::move(aOther.mPhaseVocoder);
	if (!mWsola)
		mWsola = std::move(aOther.mWsola);
}

bool TimeStretcher::reserve(double aLowestTempo, double aHighestTempo, float aPitch)
{
	if (!mPassThrough || !mInput.mData || !mTail.mData || !mJoinScore.mData)
		return false;
	const double highest = std::max(aHighestTempo, mHighestTempo);
	// everything that depends on the tempo is at most this long, give or take a few seconds
	if (highest * mSamplerate > MAX_BUFFER_FRAMES)
		return false;

	std::unique_ptr<PhaseVocoderEngine> newPhaseVocoder;
	if (lacksPhaseVocoder(aLowestTempo, aPitch))
	{
		newPhaseVocoder.reset(new (std::nothrow) PhaseVocoderEngine());
		if (!newPhaseVocoder || !newPhaseVocoder->init(mChannels, mSamplerate))
			return false;
	}
	std::unique_ptr<WsolaEngine> newWsola;
	if (lacksWsola(aHighestTempo, aPitch))
	{
		newWsola.reset(new (std::nothrow) WsolaEngine(mChannels, mSamplerate));
		if (!newWsola || !newWsola->init())
			return false;
	}
	const PhaseVocoderEngine *phaseVocoder = newPhaseVocoder ? newPhaseVocoder.get() : mPhaseVocoder.get();
	WsolaEngine *wsola = newWsola ? newWsola.get() : mWsola.get();
	if (wsola && !wsola->reserve(highest))
		return false;

	// what either engine holds in flight, the slack on both sides of a join, and the source of a mix chunk and of the tail a join renders ahead
	const unsigned int inFlight = std::max(phaseVocoder ? phaseVocoder->primeLength(highest) : 0u, wsola ? wsola->primeLength(highest) : 0u);
	const unsigned int held = inFlight + 2 * mJoinSlack + (unsigned int)std::ceil(highest * (SAMPLE_GRANULARITY + mJoinFrames)) + READ_CHUNK;
	// and as much again, so that the frames still needed only have to be moved back to the front once in a while, and for what changes of tempo
	// can add to what the time-domain engine holds
	const unsigned int needed = 2 * held;
	if (needed > mSourceFrames)
	{
		AlignedFloatBuffer bigger(needed * mChannels);
		if (!bigger.mData)
			return false;
		if (mPrimed)
		{
			for (unsigned int ch = 0; ch < mChannels; ch++)
				memcpy(lane(bigger, ch, needed), lane(mSource, ch, mSourceFrames), (size_t)(mRead - mSourceStart) * sizeof(float));
		}
		mSource.swap(bigger);
		mSourceFrames = needed;
	}

	if (newPhaseVocoder)
		mPhaseVocoder = std::move(newPhaseVocoder);
	if (newWsola)
		mWsola = std::move(newWsola);
	mLowestTempo = std::min(aLowestTempo, mLowestTempo);
	mHighestTempo = highest;
	return true;
}

TimeStretcher::Engine *TimeStretcher::wantedEngine() const
{
	if (mPitch != 1.0f || mTempo < 1.0)
		return mPhaseVocoder.get();
	if (mTempo > 1.0)
		return mWsola.get();
	return mPassThrough.get();
}

bool TimeStretcher::isTimeDomain() const
{
	return mPrimed && mEngine == mWsola.get();
}

void TimeStretcher::addSegment(double aStart, double aTempo)
{
	if (mSegmentCount > 0 && (aStart - mSegments[mSegmentCount - 1].mStart < SEGMENT_MERGE_FRAMES || mSegmentCount == MAX_SEGMENTS))
	{
		mSegments[mSegmentCount - 1].mTempo = aTempo;
		return;
	}
	mSegments[mSegmentCount++] = {.mStart = aStart, .mTempo = aTempo};
}

double TimeStretcher::outputSpan(double aFrom, double aTo) const
{
	double span = 0.0;
	for (unsigned int i = 0; i < mSegmentCount; i++)
	{
		const double begin = i == 0 ? aFrom : std::max(aFrom, mSegments[i].mStart);
		const double end = i + 1 < mSegmentCount ? std::min(aTo, mSegments[i + 1].mStart) : aTo;
		if (end > begin)
			span += (end - begin) * mSegments[i].mTempo;
	}
	return span;
}

double TimeStretcher::outputIndexOf(double aIndex) const
{
	// the frames in flight come out from mProduced on, spanning the segments from there
	double remaining = std::max(aIndex - mSpanProduced, 0.0);
	double index = (double)mProduced;
	unsigned int i = 0;
	while (i + 1 < mSegmentCount && mSegments[i + 1].mStart <= index)
		i++;
	for (;; i++)
	{
		const double end = i + 1 < mSegmentCount ? mSegments[i + 1].mStart : std::numeric_limits<double>::infinity();
		const double length = (end - index) * mSegments[i].mTempo;
		if (remaining <= length)
			return index + remaining / mSegments[i].mTempo;
		remaining -= length;
		index = end;
	}
}

double TimeStretcher::queuedSpan(unsigned int aFill, double aFrom, double aTo) const
{
	// the last queued frame is the last one produced
	return outputSpan((double)mProduced - ((double)aFill - aFrom), (double)mProduced - ((double)aFill - aTo));
}

void TimeStretcher::invalidate()
{
	mPrimed = false;
	mEnded = false;
	mDrained = false;
}

float *TimeStretcher::sourceAt(unsigned int aChannel, idx aIndex) const
{
	return lane(mSource, aChannel, mSourceFrames) + (aIndex - mSourceStart);
}

// Queues the voice's pending loop wrap where the audio from the loop point on will land: this many frames past the end of the queue (the
// frames produced in the current produce() count as not queued yet). One that has come out already stays where it is
void TimeStretcher::placeWrap(AudioSourceInstance *aVoice) const
{
	if ((double)mReadAtWrap < mSpanProduced)
		return;
	const double ahead = outputIndexOf((double)mReadAtWrap) - (double)mProduced;
	aVoice->mLoopWrapIndex = aVoice->mResampleBufferFill + (unsigned int)std::lround(ahead);
}

void TimeStretcher::readUpTo(AudioSourceInstance *aVoice, idx aEnd)
{
	while (mRead < aEnd)
	{
		const unsigned int count = (unsigned int)std::min<idx>(aEnd - mRead, READ_CHUNK);
		if (mRead - mSourceStart + count > mSourceFrames)
		{
			// a join goes back to the slack before what has come out at most
			const idx keepFrom = std::clamp((idx)mSpanProduced - mJoinSlack, mSourceStart, mFed);
			for (unsigned int ch = 0; ch < mChannels; ch++)
				memmove(lane(mSource, ch, mSourceFrames), sourceAt(ch, keepFrom), (size_t)(mRead - keepFrom) * sizeof(float));
			mSourceStart = keepFrom;
			SOLOUD_ASSERT(mRead - mSourceStart + count <= mSourceFrames);
		}

		unsigned int got = 0;
		if (!mEnded)
		{
			unsigned int wrapOffset = UINT_MAX;
			double wrapFrame = 0.0;
			got = Soloud::readSourceFrames_internal(aVoice, mInput.mData, count, count, mInput.mData + (size_t)READ_CHUNK * mChannels, READ_CHUNK * mChannels,
			                                        wrapOffset, wrapFrame);
			if (wrapOffset != UINT_MAX)
			{
				mReadAtWrap = mRead + wrapOffset;
				aVoice->mLoopWrapPending = true;
				aVoice->mLoopWrapFrame = wrapFrame;
				placeWrap(aVoice);
				mEngine->anchor(mReadAtWrap - mEngineStart);
			}
			if (got < count)
			{
				mEnded = true;
				mSourceEnd = mRead + got;
				mEngine->anchor(mSourceEnd - mEngineStart);
			}
		}
		for (unsigned int ch = 0; ch < mChannels; ch++)
		{
			float *dest = sourceAt(ch, mRead);
			memcpy(dest, mInput.mData + (size_t)ch * count, got * sizeof(float));
			memset(dest + got, 0, (count - got) * sizeof(float));
		}
		mRead += count;
	}
}

void TimeStretcher::start(AudioSourceInstance *aVoice)
{
	// what is queued is the source as it is, so it counts as passed through
	const unsigned int queued = aVoice->mResampleBufferFill - aVoice->mResampleBufferPos;
	mProduced = queued;
	mSpanProduced = queued;
	mSourceStart = queued;
	mRead = queued;
	mFed = queued;
	if (aVoice->mLoopWrapPending)
		mReadAtWrap = (idx)aVoice->mLoopWrapIndex - aVoice->mResampleBufferPos;
	mSegments[0] = {.mStart = 0.0, .mTempo = 1.0};
	mSegmentCount = 1;
	mJoined = mJoinFrames;
	mEnded = false;
	mDrained = false;
	mEngine = mPassThrough.get();
	mEngineTempo = 1.0;
	mCarry = 0.0;
	if (queued == 0)
	{
		// nothing to carry on from
		mSegments[0].mTempo = mTempo;
		prime(aVoice, 0);
	}
	mPrimed = true;
}

void TimeStretcher::prime(AudioSourceInstance *aVoice, idx aStart)
{
	mEngine = wantedEngine();
	mEngineTempo = mTempo;
	mEnginePitch = mPitch;
	mEngine->setTempo(mEngineTempo);
	mEngine->setPitch(mEnginePitch);
	mCarry = 0.0;
	mEngineStart = aStart;
	// what readUpTo() may not drop from here on
	mFed = aStart;

	const unsigned int length = mEngine->primeLength(mEngineTempo);
	readUpTo(aVoice, aStart + length);
	float *channels[MAX_CHANNELS];
	for (unsigned int ch = 0; ch < mChannels; ch++)
		channels[ch] = sourceAt(ch, aStart);
	mEngine->prime(channels, length);
	mFed = aStart + length;
	// the discontinuities in what has been read, announced now that the engine starts afresh
	if (aVoice->mLoopWrapPending && mReadAtWrap >= aStart)
		mEngine->anchor(mReadAtWrap - aStart);
	if (mEnded && mSourceEnd >= aStart)
		mEngine->anchor(mSourceEnd - aStart);
}

idx TimeStretcher::joinPoint(idx aNominal)
{
	// not so far that the position would stand still or go back over the crossfade
	const idx slack = std::min<idx>(mJoinSlack, (idx)(0.5 * mTempo * mJoinFrames));
	const idx from = std::max(aNominal - slack, mSourceStart);
	const idx to = std::max(std::min(aNominal + slack, mRead - mJoinFrames), from);
	const unsigned int count = (unsigned int)(to - from) + 1;
	float *score = mJoinScore.mData;
	float *energy = score + count;
	scoreCandidates(sourceAt(0, from), mSourceFrames, mTail.mData, mJoinFrames, mChannels, mJoinFrames, count, score, energy);
	unsigned int best = 0;
	double bestScore = -std::numeric_limits<double>::infinity();
	for (unsigned int j = 0; j < count; j++)
	{
		const double s = score[j] / std::sqrt(energy[j] + ENERGY_EPSILON);
		// of equals (silence), the one closest to the nominal position
		if (s > bestScore || (s == bestScore && std::abs(from + j - aNominal) < std::abs(from + best - aNominal)))
		{
			bestScore = s;
			best = j;
		}
	}
	double tailEnergy = 0.0;
	for (unsigned int i = 0; i < mJoinFrames * mChannels; i++)
		tailEnergy += (double)mTail.mData[i] * mTail.mData[i];
	mJoinCorrelation = (float)std::clamp(bestScore / std::sqrt(tailEnergy + ENERGY_EPSILON), 0.0, 1.0);
	return from + best;
}

void TimeStretcher::join(AudioSourceInstance *aVoice)
{
	// what the current engine would play next is what the wanted one fades in over
	render(aVoice, mTail.mData, mJoinFrames, mJoinFrames);
	idx start = std::llround(mSpanProduced);
	if (mEngine == mPassThrough.get())
		mJoinCorrelation = 1.0f; // the source itself: there is nothing to line up
	else
		start = joinPoint(start);

	// from here on the output follows the wanted engine's tempo, and over the crossfade makes up for the distance the join was moved by
	while (mSegmentCount > 1 && mSegments[mSegmentCount - 1].mStart >= (double)mProduced)
		mSegmentCount--;
	SOLOUD_ASSERT(mSegmentCount + 2 <= MAX_SEGMENTS);
	mSegments[mSegmentCount++] = {.mStart = (double)mProduced, .mTempo = mTempo + ((double)start - mSpanProduced) / mJoinFrames};
	mSegments[mSegmentCount++] = {.mStart = (double)(mProduced + mJoinFrames), .mTempo = mTempo};
	mJoined = 0;
	if (aVoice->mLoopWrapPending)
		placeWrap(aVoice);
	prime(aVoice, start);
}

void TimeStretcher::render(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aFrames, unsigned int aStride)
{
	const double owed = aFrames * mEngineTempo + mCarry;
	const int whole = (int)owed;
	mCarry = owed - whole;
	const unsigned int need = (unsigned int)std::max(whole + mEngine->inputDeficit(), 0);

	// the source frames come in over reads of at most READ_CHUNK each, with the output split in proportion, and each read's share goes through
	// process() in slices of at most PROCESS_CHUNK output frames: the phase vocoder places its analysis blocks linearly across each call's
	// input, so a call with no input or no output would bunch them up
	const unsigned int reads = std::max(1u, (need + READ_CHUNK - 1) / READ_CHUNK);
	unsigned int fedNow = 0;
	unsigned int producedNow = 0;
	float *inputs[MAX_CHANNELS];
	float *outputs[MAX_CHANNELS];
	for (unsigned int r = 1; r <= reads; r++)
	{
		const unsigned int inChunk = (unsigned int)((uint64_t)need * r / reads) - fedNow;
		const unsigned int outChunk = (unsigned int)((uint64_t)aFrames * r / reads) - producedNow;
		readUpTo(aVoice, mFed + inChunk);
		const unsigned int slices = std::max(1u, (outChunk + PROCESS_CHUNK - 1) / PROCESS_CHUNK);
		unsigned int inDone = 0;
		unsigned int outDone = 0;
		for (unsigned int j = 1; j <= slices; j++)
		{
			const unsigned int in = (unsigned int)((uint64_t)inChunk * j / slices) - inDone;
			const unsigned int out = (unsigned int)((uint64_t)outChunk * j / slices) - outDone;
			for (unsigned int ch = 0; ch < mChannels; ch++)
			{
				inputs[ch] = sourceAt(ch, mFed + inDone);
				outputs[ch] = aBuffer + (size_t)ch * aStride + producedNow + outDone;
			}
			mEngine->process(inputs, in, outputs, out);
			inDone += in;
			outDone += out;
		}
		mFed += inChunk;
		fedNow += inChunk;
		producedNow += outChunk;
	}
}

unsigned int TimeStretcher::produce(AudioSourceInstance *aVoice, float *aBuffer, unsigned int aFrames, unsigned int aStride)
{
	if (!mPrimed)
		start(aVoice);
	if (mDrained || aFrames == 0)
		return 0;

	if (mJoined == mJoinFrames)
	{
		if (mEngine != wantedEngine())
			join(aVoice);
		else if (mTempo != mEngineTempo || mPitch != mEnginePitch)
		{
			// what the engine has already made keeps the old spacing
			if (mTempo != mEngineTempo)
			{
				addSegment((double)(mProduced + mEngine->outputLatency()), mTempo);
				if (aVoice->mLoopWrapPending)
					placeWrap(aVoice);
			}
			mEngineTempo = mTempo;
			mEnginePitch = mPitch;
			mEngine->setTempo(mEngineTempo);
			mEngine->setPitch(mEnginePitch);
		}
	}

	render(aVoice, aBuffer, aFrames, aStride);
	if (mJoined < mJoinFrames)
	{
		const unsigned int count = std::min(mJoinFrames - mJoined, aFrames);
		for (unsigned int i = 0; i < count; i++)
		{
			const float in = (float)(0.5 - 0.5 * std::cos(M_PI * (mJoined + i + 0.5) / mJoinFrames));
			const float out = 1.0f - in;
			// keeps the level whether the two sides carry the same waveform or not
			const float gain = 1.0f / std::sqrt(in * in + out * out + 2.0f * mJoinCorrelation * in * out);
			for (unsigned int ch = 0; ch < mChannels; ch++)
			{
				float &sample = aBuffer[(size_t)ch * aStride + i];
				sample = gain * (in * sample + out * mTail.mData[(size_t)ch * mJoinFrames + mJoined + i]);
			}
		}
		mJoined += count;
	}

	// once the source has ended, what comes out past its last audio is the padding's
	unsigned int producedNow = aFrames;
	if (mEnded)
	{
		const idx realEnd = (idx)std::ceil(outputIndexOf((double)mSourceEnd));
		if (mProduced + producedNow >= realEnd)
		{
			producedNow = realEnd > mProduced ? (unsigned int)(realEnd - mProduced) : 0;
			mDrained = true;
		}
	}
	mSpanProduced += outputSpan((double)mProduced, (double)(mProduced + producedNow));
	mProduced += producedNow;
	// segments only the queue could still refer to are kept
	while (mSegmentCount > 1 && mSegments[1].mStart + AudioSourceInstance::RESAMPLE_BUFFER_SIZE < (double)mProduced)
	{
		for (unsigned int i = 1; i < mSegmentCount; i++)
			mSegments[i - 1] = mSegments[i];
		mSegmentCount--;
	}
	return producedNow;
}
} // namespace SoLoud
