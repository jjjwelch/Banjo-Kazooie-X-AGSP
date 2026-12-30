# Banjo-Kazooie for the AGSP console

A native ARM version of *Banjo-Kazooie* (N64, 1998) for the AGSP, an RK3036 retro console (two Cortex-A7 cores at 1.2 GHz, Mali-400 graphics, 32-bit ARM Linux). It is the game's own code compiled for the console. It is not an emulator.

**Status:** finished, tested on the console, and in the AGSP Game Tool.

The console port is on the [`agsp-arm-port`](https://github.com/jjjwelch/Banjo-Kazooie-X-AGSP/tree/agsp-arm-port) branch. The default branch is the project it was made from.

## You need your own ROM

The **USA (Rev 1)** release, `.z64`, SHA-1 `ded6ee166e740ad1bc810fd678a84b48e245ab80`. No game data is in this repository.

## What it does

* The whole game
* A camera menu on **Select**: *Free camera* on the right stick, or the game's own *Stock camera*. The choice is remembered
* The **Talon Trot** on L1 for as long as it is held, and the **Beak Barge** on R1, once Banjo has learned them; the original button combinations work too
* A drawing path written for this console (`native=1`), with the older one still there
* Drawn at 480x360 as it comes and stretched to the whole screen; 640x480 is sharper but slower in busy places

## Getting it onto the console

The [AGSP Game Tool](https://github.com/jjjwelch/AGSPGameTool) (Windows) makes the finished game folder from your ROM. Copy it to `Games/Native/` on the SD card and start it from the Native Launcher.

## Controls

| Game | Standard / PlayStation pad | The console's own joystick |
| --- | --- | --- |
| A: jump | A / Cross | A |
| B: attack | X / Square | B |
| Z: crouch | L2 or R2 | Trigger (right bumper) |
| R: camera behind Banjo | right stick click | Menu (left bumper) |
| Talon Trot | L1 | |
| Beak Barge (R while flying or swimming) | R1 | |
| C buttons | right stick, Y / Triangle (up), B / Circle (down) | Select + stick |
| Camera menu | tap Back / Share | tap Select |

Player 1 is the first pad that is plugged in or paired; the console's own joystick comes after those. Any button can be moved on the
[AGSP Game Tool](https://github.com/jjjwelch/AGSPGameTool)'s Controls tab, which writes a `buttons.txt` next to the game. Hold **Home** (the PS button) for about a second to leave.

## Settings

`bk.ini` next to the game: `freelook`, `renderwidth`, `renderheight`, `dynres`, `freelook_invert_x` / `_y` and more, explained in the README that comes with the game.

## How it is put together

The console's side is in [`arm`](https://github.com/jjjwelch/Banjo-Kazooie-X-AGSP/tree/agsp-arm-port/arm) and [`tools/arm`](https://github.com/jjjwelch/Banjo-Kazooie-X-AGSP/tree/agsp-arm-port/tools/arm): a drawing path that sends each picture's vertices once, transformed with NEON, with shaders built at the start; pads and the move buttons; the way back to RetroArch. [`tools/arm/test`](https://github.com/jjjwelch/Banjo-Kazooie-X-AGSP/tree/agsp-arm-port/tools/arm/test) runs the game on a PC under qemu.

## Building

```
python3 tools/arm/build_arm.py
```

The compiler is `pip install ziglang`; the static SDL2 all these ports use is built by [`build_sdl.sh`](https://github.com/jjjwelch/Diddy-Kong-Racing-X-AGSP/blob/agsp-arm-port/tools/arm/build_sdl.sh).

## Where it comes from

[Banjo-Kazooie-X](https://github.com/Team-Resurgent/Banjo-Kazooie-X) by Team Resurgent, made from [Lighthouse](https://github.com/HarbourMasters/Lighthouse), HarbourMasters' port of the [Banjo-Kazooie decompilation](https://gitlab.com/banjo.decomp/banjo-kazooie).

The original README, about the Xbox version, is kept as [README.xbox.md](README.xbox.md).
