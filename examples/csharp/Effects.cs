using System;
using System.Threading;
using SoLoud;

static class Effects
{
    public static void Run()
    {
        using var soloud = new Soloud();
        soloud.Init().ThrowIfFailed();

        using var echo = new EchoFilter();
        using var lowpass = new BiquadResonantFilter();
        echo.SetParams(delay: 0.25f, decay: 0.5f).ThrowIfFailed();
        lowpass.SetParams(BiquadFilterType.Lowpass, frequency: 8000, resonance: 2).ThrowIfFailed();

        // Sounds played through a bus are mixed together first, and then share its volume and filters. The bus itself has to be playing for that.
        using var bus = new Bus();
        bus.SetFilter(0, echo);
        bus.SetFilter(1, lowpass);
        uint busVoice = soloud.Play(bus);

        Console.WriteLine("Sound effects...");
        using var sfxr = new Sfxr();
        foreach (SfxrPreset preset in Enum.GetValues<SfxrPreset>())
        {
            sfxr.LoadPreset(preset, randSeed: 1).ThrowIfFailed();
            bus.Play(sfxr, volume: 0.5f);
            Thread.Sleep(600);
        }

        Console.WriteLine("Speech, with a filter that closes...");
        using var speech = new Speech();
        speech.SetText("Every voice on this bus is going under water.").ThrowIfFailed();
        uint voice = bus.Play(speech);
        // Filters are addressed by the voice they are on (here, that of the bus) and their slot. 1 is the lowpass, see above.
        soloud.FadeFilterParameter(busVoice, 1, BiquadResonantFilter.Frequency, to: 300, time: 3);
        while (soloud.IsValidVoiceHandle(voice))
            Thread.Sleep(50);

        // Let the echo ring out
        Thread.Sleep(1000);
    }
}
