// Lists the playback devices, or plays a sound on one of them.
//
// devices [number]

#include "soloud.h"
#include "soloud_speech.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <thread>

int main(int argc, char **argv)
{
	SoLoud::Soloud soloud;
	SoLoud::result res = soloud.init();
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't initialize: %s\n", soloud.getErrorString(res));
		return 1;
	}

	// The list belongs to the engine, and is valid until the next call
	SoLoud::DeviceInfo *devices = nullptr;
	unsigned int count = 0;
	res = soloud.enumerateDevices(&devices, &count);
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't list the devices: %s\n", soloud.getErrorString(res));
		return 1;
	}
	for (unsigned int i = 0; i < count; i++)
		printf("%u: %s%s%s\n", i, devices[i].name.data(), devices[i].isDefault ? " (default)" : "", devices[i].isExclusive ? " (exclusive)" : "");

	if (argc < 2)
		return 0;
	const unsigned int choice = (unsigned int)atoi(argv[1]);
	if (choice >= count)
	{
		printf("There is no device %u\n", choice);
		return 1;
	}

	SoLoud::Speech speech;
	speech.setText("This is the device you have chosen.");
	const SoLoud::handle voice = soloud.play(speech, -1, 0, true);

	// This can be done at any time: whatever is playing continues on the new device
	res = soloud.setDevice(devices[choice].identifier.data());
	if (res != SoLoud::SO_NO_ERROR)
	{
		printf("Can't switch to it: %s\n", soloud.getErrorString(res));
		return 1;
	}
	soloud.setPause(voice, false);
	while (soloud.isValidVoiceHandle(voice))
		std::this_thread::sleep_for(std::chrono::milliseconds(50));
	return 0;
}
