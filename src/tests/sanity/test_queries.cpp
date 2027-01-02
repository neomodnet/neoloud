#include "sanity.h"

#include "soloud_bus.h"
#include "soloud_queue.h"
#include "soloud_thread.h"
#include "soloud_timestretch.h"
#include "soloud_wavstream.h"

#include <atomic>
#include <functional>

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)

namespace
{
constexpr unsigned int RATE = 44100;
constexpr unsigned int BUF = 512;

// silence that calls back from inside the engine
struct HookSource : SoLoud::AudioSource
{
	std::function<void()> onAudio;
	std::function<void()> onDestroy;

	struct Instance : SoLoud::AudioSourceInstance
	{
		HookSource *mParent;
		Instance(HookSource *aParent)
		    : mParent(aParent)
		{
		}
		~Instance() override
		{
			if (mParent->onDestroy)
				mParent->onDestroy();
		}
		unsigned int getAudio(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize) override
		{
			for (unsigned int i = 0; i < aSamplesToRead; i++)
				aBuffer[i] = 0;
			if (mParent->onAudio)
				mParent->onAudio();
			return aSamplesToRead;
		}
		bool hasEnded() override { return false; }
		SoLoud::result rewind() override { return SoLoud::SO_NO_ERROR; }
	};

	HookSource() { mBaseSamplerate = (float)RATE; }
	~HookSource() override { stop(); }
	SoLoud::AudioSourceInstance *createInstance() override { return new Instance(this); }
};

// every getter against the state of the voice itself
bool matchesVoice(SoLoud::Soloud &aSoloud, SoLoud::handle aHandle)
{
	const SoLoud::AudioSourceInstance *voice = aSoloud.mVoice[(aHandle & 0xfff) - 1];
	using Flags = SoLoud::AudioSourceInstance;
	aSoloud.calcActiveVoices_internal();
	return aSoloud.isValidVoiceHandle(aHandle) && aSoloud.getActiveVoiceCount() == aSoloud.mActiveVoiceCount &&
	       aSoloud.getPause(aHandle) == !!(voice->mFlags & Flags::PAUSED) && aSoloud.getLooping(aHandle) == !!(voice->mFlags & Flags::LOOPING) &&
	       aSoloud.getProtectVoice(aHandle) == !!(voice->mFlags & Flags::PROTECTED) && aSoloud.getAutoStop(aHandle) == !(voice->mFlags & Flags::DISABLE_AUTOSTOP) &&
	       aSoloud.getVolume(aHandle) == voice->mSetVolume && aSoloud.getOverallVolume(aHandle) == voice->mOverallVolume && aSoloud.getPan(aHandle) == voice->mPan &&
	       aSoloud.getSamplerate(aHandle) == voice->mBaseSamplerate && aSoloud.getRelativePlaySpeed(aHandle) == voice->mSetRelativePlaySpeed &&
	       aSoloud.getTempo(aHandle) == (voice->mStretcher ? (float)voice->mStretcher->getTempo() : 1.0f) &&
	       aSoloud.getPitchShift(aHandle) == (voice->mStretcher ? voice->mStretcher->getPitch() : 1.0f) && aSoloud.getStreamTime(aHandle) == voice->mStreamTime &&
	       aSoloud.getStreamPosition(aHandle) == voice->mStreamPosition && aSoloud.getLoopPoint(aHandle) == voice->mLoopPoint &&
	       aSoloud.getLoopCount(aHandle) == voice->mLoopCount;
}

void testMatching()
{
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	std::vector<float> samples(RATE / 10, 0.1f);
	SoLoud::Wav wav;
	wav.loadRawWave(samples.data(), (unsigned int)samples.size(), (float)RATE, 1, true, false);
	wav.setLooping(true);
	float out[BUF * 2];

	SoLoud::handle h = soloud.play(wav, 0.5f, 0.25f, true);
	const std::function<void()> steps[] = {
	    [] {},
	    [&] { soloud.setPause(h, false); },
	    [&] { soloud.mix(out, BUF); },
	    [&] { soloud.setVolume(h, 0.7f); },
	    [&] { soloud.setPan(h, -0.5f); },
	    [&] { soloud.setProtectVoice(h, true); },
	    [&] { soloud.setAutoStop(h, false); },
	    [&] { soloud.setLoopPoint(h, 0.01); },
	    [&] { soloud.setRelativePlaySpeed(h, 1.5f); },
	    [&] { soloud.setSamplerate(h, 22050.0f); },
	    [&] { soloud.setTempo(h, 1.25f); },
	    [&] { soloud.setPitchShift(h, 1.1f); },
	    [&] { soloud.mix(out, BUF); },
	    [&] { soloud.seek(h, 0.05); },
	    [&] { soloud.setPauseAll(true); },
	    [&] { soloud.setPauseAll(false); },
	    [&] { soloud.setInaudibleBehavior(h, true, false); },
	    [&] { soloud.setMaxActiveVoiceCount(1); },
	    [&] {
		    soloud.fadeVolume(h, 0.1f, 1.0);
		    soloud.fadePan(h, 0.3f, 1.0);
		    soloud.fadeRelativePlaySpeed(h, 0.8f, 1.0);
		    soloud.fadeTempo(h, 0.9f, 1.0);
	    },
	    [&] {
		    for (int i = 0; i < 40; i++)
			    soloud.mix(out, BUF);
	    },
	    [&] { soloud.schedulePause(h, 0.001); },
	    [&] { soloud.mix(out, BUF); },
	};
	for (const auto &step : steps)
	{
		step();
		CHECK(matchesVoice(soloud, h));
	}
	CHECK(soloud.getLoopCount(h) > 0);
	CHECK(soloud.getPause(h));

	// a group reports its first voice
	SoLoud::handle second = soloud.play(wav, 0.9f);
	SoLoud::handle group = soloud.createVoiceGroup();
	CHECK(soloud.getVolume(group) == 0.0f);
	soloud.addVoiceToGroup(group, second);
	soloud.addVoiceToGroup(group, h);
	soloud.setVolume(group, 0.6f);
	CHECK(soloud.getVolume(group) == 0.6f && soloud.getVolume(h) == 0.6f && soloud.getVolume(second) == 0.6f);
	CHECK(!soloud.getPause(group));
	// and fades each voice from where it is
	soloud.setVolume(second, 0.2f);
	soloud.setPause(h, false);
	soloud.fadeVolume(group, 1.0f, 1.0);
	soloud.mix(out, BUF);
	CHECK(soloud.getVolume(h) > 0.6f && soloud.getVolume(second) > 0.2f && soloud.getVolume(second) < 0.6f);
	soloud.setPause(h, true);
	CHECK(!soloud.isValidVoiceHandle(group));
	CHECK(soloud.getVoiceCount() == 2 && soloud.countAudioSource(wav) == 2);

	soloud.stop(second);
	CHECK(!soloud.isVoiceGroupEmpty(group));
	CHECK(soloud.getPause(group));
	soloud.destroyVoiceGroup(group);

	SoLoud::handle positional = soloud.play3d(wav, 10.0f, 0.0f, 0.0f);
	CHECK(matchesVoice(soloud, positional));
	soloud.set3dSourceMinMaxDistance(positional, 1.0f, 20.0f);
	soloud.set3dSourceAttenuation(positional, SoLoud::AudioSource::LINEAR_DISTANCE, 1.0f);
	soloud.update3dAudio();
	CHECK(soloud.getOverallVolume(positional) < 1.0f);
	CHECK(matchesVoice(soloud, positional));

	SoLoud::Bus bus;
	soloud.play(bus);
	bus.annexSound(positional);
	CHECK(bus.getActiveVoiceCount() == 1);
	bus.stop();
	CHECK(!soloud.isValidVoiceHandle(positional));

	soloud.stop(h);
	CHECK(!soloud.isValidVoiceHandle(h));
	CHECK(soloud.getVoiceCount() == 0 && soloud.getActiveVoiceCount() == 0 && soloud.countAudioSource(wav) == 0);
	CHECK(soloud.getVolume(h) == 0.0f && soloud.getRelativePlaySpeed(h) == 1.0f && soloud.getTempo(h) == 1.0f && !soloud.getAutoStop(h));

	// no slot at all
	for (SoLoud::handle bad : {0u, 0x1000u, 0x1fffu, 0xfffff000u, 0xffffffffu})
	{
		CHECK(!soloud.isValidVoiceHandle(bad) && soloud.getStreamPosition(bad) == 0.0);
	}
	soloud.deinit();
}

// voices that play without being among the active ones still keep time, advance and fade
void testInactive()
{
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	HookSource source;
	float out[BUF * 2];
	soloud.setMaxActiveVoiceCount(1);

	soloud.play(source, 1.0f);
	const SoLoud::handle idle = soloud.play(source, 0.5f);
	const SoLoud::handle fading = soloud.play(source, 0.5f);
	const SoLoud::handle pausing = soloud.play(source, 0.5f);
	const SoLoud::handle stopping = soloud.play(source, 0.5f);
	const SoLoud::handle paused = soloud.play(source, 0.5f, 0.0f, true);
	soloud.fadeVolume(fading, 0.1f, 1.0);
	soloud.fadePan(fading, 0.3f, 1.0);
	soloud.fadeRelativePlaySpeed(fading, 0.8f, 1.0);
	soloud.fadeTempo(fading, 0.9f, 1.0);
	soloud.schedulePause(pausing, 0.001);
	soloud.scheduleStop(stopping, 0.001);
	for (int i = 0; i < 3; i++)
	{
		soloud.mix(out, BUF);
		for (SoLoud::handle h : {idle, fading, pausing, paused})
		{
			CHECK(matchesVoice(soloud, h));
		}
	}
	CHECK(soloud.getStreamTime(idle) > 0.0 && fabs(soloud.getStreamPosition(idle) - soloud.getStreamTime(idle)) < 0.0001);
	CHECK(soloud.getVolume(fading) < 0.5f && soloud.getPan(fading) > 0.0f && soloud.getRelativePlaySpeed(fading) < 1.0f && soloud.getTempo(fading) < 1.0f);
	CHECK(soloud.getPause(pausing));
	CHECK(!soloud.isValidVoiceHandle(stopping));
	CHECK(soloud.getStreamTime(paused) == 0.0);
	soloud.deinit();
}

// the same sound twice: on its own, and above the active voice limit for a while
void testAboveLimit(SoLoud::AudioSource &aSource, float aSpeed, bool aOnBus, double aLoopLength = 0.0)
{
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	SoLoud::Soloud alone;
	res = alone.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	// silent and louder, so that only the source shows in the output
	HookSource loud;
	loud.setInaudibleBehavior(true, false);
	SoLoud::Bus bus, aloneBus;
	constexpr unsigned int BLOCKS = 24, LEAVES = 6, RETURNS = 12;
	// louder than any step within the signal, but a lot less than its level
	constexpr float CLICK = 0.03f;
	// how far a loop that is crossfaded, which holds on to its last sample, can be from one that isn't
	constexpr float LOOP_CROSSFADE = 0.05f;

	// one source can only play on one object at a time
	std::vector<float> ref(BLOCKS * BUF * 2), out(BLOCKS * BUF * 2);
	double positions[BLOCKS];
	unsigned int loops[BLOCKS];
	bool valid[BLOCKS];
	const auto play = [&](SoLoud::Soloud &aSoloud, SoLoud::Bus &aBus) {
		if (aOnBus)
			aSoloud.play(aBus);
		const SoLoud::handle h = aOnBus ? aBus.play(aSource, 0.5f) : aSoloud.play(aSource, 0.5f);
		aSoloud.setRelativePlaySpeed(h, aSpeed);
		return h;
	};
	SoLoud::handle h = play(alone, aloneBus);
	for (unsigned int block = 0; block < BLOCKS; block++)
	{
		alone.mix(&ref[(size_t)block * BUF * 2], BUF);
		positions[block] = alone.getStreamPosition(h);
		loops[block] = alone.getLoopCount(h);
		valid[block] = alone.isValidVoiceHandle(h);
	}

	h = play(soloud, bus);
	soloud.setMaxActiveVoiceCount(aOnBus ? 2 : 1);
	SoLoud::handle louder = 0;
	int wrong = 0;
	float worstStep = 0.0f;
	for (unsigned int block = 0; block < BLOCKS; block++)
	{
		if (block == LEAVES)
			louder = soloud.play(loud, 1.0f);
		if (block == RETURNS)
			soloud.stop(louder);
		soloud.mix(&out[(size_t)block * BUF * 2], BUF);
		// how far the source is read ahead differs, so a loop can count a little sooner or later, and its end is the same as its start
		const unsigned int loopCount = soloud.getLoopCount(h);
		const double moved = std::abs(soloud.getStreamPosition(h) - positions[block]);
		if (soloud.isValidVoiceHandle(h) != valid[block] || loopCount + 1 < loops[block] || loopCount > loops[block] + 1 ||
		    (moved > 0.0001 && std::abs(moved - aLoopLength) > 0.0001) || (valid[block] && !matchesVoice(soloud, h)))
			wrong++;
	}
	CHECK(wrong == 0);
	for (unsigned int i = 2; i < out.size(); i++)
		worstStep = std::max(worstStep, std::abs(out[i] - out[i - 2]));
	CHECK(worstStep < CLICK);
	// a bus is mixed a little ahead, so it takes one block more
	const unsigned int settle = aOnBus ? 2 : 1;
	const auto at = [](std::vector<float> &aBuffer, unsigned int aBlock) { return &aBuffer[(size_t)aBlock * BUF * 2]; };
	CHECK_BUF_SAME(at(ref, 0), at(out, 0), LEAVES * BUF * 2);
	CHECK_BUF_ZERO(at(out, LEAVES + settle), (int)((RETURNS - LEAVES - settle) * BUF * 2));
	// whether a loop is crossfaded depends on how much is read at once
	float worstDifference = 0.0f;
	for (size_t i = (size_t)(RETURNS + settle) * BUF * 2; i < out.size(); i++)
		worstDifference = std::max(worstDifference, std::abs(out[i] - ref[i]));
	CHECK(worstDifference < (aLoopLength > 0.0 ? LOOP_CROSSFADE : 0.00001f));
	soloud.deinit();
	alone.deinit();
}

void testAboveLimit()
{
	// an offset, so that a cut is a large step
	const auto wave = [](unsigned int aSamples) {
		std::vector<float> samples(aSamples);
		for (unsigned int i = 0; i < aSamples; i++)
			samples[i] = 0.5f + 0.2f * (float)sin(i * 2 * M_PI / 128);
		return samples;
	};
	// fades in and out, and ends after the voice is back, while it is silent, or not at all
	for (const unsigned int length : {BUF * 20, BUF * 9 + 100, BUF * 40})
	{
		std::vector<float> samples = wave(length);
		for (unsigned int i = 0; i < BUF; i++)
		{
			samples[i] *= (float)i / BUF;
			samples[length - 1 - i] *= (float)i / BUF;
		}
		SoLoud::Wav wav;
		wav.loadRawWave(samples.data(), length, (float)RATE, 1, true, false);
		const std::vector<unsigned char> file = makeWavFile(samples, RATE);
		SoLoud::WavStream stream;
		stream.loadMem(file.data(), (unsigned int)file.size(), false, false);
		for (SoLoud::AudioSource *source : {(SoLoud::AudioSource *)&wav, (SoLoud::AudioSource *)&stream})
		{
			testAboveLimit(*source, 1.0f, false);
			testAboveLimit(*source, 0.73f, false);
			testAboveLimit(*source, 1.37f, false);
			testAboveLimit(*source, 1.0f, true);
		}
	}
	// loops, several times while it is silent
	std::vector<float> samples = wave(128 * 9);
	SoLoud::Wav loop;
	loop.loadRawWave(samples.data(), (unsigned int)samples.size(), (float)RATE, 1, true, false);
	loop.setLooping(true);
	const double length = (double)samples.size() / RATE, loopPoint = 256.0 / RATE;
	testAboveLimit(loop, 1.0f, false, length);
	testAboveLimit(loop, 1.37f, false, length);
	loop.setLoopPoint(loopPoint);
	testAboveLimit(loop, 1.0f, false, length - loopPoint);
	testAboveLimit(loop, 0.73f, true, length - loopPoint);

	// a sound that never gets to be heard ends as well, so they don't pile up, no matter how they are flagged
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	soloud.setMaxActiveVoiceCount(1);
	HookSource loud;
	loud.setInaudibleBehavior(true, false);
	samples = wave(BUF * 2);
	SoLoud::Wav wav;
	wav.loadRawWave(samples.data(), (unsigned int)samples.size(), (float)RATE, 1, true, false);
	SoLoud::handle louder = soloud.play(loud, 1.0f);
	float out[BUF * 2];
	for (const int flags : {0, 1, 2, 3})
	{
		wav.setInaudibleBehavior(flags & 1, flags & 2);
		const SoLoud::handle delayed = soloud.play(wav, 0.5f);
		soloud.setDelaySamples(delayed, BUF);
		const SoLoud::handle paused = soloud.play(wav, 0.5f, 0.0f, true);
		for (int i = 0; i < 20; i++)
			soloud.play(wav, 0.5f);
		soloud.mix(out, BUF);
		CHECK_BUF_ZERO(out, BUF * 2);
		CHECK(soloud.getVoiceCount() == 23 && soloud.getStreamPosition(delayed) == 0.0);
		soloud.mix(out, BUF);
		CHECK(soloud.getVoiceCount() == 3 && soloud.isValidVoiceHandle(delayed) && soloud.isValidVoiceHandle(paused));
		soloud.mix(out, BUF);
		CHECK_BUF_ZERO(out, BUF * 2);
		CHECK(soloud.getVoiceCount() == 2 && soloud.getStreamPosition(paused) == 0.0);

		soloud.stop(paused);
	}

	// one that started above the limit fades in as well, because that isn't its start anymore
	SoLoud::handle h = soloud.play(wav, 0.5f);
	soloud.mix(out, BUF);
	soloud.stop(louder);
	soloud.mix(out, BUF);
	CHECK(std::abs(out[0]) < 0.01f && std::abs(out[BUF]) > 0.05f);
	// one that was paused before there were too many doesn't, because it wasn't mixed right before
	h = soloud.play(wav, 0.5f);
	soloud.mix(out, BUF / 2);
	soloud.setPause(h, true);
	soloud.mix(out, BUF);
	louder = soloud.play(loud, 1.0f);
	soloud.setPause(h, false);
	soloud.mix(out, BUF);
	CHECK_BUF_ZERO(out, BUF * 2);
	soloud.deinit();
}

// asked from inside a mix, so with the audio mutex held: nothing may lock it, and the answers are the ones from before the mix
void testDuringMix()
{
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	HookSource source;
	SoLoud::Queue queue;
	SoLoud::handle h = soloud.play(source);
	float out[BUF * 2];
	soloud.mix(out, BUF);

	const double positionBefore = soloud.getStreamPosition(h);
	const double timeBefore = soloud.getStreamTime(h);
	int calls = 0, locked = 0, wrong = 0;
	source.onAudio = [&] {
		calls++;
		if (soloud.getStreamPosition(h) != positionBefore || soloud.getStreamTime(h) != timeBefore || !soloud.isValidVoiceHandle(h) || soloud.getPause(h) ||
		    soloud.getVolume(h) != 1.0f)
			wrong++;
		soloud.getOverallVolume(h);
		soloud.getPan(h);
		soloud.getSamplerate(h);
		soloud.getRelativePlaySpeed(h);
		soloud.getTempo(h);
		soloud.getPitchShift(h);
		soloud.getLooping(h);
		soloud.getAutoStop(h);
		soloud.getProtectVoice(h);
		soloud.getLoopPoint(h);
		soloud.getLoopCount(h);
		if (soloud.getVoiceCount() != 1 || soloud.getActiveVoiceCount() != 1 || soloud.countAudioSource(source) != 1 || queue.getQueueCount() != 0)
			wrong++;
		// unlocking clears this
		if (!soloud.mInsideAudioThreadMutex)
			locked++;
	};
	// nothing else runs here, so go without the mutex: a query that locks shows up in the flag instead of hanging
	void *mutex = soloud.mAudioThreadMutex;
	soloud.mAudioThreadMutex = nullptr;
	soloud.mix(out, BUF);
	soloud.mAudioThreadMutex = mutex;
	CHECK(calls > 0);
	CHECK(locked == 0);
	CHECK(wrong == 0);
	CHECK(soloud.getStreamPosition(h) > positionBefore);

	// whoever sees the handle go invalid can rely on the instance being gone
	bool validInDestructor = false;
	source.onDestroy = [&] { validInDestructor = soloud.isValidVoiceHandle(h); };
	soloud.stop(h);
	CHECK(validInDestructor);
	CHECK(!soloud.isValidVoiceHandle(h));
	source.onDestroy = nullptr;
	soloud.deinit();
}

// asks about the handles of a recycled slot, until it's told to stop
struct Poller
{
	static constexpr int MAX_IDLE_POLLS = 1000;

