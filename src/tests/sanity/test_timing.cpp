#include "sanity.h"

#include "soloud_bus.h"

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

// What a resampler makes of a position between two samples of aSource. Sinc gets close enough to the tone that the samples were taken from.
static double referenceSample(const std::vector<float> &aSource, double aPos, double aToneStep, double aAmplitude, unsigned int aResampler)
{
	if (aResampler == SoLoud::Soloud::RESAMPLER_SINC)
		return aAmplitude * std::sin(aPos * aToneStep);
	const size_t at = (size_t)aPos;
	const double t = aPos - at;
	const double p0 = at > 0 ? aSource[at - 1] : 0.0, p1 = aSource[at], p2 = aSource[at + 1], p3 = aSource[at + 2];
	if (aResampler == SoLoud::Soloud::RESAMPLER_POINT)
		return p1;
	if (aResampler == SoLoud::Soloud::RESAMPLER_LINEAR)
		return p1 + (p2 - p1) * t;
	return 0.5 * (2 * p1 + (p2 - p0) * t + (2 * p0 - 5 * p1 + 4 * p2 - p3) * t * t + (3 * p1 - p0 - 3 * p2 + p3) * t * t * t);
}

// Test that sounds which play at the output rate come out unchanged, and continue from the right place when the rate changes to it and away from it
void testUnityRate()
{
	const unsigned int backendSampleRate = 44100;
	const unsigned int maxMixSize = 512;
	const double toneStep = 1.0; // about 7 kHz
	const double amplitude = 0.5;
	const double panGain = std::sqrt(0.5); // of a centered sound
	float scratch[maxMixSize * 2];

	struct Stretch
	{
		float speed;
		unsigned int frames;
	};
	const Stretch stretches[] = {
	    {.speed = 1.0f,    .frames = 512},
        {.speed = 1.0f,    .frames = 77 },
        {.speed = 1.5f,    .frames = 333}, // leaves the position between two samples
	    {.speed = 1.0f,    .frames = 512},
        {.speed = 1.0f,    .frames = 100},
        {.speed = 0.5f,    .frames = 101}, // and back on one
	    {.speed = 1.0f,    .frames = 512},
        {.speed = 2.0f,    .frames = 200},
        {.speed = 1.0f,    .frames = 300},
	    {.speed = 1.3719f, .frames = 250}, // doesn't get close to another sample, where rounding would decide which one point sampling takes
	    {.speed = 1.0f,    .frames = 512},
        {.speed = 1.0f,    .frames = 512},
	};

	std::vector<float> source(16384);
	for (size_t i = 0; i < source.size(); i++)
		source[i] = (float)(amplitude * std::sin(i * toneStep));

	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, backendSampleRate, 2048, 2);
	CHECK_RES(res);
	soloud.setPostClipScaler(1.0f);

	SoLoud::Wav wav;
	res = wav.loadRawWave(source.data(), (unsigned int)source.size(), (float)backendSampleRate, 1, true, false);
	CHECK_RES(res);

	for (unsigned int resampler :
	     {SoLoud::Soloud::RESAMPLER_POINT, SoLoud::Soloud::RESAMPLER_LINEAR, SoLoud::Soloud::RESAMPLER_CATMULLROM, SoLoud::Soloud::RESAMPLER_SINC})
	{
		soloud.setMainResampler(resampler);
		CHECK(soloud.getMainResampler() == resampler);

		SoLoud::handle h = soloud.play(wav);
		double pos = 0.0;
		double maxError = 0.0;
		double maxUnchangedError = 0.0;
		double maxPositionError = 0.0;
		for (const Stretch &stretch : stretches)
		{
			soloud.setRelativePlaySpeed(h, stretch.speed);
			const double step = (float)backendSampleRate * stretch.speed / (double)backendSampleRate;
			soloud.mix(scratch, stretch.frames);
			for (unsigned int i = 0; i < stretch.frames; i++)
			{
				const double at = pos + i * step;
				// the silence before the start isn't part of the tone
				if (resampler == SoLoud::Soloud::RESAMPLER_SINC && at != std::floor(at) && at < 4.0)
					continue;
				maxError = std::max(maxError, std::abs(scratch[i * 2] - referenceSample(source, at, toneStep, amplitude, resampler) * panGain));
				if (stretch.speed == 1.0f && pos == std::floor(pos))
					maxUnchangedError = std::max(maxUnchangedError, std::abs(scratch[i * 2] - source[(size_t)at] * panGain));
			}
			pos += stretch.frames * step;
			maxPositionError = std::max(maxPositionError, std::abs(soloud.getStreamPosition(h) * backendSampleRate - pos));
		}
		PRINTINFO("Resampler %u at changing speeds: max error %g, %g at the output rate, position %g\n", resampler, maxError, maxUnchangedError, maxPositionError);
		CHECK(maxError < (resampler == SoLoud::Soloud::RESAMPLER_SINC ? 0.001 : 0.0001));
		CHECK(maxUnchangedError < 0.0000002);
		CHECK(maxPositionError < 0.001);
		soloud.stopAll();

		// a voice that only ticks gets just as far
		soloud.setInaudibleBehavior(h = soloud.play(wav), true, false);
		soloud.mix(scratch, maxMixSize);
		soloud.setVolume(h, 0.0f);
		for (unsigned int block = 0; block < 3; block++)
			soloud.mix(scratch, maxMixSize);
		soloud.setVolume(h, 1.0f);
		soloud.mix(scratch, maxMixSize); // ramps the volume up
		soloud.mix(scratch, maxMixSize);
		maxUnchangedError = 0.0;
		for (unsigned int i = 0; i < maxMixSize; i++)
			maxUnchangedError = std::max(maxUnchangedError, std::abs(scratch[i * 2] - source[(size_t)maxMixSize * 5 + i] * panGain));
		PRINTINFO("Resampler %u after ticking inaudibly: max error %g\n", resampler, maxUnchangedError);
		CHECK(maxUnchangedError < 0.0000002);
		soloud.stopAll();
	}

	// a loop that doesn't fit the blocks
	const unsigned int loopFrames = 3001;
	const unsigned int seamFrames = 64; // crossfaded
	res = wav.loadRawWave(source.data(), loopFrames, (float)backendSampleRate, 1, true, false);
	CHECK_RES(res);
	wav.setLooping(true);
	SoLoud::handle h = soloud.play(wav);
	double maxError = 0.0;
	double maxPositionError = 0.0;
	unsigned int at = 0;
	for (unsigned int block = 0; block < 50; block++)
	{
		soloud.mix(scratch, maxMixSize);
		for (unsigned int i = 0; i < maxMixSize; i++, at = (at + 1) % loopFrames)
		{
			if (at >= seamFrames)
				maxError = std::max(maxError, std::abs(scratch[i * 2] - source[at] * panGain));
		}
		maxPositionError = std::max(maxPositionError, std::abs(soloud.getStreamPosition(h) * backendSampleRate - at));
	}
	PRINTINFO("Loop at the output rate: max error %g, position %g\n", maxError, maxPositionError);
	CHECK(maxError < 0.0000002);
	CHECK(maxPositionError < 0.001);

	soloud.deinit();
}

