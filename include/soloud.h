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

#ifndef SOLOUD_H
#define SOLOUD_H

#include <array>
#include <atomic>
#include <cmath>    // sin
#include <stdlib.h> // rand
#include <memory>   // unique_ptr

#include "soloud_config.h"

#include "soloud_audiosource3d.h"
#include "soloud_error.h"
#include "soloud_fader.h"
#include "soloud_filter.h"
#include "soloud_ll_mixing.h"
#include "soloud_containers.h"

namespace SoLoud
{
namespace FFmpeg
{
class LibraryRef;
}
class AudioSource;
struct AudioSourceLink;
class AudioSourceInstance;
class Bus;
class BusInstance;
class Queue;
class QueueInstance;
class AudioSourceInstance3dData;

// Generic device information structure for cross-backend compatibility
struct DeviceInfo
{
	std::array<char, 256> name;       // Human-readable device name
	std::array<char, 128> identifier; // Backend-specific device identifier
	unsigned int backend;             // BACKENDS value of the backend the device belongs to (pass it to init() together with the identifier)
	bool isDefault;                   // Whether this is the default device
	bool isExclusive;                 // Whether this represents exclusive mode access
	void *nativeDeviceInfo;           // Backend-specific device info (optional)
};

// Device management function pointer types
typedef result (*enumerateDevicesFunc)(Soloud *aSoloud);
typedef result (*getCurrentDeviceFunc)(Soloud *aSoloud, DeviceInfo *pDeviceInfo);
typedef result (*setDeviceFunc)(Soloud *aSoloud, const char *deviceIdentifier);
typedef result (*getDeviceLatencyFunc)(Soloud *aSoloud, unsigned int *pLatencyFrames, unsigned int *pCallbackFrames);
typedef result (*getBufferSizeLimitsFunc)(Soloud *aSoloud, unsigned int *pMinSize, unsigned int *pMaxSize, unsigned int *pPreferredSize, int *pGranularity);
typedef result (*openControlPanelFunc)(Soloud *aSoloud);
typedef bool (*isDeviceLostFunc)(Soloud *aSoloud);

// What the getters report about the voice in a slot, readable without the audio mutex (the instance itself can be freed by the audio thread)
struct VoiceState
{
	std::atomic<handle> mHandle; // 0 while the slot is free
	std::atomic<unsigned int> mFlags;
	std::atomic<unsigned int> mLoopCount;
	std::atomic<unsigned int> mAudioSourceID;
	std::atomic<unsigned int> mBusHandle;
	std::atomic<float> mPan;
	std::atomic<float> mSetVolume;
	std::atomic<float> mOverallVolume;
	std::atomic<float> mBaseSamplerate;
	std::atomic<float> mSetRelativePlaySpeed;
	std::atomic<float> mTempo;
	std::atomic<float> mPitchShift;
	std::atomic<time> mStreamTime;
	std::atomic<time> mStreamPosition;
	std::atomic<time> mLoopPoint;
};

// Soloud core class.
class Soloud
{
public:
	// CTor
	Soloud();
	// DTor
	~Soloud();

	enum BACKENDS
	{
		AUTO = 0,
		MINIAUDIO,
		SDL3,
		// windows only, never picked by AUTO; use enumerateDevices(..., ASIO) to list the installed drivers before init(). the driver is loaded on
		// the thread that calls init(), and every device call except isDeviceLost() and enumerateDevices() has to come from that same thread, which
		// also has to pump window messages (drivers deliver their notifications through it)
		ASIO,
		NOSOUND,
		NULLDRIVER,
		BACKEND_MAX,
	};

	enum FLAGS
	{
		// Use round-off clipper
		CLIP_ROUNDOFF = 1,
		ENABLE_VISUALIZATION = 2,
		LEFT_HANDED_3D = 4,
		NO_FPU_REGISTER_CHANGE = 8,
		INIT_EXCLUSIVE = 16 // only with MiniAudio+WASAPI, try initializing in exclusive mode before shared mode
	};

	enum WAVEFORM
	{
		WAVE_SQUARE = 0,
		WAVE_SAW,
		WAVE_SIN,
		WAVE_TRIANGLE,
		WAVE_BOUNCE,
		WAVE_JAWS,
		WAVE_HUMPS,
		WAVE_FSQUARE,
		WAVE_FSAW
	};

	// Resamplers, for setMainResampler() and Bus::setResampler(). They only differ for sounds that don't play at the output sample rate.
	// None of them keeps frequencies above half the output sample rate from aliasing when a sound plays faster than that rate.
	enum RESAMPLER
	{
		// Nearest earlier sample: the cheapest one, and audibly distorted
		RESAMPLER_POINT,
		// Linear interpolation: cheap, dulls and distorts high frequencies
		RESAMPLER_LINEAR,
		// Cubic interpolation: cleaner than linear, mostly for low and middle frequencies
		RESAMPLER_CATMULLROM,
		// Windowed sinc interpolation over 8 samples: the only one that keeps high frequencies clean
		RESAMPLER_SINC
	};

