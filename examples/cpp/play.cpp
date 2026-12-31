// Plays a file, optionally faster or slower and higher or lower.
//
// play <file> [tempo] [pitch]

#include "soloud.h"
#include "soloud_wavstream.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char **argv)
{
	if (argc < 2)
	{
		printf("Usage: %s <file> [tempo] [pitch]\n", argv[0]);
		return 1;
	}

	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init();
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't initialize: %s\n", soloud.getErrorString(res));
		return 1;
	}

	// WavStream decodes while playing, which suits music. Wav decodes everything up front, which suits sound effects.
	SoLoud::WavStream music;
	res = music.load(argv[1]);
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't load %s: %s\n", argv[1], soloud.getErrorString(res));
		return 1;
	}

	// Start paused, so that not even the first moment is heard without the settings
	const SoLoud::handle voice = soloud.play(music, 1.0f, 0.0f, true);
	if (argc > 2)
		soloud.setTempo(voice, (float)atof(argv[2])); // 2 is twice as fast, at the same pitch
	if (argc > 3)
		soloud.setPitchShift(voice, (float)atof(argv[3])); // 2 is an octave up, at the same speed
	soloud.setPause(voice, false);

	// The handle stays valid until the voice is done
	while (soloud.isValidVoiceHandle(voice))
	{
		printf("\r%.1f / %.1f s", soloud.getStreamPosition(voice), music.getLength());
		fflush(stdout);
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	}
	printf("\n");
	return 0;
}
