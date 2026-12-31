// Generated sound effects and speech, played through a bus with an echo on it.

#include "soloud.h"
#include "soloud_biquadresonantfilter.h"
#include "soloud_bus.h"
#include "soloud_echofilter.h"
#include "soloud_sfxr.h"
#include "soloud_speech.h"

#include <chrono>
#include <cstdio>
#include <thread>

static void wait(int aMilliseconds)
{
	std::this_thread::sleep_for(std::chrono::milliseconds(aMilliseconds));
}

int main()
{
	SoLoud::Soloud soloud;
	const SoLoud::result res = soloud.init();
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't initialize: %s\n", soloud.getErrorString(res));
		return 1;
	}

	// Filters have to outlive what they are set on, so they are declared before it
	SoLoud::EchoFilter echo;
	SoLoud::BiquadResonantFilter lowpass;
	echo.setParams(0.25f, 0.5f);
	lowpass.setParams(SoLoud::BiquadResonantFilter::LOWPASS, 8000, 2);

	// Sounds played through a bus are mixed together first, and then share its volume and filters. The bus itself has to be playing for that.
	SoLoud::Bus bus;
	bus.setFilter(0, &echo);
	bus.setFilter(1, &lowpass);
	const SoLoud::handle busVoice = soloud.play(bus);

	printf("Sound effects...\n");
	SoLoud::Sfxr sfxr;
	for (int preset = SoLoud::Sfxr::COIN; preset <= SoLoud::Sfxr::BLIP; preset++)
	{
		sfxr.loadPreset(preset, 1);
		bus.play(sfxr, 0.5f);
		wait(600);
	}

	printf("Speech, with a filter that closes...\n");
	SoLoud::Speech speech;
	speech.setText("Every voice on this bus is going under water.");
	const SoLoud::handle voice = bus.play(speech);
	// Filters are addressed by the voice they are on (here, that of the bus) and their slot. 1 is the lowpass, see above.
	soloud.fadeFilterParameter(busVoice, 1, SoLoud::BiquadResonantFilter::FREQUENCY, 300, 3);
	while (soloud.isValidVoiceHandle(voice))
		wait(50);

	// Let the echo ring out
	wait(1000);
	return 0;
}