	// Initialize SoLoud. Must be called before SoLoud can be used.
	// aDeviceIdentifier optionally selects the playback device (see enumerateDevices()), NULL means the backend's default device (for ASIO, which
	// has no default, the first installed driver). Backends that can't open a specific device directly switch to it after initializing;
	// initialization fails if that doesn't succeed.
	result init(unsigned int aFlags = Soloud::CLIP_ROUNDOFF, unsigned int aBackend = Soloud::AUTO, unsigned int aSamplerate = Soloud::AUTO,
	            unsigned int aBufferSize = Soloud::AUTO, unsigned int aChannels = 2, const char *aDeviceIdentifier = nullptr);

	// Pause the playback device. To pause sounds, use setPause or setPauseAll.
	result pause();
	// Resume the playback device
	result resume();

	// Deinitialize SoLoud. Must be called before shutting down.
	void deinit();

	// Query SoLoud version number (should equal to SOLOUD_VERSION macro)
	unsigned int getVersion() const;

	// Translate error number to an asciiz string
	const char *getErrorString(result aErrorCode) const;

	// Returns current backend ID (BACKENDS enum)
	unsigned int getBackendId();
	// Returns current backend string. May be NULL.
	const char *getBackendString();
	// Returns current backend channel count (1 mono, 2 stereo, etc)
	unsigned int getBackendChannels();
	// Returns current backend sample rate
	unsigned int getBackendSamplerate();
	// Returns current backend buffer size
	unsigned int getBackendBufferSize();

	// Device management API
	/*
	Enumerates available playback devices.

	Parameters
	----------
	ppDevices (out)
	    Pointer to array of DeviceInfo structures. Points to internal storage that remains
	    valid until the next call to enumerateDevices() or until SoLoud is destroyed.

	pDeviceCount (out)
	    Number of devices returned in ppDevices array.

	aBackend (in)
	    Backend whose devices to list (BACKENDS enum). AUTO lists the current backend's devices.
	    Any other backend can be listed while a different one is active, or before init():
	    MiniAudio goes through a temporary context for that, SDL3 initializes its audio
	    subsystem (and leaves it initialized, its device ids are only valid while it is), ASIO
	    reads the installed drivers from the registry. Identifiers obtained this way are valid
	    for init()'s aDeviceIdentifier with that backend.

	Return Value
	------------
	SO_NO_ERROR if successful; error code otherwise.
	NOT_IMPLEMENTED if the backend doesn't support device enumeration.

	Thread Safety
	-------------
	Unsafe. Do not call from multiple threads simultaneously.

	Remarks
	-------
	The returned device list points to internal storage and becomes invalid on the next
	call to enumerateDevices(). Device availability may change over time (devices can
	be plugged/unplugged), so re-enumerate when needed.

	For backends that support exclusive mode (e.g., WASAPI), each physical device will
	appear twice in the enumeration: once for shared mode and once for exclusive mode.
	Check the isExclusive field to distinguish between them.

	Each entry records the backend it belongs to in its backend field, so entries from
	several enumerations can be kept in one list. ASIO lists the installed drivers, none
	of which is marked as the default.
	*/
	result enumerateDevices(DeviceInfo **ppDevices, unsigned int *pDeviceCount, unsigned int aBackend = Soloud::AUTO);

	/*
	Gets information about the currently active playback device.

	Parameters
	----------
	pDeviceInfo (out)
	    DeviceInfo structure to receive current device information.

	Return Value
	------------
	SO_NO_ERROR if successful; error code otherwise.
	NOT_IMPLEMENTED if current backend doesn't support device enumeration.

	Thread Safety
	-------------
	Safe, except with the ASIO backend (init() thread only, see BACKENDS).
	*/
	result getCurrentDevice(DeviceInfo *pDeviceInfo);

	/*
	Switches to a different playback device.

	Parameters
	----------
	deviceIdentifier (in)
	    Device identifier string from DeviceInfo.identifier, or NULL for default device.

	Return Value
	------------
	SO_NO_ERROR if successful; error code otherwise.
	NOT_IMPLEMENTED if current backend doesn't support device switching.
	INVALID_PARAMETER if device identifier is invalid.

	Thread Safety
	-------------
	Safe, except with the ASIO backend (init() thread only, see BACKENDS).

	Remarks
	-------
	Audio playback will continue seamlessly on the new device. If the new device has
	different capabilities (sample rate, channels), internal buffers will be reconfigured
	automatically. Currently playing sounds will continue from their current position.

	When switching to an exclusive mode device, initialization may fail if the device
	does not support exclusive mode or if another application has exclusive access.
	In such cases, this function will return an error code.
	*/
	result setDevice(const char *deviceIdentifier);