// Test that sinc interpolation follows a high tone in both channels, no matter how the output is split into blocks
void testSinc()
{
	const unsigned int backendSampleRate = 44100;
	const unsigned int outputSamples = 20000;
	const unsigned int maxMixSize = 1024;
	const double toneStep = 1.4; // about 10 kHz at 44.1 kHz
	const double amplitude = 0.5;
	const double tolerance = 0.002 * amplitude;
	const double panGain = std::sqrt(0.5); // of a centered sound
	float scratch[maxMixSize * 2];

	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, backendSampleRate, 2048, 2);
	CHECK_RES(res);
	soloud.setMainResampler(SoLoud::Soloud::RESAMPLER_SINC);
	soloud.setPostClipScaler(1.0f);

	// the one after the last is refused
	soloud.setMainResampler(SoLoud::Soloud::RESAMPLER_SINC + 1);
	CHECK(soloud.getMainResampler() == SoLoud::Soloud::RESAMPLER_SINC);
	SoLoud::Bus bus;
	bus.setResampler(SoLoud::Soloud::RESAMPLER_SINC);
	CHECK(bus.getResampler() == SoLoud::Soloud::RESAMPLER_SINC);
	bus.setResampler(SoLoud::Soloud::RESAMPLER_SINC + 1);
	CHECK(bus.getResampler() == SoLoud::Soloud::RESAMPLER_SINC);

	for (unsigned int sourceSampleRate : {96000u, 48000u, 32000u, 22050u, 8000u})
	{
		const double step = (double)sourceSampleRate / backendSampleRate;
		const size_t frames = (size_t)(outputSamples * step) + 2048;
		std::vector<float> source(frames * 2); // one channel after the other
		for (size_t i = 0; i < frames; i++)
		{
			source[i] = (float)(amplitude * std::sin(i * toneStep));
			source[i + frames] = (float)(amplitude * std::cos(i * toneStep));
		}
		SoLoud::Wav wav;
		res = wav.loadRawWave(source.data(), (unsigned int)source.size(), (float)sourceSampleRate, 2, true, false);
		CHECK_RES(res);

		const auto measure = [&](unsigned int aMixSize, double aGain) {
			double maxError = 0.0;
			for (unsigned int done = 0; done + aMixSize <= outputSamples; done += aMixSize)
			{
				soloud.mix(scratch, aMixSize);
				for (unsigned int i = 0; i < aMixSize; i++)
				{
					const double pos = (done + i) * step;
					if (pos < 3.0) // where the silence before the start is among the samples
						continue;
					maxError = std::max(maxError, std::abs(scratch[i * 2] - amplitude * std::sin(pos * toneStep) * aGain));
					maxError = std::max(maxError, std::abs(scratch[i * 2 + 1] - amplitude * std::cos(pos * toneStep) * aGain));
				}
			}
			soloud.stopAll();
			return maxError;
		};
		for (unsigned int mixSize : {maxMixSize, 512u, 333u, 7u})
		{
			soloud.play(wav);
			const double maxError = measure(mixSize, panGain);
			PRINTINFO("Sinc %u Hz, %u samples per mix: max error %g\n", sourceSampleRate, mixSize, maxError);
			CHECK(maxError < tolerance);
		}

		// the bus itself plays at the output rate, and is panned as well
		soloud.play(bus);
		bus.play(wav);
		const double maxError = measure(333, panGain * panGain);
		PRINTINFO("Sinc %u Hz on a bus: max error %g\n", sourceSampleRate, maxError);
		CHECK(maxError < tolerance);
	}

	// a constant signal stays constant between samples
	std::vector<float> constant(8000, 0.5f);
	SoLoud::Wav wav;
	res = wav.loadRawWave(constant.data(), (unsigned int)constant.size(), 8000.0f, 1, true, false);
	CHECK_RES(res);
	SoLoud::handle h = soloud.play(wav);
	soloud.mix(scratch, 512);
	double maxError = 0.0;
	for (unsigned int block = 0; block < 20; block++)
	{
		soloud.mix(scratch, 512);
		for (unsigned int i = 0; i < 512; i++)
			maxError = std::max(maxError, std::abs(scratch[i * 2] - 0.5 * panGain));
	}
	PRINTINFO("Sinc on a constant: max error %g\n", maxError);
	CHECK(maxError < 0.000001);

	// and the voice still ends by itself
	for (unsigned int block = 0; block < 100 && soloud.isValidVoiceHandle(h); block++)
		soloud.mix(scratch, 512);
	CHECK(!soloud.isValidVoiceHandle(h));

	soloud.deinit();
}

