// A sound that circles the listener.

#include "soloud.h"
#include "soloud_sfxr.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

int main()
{
	SoLoud::Soloud soloud;
	const SoLoud::result res = soloud.init();
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't initialize: %s\n", soloud.getErrorString(res));
		return 1;
	}

	SoLoud::Sfxr sound;
	sound.loadPreset(SoLoud::Sfxr::POWERUP, 3);
	sound.setLooping(true);
	// Full volume up to a distance of 1, and quieter the further away it is
	sound.set3dMinMaxDistance(1, 100);
	sound.set3dAttenuation(SoLoud::AudioSource::INVERSE_DISTANCE, 0.5f);

	// Stand in the middle, looking along the z axis, with y pointing up
	soloud.set3dListenerParameters(0, 0, 0, 0, 0, 1, 0, 1, 0);

	constexpr float RADIUS = 5;          // m
	constexpr float ROUND_TIME = 4;      // s
	constexpr float DURATION = 12;       // s
	constexpr float FRAME_TIME = 0.016f; // s
	constexpr float ANGULAR_SPEED = 2 * 3.14159265f / ROUND_TIME;

	const SoLoud::handle voice = soloud.play3d(sound, 0, 0, RADIUS);
	for (float t = 0; t < DURATION; t += FRAME_TIME)
	{
		const float x = std::sin(t * ANGULAR_SPEED) * RADIUS;
		const float z = std::cos(t * ANGULAR_SPEED) * RADIUS;
		// The velocity is only used for the doppler effect
		soloud.set3dSourceParameters(voice, x, 0, z, z * ANGULAR_SPEED, 0, -x * ANGULAR_SPEED);
		// None of the 3d settings do anything until this is called, usually once per frame
		soloud.update3dAudio();
		printf("\rx %5.1f  z %5.1f", x, z);
		fflush(stdout);
		std::this_thread::sleep_for(std::chrono::duration<float>(FRAME_TIME));
	}
	printf("\n");
	return 0;
}