	/*
	Gets the output latency of the current playback device.

	Parameters
	----------
	pLatencyFrames (out)
	    Time between a mix callback and its first frame becoming audible, in sample frames at the
	    backend sample rate.
	pCallbackFrames (out, optional)
	    Number of sample frames that a mix callback asks for, which can be very different from
	    getBackendBufferSize(). Stream positions jump ahead by this much with every callback, so on
	    average they are the latency plus half of this ahead of what is audible.

	Return Value
	------------
	SO_NO_ERROR if successful; error code otherwise.
	NOT_IMPLEMENTED if the current backend can't report latency, or if it isn't known yet.
	MiniAudio supports this for WASAPI, DirectSound, WinMM, Core Audio, PulseAudio, ALSA, JACK and
	Web Audio. It measures both values during the first 1.5 seconds after a device is opened or
	rerouted (Core Audio knows them immediately), and returns the same ones from then on.
	SDL3 doesn't support this, since SDL has no way to query it.

	Thread Safety
	-------------
	Backend dependent; ASIO only accepts calls from the thread that called init() (see BACKENDS).
	*/
	result getDeviceLatency(unsigned int *pLatencyFrames, unsigned int *pCallbackFrames = nullptr);

	/*
	Gets the range of buffer sizes the current playback device accepts (for init()'s aBufferSize).

	Parameters
	----------
	pMinSize, pMaxSize, pPreferredSize (out)
	    Limits and the driver's preferred size, in sample frames.

	pGranularity (out)
	    Step between valid sizes: a positive value means multiples of it counted from the
	    minimum, -1 means powers of two counted from the minimum, 0 means there is no fixed
	    step (typically because the minimum and maximum are the same).

	Return Value
	------------
	SO_NO_ERROR if successful; error code otherwise.
	NOT_IMPLEMENTED if the current backend doesn't expose buffer size limits.

	Thread Safety
	-------------
	Backend dependent; ASIO only accepts calls from the thread that called init() (see BACKENDS).
	*/
	result getBufferSizeLimits(unsigned int *pMinSize, unsigned int *pMaxSize, unsigned int *pPreferredSize, int *pGranularity);

	/*
	Opens the settings panel of the current playback device's driver, if it has one (e.g. ASIO drivers).

	Return Value
	------------
	SO_NO_ERROR if successful; error code otherwise.
	NOT_IMPLEMENTED if the current backend or device has no control panel.

	Thread Safety
	-------------
	Backend dependent; ASIO only accepts calls from the thread that called init() (see BACKENDS).

	Remarks
	-------
	The call can block until the panel is closed. Settings changed in the panel can require
	the device to be reopened, see isDeviceLost().
	*/
	result openDeviceControlPanel();

	/*
	Checks whether the current playback device has stopped working.

	Return Value
	------------
	true if the backend can't play audio on its device until it is reopened: the device was
	unplugged or disabled (MiniAudio, ASIO), or its driver requested a reset (ASIO, e.g. after
	buffer size changes in its control panel). Recover by calling setDevice() again, or by
	re-initializing. A reopened ASIO device uses whatever its driver prefers now rather than the
	buffer size and sample rate init() asked for, so the panel's settings stick.

	Thread Safety
	-------------
	Safe.
	*/
	bool isDeviceLost();

	// Set speaker position in 3d space
	result setSpeakerPosition(unsigned int aChannel, float aX, float aY, float aZ);
	// Get speaker position in 3d space
	result getSpeakerPosition(unsigned int aChannel, float &aX, float &aY, float &aZ);

	// Start playing a sound. Returns voice handle, which can be ignored or used to alter the playing sound's parameters, or 0 if there is no free
	// voice or not enough memory. Negative volume means to use default. Destroying the sound stops it, and so does playing it on another Soloud
	// object.
	handle play(AudioSource &aSound, float aVolume = -1.0f, float aPan = 0.0f, bool aPaused = 0, unsigned int aBus = 0);
	// Start playing a sound delayed in relation to other sounds called via this function. Negative volume means to use default.
	handle playClocked(time aSoundTime, AudioSource &aSound, float aVolume = -1.0f, float aPan = 0.0f, unsigned int aBus = 0);
	// Start playing a 3d audio source
	handle play3d(AudioSource &aSound, float aPosX, float aPosY, float aPosZ, float aVelX = 0.0f, float aVelY = 0.0f, float aVelZ = 0.0f, float aVolume = 1.0f,
	              bool aPaused = 0, unsigned int aBus = 0);
	// Start playing a 3d audio source, delayed in relation to other sounds called via this function.
	handle play3dClocked(time aSoundTime, AudioSource &aSound, float aPosX, float aPosY, float aPosZ, float aVelX = 0.0f, float aVelY = 0.0f, float aVelZ = 0.0f,
	                     float aVolume = 1.0f, unsigned int aBus = 0);
	// Start playing a sound without any panning. It will be played at full volume.
	handle playBackground(AudioSource &aSound, float aVolume = -1.0f, bool aPaused = 0, unsigned int aBus = 0);

