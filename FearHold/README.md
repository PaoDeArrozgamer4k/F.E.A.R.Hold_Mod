# F.E.A.R. Hold Controls

A small plugin for [EchoPatch](https://github.com/Wemino/EchoPatch) that turns
the Run, Crouch and Aim (zoom) toggles of F.E.A.R. into hold actions.

This repository contains the source code of the mod. The compiled release is
available on Nexus Mods: [text](https://www.nexusmods.com/fear/mods/179)

## How it works

The mod is a `dinput8` proxy DLL. EchoPatch loads it as `dinput8_hook.dll`
(its dinput8 chaining feature), and it forwards everything to the real
DirectInput. It patches the `GetDeviceData` method of the keyboard and mouse
devices: when a configured key is released, it adds a short simulated key press,
so the game's own toggle switches off. Nothing in the game files or memory is
modified, and there is no network access.

## Building

Requirements:
- Windows
- Visual Studio (Community is fine) or Build Tools for Visual Studio, with the
  workload "Desktop development with C++" (the MSVC x86 tools are needed,
  because F.E.A.R. is a 32-bit game)

Steps:
1. Clone or download this repository.
2. Double-click `build.bat` (or run it from a terminal).
3. The result is `dinput8_hook.dll` in the same folder.

Manual build, from the "x86 Native Tools Command Prompt for VS":

    cl /LD /O2 /EHsc /MT FearHold.cpp /Fe:dinput8_hook.dll user32.lib

The DLL must be 32-bit (x86). A 64-bit build will not load.

## Installing

1. Install EchoPatch in the F.E.A.R. folder.
2. Copy `dinput8_hook.dll` and `FearHold.ini` next to `FEAR.exe`.

## Configuration

See `FearHold.ini`. The codes are the DirectInput object offsets used by the
game for each physical key (for example `0x70` = Ctrl). Set `Log=1` to write
`FearHold.log` and find the code of any other key.

## Known limitations

The mod does not read the game's real state, so interrupting an action while
the key is held (pause, loading a save, minimizing) can leave it out of sync.
See the mod page for how to fix it.

## License

MIT, see `LICENSE`.