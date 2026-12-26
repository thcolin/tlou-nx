<div align="center">

# tlou-nx

**The Last of Us Remastered (PS4, 2014) on the Nintendo Switch, by static recompilation: a feasibility study.**

Nothing plays yet. This repository holds the measurements that decide whether a native port can run on the console,
and the tools that made them.

![Switch](https://img.shields.io/badge/Nintendo%20Switch-homebrew-E60012?logo=nintendoswitch&logoColor=white)
![deko3d](https://img.shields.io/badge/graphics-deko3d-5586A4)
![Status](https://img.shields.io/badge/status-exploring-lightgrey)
[![License: GPL-2.0-or-later](https://img.shields.io/badge/license-GPL--2.0--or--later-blue)](LICENSE)

</div>

> [!IMPORTANT]
> There are no game files in this repository, and there will be none. Please don't ask for game files or built files in
> the issues.

## How it is measured

The game already runs on Apple Silicon Macs, through [TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac),
a fork of the PS4 recompiler [PS4Recomp](https://github.com/wie-project/PS4Recomp). This study records calls, frames
and memory on that Mac port, then times them and draws them again on the Switch, before writing any port. The release measured is the
European one, product code `CUSA00556`, update 1.11.

Two scenes of the game are used: the entrance of the university, a calm one, and Boston's quarantine zone with
passers-by, a heavy one.

## Status

The game does not start on the Switch. Three steps were measured:

| Step | Question | Result |
|---|---|---|
| 1. CPU | How fast does the game's code run on the Switch? | Fast enough: 35 ms of game code per frame at the university, 65 ms in Boston, summed over all cores |
| 2. Memory | Does the game fit in the memory a Switch application gets? | Not yet: 1702 to 1920 MiB at the peak, for about 1760 MiB |
| 3. GPU | Can the Switch draw the game's frames in time? | Yes, with lighter rendering: 27 ms at the university, 23 ms in Boston, in 960x540 |

- The aim is 30 frames per second in handheld mode, with the console plugged in to power it over USB. That leaves 33 ms
  per frame for the GPU, and three cores times 33 ms, 100 ms, for the CPU.
- All figures come from a first-model Switch (Erista), overclocked with sys-clk: CPU at 1785 MHz, GPU at 768 MHz.
  sys-clk only allows that GPU clock in handheld mode when the console is plugged in; on battery it stops at 460 MHz.
- **Step 1** replays 1106 calls of the game's own functions, recorded on the Mac port with their inputs and outputs. On
  the Switch, the game's x86-64 code is translated by `x64recomp`, OlympusPort's translator. They cover 73 % of the game's CPU time at the university and 80 % in Boston; the 35 and 65
  ms are estimates for the whole frame. The console gives the same results as the Mac.
- **Step 2** measures the memory the game writes on the Mac port, then shrinks the engine's heaps, the pools it takes
  its memory from: textures, buffers that feed the GPU, loading. About 1760 MiB is what a Switch application keeps for
  the game once rendering has taken its share, after OlympusPort's figures. Counted by 16 KiB page, the peak of a 47-minute session is 1702 MiB and fits. Counted by 2 MiB block, the size in
  which unused memory goes back to the console, it is 1920 MiB, 160 MiB too many.
- **Step 3** replays two frames captured on the Mac port. The lighter rendering freezes cloth, drops ambient occlusion,
  halves the shadows and cuts some end-of-frame effects.
- The CPU also prepares the GPU's commands: 12 ms at the university, 9 in Boston, measured in step 3. With those and 8
  ms of sound, CPU time comes to 55 and 82 ms per frame. That fits under 100 ms only if the work spreads perfectly over the three cores, which real threads won't.

Next steps, each with a condition that stops the work:

4. Start the engine up to the title screen. Stop if it hangs or crashes within 30 minutes.
5. Make one level playable, the university, then Boston. Stop if the university runs under 25 frames per second, or
   Boston under 20.

A port still has to write fibers (`sceFiber`), the compute shaders that write to buffers, which the characters
depend on, half-float conversions (F16C), and the Sony system libraries the game calls.

### The PS3 version

The PS3 version was studied first and set aside. Ports built on [ps3recomp](https://github.com/sp00nznet/ps3recomp) run
well below 30 fps on the Switch's three cores, and most of Naughty Dog's PS3 engine runs on the SPUs.
[docs/faisabilite.md](docs/faisabilite.md) has the figures.

## What is here

Notes and folder names are in French.

| Folder | What it holds |
|---|---|
| `docs/` | One page per step, and the PS3 study |
| `tools/banc-processeur/` | Step 1: records the game's calls on the Mac, translates them and times them on the Switch |
| `tools/mesure-memoire/` | Step 2: a patch for the Mac port that samples the memory the game writes, heap by heap, and the smaller heap sizes tried |
| `tools/rejeu-image/` | Step 3: captures a frame on the Mac and draws it again on the Switch with deko3d |

## Credits

- [OlympusPort](https://github.com/KaueSantosOFC/OlympusPort) by KaueSantosOFC, God of War III Remastered on the
  Switch: its x86-64 translator, `x64recomp`, runs the game's code in step 1, and step 3 compiles its shaders with
  OlympusPort's copy of UAM, deko3d's shader compiler.
- [TLOU-Remastered-Mac](https://github.com/Liawyer/TLOU-Remastered-Mac) by Liawyer, the Mac port the calls, frames and
  memory were recorded on.
- [devkitPro](https://devkitpro.org) for the compiler and libnx, and fincs for
  [deko3d](https://github.com/devkitPro/deko3d).

## License

GPL-2.0-or-later, like OlympusPort and TLOU-Remastered-Mac, whose code the patches in `tools/` change. Not affiliated
with Naughty Dog or Sony Interactive Entertainment.
