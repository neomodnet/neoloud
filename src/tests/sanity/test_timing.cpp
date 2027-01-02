#include "sanity.h"

// NOLINTBEGIN(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)

// Test that relative play speed produces the expected playback duration.
// If the sound has duration T at 1x speed, it should have duration T/speed at speed X.
// Uses a long audio file (10s) to minimize chunk quantization error.
void testRelativePlaySpeedTiming()
{
	float scratch[2048]{};
	SoLoud::result res;
	SoLoud::Soloud soloud;

	const unsigned int backendSampleRate = 44100;
	res = soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, BACKEND, backendSampleRate, 2048, 2);
	CHECK_RES(res);

	soloud.setMainResampler(SoLoud::Soloud::RESAMPLER_CATMULLROM);

	struct SpeedTest
	{
		float speed;
		const char *name;
	};

	SpeedTest speedTests[] = {
	    {.speed = 1.0f,  .name = "1.0x (normal)"},
        {.speed = 2.0f,  .name = "2.0x (double)"},
        {.speed = 0.5f,  .name = "0.5x (half)"  },
	    {.speed = 1.5f,  .name = "1.5x"         },
        {.speed = 0.75f, .name = "0.75x"        },
        {.speed = 3.0f,  .name = "3.0x (triple)"},
	};

	// Test with different source sample rates to exercise resampling
	unsigned int sourceSampleRates[] = {44100, 48000, 22050, 96000};

	const unsigned int mixChunkSize = 512;
	// Absolute tolerance: 1 chunk worth of time (~11.6ms at 44100Hz)
	// This is the inherent quantization of chunked processing
	const float absoluteToleranceSec = (float)mixChunkSize / (float)backendSampleRate;

	for (unsigned int sourceSampleRate : sourceSampleRates)
	{
		SoLoud::Wav wav;

		const unsigned int sourceDurationSec = 20;
		const unsigned int sourceSamples = sourceSampleRate * sourceDurationSec;
		generateTimingTestWave(wav, sourceSamples, sourceSampleRate);

		float wavLength = wav.getLength();
		CHECK(std::abs(wavLength - (float)sourceDurationSec) < 0.01f);
		PRINTINFO("\nSource: %u Hz, %u samples (%.1fs)\n", sourceSampleRate, sourceSamples, wavLength);

		for (const auto &test : speedTests)
		{
			SoLoud::handle h = soloud.play(wav);
			soloud.setRelativePlaySpeed(h, test.speed);

			// Count full chunks while voice is active.
			// For the final chunk, count non-zero samples (sine wave is non-zero except at zero crossings)
			unsigned int totalSamplesMixed = 0;
			const unsigned int maxIterations = 10000000;

			for (unsigned int iter = 0; iter < maxIterations; iter++)
			{
				if (!soloud.isValidVoiceHandle(h))
					break;

				memset(scratch, 0, sizeof(scratch));
				soloud.mix(scratch, mixChunkSize);

				if (!soloud.isValidVoiceHandle(h))
				{
					// Voice stopped during this mix - find the last non-zero sample
					unsigned int lastNonZero = 0;
					for (unsigned int i = 0; i < mixChunkSize; i++)
					{
						if (scratch[i] != 0.0f || scratch[i + mixChunkSize] != 0.0f)
							lastNonZero = i + 1;
					}
					totalSamplesMixed += lastNonZero;
				}
				else
				{
					totalSamplesMixed += mixChunkSize;
				}
			}

			float expectedDuration = wavLength / test.speed;
			float actualDuration = (float)totalSamplesMixed / (float)backendSampleRate;
			float deviationSec = std::abs(actualDuration - expectedDuration);

			PRINTINFO("  Speed %s: expected %.4fs, actual %.4fs (deviation: %.1fms)\n", test.name, expectedDuration, actualDuration, deviationSec * 1000.0f);

			gTests++;
			if (deviationSec > absoluteToleranceSec)
			{
				gErrorCount++;
				SoLoud::logStdout(__FILE__ ":" STRINGIZE_MACRO(__LINE__) ":%s: Playback timing for %uHz @ %s exceeded tolerance: "
				                                                         "expected %.4fs, got %.4fs (%.1fms > %.1fms tolerance)\n",
				                  PFUNC, sourceSampleRate, test.name, expectedDuration, actualDuration, deviationSec * 1000.0f, absoluteToleranceSec * 1000.0f);
			}

			soloud.stopAll();
		}
	}

	soloud.deinit();
}

