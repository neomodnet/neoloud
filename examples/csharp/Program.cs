// dotnet run -- <example> [arguments]

using System;
using SoLoud;

try
{
    switch (args.Length > 0 ? args[0] : "")
    {
        case "play" when args.Length > 1:
            Play.Run(args[1..]);
            return 0;
        case "effects":
            Effects.Run();
            return 0;
        case "positional":
            Positional.Run();
            return 0;
        case "devices":
            Devices.Run(args[1..]);
            return 0;
    }
}
catch (SoloudException e)
{
    Console.WriteLine(e.Message);
    return 1;
}

Console.WriteLine("""
    Usage: dotnet run -- <example>

    play <file> [tempo] [pitch]   Play a file, optionally faster or slower and higher or lower
    effects                       Generated sound effects and speech, played through a bus with an echo on it
    positional                    A sound that circles the listener
    devices [number]              List the playback devices, or play a sound on one of them
    """);
return 1;