	// Seek the audio stream to certain point in time. Some streams can't seek backwards.
	result seek(handle aVoiceHandle, time aSeconds);
	// Stop the sound.
	void stop(handle aVoiceHandle);
	// Stop all voices.
	void stopAll();
	// Stop all voices that play this sound source
	void stopAudioSource(AudioSource &aSound);
	// Count voices that play this audio source
	int countAudioSource(AudioSource &aSound);

	// Set a live filter parameter. Use 0 for the global filters.
	void setFilterParameter(handle aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId, float aValue);
	// Get a live filter parameter. Use 0 for the global filters.
	float getFilterParameter(handle aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId);
	// Fade a live filter parameter. Use 0 for the global filters.
	void fadeFilterParameter(handle aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId, float aTo, time aTime);
	// Oscillate a live filter parameter. Use 0 for the global filters.
	void oscillateFilterParameter(handle aVoiceHandle, unsigned int aFilterId, unsigned int aAttributeId, float aFrom, float aTo, time aTime);

	// The voice getters below don't wait for the audio thread (a mix in progress doesn't show yet), except when asked about a voice group.

	// Get current play time, in seconds.
	time getStreamTime(handle aVoiceHandle);
	// Get current sample position, in seconds.
	time getStreamPosition(handle aVoiceHandle);
	// Get current pause state.
	bool getPause(handle aVoiceHandle);
	// Get current volume.
	float getVolume(handle aVoiceHandle);
	// Get current overall volume (set volume * 3d volume)
	float getOverallVolume(handle aVoiceHandle);
	// Get current pan.
	float getPan(handle aVoiceHandle);
	// Get current sample rate.
	float getSamplerate(handle aVoiceHandle);
	// Get current voice protection state.
	bool getProtectVoice(handle aVoiceHandle);
	// Get the current number of busy voices.
	unsigned int getActiveVoiceCount();
	// Get the current number of voices in SoLoud
	unsigned int getVoiceCount();
	// Check if the handle is still valid, or if the sound has stopped.
	bool isValidVoiceHandle(handle aVoiceHandle);
	// Get current relative play speed.
	float getRelativePlaySpeed(handle aVoiceHandle);
	// Get current tempo (see setTempo); 1.0 unless set.
	float getTempo(handle aVoiceHandle);
	// Get current pitch shift (see setPitchShift); 1.0 unless set.
	float getPitchShift(handle aVoiceHandle);
	// Get current post-clip scaler value.
	float getPostClipScaler() const;
	// Get the current main resampler
	unsigned int getMainResampler() const;
	// Get current global volume
	float getGlobalVolume() const;
	// Get current maximum active voice setting
	unsigned int getMaxActiveVoiceCount() const;
	// Query whether a voice is set to loop.
	bool getLooping(handle aVoiceHandle);
	// Query whether a voice is set to auto-stop when it ends.
	bool getAutoStop(handle aVoiceHandle);
	// Get voice loop point value
	time getLoopPoint(handle aVoiceHandle);

