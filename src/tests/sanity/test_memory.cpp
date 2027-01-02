/*
SoLoud audio engine - sanity tests: running out of memory
Copyright (c) 2013-2020 Jari Komppa
Copyright (c) 2027 William Horvath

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

#include "sanity.h"

#include <cstddef>
#include <memory>
#include <new>

#include "soloud_audiosource.h"
#include "soloud_ay.h"
#include "soloud_bassboostfilter.h"
#include "soloud_biquadresonantfilter.h"
#include "soloud_bus.h"
#include "soloud_dcremovalfilter.h"
#include "soloud_duckfilter.h"
#include "soloud_echofilter.h"
#include "soloud_eqfilter.h"
#include "soloud_error.h"
#include "soloud_fftfilter.h"
#include "soloud_file.h"
#include "soloud_flangerfilter.h"
#include "soloud_freeverbfilter.h"
#include "soloud_lofifilter.h"
#include "soloud_loudness.h"
#include "soloud_monotone.h"
#include "soloud_noise.h"
#include "soloud_queue.h"
#include "soloud_robotizefilter.h"
#include "soloud_sfxr.h"
#include "soloud_speech.h"
#include "soloud_tedsid.h"
#include "soloud_vic.h"
#include "soloud_vizsn.h"
#include "soloud_wav.h"
#include "soloud_waveshaperfilter.h"
#include "soloud_wavstream.h"

// Replaces the allocation functions of the whole program, to make them fail on request. What the decoder libraries get from malloc isn't
// affected, and neither is a shared library on Windows.

namespace
{
bool gCounting = false;   // only set while calling the library
unsigned int gCount = 0;  // allocations since it was set
unsigned int gFailAt = 0; // the one that fails, counted from 1
bool gFailRest = false;   // as well as all after it
bool gFailed = false;
int gLive = 0; // allocations that haven't been freed (only what was counted)

// in front of every allocation
struct alignas(std::max_align_t) Header
{
	void *mBase;
	bool mCounted;
};

void *allocate(size_t aSize, size_t aAlignment) noexcept
{
	if (gCounting)
	{
		gCount++;
		if (gCount == gFailAt || (gFailRest && gFailAt != 0 && gCount > gFailAt))
		{
			gFailed = true;
			return nullptr;
		}
	}
	const size_t overhead = sizeof(Header) + aAlignment - 1;
	void *base = aSize <= SIZE_MAX - overhead ? malloc(aSize + overhead) : nullptr;
	if (!base)
		return nullptr;
	const size_t address = (reinterpret_cast<size_t>(base) + overhead) & ~(aAlignment - 1);
	Header *header = reinterpret_cast<Header *>(address) - 1;
	header->mBase = base;
	header->mCounted = gCounting;
	if (gCounting)
		gLive++;
	return reinterpret_cast<void *>(address);
}

// what the library may not call, unless it can't fail
void *allocateOrAbort(size_t aSize, size_t aAlignment)
{
	void *data = allocate(aSize, aAlignment);
	if (!data)
	{
		SoLoud::logStdout("out of memory in an operator new that can't report it\n");
		abort();
	}
	return data;
}

void release(void *aData) noexcept
{
	if (!aData)
		return;
	Header *header = static_cast<Header *>(aData) - 1;
	if (header->mCounted)
		gLive--;
	free(header->mBase);
}

constexpr size_t DEFAULT_ALIGNMENT = alignof(std::max_align_t);
} // namespace

void *operator new(size_t aSize)
{
	return allocateOrAbort(aSize, DEFAULT_ALIGNMENT);
}
void *operator new[](size_t aSize)
{
	return allocateOrAbort(aSize, DEFAULT_ALIGNMENT);
}
void *operator new(size_t aSize, std::align_val_t aAlignment)
{
	return allocateOrAbort(aSize, static_cast<size_t>(aAlignment));
}
void *operator new[](size_t aSize, std::align_val_t aAlignment)
{
	return allocateOrAbort(aSize, static_cast<size_t>(aAlignment));
}
void *operator new(size_t aSize, const std::nothrow_t & /*aNothrow*/) noexcept
{
	return allocate(aSize, DEFAULT_ALIGNMENT);
}
void *operator new[](size_t aSize, const std::nothrow_t & /*aNothrow*/) noexcept
{
	return allocate(aSize, DEFAULT_ALIGNMENT);
}
void *operator new(size_t aSize, std::align_val_t aAlignment, const std::nothrow_t & /*aNothrow*/) noexcept
{
	return allocate(aSize, static_cast<size_t>(aAlignment));
}
void *operator new[](size_t aSize, std::align_val_t aAlignment, const std::nothrow_t & /*aNothrow*/) noexcept
{
	return allocate(aSize, static_cast<size_t>(aAlignment));
}
void operator delete(void *aData) noexcept
{
	release(aData);
}
void operator delete[](void *aData) noexcept
{
	release(aData);
}
void operator delete(void *aData, size_t /*aSize*/) noexcept
{
	release(aData);
}
void operator delete[](void *aData, size_t /*aSize*/) noexcept
{
	release(aData);
}
void operator delete(void *aData, std::align_val_t /*aAlignment*/) noexcept
{
	release(aData);
}
void operator delete[](void *aData, std::align_val_t /*aAlignment*/) noexcept
{
	release(aData);
}
void operator delete(void *aData, size_t /*aSize*/, std::align_val_t /*aAlignment*/) noexcept
{
	release(aData);
}
void operator delete[](void *aData, size_t /*aSize*/, std::align_val_t /*aAlignment*/) noexcept
{
	release(aData);
}