// Test that loops which continue smoothly are played as they are, and that others don't click, wherever reads of the source happen to end
void testLoopSeam()
{
	const unsigned int sampleRate = 44100;
	const unsigned int maxMixSize = 512;
	const unsigned int fadeFrames = 64;
	const unsigned int outputFrames = 20000;
	const double amplitude = 0.5;
	const double panGain = std::sqrt(0.5); // of a centered sound

	enum SHAPE
	{
		SMOOTH,
		HIGH,   // close to half the sample rate, so neighboring samples are far apart
		SQUARE, // with an edge at the seam, and others close to it
		JUMP,   // from the lowest to the highest value
		SHAPE_COUNT
	};
	const char *names[SHAPE_COUNT] = {"smooth", "high", "square", "jump"};

	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init(0, BACKEND, sampleRate, maxMixSize, 2);
	CHECK_RES(res);
	soloud.setPostClipScaler(1.0f);
	alignas(32) float scratch[maxMixSize * 2];

	for (unsigned int shape = 0; shape < SHAPE_COUNT; shape++)
	{
		double worstError = 0.0, worstFadeError = 0.0, worstStep = 0.0;
		for (const unsigned int loopFrames : {512u, 1024u, 1000u, 1151u, 3001u})
		{
			// the channels differ, the second one never has a jump
			std::vector<float> source((size_t)loopFrames * 2);
			for (unsigned int i = 0; i < loopFrames; i++)
			{
				const double turn = 2.0 * M_PI * i / loopFrames;
				double value = 0.0;
				switch (shape)
				{
				case SMOOTH:
					value = sin(turn * 5);
					break;
				case HIGH:
					value = sin(turn * (loopFrames * 2 / 5)); // NOLINT(bugprone-integer-division)
					break;
				case SQUARE:
					value = sin(turn * (loopFrames / 20) + 0.1) < 0.0 ? -1.0 : 1.0; // NOLINT(bugprone-integer-division)
					break;
				default:
					value = cos(turn * 0.5);
					break;
				}
				source[i] = (float)(amplitude * value);
				source[(size_t)loopFrames + i] = (float)(amplitude * sin(turn));
			}
			SoLoud::Wav wav;
			res = wav.loadRawWave(source.data(), loopFrames * 2, (float)sampleRate, 2, true, false);
			CHECK_RES(res);
			wav.setLooping(true);

			for (const unsigned int mixSize : {64u, 333u, 512u})
			{
				soloud.play(wav, 1.0f);
				double previous[2]{};
				for (unsigned int frame = 0; frame < outputFrames;)
				{
					soloud.mix(scratch, mixSize);
					for (unsigned int i = 0; i < mixSize; i++, frame++)
					{
						const unsigned int at = frame % loopFrames;
						for (unsigned int ch = 0; ch < 2; ch++)
						{
							const double value = scratch[i * 2 + ch] / panGain;
							const double step = std::abs(value - previous[ch]);
							previous[ch] = value;
							if (frame < maxMixSize)
								continue; // the volume ramps up
							const double error = std::abs(value - source[(size_t)ch * loopFrames + at]);
							double &worst = at < fadeFrames ? worstFadeError : worstError;
							if (shape != JUMP || ch == 1 || at >= fadeFrames)
								worst = std::max(worst, error);
							worstStep = std::max(worstStep, step);
						}
					}
				}
				soloud.stopAll();
			}
		}
		PRINTINFO("Loop seam, %s: max error %g, %g after the seam, largest step %g\n", names[shape], worstError, worstFadeError, worstStep);
		CHECK(worstError < 0.000001);
		CHECK(worstFadeError < 0.001 * amplitude);
		if (shape == JUMP)
		{
			CHECK(worstStep < 0.05 * amplitude);
		}
	}
	soloud.deinit();
}

// NOLINTEND(cppcoreguidelines-avoid-c-arrays, modernize-avoid-c-arrays)