	// Set voice loop point value
	void setLoopPoint(handle aVoiceHandle, time aLoopPoint);
	// Set voice's loop state
	void setLooping(handle aVoiceHandle, bool aLooping);
	// Set whether sound should auto-stop when it ends
	void setAutoStop(handle aVoiceHandle, bool aAutoStop);
	// Set current maximum active voice setting: how many voices are mixed at once. If there are more, protected ones come first, then the ones
	// with aMustTick set by setInaudibleBehavior, then the rest, and the louder ones first among each. The ones left out go on silently, and fade
	// in from where they are by then once there is room. That takes very little CPU time for a Wav, but streams still have to be decoded.
	result setMaxActiveVoiceCount(unsigned int aVoiceCount);
	// Set what happens to a 3d sound while it is too far away to be heard. By default it waits, and continues from there afterwards. With
	// aMustTick it goes on silently instead. With aKill it is stopped, whether aMustTick is set or not.
	void setInaudibleBehavior(handle aVoiceHandle, bool aMustTick, bool aKill);
	// Set the global volume
	void setGlobalVolume(float aVolume);
	// Set the post clip scaler value
	void setPostClipScaler(float aScaler);
	// Set the main resampler. The default is RESAMPLER_SINC, or RESAMPLER_LINEAR if the library was built without SIMD.
	void setMainResampler(unsigned int aResampler);
	// Set the pause state
	void setPause(handle aVoiceHandle, bool aPause);
	// Pause all voices
	void setPauseAll(bool aPause);
	// Set the relative play speed
	result setRelativePlaySpeed(handle aVoiceHandle, float aSpeed);
	// Set the tempo, which changes the speed but not the pitch: 1.0 is the default, 2.0 is twice as fast, 0.5 is half as fast. Has to be above 0.
	// It can be changed smoothly during playback, and is multiplied with the relative play speed, which changes speed and pitch together.
	// Any tempo other than 1.0 takes more CPU time.
	result setTempo(handle aVoiceHandle, float aTempo);
	// Set the pitch shift, which changes the pitch but not the speed: 1.0 is the default, 2.0 is an octave up, 0.5 is an octave down. Has to be
	// above 0. Otherwise works like the tempo.
	result setPitchShift(handle aVoiceHandle, float aFactor);
	// Set the voice protection state. A protected voice isn't stopped to make room for a new one, and is the last to be left out of the mix when
	// there are more voices than setMaxActiveVoiceCount allows.
	void setProtectVoice(handle aVoiceHandle, bool aProtect);
	// Set the sample rate
	void setSamplerate(handle aVoiceHandle, float aSamplerate);
	// Set panning value; -1 is left, 0 is center, 1 is right
	void setPan(handle aVoiceHandle, float aPan);
	// Set absolute left/right volumes
	void setPanAbsolute(handle aVoiceHandle, float aLVolume, float aRVolume);
	// Set channel volume (volume for a specific speaker)
	void setChannelVolume(handle aVoiceHandle, unsigned int aChannel, float aVolume);
	// Set overall volume
	void setVolume(handle aVoiceHandle, float aVolume);
	// Set delay, in samples, before starting to play samples. Calling this on a live sound will cause glitches.
	void setDelaySamples(handle aVoiceHandle, unsigned int aSamples);

	// Set up volume fader
	void fadeVolume(handle aVoiceHandle, float aTo, time aTime);
	// Set up panning fader
	void fadePan(handle aVoiceHandle, float aTo, time aTime);
	// Set up relative play speed fader
	void fadeRelativePlaySpeed(handle aVoiceHandle, float aTo, time aTime);
	// Set up tempo fader (see setTempo)
	result fadeTempo(handle aVoiceHandle, float aTo, time aTime);
	// Set up global volume fader
	void fadeGlobalVolume(float aTo, time aTime);
	// Schedule a stream to pause
	void schedulePause(handle aVoiceHandle, time aTime);
	// Schedule a stream to stop
	void scheduleStop(handle aVoiceHandle, time aTime);

	// Set up volume oscillator
	void oscillateVolume(handle aVoiceHandle, float aFrom, float aTo, time aTime);
	// Set up panning oscillator
	void oscillatePan(handle aVoiceHandle, float aFrom, float aTo, time aTime);
	// Set up tempo oscillator (see setTempo)
	result oscillateTempo(handle aVoiceHandle, float aFrom, float aTo, time aTime);
	// Set up relative play speed oscillator
	void oscillateRelativePlaySpeed(handle aVoiceHandle, float aFrom, float aTo, time aTime);
	// Set up global volume oscillator
	void oscillateGlobalVolume(float aFrom, float aTo, time aTime);

	// Set global filters. Set to NULL to clear the filter. If this fails, the filter that was set before stays.
	result setGlobalFilter(unsigned int aFilterId, Filter *aFilter);

	// Enable or disable visualization data gathering
	void setVisualizationEnable(bool aEnable);

	// Calculate and get 256 floats of FFT data for visualization. Visualization has to be enabled before use.
	float *calcFFT();

	// Get 256 floats of wave data for visualization. Visualization has to be enabled before use.
	float *getWave();

	// Get approximate output volume for a channel for visualization. Visualization has to be enabled before use.
	float getApproximateVolume(unsigned int aChannel);

	// Get current loop count. Returns 0 if handle is not valid. (All audio sources may not update loop count)
	unsigned int getLoopCount(handle aVoiceHandle);

	// Get audiosource-specific information from a voice.
	float getInfo(handle aVoiceHandle, unsigned int aInfoKey);

	// Create a voice group. Returns 0 if unable (out of voice groups)
	handle createVoiceGroup();
	// Destroy a voice group.
	result destroyVoiceGroup(handle aVoiceGroupHandle);
	// Add a voice handle to a voice group
	result addVoiceToGroup(handle aVoiceGroupHandle, handle aVoiceHandle);
	// Is this handle a valid voice group?
	bool isVoiceGroup(handle aVoiceGroupHandle);
	// Is this voice group empty?
	bool isVoiceGroupEmpty(handle aVoiceGroupHandle);

