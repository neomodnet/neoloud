using System;
using System.Threading;
using SoLoud;

static class Positional
{
    const float Radius = 5; // m
    const float RoundTime = 4; // s
    const float Duration = 12; // s
    const float FrameTime = 0.016f; // s
    const float AngularSpeed = 2 * MathF.PI / RoundTime;

    public static void Run()
    {
        using var soloud = new Soloud();
        soloud.Init().ThrowIfFailed();

        using var sound = new Sfxr();
        sound.LoadPreset(SfxrPreset.Powerup, randSeed: 3).ThrowIfFailed();
        sound.SetLooping(true);
        // Full volume up to a distance of 1, and quieter the further away it is
        sound.Set3dMinMaxDistance(1, 100);
        sound.Set3dAttenuation(AttenuationModel.InverseDistance, attenuationRolloffFactor: 0.5f);

        // Stand in the middle, looking along the z axis, with y pointing up
        soloud.Set3dListenerParameters(0, 0, 0, atX: 0, atY: 0, atZ: 1, upX: 0, upY: 1, upZ: 0);

        uint voice = soloud.Play3d(sound, 0, 0, Radius);
        for (float t = 0; t < Duration; t += FrameTime)
        {
            float x = MathF.Sin(t * AngularSpeed) * Radius;
            float z = MathF.Cos(t * AngularSpeed) * Radius;
            // The velocity is only used for the doppler effect
            soloud.Set3dSourceParameters(voice, x, 0, z, velocityX: z * AngularSpeed, velocityZ: -x * AngularSpeed);
            // None of the 3d settings do anything until this is called, usually once per frame
            soloud.Update3dAudio();
            Console.Write($"\rx {x,5:F1}  z {z,5:F1}");
            Thread.Sleep(TimeSpan.FromSeconds(FrameTime));
        }
        Console.WriteLine();
    }
}
