/* **************************************************
 *  WARNING: this is a generated file. Do not edit. *
 *  Any edits will be overwritten by the generator. *
 ************************************************** */

/*
SoLoud audio engine
Copyright (c) 2013-2020 Jari Komppa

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

/* SoLoud C-Api Code Generator (c)2013-2020 Jari Komppa http://iki.fi/sol/ */

/*
 * - Objects are created with X_create and destroyed with X_destroy. X_create returns NULL if there isn't enough memory. A source can be
 *   played any number of times at once, and destroying it stops it. A filter has to outlive the sources, busses and engines it is set on.
 * - A source belongs to one engine at a time: playing it on another one stops it on the first.
 * - Functions with optional parameters come in two versions: X_y leaves them at the defaults which X_yEx has in its comments.
 * - Any kind of source can be passed as an AudioSource, and any kind of filter as a Filter.
 * - Unless noted otherwise, functions that return an int return an error code (SOLOUD_SO_NO_ERROR, which is 0, on success), or 0 and 1
 *   for no and yes.
 * - The documentation is that of the C++ API: what it calls y() or X::y() is X_y() here, and the constants have a prefix as well.
 * - Memory passed to a function always stays the caller's. It is copied if necessary, unless aCopy is 0.
 */

#ifndef SOLOUD_C_H_INCLUDED
#define SOLOUD_C_H_INCLUDED

#include <stdbool.h>