	// Perform 3d audio parameter update
	void update3dAudio();

	// Set the speed of sound constant for doppler
	result set3dSoundSpeed(float aSpeed);
	// Get the current speed of sound constant for doppler
	float get3dSoundSpeed();
	// Set 3d listener parameters
	void set3dListenerParameters(float aPosX, float aPosY, float aPosZ, float aAtX, float aAtY, float aAtZ, float aUpX, float aUpY, float aUpZ,
	                             float aVelocityX = 0.0f, float aVelocityY = 0.0f, float aVelocityZ = 0.0f);
	// Set 3d listener position
	void set3dListenerPosition(float aPosX, float aPosY, float aPosZ);
	// Set 3d listener "at" vector
	void set3dListenerAt(float aAtX, float aAtY, float aAtZ);
	// set 3d listener "up" vector
	void set3dListenerUp(float aUpX, float aUpY, float aUpZ);
	// Set 3d listener velocity
	void set3dListenerVelocity(float aVelocityX, float aVelocityY, float aVelocityZ);

	// Set 3d audio source parameters
	void set3dSourceParameters(handle aVoiceHandle, float aPosX, float aPosY, float aPosZ, float aVelocityX = 0.0f, float aVelocityY = 0.0f,
	                           float aVelocityZ = 0.0f);
	// Set 3d audio source position
	void set3dSourcePosition(handle aVoiceHandle, float aPosX, float aPosY, float aPosZ);
	// Set 3d audio source velocity
	void set3dSourceVelocity(handle aVoiceHandle, float aVelocityX, float aVelocityY, float aVelocityZ);
	// Set 3d audio source min/max distance (distance < min means max volume)
	void set3dSourceMinMaxDistance(handle aVoiceHandle, float aMinDistance, float aMaxDistance);
	// Set 3d audio source attenuation parameters
	void set3dSourceAttenuation(handle aVoiceHandle, unsigned int aAttenuationModel, float aAttenuationRolloffFactor);
	// Set 3d audio source doppler factor to reduce or enhance doppler effect. Default = 1.0
	void set3dSourceDopplerFactor(handle aVoiceHandle, float aDopplerFactor);

public:
	// Rest of the stuff is used internally.

	// Runtime-dispatched low-level mixing things (soloud_ll_mixing.h)
	mixing::Mixer *mMixer;

	// Keeps the FFmpeg libraries loaded between the sources which need them, once one has
	std::unique_ptr<FFmpeg::LibraryRef> mFFmpegRef;

	// Mix N samples * M channels. Called by other mix_ functions.
	void mix_internal(unsigned int aSamples, unsigned int aStride);