namespace
{
constexpr unsigned int MIX_SAMPLES = 1000;

// Runs aScenario(soloud) once for each allocation it makes, with that one failing, alone and then together with everything after it.
// It returns whether everything worked, and may only do so despite the failure if aDegrades is set, which is for what has a fallback and can't
// report anything. Either way, the engine has to work afterwards, and nothing may be lost.
template <typename Scenario>
void checkFailures(const char *aName, Scenario aScenario, bool aDegrades = false)
{
	static float scratch[MIX_SAMPLES * 2];
	for (const bool failRest : {false, true})
	{
		for (unsigned int failAt = 0;; failAt++) // the first run doesn't fail, 0 is never reached
		{
			bool worked = false;
			bool usable = false;
			const int liveBefore = gLive;
			{
				SoLoud::Soloud soloud;
				soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND);

				gCount = 0;
				gFailAt = failAt;
				gFailRest = failRest;
				gFailed = false;
				gCounting = true;
				worked = aScenario(soloud);
				gCounting = false;

				SoLoud::Wav wav;
				generateTestWave(wav);
				usable = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND) == SoLoud::SO_NO_ERROR && soloud.play(wav) != 0;
				soloud.mix(scratch, MIX_SAMPLES);
			}
			const int lost = gLive - liveBefore;

			if (failAt == 0)
			{
				CHECK(worked);
				if (gCount == 0)
				{
					PRINTINFO("%s: no allocations can be made to fail, skipping\n", aName);
					return;
				}
			}
			else if (!gFailed)
			{
				break; // that was all of them
			}

			if ((failAt != 0 && worked && !aDegrades) || !usable || lost != 0)
				SoLoud::logStdout("%s, allocation %u%s: worked %d, usable %d, lost %d\n", aName, failAt, failRest ? " and up" : "", worked, usable, lost);
			CHECK(failAt == 0 || !worked || aDegrades);
			CHECK(usable);
			CHECK_BUF_NONZERO(scratch, (int)MIX_SAMPLES * 2);
			CHECK(lost == 0);
		}
	}
}

