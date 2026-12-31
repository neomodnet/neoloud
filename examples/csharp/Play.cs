using System;
using System.Globalization;
using System.Threading;
using SoLoud;

static class Play
{
    public static void Run(string[] args)
    {
        // Everything has to be disposed of when it's no longer needed. The garbage collector doesn't do it.
        using var soloud = new Soloud();
        // Most functions return a Result, which is easy to miss. ThrowIfFailed turns it into an exception.
        soloud.Init().ThrowIfFailed();

        // WavStream decodes while playing, which suits music. Wav decodes everything up front, which suits sound effects.
        using var music = new WavStream();
        music.Load(args[0]).ThrowIfFailed();

        // Start paused, so that not even the first moment is heard without the settings
        uint voice = soloud.Play(music, paused: true);
        if (args.Length > 1)
            soloud.SetTempo(voice, float.Parse(args[1], CultureInfo.InvariantCulture)); // 2 is twice as fast, at the same pitch
        if (args.Length > 2)
            soloud.SetPitchShift(voice, float.Parse(args[2], CultureInfo.InvariantCulture)); // 2 is an octave up, at the same speed
        soloud.SetPause(voice, false);

        // The handle stays valid until the voice is done
        while (soloud.IsValidVoiceHandle(voice))
        {
            Console.Write($"\r{soloud.GetStreamPosition(voice):F1} / {music.GetLength():F1} s");
            Thread.Sleep(50);
        }
        Console.WriteLine();
    }
}