	// Update list of active voices
	void calcActiveVoices_internal();
	// Other internal mixing helpers
	static unsigned int ensureSourceData_internal(AudioSourceInstance *voice, unsigned int samplesNeeded, float *scratchBuffer, unsigned int scratchSize);
	// Read aFrames frames of voice's source into aBuffer (channel-separated at stride aStride), continuing from the loop point when a looping
	// source runs out: aScratch is where that path reads the post-loop frames, and where a tape seek discards audio. Returns the frames read.
	// A loop wrap in the read is reported through aWrapOffset (the frame of aBuffer where the audio from source frame aWrapFrame starts, or
	// UINT_MAX when there was none) for the caller to record against its own queue, since where those frames land differs per caller.
	static unsigned int readSourceFrames_internal(AudioSourceInstance *voice, float *aBuffer, unsigned int aFrames, unsigned int aStride, float *aScratch,
	                                              unsigned int aScratchSize, unsigned int &aWrapOffset, double &aWrapFrame);
	unsigned int resampleVoicePrecise_internal(AudioSourceInstance *voice, float *outputBuffer, unsigned int outputSamples, unsigned int outputStride,
	                                           double outputSampleRate, unsigned int resampler, float *scratchBuffer, unsigned int scratchSize);
	// Advance a silent voice without reading its audio, if it can do that
	bool skipVoice_internal(AudioSourceInstance *voice, unsigned int outputSamples, double outputSampleRate);
	// Perform mixing for a specific bus. aScratch holds one voice's block, see VoiceScratch in soloud_mixing_internal.h
	void mixBus_internal(float *aBuffer, unsigned int aSamplesToRead, unsigned int aBufferSize, float *aScratch, unsigned int aBus, float aSamplerate,
	                     unsigned int aChannels, unsigned int aResampler);
	// Find a free voice, stopping the oldest if no free voice is found.
	int findFreeVoice_internal();
	// Converts handle to voice, if the handle is valid. Returns -1 if not.
	int getVoiceFromHandle_internal(handle aVoiceHandle) const;
	// Converts voice + playindex into handle
	handle getHandleFromVoice_internal(unsigned int aVoice) const;
	// Make a voice's current state visible to the getters. Call before releasing the audio mutex, after changing a voice.
	void publishVoice_internal(unsigned int aVoice);
	// Read a member of a voice's published state, or aDefault if the handle is not valid.
	template <typename T>
	T readVoiceState_internal(handle aVoiceHandle, std::atomic<T> VoiceState::*aMember, T aDefault);
	// Stop voice (not handle).
	void stopVoice_internal(unsigned int aVoice);
	// Set voice (not handle) pan.
	void setVoicePan_internal(unsigned int aVoice, float aPan);
	// Set voice (not handle) relative play speed.
	result setVoiceRelativePlaySpeed_internal(unsigned int aVoice, float aSpeed);
	// Set voice (not handle) tempo / pitch shift, engaging its time-stretch stage on the first value other than 1.0.
	result setVoiceTempo_internal(unsigned int aVoice, float aTempo);
	result setVoicePitchShift_internal(unsigned int aVoice, float aFactor);
	// Engage a voice's time-stretch stage (at unity, until a tempo or pitch shift is set) if it has none, and have it allocate what it needs for
	// any tempo from aLowestTempo to aHighestTempo, as well as 1.0 and those it was engaged for before, with a pitch shift of aPitch.
	result engageVoiceTimeStretch_internal(AudioSourceInstance *voice, float aLowestTempo, float aHighestTempo, float aPitch);
	// Do the slow part of that ahead for a voice or the voices of a group, without holding the audio mutex meanwhile. An aPitch of 0 stands for the
	// pitch shift the voice has. If this returns OUT_OF_MEMORY, the tempo and pitch shift can't be set.
	result prepareTimeStretch_internal(handle aVoiceHandle, float aLowestTempo, float aHighestTempo, float aPitch);
	// Drop the voice's time-stretch stage if it is at unity tempo and pitch shift, holds no source audio and isn't being faded.
	void settleVoiceTimeStretch_internal(AudioSourceInstance *voice);
	// Set voice (not handle) volume.
	void setVoiceVolume_internal(unsigned int aVoice, float aVolume);
	// Set voice (not handle) pause state.
	void setVoicePause_internal(unsigned int aVoice, int aPause);
	// Update overall volume from set and 3d volumes
	void updateVoiceVolume_internal(unsigned int aVoice);
	// Update overall relative play speed from set and 3d speeds
	void updateVoiceRelativePlaySpeed_internal(unsigned int aVoice);
	// Perform 3d audio calculation for array of voices
	void update3dVoices_internal(unsigned int *aVoiceList, unsigned int aVoiceCount);
	// Remove all non-active voices from group
	void trimVoiceGroup_internal(handle aVoiceGroupHandle);
	// Get pointer to the zero-terminated array of voice handles in a voice group
	handle *voiceGroupHandleToArray_internal(handle aVoiceGroupHandle) const;

	// Max. number of active voices. Busses and tickable inaudibles also count against this.
	std::atomic<unsigned int> mMaxActiveVoices;
	// Highest voice in use so far
	std::atomic<unsigned int> mHighestVoice;
	// Scratch buffer, used for resampling, and as the discard buffer for seek(). Only touch it while holding the audio mutex.
	AlignedFloatBuffer mScratch;
	// Current size of the scratch, in samples.
	unsigned int mScratchSize;
	// Output scratch buffer, used in mix_(). The audio thread clips and interleaves out of it after releasing the audio mutex, so nothing else may use it.
	AlignedFloatBuffer mOutputScratch;
	// Audio voices.
	std::array<AudioSourceInstance *, VOICE_COUNT> mVoice;
	// Published state of the audio voices. Written while holding the audio mutex, read without it.
	std::array<VoiceState, VOICE_COUNT> mVoiceState;
	// Resampler for the main bus
	unsigned int mResampler;
	// Output sample rate (not float)
	unsigned int mSamplerate;
	// Output channel count
	unsigned int mChannels;
	// Maximum size of output buffer; used to calculate needed scratch.
	unsigned int mBufferSize;
	// Flags; see Soloud::FLAGS
	unsigned int mFlags;
	// Global volume. Applied before clipping.
	float mGlobalVolume;
	// Post-clip scaler. Applied after clipping.
	float mPostClipScaler;
	// Current play index. Used to create audio handles.
	unsigned int mPlayIndex;
	// Current sound source index. Used to create sound source IDs.
	unsigned int mAudioSourceID;
	// List of the sound sources whose mSoloud points here, linked through the sources themselves
	AudioSourceLink *mFirstAudioSource;
	// Fader for the global volume.
	Fader mGlobalVolumeFader;
	// Global stream time, for the global volume fader.
	time mStreamTime;
	// Last time seen by the playClocked call
	time mLastClockedTime;
	// Global filter
	std::array<Filter *, FILTERS_PER_STREAM> mFilter;
	// Global filter instance
	std::array<FilterInstance *, FILTERS_PER_STREAM> mFilterInstance;

