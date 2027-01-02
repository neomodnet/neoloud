#include "sanity.h"

#include <memory>
#include <stdio.h>

#include "soloud_bus.h"
#include "soloud_dcremovalfilter.h"
#include "soloud_echofilter.h"
#include "soloud_loudness.h"
#include "soloud_monotone.h"
#include "soloud_queue.h"
#include "soloud_sfxr.h"
#include "soloud_tedsid.h"
#include "soloud_vizsn.h"
#include "soloud_wavstream.h"

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)

// Objects going away in any order, and parameters which don't make sense. Most of these only fail visibly with AddressSanitizer.
void testLifetimes()
{
	float scratch[2048]{};
	const std::vector<unsigned char> wavFile = makeWavFile(std::vector<float>(50000, 0.5f), 44100);

	// sources can be destroyed after the engine they were played on
	{
		SoLoud::Wav wav;
		SoLoud::Bus bus;
		SoLoud::Queue queue;
		SoLoud::EchoFilter echo;
		generateTestWave(wav);
		{
			SoLoud::Soloud soloud;
			CHECK_RES(soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND));
			soloud.play(bus);
			soloud.play(queue);
			CHECK(bus.play(wav) != 0);
			soloud.mix(scratch, 1000);
		}
		wav.stop();
		// and used until then
		bus.setFilter(0, &echo);
		bus.calcFFT();
		CHECK(bus.getActiveVoiceCount() == 0);
		CHECK(bus.play(wav) == 0);
		CHECK(queue.play(wav) == SoLoud::INVALID_PARAMETER);
	}

	SoLoud::Soloud soloud;
	CHECK_RES(soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND));

	// no matter which of them went before it
	{
		auto first = std::make_unique<SoLoud::Wav>();
		auto middle = std::make_unique<SoLoud::Wav>();
		auto last = std::make_unique<SoLoud::Wav>();
		SoLoud::Wav remaining;
		{
			SoLoud::Soloud soloud;
			CHECK_RES(soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND));
			for (SoLoud::Wav *wav : {first.get(), &remaining, middle.get(), last.get()})
			{
				generateTestWave(*wav);
				soloud.play(*wav);
			}
			middle.reset();
			first.reset();
			last.reset();
			CHECK(soloud.getVoiceCount() == 1);
			soloud.mix(scratch, 1000);
		}
		CHECK(remaining.mSoloud == nullptr);
	}

	// or be played on another engine after it, which stops them on the first one
	{
		SoLoud::Wav wav;
		SoLoud::Wav unrelated;
		generateTestWave(wav);
		generateTestWave(unrelated);
		auto other = std::make_unique<SoLoud::Soloud>();
		CHECK_RES(other->init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND));
		const SoLoud::handle hUnrelated = soloud.play(unrelated);
		const SoLoud::handle hOther = other->play(wav);
		const SoLoud::handle h = soloud.play(wav);
		CHECK(!other->isValidVoiceHandle(hOther));
		CHECK(soloud.countAudioSource(wav) == 1);
		CHECK(other->countAudioSource(wav) == 0);
		other.reset();
		soloud.mix(scratch, 1000);
		CHECK(soloud.isValidVoiceHandle(h));
		wav.stop();
		CHECK(!soloud.isValidVoiceHandle(h));
		CHECK(soloud.isValidVoiceHandle(hUnrelated));
	}
	CHECK(soloud.getVoiceCount() == 0);

	// a bus whose voice is gone, or was never there
	{
		SoLoud::Wav wav;
		SoLoud::Bus bus;
		SoLoud::EchoFilter echo;
		generateTestWave(wav);
		CHECK(bus.getActiveVoiceCount() == 0);
		bus.annexSound(1);

		// stopping it only stops what plays on it
		const SoLoud::handle h = soloud.play(wav);
		soloud.stop(soloud.play(bus));
		CHECK(soloud.isValidVoiceHandle(h));
		CHECK(bus.play(wav) == 0);
		bus.setFilter(0, &echo);
		bus.calcFFT();
		bus.getWave();
		bus.getApproximateVolume(0);
		CHECK(bus.getApproximateVolume(bus.getChannels()) == 0);

		const SoLoud::handle hBus = soloud.play(bus);
		const SoLoud::handle hOnBus = bus.play(wav);
		CHECK(hOnBus != 0);
		CHECK(bus.getActiveVoiceCount() == 1);
		soloud.stop(hBus);
		CHECK(!soloud.isValidVoiceHandle(hOnBus));
		CHECK(soloud.isValidVoiceHandle(h));

		// there is only ever one of it
		const SoLoud::handle first = soloud.play(bus);
		const SoLoud::handle second = soloud.play(bus);
		CHECK(!soloud.isValidVoiceHandle(first));
		CHECK(soloud.isValidVoiceHandle(second));
		soloud.mix(scratch, 1000);
	}
	CHECK(soloud.getVoiceCount() == 0);

	// a filter only has to stay around until it is cleared, even if something still plays through it
	{
		SoLoud::Wav wav;
		generateTestWave(wav);
		auto filter = std::make_unique<SoLoud::DCRemovalFilter>();
		wav.setFilter(0, filter.get());
		soloud.play(wav);
		wav.setFilter(0, nullptr);
		filter.reset();
		soloud.mix(scratch, 1000);
	}

	// sources which have nothing to play
	{
		SoLoud::Vizsn vizsn;
		SoLoud::Monotone monotone;
		SoLoud::TedSid tedsid;
		soloud.play(vizsn);
		soloud.play(monotone);
		soloud.play(tedsid);
		soloud.mix(scratch, 1000);
	}

	// loading something else stops what is playing
	{
		SoLoud::WavStream stream;
		CHECK_RES(stream.loadMem(wavFile.data(), (unsigned int)wavFile.size(), true));
		const SoLoud::handle h = soloud.play(stream);
		soloud.mix(scratch, 1000);
		CHECK_RES(stream.loadMem(wavFile.data(), (unsigned int)wavFile.size(), true));
		CHECK(!soloud.isValidVoiceHandle(h));
		soloud.mix(scratch, 1000);
	}

	// a file which is gone by the time it's played
	{
		const char *const filename = "sanity_stream.wav";
		FILE *file = fopen(filename, "wb");
		CHECK(file != nullptr);
		if (file)
		{
			fwrite(wavFile.data(), 1, wavFile.size(), file);
			fclose(file);
			SoLoud::WavStream stream;
			CHECK_RES(stream.load(filename));
			remove(filename);
			const SoLoud::handle h = soloud.play(stream);
			soloud.seek(h, 0.5);
			soloud.mix(scratch, 1000);
			CHECK(!soloud.isValidVoiceHandle(h));

			// what reads from it until it has ended doesn't wait forever
			SoLoud::Queue queue;
			queue.setParamsFromAudioSource(stream);
			soloud.play(queue);
			CHECK_RES(queue.play(stream));
			soloud.mix(scratch, 1000);
			CHECK(queue.getQueueCount() == 0);
			float loudness = 0;
			SoLoud::Loudness::integratedLoudness(stream, loudness);
		}
	}

	// a protected voice is mixed even if there are more voices than can be active, no matter how loud, how old and how flagged those are
	{
		SoLoud::Wav music;
		SoLoud::Wav hitsound;
		generateTestWave(music);
		generateTestWave(hitsound);
		music.setInaudibleBehavior(true, false);
		hitsound.setInaudibleBehavior(true, true);
		const unsigned int limit = soloud.getMaxActiveVoiceCount();
		const auto isMixed = [&](SoLoud::handle aHandle) { return soloud.mVoice[(aHandle & 0xfff) - 1]->mMixed; };
		for (unsigned int i = 0; i < limit * 2; i++)
			soloud.play(hitsound, 1.0f);
		const SoLoud::handle h = soloud.play(music, 0.1f);
		soloud.mix(scratch, 100);
		CHECK(!isMixed(h));
		soloud.setProtectVoice(h, true);
		soloud.mix(scratch, 100);
		CHECK(isMixed(h));
		soloud.stopAll();

		// paused ones don't take up room
		for (unsigned int i = 0; i < limit; i++)
			soloud.play(hitsound, 1.0f, 0.0f, true);
		CHECK(soloud.getActiveVoiceCount() == 0);
		const SoLoud::handle last = soloud.play(hitsound, 0.1f);
		soloud.mix(scratch, 100);
		CHECK(isMixed(last));
		soloud.stopAll();
	}

	// running out of voices
	{
		SoLoud::Wav wav;
		generateTestWave(wav);
		for (int i = 0; i < VOICE_COUNT; i++)
			soloud.setProtectVoice(soloud.play(wav), true);
		CHECK(soloud.getVoiceCount() == VOICE_COUNT);
		CHECK(soloud.play(wav) == 0);
	}

	// numbers which aren't handles
	for (const SoLoud::handle h : {0u, 1u, VOICE_COUNT + 1u, 0xfffu, 0x1000u, 0xfffff000u, ~0u})
	{
		soloud.setVolume(h, 0.5f);
		soloud.set3dSourcePosition(h, 1, 2, 3);
		soloud.stop(h);
		CHECK(soloud.getInfo(h, 0) == 0);
		CHECK(!soloud.isValidVoiceHandle(h));
	}

	// sample rate and channel count the wrong way around
	SoLoud::Wav wav;
	CHECK(wav.loadRawWave(scratch, 2048, 2, 44100, true) == SoLoud::INVALID_PARAMETER);

	// a sound effect which has ended stays that way, even if more is read from it
	{
		SoLoud::Sfxr sfxr;
		CHECK_RES(sfxr.loadPreset(SoLoud::Sfxr::COIN, 0));
		std::unique_ptr<SoLoud::AudioSourceInstance> instance(sfxr.createInstance());
		const unsigned int maxReads = 1000;
		for (unsigned int i = 0; i < maxReads && !instance->hasEnded(); i++)
			instance->getAudio(scratch, 512, 512);
		CHECK(instance->hasEnded());
		CHECK(instance->getAudio(scratch, 512, 512) == 0);
	}

	soloud.deinit();
}

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)
