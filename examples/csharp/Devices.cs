using System;
using System.Threading;
using SoLoud;

static class Devices
{
    public static void Run(string[] args)
    {
        using var soloud = new Soloud();
        soloud.Init().ThrowIfFailed();

        soloud.EnumerateDevices(out DeviceInfo[] devices).ThrowIfFailed();
        for (int i = 0; i < devices.Length; i++)
            Console.WriteLine($"{i}: {devices[i].Name}{(devices[i].IsDefault ? " (default)" : "")}{(devices[i].IsExclusive ? " (exclusive)" : "")}");

        if (args.Length == 0)
            return;
        if (!int.TryParse(args[0], out int choice) || choice < 0 || choice >= devices.Length)
        {
            Console.WriteLine($"There is no device {args[0]}");
            return;
        }

        using var speech = new Speech();
        speech.SetText("This is the device you have chosen.").ThrowIfFailed();
        uint voice = soloud.Play(speech, paused: true);

        // This can be done at any time: whatever is playing continues on the new device
        soloud.SetDevice(devices[choice].Identifier).ThrowIfFailed();
        soloud.SetPause(voice, false);
        while (soloud.IsValidVoiceHandle(voice))
            Thread.Sleep(50);
    }
}
