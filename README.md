### NOTE: This fork is solely tested and used with https://github.com/whrvt/McOsu-ng and https://github.com/neomodnet/neomod
### Any other usecase is (currently) not supported.

SoLoud
======

SoLoud is an easy to use, free, portable c/c++ audio engine for games.

![ScreenShot](https://raw.github.com/whrvt/neoloud/master/soloud.png)

Zlib/LibPng licensed. Portable. Easy.

This fork adds per-voice time-stretching and pitch-shifting (`setTempo`, `setPitchShift`) on top of the stock engine: a tempo above 1.0 with no pitch shift is stretched in the time domain by the engine's own WSOLA, with the source's onsets kept on their exact position, and everything else by [Signalsmith Stretch](https://github.com/Signalsmith-Audio/signalsmith-stretch) (MIT).

The `examples` folder has short demos in C++ (built with `-DSOLOUD_EXAMPLES=ON`) and C#:

```bash
# C++
cmake -B build -DSOLOUD_EXAMPLES=ON
cmake --build build --parallel
./build/example_play song.ogg 1.5

# C#, which uses the bindings in src/c_api/soloud.cs
cmake -B build -DBUILD_SHARED_LIBS=ON
cmake --build build --parallel
cd examples/csharp && dotnet run -- play song.ogg 1.5
```

C programs can use the C API (`soloud_c.h`) without linking to the C++ runtime themselves. They link to `soloud_nocxx` instead of `soloud`, for example with `SoLoud::soloud_nocxx` in CMake, or with pkg-config (static builds only):

```bash
cc main.c $(pkg-config --cflags --static --libs soloud-nocxx)
```

Programs which contain C++ code themselves, or link to static C++ libraries, have to use the normal `soloud` library.

Official site with documentation can be found at:
 http://soloud-audio.com