void testMixer()
{
	SoLoud::Soloud soloud;
	SoLoud::Wav wav;
	soloud.init(SoLoud::Soloud::CLIP_ROUNDOFF, SoLoud::Soloud::NULLDRIVER);

	float val[16] = {0.8f, -0.8f, 0.8f, -0.8f, 0.8f, -0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f, 0.8f};
	wav.loadRawWave(val, 2, 441, 1, true);
	float scratch[2048]{};
	wav.setLooping(true);
	SoLoud::handle h = soloud.play(wav);
	int i;
	for (i = 0; i < 10; i++)
		soloud.mix(scratch + 200 * i, 100);
	int waszero = 0;
	for (i = 0; i < 2000; i++)
		if (scratch[i] < 0.00001)
		{
			if (!waszero)
			{
				SoLoud::logStdout("Zero at index %d", i);
			}
			waszero = 1;
		}
		else
		{
			if (waszero)
			{
				SoLoud::logStdout(" - %d\n", i - 1);
			}
			waszero = 0;
		}
	if (waszero)
	{
		SoLoud::logStdout(" - %d\n", i - 1);
	}

	soloud.stopAll();
	soloud.deinit();
}

// Test that Catmull-Rom interpolates every sample from its actual neighbors, no matter how the output is split into blocks
void testCatmullRom()
{
	const unsigned int backendSampleRate = 44100;
	const unsigned int outputSamples = 20000;
	const unsigned int maxMixSize = 1024;
	const float tolerance = 0.0001f;
	const double panGain = std::sqrt(0.5); // of a centered mono sound
	float scratch[maxMixSize * 2];

	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, backendSampleRate, 2048, 2);
	CHECK_RES(res);
	soloud.setMainResampler(SoLoud::Soloud::RESAMPLER_CATMULLROM);
	soloud.setPostClipScaler(1.0f);

	for (unsigned int sourceSampleRate : {96000u, 48000u, 32000u, 22050u, 8000u})
	{
		const double step = (double)sourceSampleRate / backendSampleRate;
		// a tone high enough for neighboring samples to be far apart
		std::vector<float> source((size_t)(outputSamples * step) + 2048);
		for (size_t i = 0; i < source.size(); i++)
			source[i] = 0.5f * (float)std::sin(i * 2.0);
		SoLoud::Wav wav;
		res = wav.loadRawWave(source.data(), (unsigned int)source.size(), (float)sourceSampleRate, 1, true, false);
		CHECK_RES(res);

		for (unsigned int mixSize : {maxMixSize, 512u, 333u, 7u})
		{
			soloud.play(wav);
			double maxError = 0.0;
			for (unsigned int done = 0; done + mixSize <= outputSamples; done += mixSize)
			{
				soloud.mix(scratch, mixSize);
				for (unsigned int i = 0; i < mixSize; i++)
				{
					const double pos = (done + i) * step;
					const size_t at = (size_t)pos;
					const double t = pos - at;
					const double p0 = at > 0 ? source[at - 1] : 0.0, p1 = source[at], p2 = source[at + 1], p3 = source[at + 2];
					const double expected = 0.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (3 * p1 - p0 - 3 * p2 + p3) * t * t * t);
					maxError = std::max(maxError, std::abs(scratch[i * 2] - expected * panGain));
				}
			}
			PRINTINFO("Catmull-Rom %u Hz, %u samples per mix: max error %g\n", sourceSampleRate, mixSize, maxError);
			CHECK(maxError < tolerance);
			soloud.stopAll();
		}
	}

	// a constant signal stays constant while the time-stretch stage engages and goes back to unity (at a tempo that gets the time-domain engine, as
	// the phase vocoder doesn't keep it constant by itself)
	std::vector<float> constant(backendSampleRate, 0.5f);
	SoLoud::Wav wav;
	res = wav.loadRawWave(constant.data(), (unsigned int)constant.size(), 8000.0f, 1, true, false);
	CHECK_RES(res);
	SoLoud::handle h = soloud.play(wav);
	soloud.mix(scratch, 512);
	float maxError = 0.0f;
	for (float tempo : {1.5f, 1.0f})
	{
		soloud.setTempo(h, tempo);
		for (unsigned int block = 0; block < 20; block++)
		{
			soloud.mix(scratch, 512);
			for (unsigned int i = 0; i < 512; i++)
				maxError = std::max(maxError, std::abs(scratch[i * 2] - 0.5f * (float)panGain));
		}
		PRINTINFO("Catmull-Rom over tempo %g: max error %g\n", tempo, maxError);
	}
	CHECK(maxError < 0.01f);

	soloud.deinit();
}

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)