	// Approximate volume for channels.
	std::array<float, MAX_CHANNELS> mVisualizationChannelVolume;
	// Mono-mixed wave data for visualization and for visualization FFT input
	std::array<float, 256> mVisualizationWaveData;
	// FFT output data
	std::array<float, 256> mFFTData;
	// Snapshot of wave data for visualization
	std::array<float, 256> mWaveData;

	// 3d listener position
	std::array<float, 3> m3dPosition;
	// 3d listener look-at
	std::array<float, 3> m3dAt;
	// 3d listener up
	std::array<float, 3> m3dUp;
	// 3d listener velocity
	std::array<float, 3> m3dVelocity;
	// 3d speed of sound (for doppler)
	float m3dSoundSpeed;

	// 3d position of speakers
	std::array<float, 3ULL * MAX_CHANNELS> m3dSpeakerPosition;

	// Data related to 3d processing, separate from AudioSource so we can do 3d calculations without audio mutex.
	std::array<AudioSourceInstance3dData, VOICE_COUNT> m3dData;

	// For each voice group, first int is number of ints alocated.
	unsigned int **mVoiceGroup;
	unsigned int mVoiceGroupCount;

	// List of currently active voices, followed by the ones above the limit
	std::array<unsigned int, VOICE_COUNT> mActiveVoice;
	// Number of currently active voices
	unsigned int mActiveVoiceCount;
	// Number of voices above the limit, which advance without being mixed
	unsigned int mSilentVoiceCount;
	// Active voices list needs to be recalculated
	bool mActiveVoiceDirty;

public:
	// Implementation details exposed for output backends.

	// Handle rest of initialization (called from backend). If this returns OUT_OF_MEMORY, nothing has changed, and the device can't be started.
	result postinit_internal(unsigned int aSamplerate, unsigned int aBufferSize, unsigned int aChannels);

	// Returns mixed float samples in buffer. Called by the back-end, or user with null driver. Any number of samples is fine.
	void mix(void *aBuffer, unsigned int aSamples, mixing::SAMPLE_FORMAT aFormat = mixing::SAMPLE_FLOAT32);
	// Same as mix(), but with the samples of each channel in a buffer of its own (aBuffers[0..channels-1]) instead of interleaved.
	void mixPlanar(void *const *aBuffers, unsigned int aSamples, mixing::SAMPLE_FORMAT aFormat = mixing::SAMPLE_FLOAT32);

	// Lock audio thread mutex.
	void lockAudioMutex_internal();
	// Unlock audio thread mutex.
	void unlockAudioMutex_internal();

	// Current backend ID
	unsigned int mBackendID;
	// Current backend string
	const char *mBackendString;
	// Back-end data; content is up to the back-end implementation.
	void *mBackendData;
	// Pointer for the audio thread mutex.
	void *mAudioThreadMutex;
	// Flag for when we're inside the mutex, used for debugging.
	bool mInsideAudioThreadMutex;
#ifdef __EMSCRIPTEN__
	// Emscripten AudioWorklet threads can't call free() (dlmalloc uses pthreads
	// internally, but the worklet isn't a proper pthread). Voice destruction is
	// deferred to the next main-thread API call where free() works.
	bool mInAudioCallback;
	int mDeferredDeleteCount;
	std::array<AudioSourceInstance *, VOICE_COUNT> mDeferredDeletes;
#endif
	// Called by SoLoud to shut down the back-end. If NULL, not called. Should be set by back-end.
	soloudCallFunction mBackendCleanupFunc;

	// Some backends like CoreAudio on iOS must be paused/resumed in some cases. On incoming call as instance.
	soloudResultFunction mBackendPauseFunc;
	soloudResultFunction mBackendResumeFunc;

	// Device management function pointers (set by backend during initialization)
	enumerateDevicesFunc mEnumerateDevicesFunc;
	getCurrentDeviceFunc mGetCurrentDeviceFunc;
	setDeviceFunc mSetDeviceFunc;
	getDeviceLatencyFunc mGetDeviceLatencyFunc;
	getBufferSizeLimitsFunc mGetBufferSizeLimitsFunc;
	openControlPanelFunc mOpenControlPanelFunc;
	isDeviceLostFunc mIsDeviceLostFunc;

	// Internal device list storage
	DeviceInfo *mDeviceList;
	unsigned int mDeviceCount;
};
}; // namespace SoLoud

#endif