	SoLoud::Soloud &soloud;
	std::atomic<SoLoud::handle> current{0};
	std::atomic<bool> polling{false}, done{false};
	int mismatches{0};

	// a volume that identifies the voice, from the play index in its handle
	static float volumeOf(unsigned int aPlayIndex) { return (float)(aPlayIndex % 1000 + 1) / 1000.0f; }

	static void run(void *aPoller)
	{
		auto &self = *static_cast<Poller *>(aPoller);
		SoLoud::handle previous = 0;
		int idlePolls = 0;
		while (!self.done)
		{
			// the voice that is about to go, and the one that is about to come
			SoLoud::handle last = self.current;
			for (SoLoud::handle h : {last, last + 0x1000})
			{
				float volume = self.soloud.getVolume(h);
				if (volume != 0.0f && volume != volumeOf(h >> 12))
					self.mismatches++;
			}
			self.polling = true;

			idlePolls = last == previous ? idlePolls + 1 : 0;
			previous = last;
			if (idlePolls == MAX_IDLE_POLLS)
			{
				SoLoud::Thread::sleep(1);
				idlePolls = 0;
			}
		}
	}
};

// One slot recycled as fast as possible while another thread asks about its handles. Both threads sleep now and then, because on systems with
// a single core or cooperative scheduling, the other one may not run otherwise (a yield doesn't guarantee that).
void testRecycledSlot()
{
	constexpr int VOICES = 400000;
	constexpr int VOICES_PER_SLEEP = 10000;
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, RATE, BUF, 2);
	CHECK_RES(res);
	HookSource source;

	Poller poller{soloud};
	SoLoud::Thread::ThreadHandle thread = SoLoud::Thread::createThread(Poller::run, &poller);
	CHECK(thread != nullptr);
	if (!thread)
		return;
	while (!poller.polling)
		SoLoud::Thread::sleep(1);
	float out[BUF * 2];
	for (int i = 0; i < VOICES; i++)
	{
		poller.current = soloud.play(source, Poller::volumeOf(soloud.mPlayIndex));
		if (i % 16 == 0)
			soloud.mix(out, 64);
		if (i % VOICES_PER_SLEEP == 0)
			SoLoud::Thread::sleep(1);
		soloud.stop(poller.current);
	}
	poller.done = true;
	SoLoud::Thread::wait(thread);
	SoLoud::Thread::release(thread);
	CHECK(poller.mismatches == 0);
	soloud.deinit();
}
} // namespace

// Voice queries, which don't take the audio mutex
void testQueries()
{
	testMatching();
	testInactive();
	testAboveLimit();
	testDuringMix();
	testRecycledSlot();
}

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)