void mixSome(SoLoud::Soloud &aSoloud, unsigned int aTimes = 4)
{
	static float scratch[MIX_SAMPLES * 2];
	while (aTimes--)
		aSoloud.mix(scratch, MIX_SAMPLES);
}

// plays something through the filter, on a voice, a bus and the engine
template <typename FilterType>
void checkFilter(const char *aName)
{
	SoLoud::Wav wav;
	generateTestWave(wav);
	checkFailures(aName, [&](SoLoud::Soloud &aSoloud) {
		FilterType filter;
		SoLoud::Sfxr sfxr;
		sfxr.loadPreset(SoLoud::Sfxr::COIN, 3);
		const bool worked = sfxr.setFilter(0, &filter) == SoLoud::SO_NO_ERROR && aSoloud.play(sfxr) != 0;
		// taken off again, because nothing that is still playing may use it once it's gone
		sfxr.stop();
		return worked;
	});
	checkFailures(aName, [&](SoLoud::Soloud &aSoloud) {
		FilterType filter;
		SoLoud::Bus bus;
		bool worked = aSoloud.play(bus) != 0 && bus.setFilter(0, &filter) == SoLoud::SO_NO_ERROR && bus.play(wav) != 0;
		worked = aSoloud.setGlobalFilter(0, &filter) == SoLoud::SO_NO_ERROR && worked;
		aSoloud.setGlobalFilter(0, nullptr);
		wav.stop();
		return worked;
	});
	// what it allocates while mixing can't be reported, but has to leave the audio intact
	checkFailures(
	    aName,
	    [&](SoLoud::Soloud &aSoloud) {
		    gCounting = false;
		    FilterType filter;
		    SoLoud::Wav filtered;
		    generateTestWave(filtered);
		    filtered.setFilter(0, &filter);
		    aSoloud.play(filtered);
		    gCounting = true;
		    mixSome(aSoloud);
		    return true;
	    },
	    true);
}
} // namespace