#ifdef __cplusplus
extern "C"
{
#endif
	// Collected enumerations
	enum SOLOUD_ENUMS
	{
		SOLOUD_AUTO = 0,
		SOLOUD_MINIAUDIO = 1,
		SOLOUD_SDL3 = 2,
		// windows only, never picked by AUTO; use enumerateDevices(..., ASIO) to list the installed drivers before init(). the driver is loaded on
		// the thread that calls init(), and every device call except isDeviceLost() and enumerateDevices() has to come from that same thread, which
		// also has to pump window messages (drivers deliver their notifications through it)
		SOLOUD_ASIO = 3,
		SOLOUD_NOSOUND = 4,
		SOLOUD_NULLDRIVER = 5,
		SOLOUD_BACKEND_MAX = 6,
		// Use round-off clipper
		SOLOUD_CLIP_ROUNDOFF = 1,
		SOLOUD_ENABLE_VISUALIZATION = 2,
		SOLOUD_LEFT_HANDED_3D = 4,
		SOLOUD_NO_FPU_REGISTER_CHANGE = 8,
		// only with MiniAudio+WASAPI, try initializing in exclusive mode before shared mode
		SOLOUD_INIT_EXCLUSIVE = 16,
		SOLOUD_WAVE_SQUARE = 0,
		SOLOUD_WAVE_SAW = 1,
		SOLOUD_WAVE_SIN = 2,
		SOLOUD_WAVE_TRIANGLE = 3,
		SOLOUD_WAVE_BOUNCE = 4,
		SOLOUD_WAVE_JAWS = 5,
		SOLOUD_WAVE_HUMPS = 6,
		SOLOUD_WAVE_FSQUARE = 7,
		SOLOUD_WAVE_FSAW = 8,
		// Nearest earlier sample: the cheapest one, and audibly distorted
		SOLOUD_RESAMPLER_POINT = 0,
		// Linear interpolation: cheap, dulls and distorts high frequencies
		SOLOUD_RESAMPLER_LINEAR = 1,
		// Cubic interpolation: cleaner than linear, mostly for low and middle frequencies
		SOLOUD_RESAMPLER_CATMULLROM = 2,
		// Windowed sinc interpolation over 8 samples: the only one that keeps high frequencies clean
		SOLOUD_RESAMPLER_SINC = 3,
		// The instances from this audio source should loop
		AUDIOSOURCE_SHOULD_LOOP = 1,
		// Only one instance of this audio source should play at the same time
		AUDIOSOURCE_SINGLE_INSTANCE = 2,
		// Visualization data gathering enabled. Only for busses.
		AUDIOSOURCE_VISUALIZATION_DATA = 4,
		// Audio instances created from this source are affected by 3d processing
		AUDIOSOURCE_PROCESS_3D = 8,
		// Audio instances created from this source have listener-relative 3d coordinates
		AUDIOSOURCE_LISTENER_RELATIVE = 16,
		// Delay start of sound by the distance from listener
		AUDIOSOURCE_DISTANCE_DELAY = 32,
		// If inaudible, should be killed (default)
		AUDIOSOURCE_INAUDIBLE_KILL = 64,
		// If inaudible, should still be ticked (default = pause)
		AUDIOSOURCE_INAUDIBLE_TICK = 128,
		// Disable auto-stop
		AUDIOSOURCE_DISABLE_AUTOSTOP = 256,
		// No attenuation
		AUDIOSOURCE_NO_ATTENUATION = 0,
		// Inverse distance attenuation model
		AUDIOSOURCE_INVERSE_DISTANCE = 1,
		// Linear distance attenuation model
		AUDIOSOURCE_LINEAR_DISTANCE = 2,
		// Exponential distance attenuation model
		AUDIOSOURCE_EXPONENTIAL_DISTANCE = 3,
		BASSBOOSTFILTER_WET = 0,
		BASSBOOSTFILTER_BOOST = 1,
		BIQUADRESONANTFILTER_LOWPASS = 0,
		BIQUADRESONANTFILTER_HIGHPASS = 1,
		BIQUADRESONANTFILTER_BANDPASS = 2,
		BIQUADRESONANTFILTER_WET = 0,
		BIQUADRESONANTFILTER_TYPE = 1,
		BIQUADRESONANTFILTER_FREQUENCY = 2,
		BIQUADRESONANTFILTER_RESONANCE = 3,
		DUCKFILTER_WET = 0,
		DUCKFILTER_ONRAMP = 1,
		DUCKFILTER_OFFRAMP = 2,
		DUCKFILTER_LEVEL = 3,
		ECHOFILTER_WET = 0,
		ECHOFILTER_DELAY = 1,
		ECHOFILTER_DECAY = 2,
		ECHOFILTER_FILTER = 3,
		EQFILTER_WET = 0,
		EQFILTER_BAND1 = 1,
		EQFILTER_BAND2 = 2,
		EQFILTER_BAND3 = 3,
		EQFILTER_BAND4 = 4,
		EQFILTER_BAND5 = 5,
		EQFILTER_BAND6 = 6,
		EQFILTER_BAND7 = 7,
		EQFILTER_BAND8 = 8,
		FILTER_FLOAT_PARAM = 0,
		FILTER_INT_PARAM = 1,
		FILTER_BOOL_PARAM = 2,
		FLANGERFILTER_WET = 0,
		FLANGERFILTER_DELAY = 1,
		FLANGERFILTER_FREQ = 2,
		FREEVERBFILTER_WET = 0,
		FREEVERBFILTER_FREEZE = 1,
		FREEVERBFILTER_ROOMSIZE = 2,
		FREEVERBFILTER_DAMP = 3,
		FREEVERBFILTER_WIDTH = 4,
		LOFIFILTER_WET = 0,
		LOFIFILTER_SAMPLERATE = 1,
		LOFIFILTER_BITDEPTH = 2,
		NOISE_WHITE = 0,
		NOISE_PINK = 1,
		NOISE_BROWNISH = 2,
		NOISE_BLUEISH = 3,
		ROBOTIZEFILTER_WET = 0,
		ROBOTIZEFILTER_FREQ = 1,
		ROBOTIZEFILTER_WAVE = 2,
		SFXR_COIN = 0,
		SFXR_LASER = 1,
		SFXR_EXPLOSION = 2,
		SFXR_POWERUP = 3,
		SFXR_HURT = 4,
		SFXR_JUMP = 5,
		SFXR_BLIP = 6,
		SPEECH_KW_SAW = 0,
		SPEECH_KW_TRIANGLE = 1,
		SPEECH_KW_SIN = 2,
		SPEECH_KW_SQUARE = 3,
		SPEECH_KW_PULSE = 4,
		SPEECH_KW_NOISE = 5,
		SPEECH_KW_WARBLE = 6,
		VIC_PAL = 0,
		VIC_NTSC = 1,
		VIC_BASS = 0,
		VIC_ALTO = 1,
		VIC_SOPRANO = 2,
		VIC_NOISE = 3,
		VIC_MAX_REGS = 4,
		WAVESHAPERFILTER_WET = 0,
		WAVESHAPERFILTER_AMOUNT = 1,
		// Try FFmpeg (if it is available) before the other decoders, rather than after them
		WAVSTREAM_PREFER_FFMPEG = 1,
		// Find out the exact length when loading. This can read the whole file, which takes longer
		WAVSTREAM_PRESCAN = 2,
		// No error
		SOLOUD_SO_NO_ERROR = 0,
		// Some parameter is invalid
		SOLOUD_INVALID_PARAMETER = 1,
		// File not found
		SOLOUD_FILE_NOT_FOUND = 2,
		// File found, but could not be loaded
		SOLOUD_FILE_LOAD_FAILED = 3,
		// DLL not found, or wrong DLL
		SOLOUD_DLL_NOT_FOUND = 4,
		// Out of memory
		SOLOUD_OUT_OF_MEMORY = 5,
		// Feature not implemented
		SOLOUD_NOT_IMPLEMENTED = 6,
		// Other error
		SOLOUD_UNKNOWN_ERROR = 7,
		SOLOUD_SAMPLE_FLOAT32 = 0,
		SOLOUD_SAMPLE_UNSIGNED8 = 1,
		SOLOUD_SAMPLE_SIGNED16 = 2,
		SOLOUD_SAMPLE_SIGNED24 = 3,
		SOLOUD_SAMPLE_SIGNED32 = 4,
	};

	// Object types. The base classes are void, so that pointers to what is derived from them convert implicitly.
	typedef struct Soloud Soloud;
	typedef void AudioSource;
	typedef struct Ay Ay;
	typedef struct BassboostFilter BassboostFilter;
	typedef struct BiquadResonantFilter BiquadResonantFilter;
	typedef struct Bus Bus;
	typedef struct DCRemovalFilter DCRemovalFilter;
	typedef struct DuckFilter DuckFilter;
	typedef struct EchoFilter EchoFilter;
	typedef struct EqFilter EqFilter;
	typedef struct FFTFilter FFTFilter;
	typedef void Filter;
	typedef struct FlangerFilter FlangerFilter;
	typedef struct FreeverbFilter FreeverbFilter;
	typedef struct LofiFilter LofiFilter;
	typedef struct Monotone Monotone;
	typedef struct Noise Noise;
	typedef struct Openmpt Openmpt;
	typedef struct Queue Queue;
	typedef struct RobotizeFilter RobotizeFilter;
	typedef struct Sfxr Sfxr;
	typedef struct Speech Speech;
	typedef struct TedSid TedSid;
	typedef struct Vic Vic;
	typedef struct Vizsn Vizsn;
	typedef struct Wav Wav;
	typedef struct WaveShaperFilter WaveShaperFilter;
	typedef struct WavStream WavStream;

	typedef struct DeviceInfo
	{
		// Human-readable device name
		char name[256];
		// Backend-specific device identifier
		char identifier[128];
		// BACKENDS value of the backend the device belongs to (pass it to init() together with the identifier)
		unsigned int backend;
		// Whether this is the default device
		bool isDefault;
		// Whether this represents exclusive mode access
		bool isExclusive;
		// Backend-specific device info (optional)
		void *nativeDeviceInfo;
	} DeviceInfo;

	// API to set a custom log output function instead of printf() and fprintf(stderr).
	// SoLoud will not try to synchronize calls to these functions (the log itself or the setter functions), so plan accordingly.
	// NOTE: The SDL3 output backend will use the SDL_Log facilities instead of this, which can be customized with the SDL3 API directly.
	// NOTE: There is currently no way to distinguish "log levels" in the callback, or have a guaranteed prefix/prefixless string.
	// Log levels can be set with the SOLOUD_DEBUG={debug|info|warn|error|none} environment variable.
	typedef void (*logFunctionType)(const char *aOutputString, void *aUserdata);

	/*
	 * Soloud
	 */
	void Soloud_destroy(Soloud *aSoloud);
	Soloud *Soloud_create(void);
	// Initialize SoLoud. Must be called before SoLoud can be used.
	// aDeviceIdentifier optionally selects the playback device (see enumerateDevices()), NULL means the backend's default device (for ASIO, which
	// has no default, the first installed driver). Backends that can't open a specific device directly switch to it after initializing;
	// initialization fails if that doesn't succeed.
	int Soloud_init(Soloud *aSoloud);
	int Soloud_initEx(Soloud *aSoloud, unsigned int aFlags /* = SOLOUD_CLIP_ROUNDOFF */, unsigned int aBackend /* = SOLOUD_AUTO */,
	                  unsigned int aSamplerate /* = SOLOUD_AUTO */, unsigned int aBufferSize /* = SOLOUD_AUTO */, unsigned int aChannels /* = 2 */,
	                  const char *aDeviceIdentifier /* = NULL */);
	// Pause the playback device. To pause sounds, use setPause or setPauseAll.
	int Soloud_pause(Soloud *aSoloud);
	// Resume the playback device
	int Soloud_resume(Soloud *aSoloud);
	// Deinitialize SoLoud. Must be called before shutting down.
	void Soloud_deinit(Soloud *aSoloud);
	// Query SoLoud version number (should equal to SOLOUD_VERSION macro)
	unsigned int Soloud_getVersion(Soloud *aSoloud);
	// Translate error number to an asciiz string
	const char *Soloud_getErrorString(Soloud *aSoloud, int aErrorCode);
	// Returns current backend ID (BACKENDS enum)
	unsigned int Soloud_getBackendId(Soloud *aSoloud);
	// Returns current backend string. May be NULL.
	const char *Soloud_getBackendString(Soloud *aSoloud);
	// Returns current backend channel count (1 mono, 2 stereo, etc)
	unsigned int Soloud_getBackendChannels(Soloud *aSoloud);
	// Returns current backend sample rate
	unsigned int Soloud_getBackendSamplerate(Soloud *aSoloud);
	// Returns current backend buffer size
	unsigned int Soloud_getBackendBufferSize(Soloud *aSoloud);
	// Enumerates available playback devices.
	//
	// Parameters
	// ----------
	// ppDevices (out)
	//     Pointer to array of DeviceInfo structures. Points to internal storage that remains
	//     valid until the next call to enumerateDevices() or until SoLoud is destroyed.
	//
	// pDeviceCount (out)
	//     Number of devices returned in ppDevices array.
	//
	// aBackend (in)
	//     Backend whose devices to list (BACKENDS enum). AUTO lists the current backend's devices.
	//     Any other backend can be listed while a different one is active, or before init():
	//     MiniAudio goes through a temporary context for that, SDL3 initializes its audio
	//     subsystem (and leaves it initialized, its device ids are only valid while it is), ASIO
	//     reads the installed drivers from the registry. Identifiers obtained this way are valid
	//     for init()'s aDeviceIdentifier with that backend.
	//
	// Return Value
	// ------------
	// SO_NO_ERROR if successful; error code otherwise.
	// NOT_IMPLEMENTED if the backend doesn't support device enumeration.
	//
	// Thread Safety
	// -------------
	// Unsafe. Do not call from multiple threads simultaneously.
	//
	// Remarks
	// -------
	// The returned device list points to internal storage and becomes invalid on the next
	// call to enumerateDevices(). Device availability may change over time (devices can
	// be plugged/unplugged), so re-enumerate when needed.
	//
	// For backends that support exclusive mode (e.g., WASAPI), each physical device will
	// appear twice in the enumeration: once for shared mode and once for exclusive mode.
	// Check the isExclusive field to distinguish between them.
	//
	// Each entry records the backend it belongs to in its backend field, so entries from
	// several enumerations can be kept in one list. ASIO lists the installed drivers, none
	// of which is marked as the default.
	int Soloud_enumerateDevices(Soloud *aSoloud, DeviceInfo **ppDevices, unsigned int *pDeviceCount);
	int Soloud_enumerateDevicesEx(Soloud *aSoloud, DeviceInfo **ppDevices, unsigned int *pDeviceCount, unsigned int aBackend /* = SOLOUD_AUTO */);
	// Gets information about the currently active playback device.
	//
	// Parameters
	// ----------
	// pDeviceInfo (out)
	//     DeviceInfo structure to receive current device information.
	//
	// Return Value
	// ------------
	// SO_NO_ERROR if successful; error code otherwise.
	// NOT_IMPLEMENTED if current backend doesn't support device enumeration.
	//
	// Thread Safety
	// -------------
	// Safe, except with the ASIO backend (init() thread only, see BACKENDS).
	int Soloud_getCurrentDevice(Soloud *aSoloud, DeviceInfo *pDeviceInfo);
	// Switches to a different playback device.
	//
	// Parameters
	// ----------
	// deviceIdentifier (in)
	//     Device identifier string from DeviceInfo.identifier, or NULL for default device.
	//
	// Return Value
	// ------------
	// SO_NO_ERROR if successful; error code otherwise.
	// NOT_IMPLEMENTED if current backend doesn't support device switching.
	// INVALID_PARAMETER if device identifier is invalid.
	//
	// Thread Safety
	// -------------
	// Safe, except with the ASIO backend (init() thread only, see BACKENDS).
	//
	// Remarks
	// -------
	// Audio playback will continue seamlessly on the new device. If the new device has
	// different capabilities (sample rate, channels), internal buffers will be reconfigured
	// automatically. Currently playing sounds will continue from their current position.
	//
	// When switching to an exclusive mode device, initialization may fail if the device
	// does not support exclusive mode or if another application has exclusive access.
	// In such cases, this function will return an error code.
	int Soloud_setDevice(Soloud *aSoloud, const char *deviceIdentifier);
	// Gets the output latency of the current playback device.
	//
	// Parameters
	// ----------
	// pLatencyFrames (out)
	//     Time between a mix callback and its first frame becoming audible, in sample frames at the
	//     backend sample rate.
	// pCallbackFrames (out, optional)
	//     Number of sample frames that a mix callback asks for, which can be very different from
	//     getBackendBufferSize(). Stream positions jump ahead by this much with every callback, so on
	//     average they are the latency plus half of this ahead of what is audible.
	//
	// Return Value
	// ------------
	// SO_NO_ERROR if successful; error code otherwise.
	// NOT_IMPLEMENTED if the current backend can't report latency, or if it isn't known yet.
	// MiniAudio supports this for WASAPI, DirectSound, WinMM, Core Audio, PulseAudio, ALSA, JACK and
	// Web Audio. It measures both values during the first 1.5 seconds after a device is opened or
	// rerouted (Core Audio knows them immediately), and returns the same ones from then on.
	// SDL3 doesn't support this, since SDL has no way to query it.
	//
	// Thread Safety
	// -------------
	// Backend dependent; ASIO only accepts calls from the thread that called init() (see BACKENDS).
	int Soloud_getDeviceLatency(Soloud *aSoloud, unsigned int *pLatencyFrames);
	int Soloud_getDeviceLatencyEx(Soloud *aSoloud, unsigned int *pLatencyFrames, unsigned int *pCallbackFrames /* = NULL */);
	// Gets the range of buffer sizes the current playback device accepts (for init()'s aBufferSize).
	//
	// Parameters
	// ----------
	// pMinSize, pMaxSize, pPreferredSize (out)
	//     Limits and the driver's preferred size, in sample frames.
	//
	// pGranularity (out)
	//     Step between valid sizes: a positive value means multiples of it counted from the
	//     minimum, -1 means powers of two counted from the minimum, 0 means there is no fixed
	//     step (typically because the minimum and maximum are the same).
	//
	// Return Value
	// ------------
	// SO_NO_ERROR if successful; error code otherwise.
	// NOT_IMPLEMENTED if the current backend doesn't expose buffer size limits.
	//
	// Thread Safety
	// -------------
	// Backend dependent; ASIO only accepts calls from the thread that called init() (see BACKENDS).
	int Soloud_getBufferSizeLimits(Soloud *aSoloud, unsigned int *pMinSize, unsigned int *pMaxSize, unsigned int *pPreferredSize, int *pGranularity);
	// Opens the settings panel of the current playback device's driver, if it has one (e.g. ASIO drivers).
	//
	// Return Value
	// ------------
	// SO_NO_ERROR if successful; error code otherwise.
	// NOT_IMPLEMENTED if the current backend or device has no control panel.
	//
	// Thread Safety
	// -------------
	// Backend dependent; ASIO only accepts calls from the thread that called init() (see BACKENDS).
	//
	// Remarks
	// -------
	// The call can block until the panel is closed. Settings changed in the panel can require
	// the device to be reopened, see isDeviceLost().
	int Soloud_openDeviceControlPanel(Soloud *aSoloud);
	// Checks whether the current playback device has stopped working.
	//
	// Return Value
	// ------------
	// true if the backend can't play audio on its device until it is reopened: the device was
	// unplugged or disabled (MiniAudio, ASIO), or its driver requested a reset (ASIO, e.g. after
	// buffer size changes in its control panel). Recover by calling setDevice() again, or by
	// re-initializing. A reopened ASIO device uses whatever its driver prefers now rather than the
	// buffer size and sample rate init() asked for, so the panel's settings stick.
	//
	// Thread Safety
	// -------------
	// Safe.
	int Soloud_isDeviceLost(Soloud *aSoloud);
	// Set speaker position in 3d space
	int Soloud_setSpeakerPosition(Soloud *aSoloud, unsigned int aChannel, float aX, float aY, float aZ);
	// Get speaker position in 3d space
	int Soloud_getSpeakerPosition(Soloud *aSoloud, unsigned int aChannel, float *aX, float *aY, float *aZ);
	// Start playing a sound. Returns voice handle, which can be ignored or used to alter the playing sound's parameters, or 0 if there is no free
	// voice or not enough memory. Negative volume means to use default. Destroying the sound stops it, and so does playing it on another Soloud
	// object.
	unsigned int Soloud_play(Soloud *aSoloud, AudioSource *aSound);
	unsigned int Soloud_playEx(Soloud *aSoloud, AudioSource *aSound, float aVolume /* = -1.0f */, float aPan /* = 0.0f */, int aPaused /* = 0 */,
	                           unsigned int aBus /* = 0 */);
	// Start playing a sound delayed in relation to other sounds called via this function. Negative volume means to use default.
	unsigned int Soloud_playClocked(Soloud *aSoloud, double aSoundTime, AudioSource *aSound);
	unsigned int Soloud_playClockedEx(Soloud *aSoloud, double aSoundTime, AudioSource *aSound, float aVolume /* = -1.0f */, float aPan /* = 0.0f */,
	                                  unsigned int aBus /* = 0 */);
	// Start playing a 3d audio source
	unsigned int Soloud_play3d(Soloud *aSoloud, AudioSource *aSound, float aPosX, float aPosY, float aPosZ);
	unsigned int Soloud_play3dEx(Soloud *aSoloud, AudioSource *aSound, float aPosX, float aPosY, float aPosZ, float aVelX /* = 0.0f */, float aVelY /* = 0.0f */,
	                             float aVelZ /* = 0.0f */, float aVolume /* = 1.0f */, int aPaused /* = 0 */, unsigned int aBus /* = 0 */);
	// Start playing a 3d audio source, delayed in relation to other sounds called via this function.
	unsigned int Soloud_play3dClocked(Soloud *aSoloud, double aSoundTime, AudioSource *aSound, float aPosX, float aPosY, float aPosZ);
	unsigned int Soloud_play3dClockedEx(Soloud *aSoloud, double aSoundTime, AudioSource *aSound, float aPosX, float aPosY, float aPosZ, float aVelX /* = 0.0f */,
	                                    float aVelY /* = 0.0f */, float aVelZ /* = 0.0f */, float aVolume /* = 1.0f */, unsigned int aBus /* = 0 */);
	// Start playing a sound without any panning. It will be played at full volume.
	unsigned int Soloud_playBackground(Soloud *aSoloud, AudioSource *aSound);
	unsigned int Soloud_playBackgroundEx(Soloud *aSoloud, AudioSource *aSound, float aVolume /* = -1.0f */, int aPaused /* = 0 */, unsigned int aBus /* = 0 */);
	// Seek the audio stream to certain point in time. Some streams can't seek backwards.
	int Soloud_seek(Soloud *aSoloud, unsigned int aVoiceHandle, double aSeconds);
	// Stop the sound.
	void Soloud_stop(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Stop all voices.
	void Soloud_stopAll(Soloud *aSoloud);
	// Stop all voices that play this sound source
	void Soloud_stopAudioSource(Soloud *aSoloud, AudioSource *aSound);
	// Count voices that play this audio source
	int Soloud_countAudioSource(Soloud *aSoloud, AudioSource *aSound);
	// Set a live filter parameter. Use 0 for the global filters.
	void Soloud_setFilterParameter(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId, float aValue);
	// Get a live filter parameter. Use 0 for the global filters.
	float Soloud_getFilterParameter(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId);
	// Fade a live filter parameter. Use 0 for the global filters.
	void Soloud_fadeFilterParameter(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId, float aTo, double aTime);
	// Oscillate a live filter parameter. Use 0 for the global filters.
	void Soloud_oscillateFilterParameter(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId, float aFrom, float aTo,
	                                     double aTime);
	// Get current play time, in seconds.
	double Soloud_getStreamTime(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current sample position, in seconds.
	double Soloud_getStreamPosition(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current pause state.
	int Soloud_getPause(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current volume.
	float Soloud_getVolume(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current overall volume (set volume * 3d volume)
	float Soloud_getOverallVolume(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current pan.
	float Soloud_getPan(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current sample rate.
	float Soloud_getSamplerate(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current voice protection state.
	int Soloud_getProtectVoice(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get the current number of busy voices.
	unsigned int Soloud_getActiveVoiceCount(Soloud *aSoloud);
	// Get the current number of voices in SoLoud
	unsigned int Soloud_getVoiceCount(Soloud *aSoloud);
	// Check if the handle is still valid, or if the sound has stopped.
	int Soloud_isValidVoiceHandle(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current relative play speed.
	float Soloud_getRelativePlaySpeed(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current tempo (see setTempo); 1.0 unless set.
	float Soloud_getTempo(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current pitch shift (see setPitchShift); 1.0 unless set.
	float Soloud_getPitchShift(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get current post-clip scaler value.
	float Soloud_getPostClipScaler(Soloud *aSoloud);
	// Get the current main resampler
	unsigned int Soloud_getMainResampler(Soloud *aSoloud);
	// Get current global volume
	float Soloud_getGlobalVolume(Soloud *aSoloud);
	// Get current maximum active voice setting
	unsigned int Soloud_getMaxActiveVoiceCount(Soloud *aSoloud);
	// Query whether a voice is set to loop.
	int Soloud_getLooping(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Query whether a voice is set to auto-stop when it ends.
	int Soloud_getAutoStop(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get voice loop point value
	double Soloud_getLoopPoint(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Set voice loop point value
	void Soloud_setLoopPoint(Soloud *aSoloud, unsigned int aVoiceHandle, double aLoopPoint);
	// Set voice's loop state
	void Soloud_setLooping(Soloud *aSoloud, unsigned int aVoiceHandle, int aLooping);
	// Set whether sound should auto-stop when it ends
	void Soloud_setAutoStop(Soloud *aSoloud, unsigned int aVoiceHandle, int aAutoStop);
	// Set current maximum active voice setting: how many voices are mixed at once. If there are more, protected ones come first, then the ones
	// with aMustTick set by setInaudibleBehavior, then the rest, and the louder ones first among each. The ones left out go on silently, and fade
	// in from where they are by then once there is room. That takes very little CPU time for a Wav, but streams still have to be decoded.
	int Soloud_setMaxActiveVoiceCount(Soloud *aSoloud, unsigned int aVoiceCount);
	// Set what happens to a 3d sound while it is too far away to be heard. By default it waits, and continues from there afterwards. With
	// aMustTick it goes on silently instead. With aKill it is stopped, whether aMustTick is set or not.
	void Soloud_setInaudibleBehavior(Soloud *aSoloud, unsigned int aVoiceHandle, int aMustTick, int aKill);
	// Set the global volume
	void Soloud_setGlobalVolume(Soloud *aSoloud, float aVolume);
	// Set the post clip scaler value
	void Soloud_setPostClipScaler(Soloud *aSoloud, float aScaler);
	// Set the main resampler. The default is RESAMPLER_SINC, or RESAMPLER_LINEAR if the library was built without SIMD.
	void Soloud_setMainResampler(Soloud *aSoloud, unsigned int aResampler);
	// Set the pause state
	void Soloud_setPause(Soloud *aSoloud, unsigned int aVoiceHandle, int aPause);
	// Pause all voices
	void Soloud_setPauseAll(Soloud *aSoloud, int aPause);
	// Set the relative play speed
	int Soloud_setRelativePlaySpeed(Soloud *aSoloud, unsigned int aVoiceHandle, float aSpeed);
	// Set the tempo, which changes the speed but not the pitch: 1.0 is the default, 2.0 is twice as fast, 0.5 is half as fast. Has to be above 0.
	// It can be changed smoothly during playback, and is multiplied with the relative play speed, which changes speed and pitch together.
	// Any tempo other than 1.0 takes more CPU time.
	int Soloud_setTempo(Soloud *aSoloud, unsigned int aVoiceHandle, float aTempo);
	// Set the pitch shift, which changes the pitch but not the speed: 1.0 is the default, 2.0 is an octave up, 0.5 is an octave down. Has to be
	// above 0. Otherwise works like the tempo.
	int Soloud_setPitchShift(Soloud *aSoloud, unsigned int aVoiceHandle, float aFactor);
	// Set the voice protection state. A protected voice isn't stopped to make room for a new one, and is the last to be left out of the mix when
	// there are more voices than setMaxActiveVoiceCount allows.
	void Soloud_setProtectVoice(Soloud *aSoloud, unsigned int aVoiceHandle, int aProtect);
	// Set the sample rate
	void Soloud_setSamplerate(Soloud *aSoloud, unsigned int aVoiceHandle, float aSamplerate);
	// Set panning value; -1 is left, 0 is center, 1 is right
	void Soloud_setPan(Soloud *aSoloud, unsigned int aVoiceHandle, float aPan);
	// Set absolute left/right volumes
	void Soloud_setPanAbsolute(Soloud *aSoloud, unsigned int aVoiceHandle, float aLVolume, float aRVolume);
	// Set channel volume (volume for a specific speaker)
	void Soloud_setChannelVolume(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aChannel, float aVolume);
	// Set overall volume
	void Soloud_setVolume(Soloud *aSoloud, unsigned int aVoiceHandle, float aVolume);
	// Set delay, in samples, before starting to play samples. Calling this on a live sound will cause glitches.
	void Soloud_setDelaySamples(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aSamples);
	// Set up volume fader
	void Soloud_fadeVolume(Soloud *aSoloud, unsigned int aVoiceHandle, float aTo, double aTime);
	// Set up panning fader
	void Soloud_fadePan(Soloud *aSoloud, unsigned int aVoiceHandle, float aTo, double aTime);
	// Set up relative play speed fader
	void Soloud_fadeRelativePlaySpeed(Soloud *aSoloud, unsigned int aVoiceHandle, float aTo, double aTime);
	// Set up tempo fader (see setTempo)
	int Soloud_fadeTempo(Soloud *aSoloud, unsigned int aVoiceHandle, float aTo, double aTime);
	// Set up global volume fader
	void Soloud_fadeGlobalVolume(Soloud *aSoloud, float aTo, double aTime);
	// Schedule a stream to pause
	void Soloud_schedulePause(Soloud *aSoloud, unsigned int aVoiceHandle, double aTime);
	// Schedule a stream to stop
	void Soloud_scheduleStop(Soloud *aSoloud, unsigned int aVoiceHandle, double aTime);
	// Set up volume oscillator
	void Soloud_oscillateVolume(Soloud *aSoloud, unsigned int aVoiceHandle, float aFrom, float aTo, double aTime);
	// Set up panning oscillator
	void Soloud_oscillatePan(Soloud *aSoloud, unsigned int aVoiceHandle, float aFrom, float aTo, double aTime);
	// Set up tempo oscillator (see setTempo)
	int Soloud_oscillateTempo(Soloud *aSoloud, unsigned int aVoiceHandle, float aFrom, float aTo, double aTime);
	// Set up relative play speed oscillator
	void Soloud_oscillateRelativePlaySpeed(Soloud *aSoloud, unsigned int aVoiceHandle, float aFrom, float aTo, double aTime);
	// Set up global volume oscillator
	void Soloud_oscillateGlobalVolume(Soloud *aSoloud, float aFrom, float aTo, double aTime);
	// Set global filters. Set to NULL to clear the filter. If this fails, the filter that was set before stays.
	int Soloud_setGlobalFilter(Soloud *aSoloud, unsigned int aFilterId, Filter *aFilter);
	// Enable or disable visualization data gathering
	void Soloud_setVisualizationEnable(Soloud *aSoloud, int aEnable);
	// Calculate and get 256 floats of FFT data for visualization. Visualization has to be enabled before use.
	float *Soloud_calcFFT(Soloud *aSoloud);
	// Get 256 floats of wave data for visualization. Visualization has to be enabled before use.
	float *Soloud_getWave(Soloud *aSoloud);
	// Get approximate output volume for a channel for visualization. Visualization has to be enabled before use.
	float Soloud_getApproximateVolume(Soloud *aSoloud, unsigned int aChannel);
	// Get current loop count. Returns 0 if handle is not valid. (All audio sources may not update loop count)
	unsigned int Soloud_getLoopCount(Soloud *aSoloud, unsigned int aVoiceHandle);
	// Get audiosource-specific information from a voice.
	float Soloud_getInfo(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aInfoKey);
	// Create a voice group. Returns 0 if unable (out of voice groups)
	unsigned int Soloud_createVoiceGroup(Soloud *aSoloud);
	// Destroy a voice group.
	int Soloud_destroyVoiceGroup(Soloud *aSoloud, unsigned int aVoiceGroupHandle);
	// Add a voice handle to a voice group
	int Soloud_addVoiceToGroup(Soloud *aSoloud, unsigned int aVoiceGroupHandle, unsigned int aVoiceHandle);
	// Is this handle a valid voice group?
	int Soloud_isVoiceGroup(Soloud *aSoloud, unsigned int aVoiceGroupHandle);
	// Is this voice group empty?
	int Soloud_isVoiceGroupEmpty(Soloud *aSoloud, unsigned int aVoiceGroupHandle);
	// Perform 3d audio parameter update
	void Soloud_update3dAudio(Soloud *aSoloud);
	// Set the speed of sound constant for doppler
	int Soloud_set3dSoundSpeed(Soloud *aSoloud, float aSpeed);
	// Get the current speed of sound constant for doppler
	float Soloud_get3dSoundSpeed(Soloud *aSoloud);
	// Set 3d listener parameters
	void Soloud_set3dListenerParameters(Soloud *aSoloud, float aPosX, float aPosY, float aPosZ, float aAtX, float aAtY, float aAtZ, float aUpX, float aUpY,
	                                    float aUpZ);
	void Soloud_set3dListenerParametersEx(Soloud *aSoloud, float aPosX, float aPosY, float aPosZ, float aAtX, float aAtY, float aAtZ, float aUpX, float aUpY,
	                                      float aUpZ, float aVelocityX /* = 0.0f */, float aVelocityY /* = 0.0f */, float aVelocityZ /* = 0.0f */);
	// Set 3d listener position
	void Soloud_set3dListenerPosition(Soloud *aSoloud, float aPosX, float aPosY, float aPosZ);
	// Set 3d listener "at" vector
	void Soloud_set3dListenerAt(Soloud *aSoloud, float aAtX, float aAtY, float aAtZ);
	// set 3d listener "up" vector
	void Soloud_set3dListenerUp(Soloud *aSoloud, float aUpX, float aUpY, float aUpZ);
	// Set 3d listener velocity
	void Soloud_set3dListenerVelocity(Soloud *aSoloud, float aVelocityX, float aVelocityY, float aVelocityZ);
	// Set 3d audio source parameters
	void Soloud_set3dSourceParameters(Soloud *aSoloud, unsigned int aVoiceHandle, float aPosX, float aPosY, float aPosZ);
	void Soloud_set3dSourceParametersEx(Soloud *aSoloud, unsigned int aVoiceHandle, float aPosX, float aPosY, float aPosZ, float aVelocityX /* = 0.0f */,
	                                    float aVelocityY /* = 0.0f */, float aVelocityZ /* = 0.0f */);
	// Set 3d audio source position
	void Soloud_set3dSourcePosition(Soloud *aSoloud, unsigned int aVoiceHandle, float aPosX, float aPosY, float aPosZ);
	// Set 3d audio source velocity
	void Soloud_set3dSourceVelocity(Soloud *aSoloud, unsigned int aVoiceHandle, float aVelocityX, float aVelocityY, float aVelocityZ);
	// Set 3d audio source min/max distance (distance < min means max volume)
	void Soloud_set3dSourceMinMaxDistance(Soloud *aSoloud, unsigned int aVoiceHandle, float aMinDistance, float aMaxDistance);
	// Set 3d audio source attenuation parameters
	void Soloud_set3dSourceAttenuation(Soloud *aSoloud, unsigned int aVoiceHandle, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set 3d audio source doppler factor to reduce or enhance doppler effect. Default = 1.0
	void Soloud_set3dSourceDopplerFactor(Soloud *aSoloud, unsigned int aVoiceHandle, float aDopplerFactor);
	// Returns mixed float samples in buffer. Called by the back-end, or user with null driver. Any number of samples is fine.
	void Soloud_mix(Soloud *aSoloud, void *aBuffer, unsigned int aSamples);
	void Soloud_mixEx(Soloud *aSoloud, void *aBuffer, unsigned int aSamples, unsigned int aFormat /* = SOLOUD_SAMPLE_FLOAT32 */);
	// Same as mix(), but with the samples of each channel in a buffer of its own (aBuffers[0..channels-1]) instead of interleaved.
	void Soloud_mixPlanar(Soloud *aSoloud, void *const *aBuffers, unsigned int aSamples);
	void Soloud_mixPlanarEx(Soloud *aSoloud, void *const *aBuffers, unsigned int aSamples, unsigned int aFormat /* = SOLOUD_SAMPLE_FLOAT32 */);

	/*
	 * Ay
	 */
	void Ay_destroy(Ay *aAy);
	Ay *Ay_create(void);
	// Load from a file (path in UTF-8).
	int Ay_load(Ay *aAy, const char *aFilename);
	// Load from a file in memory.
	int Ay_loadMem(Ay *aAy, const unsigned char *aMem, unsigned int aLength);
	int Ay_loadMemEx(Ay *aAy, const unsigned char *aMem, unsigned int aLength, int aCopy /* = 1 */);
	// Set default volume for instances
	void Ay_setVolume(Ay *aAy, float aVolume);
	// Set the looping of the instances created from this audio source
	void Ay_setLooping(Ay *aAy, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Ay_setSingleInstance(Ay *aAy, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Ay_setAutoStop(Ay *aAy, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Ay_set3dMinMaxDistance(Ay *aAy, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Ay_set3dAttenuation(Ay *aAy, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Ay_set3dDopplerFactor(Ay *aAy, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Ay_set3dListenerRelative(Ay *aAy, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Ay_set3dDistanceDelay(Ay *aAy, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Ay_setInaudibleBehavior(Ay *aAy, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Ay_setLoopPoint(Ay *aAy, double aLoopPoint);
	// Get current loop point value
	double Ay_getLoopPoint(Ay *aAy);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Ay_getChannels(Ay *aAy);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Ay_getBaseSamplerate(Ay *aAy);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Ay_setFilter(Ay *aAy, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Ay_stop(Ay *aAy);

	/*
	 * BassboostFilter
	 */
	void BassboostFilter_destroy(BassboostFilter *aBassboostFilter);
	BassboostFilter *BassboostFilter_create(void);
	int BassboostFilter_getParamCount(BassboostFilter *aBassboostFilter);
	const char *BassboostFilter_getParamName(BassboostFilter *aBassboostFilter, unsigned int aParamIndex);
	unsigned int BassboostFilter_getParamType(BassboostFilter *aBassboostFilter, unsigned int aParamIndex);
	float BassboostFilter_getParamMax(BassboostFilter *aBassboostFilter, unsigned int aParamIndex);
	float BassboostFilter_getParamMin(BassboostFilter *aBassboostFilter, unsigned int aParamIndex);
	// aBoost is how much to boost, 0 for not at all. Only affects sounds that start playing afterwards.
	int BassboostFilter_setParams(BassboostFilter *aBassboostFilter, float aBoost);

	/*
	 * BiquadResonantFilter
	 */
	void BiquadResonantFilter_destroy(BiquadResonantFilter *aBiquadResonantFilter);
	BiquadResonantFilter *BiquadResonantFilter_create(void);
	int BiquadResonantFilter_getParamCount(BiquadResonantFilter *aBiquadResonantFilter);
	const char *BiquadResonantFilter_getParamName(BiquadResonantFilter *aBiquadResonantFilter, unsigned int aParamIndex);
	unsigned int BiquadResonantFilter_getParamType(BiquadResonantFilter *aBiquadResonantFilter, unsigned int aParamIndex);
	float BiquadResonantFilter_getParamMax(BiquadResonantFilter *aBiquadResonantFilter, unsigned int aParamIndex);
	float BiquadResonantFilter_getParamMin(BiquadResonantFilter *aBiquadResonantFilter, unsigned int aParamIndex);
	// aType is one of FILTERTYPE, aFrequency the cutoff (or center) frequency in Hz. Only affects sounds that start playing afterwards.
	int BiquadResonantFilter_setParams(BiquadResonantFilter *aBiquadResonantFilter, int aType, float aFrequency, float aResonance);

	/*
	 * Bus
	 */
	void Bus_destroy(Bus *aBus);
	Bus *Bus_create(void);
	// Set filter. Set to NULL to clear the filter. The filter has to outlive the bus, or be cleared before it is destroyed. If this fails, the filter
	// that was set before stays.
	int Bus_setFilter(Bus *aBus, unsigned int aFilterId, Filter *aFilter);
	// Play sound through the bus. The bus itself has to be playing already. Returns 0 on failure.
	unsigned int Bus_play(Bus *aBus, AudioSource *aSound);
	unsigned int Bus_playEx(Bus *aBus, AudioSource *aSound, float aVolume /* = 1.0f */, float aPan /* = 0.0f */, int aPaused /* = 0 */);
	// Play sound through the bus, delayed in relation to other sounds called via this function.
	unsigned int Bus_playClocked(Bus *aBus, double aSoundTime, AudioSource *aSound);
	unsigned int Bus_playClockedEx(Bus *aBus, double aSoundTime, AudioSource *aSound, float aVolume /* = 1.0f */, float aPan /* = 0.0f */);
	// Start playing a 3d audio source through the bus
	unsigned int Bus_play3d(Bus *aBus, AudioSource *aSound, float aPosX, float aPosY, float aPosZ);
	unsigned int Bus_play3dEx(Bus *aBus, AudioSource *aSound, float aPosX, float aPosY, float aPosZ, float aVelX /* = 0.0f */, float aVelY /* = 0.0f */,
	                          float aVelZ /* = 0.0f */, float aVolume /* = 1.0f */, int aPaused /* = 0 */);
	// Start playing a 3d audio source through the bus, delayed in relation to other sounds called via this function.
	unsigned int Bus_play3dClocked(Bus *aBus, double aSoundTime, AudioSource *aSound, float aPosX, float aPosY, float aPosZ);
	unsigned int Bus_play3dClockedEx(Bus *aBus, double aSoundTime, AudioSource *aSound, float aPosX, float aPosY, float aPosZ, float aVelX /* = 0.0f */,
	                                 float aVelY /* = 0.0f */, float aVelZ /* = 0.0f */, float aVolume /* = 1.0f */);
	// Set number of channels for the bus (default 2)
	int Bus_setChannels(Bus *aBus, unsigned int aChannels);
	// Enable or disable visualization data gathering
	void Bus_setVisualizationEnable(Bus *aBus, int aEnable);
	// Move a live sound to this bus
	void Bus_annexSound(Bus *aBus, unsigned int aVoiceHandle);
	// Calculate and get 256 floats of FFT data for visualization. Visualization has to be enabled before use.
	float *Bus_calcFFT(Bus *aBus);
	// Get 256 floats of wave data for visualization. Visualization has to be enabled before use.
	float *Bus_getWave(Bus *aBus);
	// Get approximate volume for output channel for visualization. Visualization has to be enabled before use.
	float Bus_getApproximateVolume(Bus *aBus, unsigned int aChannel);
	// Get number of immediate child voices to this bus
	unsigned int Bus_getActiveVoiceCount(Bus *aBus);
	// Get the current resampler for this bus
	unsigned int Bus_getResampler(Bus *aBus);
	// Set the resampler for this bus. The default is the same as for the main resampler, whatever that has been set to since.
	void Bus_setResampler(Bus *aBus, unsigned int aResampler);
	// Set default volume for instances
	void Bus_setVolume(Bus *aBus, float aVolume);
	// Set the looping of the instances created from this audio source
	void Bus_setLooping(Bus *aBus, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Bus_setSingleInstance(Bus *aBus, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Bus_setAutoStop(Bus *aBus, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Bus_set3dMinMaxDistance(Bus *aBus, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Bus_set3dAttenuation(Bus *aBus, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Bus_set3dDopplerFactor(Bus *aBus, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Bus_set3dListenerRelative(Bus *aBus, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Bus_set3dDistanceDelay(Bus *aBus, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Bus_setInaudibleBehavior(Bus *aBus, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Bus_setLoopPoint(Bus *aBus, double aLoopPoint);
	// Get current loop point value
	double Bus_getLoopPoint(Bus *aBus);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Bus_getChannels(Bus *aBus);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Bus_getBaseSamplerate(Bus *aBus);
	// Stop all voices which are playing this audio source
	void Bus_stop(Bus *aBus);

	/*
	 * DCRemovalFilter
	 */
	void DCRemovalFilter_destroy(DCRemovalFilter *aDCRemovalFilter);
	DCRemovalFilter *DCRemovalFilter_create(void);
	// aLength is the length of the averaging window, in seconds. Only affects sounds that start playing afterwards.
	int DCRemovalFilter_setParams(DCRemovalFilter *aDCRemovalFilter);
	int DCRemovalFilter_setParamsEx(DCRemovalFilter *aDCRemovalFilter, float aLength /* = 0.1f */);
	// Get the number of parameters, which can be changed on a playing voice with setFilterParameter and the like
	int DCRemovalFilter_getParamCount(DCRemovalFilter *aDCRemovalFilter);
	// Get the name of a parameter
	const char *DCRemovalFilter_getParamName(DCRemovalFilter *aDCRemovalFilter, unsigned int aParamIndex);
	// Get the type of a parameter (PARAMTYPE)
	unsigned int DCRemovalFilter_getParamType(DCRemovalFilter *aDCRemovalFilter, unsigned int aParamIndex);
	// Get the highest value of a parameter
	float DCRemovalFilter_getParamMax(DCRemovalFilter *aDCRemovalFilter, unsigned int aParamIndex);
	// Get the lowest value of a parameter
	float DCRemovalFilter_getParamMin(DCRemovalFilter *aDCRemovalFilter, unsigned int aParamIndex);

	/*
	 * DuckFilter
	 */
	void DuckFilter_destroy(DuckFilter *aDuckFilter);
	DuckFilter *DuckFilter_create(void);
	int DuckFilter_getParamCount(DuckFilter *aDuckFilter);
	const char *DuckFilter_getParamName(DuckFilter *aDuckFilter, unsigned int aParamIndex);
	unsigned int DuckFilter_getParamType(DuckFilter *aDuckFilter, unsigned int aParamIndex);
	float DuckFilter_getParamMax(DuckFilter *aDuckFilter, unsigned int aParamIndex);
	float DuckFilter_getParamMin(DuckFilter *aDuckFilter, unsigned int aParamIndex);
	// Lower the volume while the bus aListenTo is audible. aOnRamp and aOffRamp are how long it takes to get down to aLevel and back up, in
	// seconds. The bus has to be playing already, and have visualization enabled, which is what its volume is read from. Only affects sounds that
	// start playing afterwards.
	int DuckFilter_setParams(DuckFilter *aDuckFilter, Soloud *aSoloud, unsigned int aListenTo);
	int DuckFilter_setParamsEx(DuckFilter *aDuckFilter, Soloud *aSoloud, unsigned int aListenTo, float aOnRamp /* = 0.1f */, float aOffRamp /* = 0.5f */,
	                           float aLevel /* = 0.1f */);

	/*
	 * EchoFilter
	 */
	void EchoFilter_destroy(EchoFilter *aEchoFilter);
	EchoFilter *EchoFilter_create(void);
	int EchoFilter_getParamCount(EchoFilter *aEchoFilter);
	const char *EchoFilter_getParamName(EchoFilter *aEchoFilter, unsigned int aParamIndex);
	unsigned int EchoFilter_getParamType(EchoFilter *aEchoFilter, unsigned int aParamIndex);
	float EchoFilter_getParamMax(EchoFilter *aEchoFilter, unsigned int aParamIndex);
	float EchoFilter_getParamMin(EchoFilter *aEchoFilter, unsigned int aParamIndex);
	// aDelay is in seconds, aDecay the volume of each repeat relative to the one before, and aFilter (0 up to, but not including 1) how
	// much of the high frequencies each repeat loses. Only affects sounds that start playing afterwards.
	int EchoFilter_setParams(EchoFilter *aEchoFilter, float aDelay);
	int EchoFilter_setParamsEx(EchoFilter *aEchoFilter, float aDelay, float aDecay /* = 0.7f */, float aFilter /* = 0.0f */);

	/*
	 * EqFilter
	 */
	void EqFilter_destroy(EqFilter *aEqFilter);
	EqFilter *EqFilter_create(void);
	int EqFilter_getParamCount(EqFilter *aEqFilter);
	const char *EqFilter_getParamName(EqFilter *aEqFilter, unsigned int aParamIndex);
	unsigned int EqFilter_getParamType(EqFilter *aEqFilter, unsigned int aParamIndex);
	float EqFilter_getParamMax(EqFilter *aEqFilter, unsigned int aParamIndex);
	float EqFilter_getParamMin(EqFilter *aEqFilter, unsigned int aParamIndex);
	int EqFilter_setParam(EqFilter *aEqFilter, unsigned int aBand, float aVolume);

	/*
	 * FFTFilter
	 */
	void FFTFilter_destroy(FFTFilter *aFFTFilter);
	FFTFilter *FFTFilter_create(void);
	// Get the number of parameters, which can be changed on a playing voice with setFilterParameter and the like
	int FFTFilter_getParamCount(FFTFilter *aFFTFilter);
	// Get the name of a parameter
	const char *FFTFilter_getParamName(FFTFilter *aFFTFilter, unsigned int aParamIndex);
	// Get the type of a parameter (PARAMTYPE)
	unsigned int FFTFilter_getParamType(FFTFilter *aFFTFilter, unsigned int aParamIndex);
	// Get the highest value of a parameter
	float FFTFilter_getParamMax(FFTFilter *aFFTFilter, unsigned int aParamIndex);
	// Get the lowest value of a parameter
	float FFTFilter_getParamMin(FFTFilter *aFFTFilter, unsigned int aParamIndex);

	/*
	 * FlangerFilter
	 */
	void FlangerFilter_destroy(FlangerFilter *aFlangerFilter);
	FlangerFilter *FlangerFilter_create(void);
	int FlangerFilter_getParamCount(FlangerFilter *aFlangerFilter);
	const char *FlangerFilter_getParamName(FlangerFilter *aFlangerFilter, unsigned int aParamIndex);
	unsigned int FlangerFilter_getParamType(FlangerFilter *aFlangerFilter, unsigned int aParamIndex);
	float FlangerFilter_getParamMax(FlangerFilter *aFlangerFilter, unsigned int aParamIndex);
	float FlangerFilter_getParamMin(FlangerFilter *aFlangerFilter, unsigned int aParamIndex);
	// aDelay is in seconds, aFreq in Hz. Only affects sounds that start playing afterwards.
	int FlangerFilter_setParams(FlangerFilter *aFlangerFilter, float aDelay, float aFreq);

	/*
	 * FreeverbFilter
	 */
	void FreeverbFilter_destroy(FreeverbFilter *aFreeverbFilter);
	FreeverbFilter *FreeverbFilter_create(void);
	int FreeverbFilter_getParamCount(FreeverbFilter *aFreeverbFilter);
	const char *FreeverbFilter_getParamName(FreeverbFilter *aFreeverbFilter, unsigned int aParamIndex);
	unsigned int FreeverbFilter_getParamType(FreeverbFilter *aFreeverbFilter, unsigned int aParamIndex);
	float FreeverbFilter_getParamMax(FreeverbFilter *aFreeverbFilter, unsigned int aParamIndex);
	float FreeverbFilter_getParamMin(FreeverbFilter *aFreeverbFilter, unsigned int aParamIndex);
	// aMode is 0 for normal operation and 1 to freeze the reverb. The others go from 0 to 1. Only affects sounds that start playing afterwards.
	int FreeverbFilter_setParams(FreeverbFilter *aFreeverbFilter, float aMode, float aRoomSize, float aDamp, float aWidth);

	/*
	 * LofiFilter
	 */
	void LofiFilter_destroy(LofiFilter *aLofiFilter);
	LofiFilter *LofiFilter_create(void);
	int LofiFilter_getParamCount(LofiFilter *aLofiFilter);
	const char *LofiFilter_getParamName(LofiFilter *aLofiFilter, unsigned int aParamIndex);
	unsigned int LofiFilter_getParamType(LofiFilter *aLofiFilter, unsigned int aParamIndex);
	float LofiFilter_getParamMax(LofiFilter *aLofiFilter, unsigned int aParamIndex);
	float LofiFilter_getParamMin(LofiFilter *aLofiFilter, unsigned int aParamIndex);
	// aSampleRate is in Hz, aBitdepth in bits. Only affects sounds that start playing afterwards.
	int LofiFilter_setParams(LofiFilter *aLofiFilter, float aSampleRate, float aBitdepth);

	/*
	 * Monotone
	 */
	void Monotone_destroy(Monotone *aMonotone);
	Monotone *Monotone_create(void);
	// Set how many hardware channels to play the song's tracks on, and their waveform (Soloud::WAVEFORM)
	int Monotone_setParams(Monotone *aMonotone, int aHardwareChannels);
	int Monotone_setParamsEx(Monotone *aMonotone, int aHardwareChannels, int aWaveform /* = 0 */);
	// Load from a file (path in UTF-8).
	int Monotone_load(Monotone *aMonotone, const char *aFilename);
	// Load from a file in memory.
	int Monotone_loadMem(Monotone *aMonotone, const unsigned char *aMem, unsigned int aLength);
	int Monotone_loadMemEx(Monotone *aMonotone, const unsigned char *aMem, unsigned int aLength, int aCopy /* = 1 */);
	// Set default volume for instances
	void Monotone_setVolume(Monotone *aMonotone, float aVolume);
	// Set the looping of the instances created from this audio source
	void Monotone_setLooping(Monotone *aMonotone, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Monotone_setSingleInstance(Monotone *aMonotone, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Monotone_setAutoStop(Monotone *aMonotone, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Monotone_set3dMinMaxDistance(Monotone *aMonotone, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Monotone_set3dAttenuation(Monotone *aMonotone, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Monotone_set3dDopplerFactor(Monotone *aMonotone, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Monotone_set3dListenerRelative(Monotone *aMonotone, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Monotone_set3dDistanceDelay(Monotone *aMonotone, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Monotone_setInaudibleBehavior(Monotone *aMonotone, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Monotone_setLoopPoint(Monotone *aMonotone, double aLoopPoint);
	// Get current loop point value
	double Monotone_getLoopPoint(Monotone *aMonotone);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Monotone_getChannels(Monotone *aMonotone);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Monotone_getBaseSamplerate(Monotone *aMonotone);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Monotone_setFilter(Monotone *aMonotone, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Monotone_stop(Monotone *aMonotone);

	/*
	 * Noise
	 */
	void Noise_destroy(Noise *aNoise);
	Noise *Noise_create(void);
	// Set the volume of each octave, for noise of any color
	void Noise_setOctaveScale(Noise *aNoise, float aOct0, float aOct1, float aOct2, float aOct3, float aOct4, float aOct5, float aOct6, float aOct7, float aOct8,
	                          float aOct9);
	// Set the kind of noise (NOISETYPES)
	void Noise_setType(Noise *aNoise, int aType);
	// Set default volume for instances
	void Noise_setVolume(Noise *aNoise, float aVolume);
	// Set the looping of the instances created from this audio source
	void Noise_setLooping(Noise *aNoise, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Noise_setSingleInstance(Noise *aNoise, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Noise_setAutoStop(Noise *aNoise, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Noise_set3dMinMaxDistance(Noise *aNoise, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Noise_set3dAttenuation(Noise *aNoise, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Noise_set3dDopplerFactor(Noise *aNoise, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Noise_set3dListenerRelative(Noise *aNoise, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Noise_set3dDistanceDelay(Noise *aNoise, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Noise_setInaudibleBehavior(Noise *aNoise, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Noise_setLoopPoint(Noise *aNoise, double aLoopPoint);
	// Get current loop point value
	double Noise_getLoopPoint(Noise *aNoise);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Noise_getChannels(Noise *aNoise);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Noise_getBaseSamplerate(Noise *aNoise);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Noise_setFilter(Noise *aNoise, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Noise_stop(Noise *aNoise);

	/*
	 * Openmpt
	 */
	void Openmpt_destroy(Openmpt *aOpenmpt);
	Openmpt *Openmpt_create(void);
	// Load from a file (path in UTF-8). Needs the openmpt library at runtime.
	int Openmpt_load(Openmpt *aOpenmpt, const char *aFilename);
	// Load from a file in memory.
	int Openmpt_loadMem(Openmpt *aOpenmpt, const unsigned char *aMem, unsigned int aLength);
	int Openmpt_loadMemEx(Openmpt *aOpenmpt, const unsigned char *aMem, unsigned int aLength, int aCopy /* = 1 */);
	// Set default volume for instances
	void Openmpt_setVolume(Openmpt *aOpenmpt, float aVolume);
	// Set the looping of the instances created from this audio source
	void Openmpt_setLooping(Openmpt *aOpenmpt, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Openmpt_setSingleInstance(Openmpt *aOpenmpt, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Openmpt_setAutoStop(Openmpt *aOpenmpt, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Openmpt_set3dMinMaxDistance(Openmpt *aOpenmpt, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Openmpt_set3dAttenuation(Openmpt *aOpenmpt, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Openmpt_set3dDopplerFactor(Openmpt *aOpenmpt, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Openmpt_set3dListenerRelative(Openmpt *aOpenmpt, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Openmpt_set3dDistanceDelay(Openmpt *aOpenmpt, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Openmpt_setInaudibleBehavior(Openmpt *aOpenmpt, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Openmpt_setLoopPoint(Openmpt *aOpenmpt, double aLoopPoint);
	// Get current loop point value
	double Openmpt_getLoopPoint(Openmpt *aOpenmpt);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Openmpt_getChannels(Openmpt *aOpenmpt);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Openmpt_getBaseSamplerate(Openmpt *aOpenmpt);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Openmpt_setFilter(Openmpt *aOpenmpt, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Openmpt_stop(Openmpt *aOpenmpt);

	/*
	 * Queue
	 */
	void Queue_destroy(Queue *aQueue);
	Queue *Queue_create(void);
	// Play sound through the queue. The queue itself has to be playing already, and the sound has to stay alive until the queue is done with it.
	int Queue_play(Queue *aQueue, AudioSource *aSound);
	// Number of audio sources queued for replay
	unsigned int Queue_getQueueCount(Queue *aQueue);
	// Is this audio source currently playing?
	int Queue_isCurrentlyPlaying(Queue *aQueue, AudioSource *aSound);
	// Set params by reading them from an audio source
	int Queue_setParamsFromAudioSource(Queue *aQueue, AudioSource *aSound);
	// Set params manually
	int Queue_setParams(Queue *aQueue, float aSamplerate);
	int Queue_setParamsEx(Queue *aQueue, float aSamplerate, unsigned int aChannels /* = 2 */);
	// Set default volume for instances
	void Queue_setVolume(Queue *aQueue, float aVolume);
	// Set the looping of the instances created from this audio source
	void Queue_setLooping(Queue *aQueue, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Queue_setSingleInstance(Queue *aQueue, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Queue_setAutoStop(Queue *aQueue, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Queue_set3dMinMaxDistance(Queue *aQueue, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Queue_set3dAttenuation(Queue *aQueue, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Queue_set3dDopplerFactor(Queue *aQueue, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Queue_set3dListenerRelative(Queue *aQueue, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Queue_set3dDistanceDelay(Queue *aQueue, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Queue_setInaudibleBehavior(Queue *aQueue, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Queue_setLoopPoint(Queue *aQueue, double aLoopPoint);
	// Get current loop point value
	double Queue_getLoopPoint(Queue *aQueue);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Queue_getChannels(Queue *aQueue);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Queue_getBaseSamplerate(Queue *aQueue);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Queue_setFilter(Queue *aQueue, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Queue_stop(Queue *aQueue);

	/*
	 * RobotizeFilter
	 */
	void RobotizeFilter_destroy(RobotizeFilter *aRobotizeFilter);
	RobotizeFilter *RobotizeFilter_create(void);
	int RobotizeFilter_getParamCount(RobotizeFilter *aRobotizeFilter);
	const char *RobotizeFilter_getParamName(RobotizeFilter *aRobotizeFilter, unsigned int aParamIndex);
	unsigned int RobotizeFilter_getParamType(RobotizeFilter *aRobotizeFilter, unsigned int aParamIndex);
	float RobotizeFilter_getParamMax(RobotizeFilter *aRobotizeFilter, unsigned int aParamIndex);
	float RobotizeFilter_getParamMin(RobotizeFilter *aRobotizeFilter, unsigned int aParamIndex);
	// aFreq is in Hz, aWaveform one of Soloud::WAVEFORM. Only affects sounds that start playing afterwards.
	void RobotizeFilter_setParams(RobotizeFilter *aRobotizeFilter, float aFreq, int aWaveform);

	/*
	 * Sfxr
	 */
	void Sfxr_destroy(Sfxr *aSfxr);
	Sfxr *Sfxr_create(void);
	// Go back to the default sound
	void Sfxr_resetParams(Sfxr *aSfxr);
	// Load a sound saved by sfxr (path in UTF-8).
	int Sfxr_loadParams(Sfxr *aSfxr, const char *aFilename);
	// Load from an sfxr file in memory.
	int Sfxr_loadParamsMem(Sfxr *aSfxr, const unsigned char *aMem, unsigned int aLength);
	int Sfxr_loadParamsMemEx(Sfxr *aSfxr, const unsigned char *aMem, unsigned int aLength, int aCopy /* = 1 */);
	// Generate a random sound of a kind (SFXR_PRESETS). The same seed always gives the same sound.
	int Sfxr_loadPreset(Sfxr *aSfxr, int aPresetNo, int aRandSeed);
	// Set default volume for instances
	void Sfxr_setVolume(Sfxr *aSfxr, float aVolume);
	// Set the looping of the instances created from this audio source
	void Sfxr_setLooping(Sfxr *aSfxr, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Sfxr_setSingleInstance(Sfxr *aSfxr, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Sfxr_setAutoStop(Sfxr *aSfxr, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Sfxr_set3dMinMaxDistance(Sfxr *aSfxr, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Sfxr_set3dAttenuation(Sfxr *aSfxr, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Sfxr_set3dDopplerFactor(Sfxr *aSfxr, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Sfxr_set3dListenerRelative(Sfxr *aSfxr, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Sfxr_set3dDistanceDelay(Sfxr *aSfxr, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Sfxr_setInaudibleBehavior(Sfxr *aSfxr, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Sfxr_setLoopPoint(Sfxr *aSfxr, double aLoopPoint);
	// Get current loop point value
	double Sfxr_getLoopPoint(Sfxr *aSfxr);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Sfxr_getChannels(Sfxr *aSfxr);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Sfxr_getBaseSamplerate(Sfxr *aSfxr);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Sfxr_setFilter(Sfxr *aSfxr, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Sfxr_stop(Sfxr *aSfxr);

	/*
	 * Speech
	 */
	void Speech_destroy(Speech *aSpeech);
	Speech *Speech_create(void);
	// Set the (english) text to speak. Stops the voices which are playing this source.
	int Speech_setText(Speech *aSpeech, const char *aText);
	// Set the voice. aBaseWaveform is one of KLATT_WAVEFORM.
	int Speech_setParams(Speech *aSpeech);
	int Speech_setParamsEx(Speech *aSpeech, unsigned int aBaseFrequency /* = 1330 */, float aBaseSpeed /* = 10.0f */, float aBaseDeclination /* = 0.5f */,
	                       int aBaseWaveform /* = SPEECH_KW_TRIANGLE */);
	// Set default volume for instances
	void Speech_setVolume(Speech *aSpeech, float aVolume);
	// Set the looping of the instances created from this audio source
	void Speech_setLooping(Speech *aSpeech, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Speech_setSingleInstance(Speech *aSpeech, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Speech_setAutoStop(Speech *aSpeech, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Speech_set3dMinMaxDistance(Speech *aSpeech, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Speech_set3dAttenuation(Speech *aSpeech, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Speech_set3dDopplerFactor(Speech *aSpeech, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Speech_set3dListenerRelative(Speech *aSpeech, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Speech_set3dDistanceDelay(Speech *aSpeech, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Speech_setInaudibleBehavior(Speech *aSpeech, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Speech_setLoopPoint(Speech *aSpeech, double aLoopPoint);
	// Get current loop point value
	double Speech_getLoopPoint(Speech *aSpeech);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Speech_getChannels(Speech *aSpeech);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Speech_getBaseSamplerate(Speech *aSpeech);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Speech_setFilter(Speech *aSpeech, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Speech_stop(Speech *aSpeech);

	/*
	 * TedSid
	 */
	void TedSid_destroy(TedSid *aTedSid);
	TedSid *TedSid_create(void);
	// Load from a file (path in UTF-8).
	int TedSid_load(TedSid *aTedSid, const char *aFilename);
	// Load from a file in memory.
	int TedSid_loadMem(TedSid *aTedSid, const unsigned char *aMem, unsigned int aLength);
	int TedSid_loadMemEx(TedSid *aTedSid, const unsigned char *aMem, unsigned int aLength, int aCopy /* = 1 */);
	// Set default volume for instances
	void TedSid_setVolume(TedSid *aTedSid, float aVolume);
	// Set the looping of the instances created from this audio source
	void TedSid_setLooping(TedSid *aTedSid, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void TedSid_setSingleInstance(TedSid *aTedSid, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void TedSid_setAutoStop(TedSid *aTedSid, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void TedSid_set3dMinMaxDistance(TedSid *aTedSid, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void TedSid_set3dAttenuation(TedSid *aTedSid, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void TedSid_set3dDopplerFactor(TedSid *aTedSid, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void TedSid_set3dListenerRelative(TedSid *aTedSid, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void TedSid_set3dDistanceDelay(TedSid *aTedSid, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void TedSid_setInaudibleBehavior(TedSid *aTedSid, int aMustTick, int aKill);
	// Set time to jump to when looping
	void TedSid_setLoopPoint(TedSid *aTedSid, double aLoopPoint);
	// Get current loop point value
	double TedSid_getLoopPoint(TedSid *aTedSid);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int TedSid_getChannels(TedSid *aTedSid);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float TedSid_getBaseSamplerate(TedSid *aTedSid);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int TedSid_setFilter(TedSid *aTedSid, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void TedSid_stop(TedSid *aTedSid);

	/*
	 * Vic
	 */
	void Vic_destroy(Vic *aVic);
	Vic *Vic_create(void);
	// Set the VIC model (PAL or NTSC)
	void Vic_setModel(Vic *aVic, int model);
	int Vic_getModel(Vic *aVic);
	// Set a sound register (BASS, ALTO, SOPRANO or NOISE)
	void Vic_setRegister(Vic *aVic, int reg, unsigned char value);
	unsigned char Vic_getRegister(Vic *aVic, int reg);
	// Set default volume for instances
	void Vic_setVolume(Vic *aVic, float aVolume);
	// Set the looping of the instances created from this audio source
	void Vic_setLooping(Vic *aVic, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Vic_setSingleInstance(Vic *aVic, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Vic_setAutoStop(Vic *aVic, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Vic_set3dMinMaxDistance(Vic *aVic, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Vic_set3dAttenuation(Vic *aVic, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Vic_set3dDopplerFactor(Vic *aVic, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Vic_set3dListenerRelative(Vic *aVic, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Vic_set3dDistanceDelay(Vic *aVic, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Vic_setInaudibleBehavior(Vic *aVic, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Vic_setLoopPoint(Vic *aVic, double aLoopPoint);
	// Get current loop point value
	double Vic_getLoopPoint(Vic *aVic);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Vic_getChannels(Vic *aVic);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Vic_getBaseSamplerate(Vic *aVic);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Vic_setFilter(Vic *aVic, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Vic_stop(Vic *aVic);

	/*
	 * Vizsn
	 */
	void Vizsn_destroy(Vizsn *aVizsn);
	Vizsn *Vizsn_create(void);
	// Set the text to speak. Stops the voices which are playing this source.
	int Vizsn_setText(Vizsn *aVizsn, const char *aText);
	// Set default volume for instances
	void Vizsn_setVolume(Vizsn *aVizsn, float aVolume);
	// Set the looping of the instances created from this audio source
	void Vizsn_setLooping(Vizsn *aVizsn, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Vizsn_setSingleInstance(Vizsn *aVizsn, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Vizsn_setAutoStop(Vizsn *aVizsn, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Vizsn_set3dMinMaxDistance(Vizsn *aVizsn, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Vizsn_set3dAttenuation(Vizsn *aVizsn, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Vizsn_set3dDopplerFactor(Vizsn *aVizsn, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Vizsn_set3dListenerRelative(Vizsn *aVizsn, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Vizsn_set3dDistanceDelay(Vizsn *aVizsn, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Vizsn_setInaudibleBehavior(Vizsn *aVizsn, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Vizsn_setLoopPoint(Vizsn *aVizsn, double aLoopPoint);
	// Get current loop point value
	double Vizsn_getLoopPoint(Vizsn *aVizsn);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Vizsn_getChannels(Vizsn *aVizsn);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Vizsn_getBaseSamplerate(Vizsn *aVizsn);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Vizsn_setFilter(Vizsn *aVizsn, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Vizsn_stop(Vizsn *aVizsn);

	/*
	 * Wav
	 */
	void Wav_destroy(Wav *aWav);
	// Decodes everything at load time, which suits short sounds. Use WavStream for music.
	// preferFFmpeg tries FFmpeg (if it is available) before the other decoders, rather than after them.
	Wav *Wav_create(void);
	Wav *Wav_createEx(int preferFFmpeg /* = 0 */);
	// Load a WAV, Ogg Vorbis, FLAC or MP3 file (path in UTF-8), or anything else that FFmpeg can decode, if it is available.
	int Wav_load(Wav *aWav, const char *aFilename);
	// Load from a file in memory.
	int Wav_loadMem(Wav *aWav, const unsigned char *aMem, unsigned int aLength);
	int Wav_loadMemEx(Wav *aWav, const unsigned char *aMem, unsigned int aLength, int aCopy /* = 1 */);
	// Load unsigned 8-bit samples. See loadRawWave for the layout; the samples are always copied.
	int Wav_loadRawWave8(Wav *aWav, const unsigned char *aMem, unsigned int aLength);
	int Wav_loadRawWave8Ex(Wav *aWav, const unsigned char *aMem, unsigned int aLength, float aSamplerate /* = 44100.0f */, unsigned int aChannels /* = 1 */);
	// Load signed 16-bit samples. See loadRawWave for the layout; the samples are always copied.
	int Wav_loadRawWave16(Wav *aWav, const short *aMem, unsigned int aLength);
	int Wav_loadRawWave16Ex(Wav *aWav, const short *aMem, unsigned int aLength, float aSamplerate /* = 44100.0f */, unsigned int aChannels /* = 1 */);
	// Load float samples. aLength is the total number of samples in all channels together. Channels are not interleaved: all samples of the first channel come
	// first, then all of the second, and so on.
	int Wav_loadRawWave(Wav *aWav, float *aMem, unsigned int aLength);
	int Wav_loadRawWaveEx(Wav *aWav, float *aMem, unsigned int aLength, float aSamplerate /* = 44100.0f */, unsigned int aChannels /* = 1 */, int aCopy /* = 1 */);
	// Get the length, in seconds.
	double Wav_getLength(Wav *aWav);
	// Set default volume for instances
	void Wav_setVolume(Wav *aWav, float aVolume);
	// Set the looping of the instances created from this audio source
	void Wav_setLooping(Wav *aWav, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void Wav_setSingleInstance(Wav *aWav, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void Wav_setAutoStop(Wav *aWav, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void Wav_set3dMinMaxDistance(Wav *aWav, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void Wav_set3dAttenuation(Wav *aWav, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void Wav_set3dDopplerFactor(Wav *aWav, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void Wav_set3dListenerRelative(Wav *aWav, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void Wav_set3dDistanceDelay(Wav *aWav, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void Wav_setInaudibleBehavior(Wav *aWav, int aMustTick, int aKill);
	// Set time to jump to when looping
	void Wav_setLoopPoint(Wav *aWav, double aLoopPoint);
	// Get current loop point value
	double Wav_getLoopPoint(Wav *aWav);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int Wav_getChannels(Wav *aWav);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float Wav_getBaseSamplerate(Wav *aWav);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int Wav_setFilter(Wav *aWav, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void Wav_stop(Wav *aWav);

	/*
	 * WaveShaperFilter
	 */
	void WaveShaperFilter_destroy(WaveShaperFilter *aWaveShaperFilter);
	WaveShaperFilter *WaveShaperFilter_create(void);
	// aAmount goes from -1 to 1. Only affects sounds that start playing afterwards.
	int WaveShaperFilter_setParams(WaveShaperFilter *aWaveShaperFilter, float aAmount);
	int WaveShaperFilter_getParamCount(WaveShaperFilter *aWaveShaperFilter);
	const char *WaveShaperFilter_getParamName(WaveShaperFilter *aWaveShaperFilter, unsigned int aParamIndex);
	unsigned int WaveShaperFilter_getParamType(WaveShaperFilter *aWaveShaperFilter, unsigned int aParamIndex);
	float WaveShaperFilter_getParamMax(WaveShaperFilter *aWaveShaperFilter, unsigned int aParamIndex);
	float WaveShaperFilter_getParamMin(WaveShaperFilter *aWaveShaperFilter, unsigned int aParamIndex);

	/*
	 * WavStream
	 */
	void WavStream_destroy(WavStream *aWavStream);
	// Decodes while playing, which suits music and other long sounds.
	// aFlags can change which decoders are tried first, and make it find out the exact length.
	WavStream *WavStream_create(void);
	WavStream *WavStream_createEx(unsigned int aFlags /* = 0 */);
	// Stream from a WAV, Ogg Vorbis, FLAC or MP3 file (path in UTF-8), or anything else that FFmpeg can decode, if it is available. Every voice
	// opens the file again, so it has to stay where it is.
	int WavStream_load(WavStream *aWavStream, const char *aFilename);
	// Load from a file in memory. Without aCopy, the memory has to stay valid for as long as the source is in use.
	int WavStream_loadMem(WavStream *aWavStream, const unsigned char *aData, unsigned int aDataLen);
	int WavStream_loadMemEx(WavStream *aWavStream, const unsigned char *aData, unsigned int aDataLen, int aCopy /* = 1 */);
	// Read a whole file (path in UTF-8) into memory, and stream from there.
	int WavStream_loadToMem(WavStream *aWavStream, const char *aFilename);
	// Get the length, in seconds. Without the PRESCAN flag, this can be an estimate for MP3 files, and for the ones that FFmpeg decodes. They are
	// always played to their real end.
	double WavStream_getLength(WavStream *aWavStream);
	// Set default volume for instances
	void WavStream_setVolume(WavStream *aWavStream, float aVolume);
	// Set the looping of the instances created from this audio source
	void WavStream_setLooping(WavStream *aWavStream, int aLoop);
	// Set whether only one instance of this sound should ever be playing at the same time
	void WavStream_setSingleInstance(WavStream *aWavStream, int aSingleInstance);
	// Set whether audio should auto-stop when it ends or not
	void WavStream_setAutoStop(WavStream *aWavStream, int aAutoStop);
	// Set the minimum and maximum distances for 3d audio source (closer to min distance = max vol)
	void WavStream_set3dMinMaxDistance(WavStream *aWavStream, float aMinDistance, float aMaxDistance);
	// Set attenuation model and rolloff factor for 3d audio source
	void WavStream_set3dAttenuation(WavStream *aWavStream, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set doppler factor to reduce or enhance doppler effect, default = 1.0
	void WavStream_set3dDopplerFactor(WavStream *aWavStream, float aDopplerFactor);
	// Set the coordinates for this audio source to be relative to listener's coordinates.
	void WavStream_set3dListenerRelative(WavStream *aWavStream, int aListenerRelative);
	// Enable delaying the start of the sound based on the distance.
	void WavStream_set3dDistanceDelay(WavStream *aWavStream, int aDistanceDelay);
	// Set what happens to 3d sounds while they are too far away to be heard, see Soloud::setInaudibleBehavior
	void WavStream_setInaudibleBehavior(WavStream *aWavStream, int aMustTick, int aKill);
	// Set time to jump to when looping
	void WavStream_setLoopPoint(WavStream *aWavStream, double aLoopPoint);
	// Get current loop point value
	double WavStream_getLoopPoint(WavStream *aWavStream);
	// Get number of channels. For sources that load a file, only meaningful once one has been loaded.
	unsigned int WavStream_getChannels(WavStream *aWavStream);
	// Get base sample rate, which is the rate instances play at by default. Same restriction as for getChannels.
	float WavStream_getBaseSamplerate(WavStream *aWavStream);
	// Set filter. Set to NULL to clear the filter. Only affects sounds that start playing afterwards. The filter has to outlive the source, or be
	// cleared before it is destroyed.
	int WavStream_setFilter(WavStream *aWavStream, unsigned int aFilterId, Filter *aFilter);
	// Stop all voices which are playing this audio source
	void WavStream_stop(WavStream *aWavStream);

	/*
	 * Free functions
	 */
	// Whatever is passed in aUserdata will be saved and passed into the log callbacks (can be NULL).
	void Soloud_setStdoutLogFunction(logFunctionType aCustomStdout, void *aUserdata);
	void Soloud_setStderrLogFunction(logFunctionType aCustomStderr, void *aUserdata);
	// Compute integrated loudness (LUFS) per ITU-R BS.1770-4.
	// Reads all samples from the source (creates a temporary instance internally).
	// On success, writes the integrated loudness in LUFS to aLoudness.
	// Returns -HUGE_VAL via aLoudness for silent/near-silent audio.
	int Loudness_integratedLoudness(AudioSource *aSource, float *aLoudness);

#ifdef __cplusplus
} // extern "C"
#endif

#endif // SOLOUD_C_H_INCLUDED