void testMemory()
{
	using namespace SoLoud;

	// the engine itself
	checkFailures("init", [](Soloud &aSoloud) { return aSoloud.init(Soloud::CLIP_ROUNDOFF, Soloud::NULLDRIVER) == SO_NO_ERROR; });
	checkFailures("first init", [](Soloud & /*aSoloud*/) {
		std::unique_ptr<Soloud> other(new (std::nothrow) Soloud());
		return other && other->init(Soloud::CLIP_ROUNDOFF, Soloud::NULLDRIVER) == SO_NO_ERROR && other->mFFmpegRef;
	});
	checkFailures("nosound", [](Soloud &aSoloud) { return aSoloud.init(Soloud::CLIP_ROUNDOFF, Soloud::NOSOUND) == SO_NO_ERROR; });
	// the same way as a backend does when it switches to a device with another configuration
	checkFailures("postinit", [](Soloud &aSoloud) {
		const unsigned int before = aSoloud.getBackendBufferSize();
		const bool worked = aSoloud.postinit_internal(48000, before * 16, MAX_CHANNELS) == SO_NO_ERROR;
		CHECK(aSoloud.getBackendBufferSize() == (worked ? before * 16 : before));
		return worked;
	});
	checkFailures("voice group", [](Soloud &aSoloud) {
		Sfxr sfxr;
		sfxr.loadPreset(Sfxr::COIN, 3);
		handle group = 0;
		// past the initial number of groups, and of voices in a group
		for (int i = 0; i < 20; i++)
		{
			group = aSoloud.createVoiceGroup();
			if (!group)
				return false;
		}
		for (int i = 0; i < 20; i++)
		{
			const handle voice = aSoloud.play(sfxr, 1.0f, 0.0f, true);
			if (!voice || aSoloud.addVoiceToGroup(group, voice) != SO_NO_ERROR)
				return false;
		}
		return true;
	});

	// loading
	std::vector<float> samples(6000);
	for (size_t i = 0; i < samples.size(); i++)
		samples[i] = std::sin((float)i * 0.05f);
	std::vector<unsigned char> stereo = makeWavFile(samples, 44100, 2);
	std::vector<unsigned char> surround = makeWavFile(samples, 44100, 6);
	for (const bool copy : {false, true})
	{
		checkFailures("Wav::loadMem", [&](Soloud &aSoloud) {
			Wav wav;
			const result res = wav.loadMem(stereo.data(), (unsigned int)stereo.size(), copy, false);
			CHECK(res == SO_NO_ERROR || res == OUT_OF_MEMORY);
			if (res != SO_NO_ERROR || !aSoloud.play(wav))
				return false;
			mixSome(aSoloud);
			return true;
		});
		checkFailures("WavStream::loadMem", [&](Soloud &aSoloud) {
			WavStream stream;
			const result res = stream.loadMem(surround.data(), (unsigned int)surround.size(), copy, false);
			CHECK(res == SO_NO_ERROR || res == OUT_OF_MEMORY);
			if (res != SO_NO_ERROR || !aSoloud.play(stream))
				return false;
			mixSome(aSoloud);
			return true;
		});
	}
	checkFailures("WavStream ownership", [&](Soloud & /*aSoloud*/) {
		unsigned char *data = new (std::nothrow) unsigned char[stereo.size()];
		if (!data)
			return false;
		memcpy(data, stereo.data(), stereo.size());
		WavStream stream;
		return stream.loadMem(data, (unsigned int)stereo.size(), false, true) == SO_NO_ERROR;
	});
	checkFailures("loadRawWave", [&](Soloud & /*aSoloud*/) {
		gCounting = false;
		Wav wav;
		generateTestWave(wav);
		const unsigned int before = wav.mSampleCount;
		gCounting = true;
		const result res = wav.loadRawWave(samples.data(), (unsigned int)samples.size(), 44100, 1, true, false);
		CHECK(wav.mSampleCount == (res == SO_NO_ERROR ? samples.size() : before));
		return res == SO_NO_ERROR;
	});
	const char *fileName = "sanity_test_memory.wav";
	if (FILE *file = fopen(fileName, "wb"))
	{
		fwrite(stereo.data(), 1, stereo.size(), file);
		fclose(file);
		checkFailures("Wav::load", [&](Soloud & /*aSoloud*/) {
			Wav wav;
			const result res = wav.load(fileName);
			CHECK(res == SO_NO_ERROR || res == OUT_OF_MEMORY);
			return res == SO_NO_ERROR;
		});
		checkFailures("WavStream::load", [&](Soloud &aSoloud) {
			WavStream stream;
			const result res = stream.load(fileName);
			CHECK(res == SO_NO_ERROR || res == OUT_OF_MEMORY);
			return res == SO_NO_ERROR && aSoloud.play(stream) != 0;
		});
		checkFailures("WavStream::loadToMem", [&](Soloud &aSoloud) {
			WavStream stream;
			return stream.loadToMem(fileName) == SO_NO_ERROR && aSoloud.play(stream) != 0;
		});
		remove(fileName);
	}
	checkFailures("loudness", [&](Soloud & /*aSoloud*/) {
		gCounting = false;
		Wav wav;
		generateTestWave(wav);
		gCounting = true;
		float loudness = 0.0f;
		return Loudness::integratedLoudness(wav, loudness) == SO_NO_ERROR;
	});

	// the other sources
	checkFailures("synthesizers", [](Soloud &aSoloud) {
		Sfxr sfxr;
		Noise noise;
		Vic vic;
		Monotone monotone;
		Ay ay;
		TedSid tedsid;
		Vizsn vizsn;
		sfxr.loadPreset(Sfxr::COIN, 3);
		if (vizsn.setText("sanity") != SO_NO_ERROR)
			return false;
		for (AudioSource *source : {(AudioSource *)&sfxr, (AudioSource *)&noise, (AudioSource *)&vic, (AudioSource *)&monotone, (AudioSource *)&ay,
		                            (AudioSource *)&tedsid, (AudioSource *)&vizsn})
		{
			if (!aSoloud.play(*source))
				return false;
		}
		mixSome(aSoloud);
		return true;
	});
	checkFailures("speech", [](Soloud &aSoloud) {
		Speech speech;
		if (speech.setText("sanity") != SO_NO_ERROR || !aSoloud.play(speech))
			return false;
		mixSome(aSoloud);
		return true;
	});
	checkFailures("bus", [](Soloud &aSoloud) {
		Bus bus;
		Sfxr sfxr;
		sfxr.loadPreset(Sfxr::COIN, 3);
		if (!aSoloud.play(bus) || !bus.play(sfxr))
			return false;
		mixSome(aSoloud);
		return true;
	});
	checkFailures("queue", [](Soloud &aSoloud) {
		Sfxr sfxr;
		sfxr.loadPreset(Sfxr::COIN, 3);
		Queue queue;
		if (!aSoloud.play(queue) || queue.play(sfxr) != SO_NO_ERROR)
			return false;
		// until it's over, because the queue doesn't delete what is still in it
		for (int i = 0; i < 1000 && queue.getQueueCount() > 0; i++)
			mixSome(aSoloud);
		return true;
	});

	checkFilter<BassboostFilter>("bassboost");
	checkFilter<BiquadResonantFilter>("biquad");
	checkFilter<DCRemovalFilter>("dcremoval");
	checkFilter<DuckFilter>("duck");
	checkFilter<EchoFilter>("echo");
	checkFilter<EqFilter>("eq");
	checkFilter<FFTFilter>("fft");
	checkFilter<FlangerFilter>("flanger");
	checkFilter<FreeverbFilter>("freeverb");
	checkFilter<LofiFilter>("lofi");
	checkFilter<RobotizeFilter>("robotize");
	checkFilter<WaveShaperFilter>("waveshaper");

	// time stretching: a failure leaves the voice as it was
	Wav wav;
	wav.loadRawWave(samples.data(), (unsigned int)samples.size(), 44100, 1, true, false);
	wav.setLooping(true);
	auto checkTempo = [&](const char *aName, auto aSet) {
		checkFailures(aName, [&](Soloud &aSoloud) {
			const handle voice = aSoloud.play(wav);
			if (!voice)
				return false;
			mixSome(aSoloud);
			const bool worked = aSet(aSoloud, voice) == SO_NO_ERROR;
			CHECK(worked || (aSoloud.getTempo(voice) == 1.0f && aSoloud.getPitchShift(voice) == 1.0f));
			// all of it has to be allocated by now
			const unsigned int before = gCount;
			mixSome(aSoloud, 20);
			CHECK(gCount == before);
			wav.stop();
			return worked;
		});
	};
	checkTempo("setTempo", [](Soloud &aSoloud, handle aVoice) { return aSoloud.setTempo(aVoice, 3.0f); });
	checkTempo("setPitchShift", [](Soloud &aSoloud, handle aVoice) { return aSoloud.setPitchShift(aVoice, 1.5f); });
	checkTempo("fadeTempo", [](Soloud &aSoloud, handle aVoice) { return aSoloud.fadeTempo(aVoice, 4.0f, 0.2); });
	checkTempo("fadeTempo before a seek", [](Soloud &aSoloud, handle aVoice) {
		const result res = aSoloud.fadeTempo(aVoice, 4.0f, 0.2);
		CHECK(aSoloud.seek(aVoice, 0.01) == SO_NO_ERROR);
		return res;
	});
	checkTempo("oscillateTempo", [](Soloud &aSoloud, handle aVoice) { return aSoloud.oscillateTempo(aVoice, 0.5f, 4.0f, 0.2); });
	checkTempo("oscillateTempo, higher first", [](Soloud &aSoloud, handle aVoice) { return aSoloud.oscillateTempo(aVoice, 0.9f, 0.5f, 0.2); });
	// a rounding error below 1.0 mustn't need another engine
	checkTempo("oscillateTempo from 1.0", [](Soloud &aSoloud, handle aVoice) { return aSoloud.oscillateTempo(aVoice, 1.0f, 1.3f, 0.05); });
	// one engine after the other
	struct Change
	{
		float tempo;
		float pitch;
		float toTempo;
		float toPitch;
	};
	for (const Change &c : {
	         Change{0.75f, 1.0f, 1.5f,  1.0f},
             Change{1.5f,  1.0f, 0.75f, 1.0f},
             Change{1.5f,  1.0f, 1.5f,  1.2f},
             Change{1.5f,  1.2f, 1.5f,  1.0f}
    })
	{
		checkFailures("time stretching with another engine", [&](Soloud &aSoloud) {
			gCounting = false;
			const handle voice = aSoloud.play(wav);
			aSoloud.setPitchShift(voice, c.pitch);
			aSoloud.setTempo(voice, c.tempo);
			mixSome(aSoloud);
			gCounting = true;
			const bool worked = (c.toTempo == c.tempo || aSoloud.setTempo(voice, c.toTempo) == SO_NO_ERROR) &&
			                    (c.toPitch == c.pitch || aSoloud.setPitchShift(voice, c.toPitch) == SO_NO_ERROR);
			CHECK(aSoloud.getTempo(voice) == (worked ? c.toTempo : c.tempo) && aSoloud.getPitchShift(voice) == (worked ? c.toPitch : c.pitch));
			const unsigned int before = gCount;
			mixSome(aSoloud, 20);
			CHECK(gCount == before);
			wav.stop();
			return worked;
		});
	}
	checkFailures("setTempo for a group", [&](Soloud &aSoloud) {
		gCounting = false;
		const handle group = aSoloud.createVoiceGroup();
		handle voices[3];
		for (handle &voice : voices)
		{
			voice = aSoloud.play(wav);
			aSoloud.addVoiceToGroup(group, voice);
		}
		gCounting = true;
		const bool worked = aSoloud.setTempo(group, 1.5f) == SO_NO_ERROR;
		for (const handle voice : voices)
		{
			CHECK(aSoloud.getTempo(voice) == (worked ? 1.5f : 1.0f));
		}
		const unsigned int before = gCount;
		mixSome(aSoloud, 20);
		CHECK(gCount == before);
		wav.stop();
		return worked;
	});
	{
		// more than could ever be allocated
		Soloud soloud;
		CHECK_RES(soloud.init(Soloud::CLIP_ROUNDOFF, BACKEND));
		const handle voice = soloud.play(wav);
		CHECK(soloud.setTempo(voice, 1e9f) == OUT_OF_MEMORY);
		CHECK(soloud.getTempo(voice) == 1.0f);
		wav.stop();
	}

	// files with a forged header: the audio that is there, and no more
	{
		std::vector<float> many(16 * 2000, 0.5f);
		std::vector<unsigned char> file = makeWavFile(many, 44100, 16);
		Wav manyChannels;
		CHECK(manyChannels.loadMem(file.data(), (unsigned int)file.size(), true, false) == SO_NO_ERROR);
		CHECK(manyChannels.mChannels == MAX_CHANNELS && manyChannels.mSampleCount == 2000);
		CHECK(manyChannels.mData && manyChannels.mData[(size_t)MAX_CHANNELS * 2000 - 1] == 0.5f);

		WavStream stream;
		CHECK(stream.loadMem(file.data(), (unsigned int)file.size(), true, false) == SO_NO_ERROR);
		Soloud soloud;
		CHECK_RES(soloud.init(Soloud::CLIP_ROUNDOFF, BACKEND));
		CHECK(soloud.play(stream) != 0);
		mixSome(soloud);
	}
}
