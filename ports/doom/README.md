# DOOM

This directory holds the DOOM engine and its Project Horizon port. It is built
as the separate user program `/bin/doom` and is not linked into the kernel.

- `engine/`: from [doomgeneric](https://github.com/ozkl/doomgeneric), commit
  `e257a09527062bfb986b6e5e0780839b6cbd5b71`
- `doom.c`, `libc.c`, `include/`: window, input, file, and C library layer
- `data/`: [Freedoom](https://freedoom.github.io/) 0.13.0 Phase 1, downloaded by
  `make doom-data` and not kept in Git

Everything here except the Freedoom data is licensed under the GNU GPL 2.0 or
later (`LICENSE`). Freedoom uses a BSD license; its `COPYING.txt` and credits are
placed on the ISO in `/usr/share/doom`.

## Changes to the engine (25 December 2026)

- Removed the backends for other platforms, and the Zenity error box.
- Replaced floating point with integers in `i_video`, `v_video`, `m_config`, and
  `g_game`, because programs run without FPU access.
- `I_Quit` ends the program, and the default heap is 24 MiB.

## Controls

Arrow keys move and turn, `A` and `D` step sideways, `Ctrl` fires, `Space` opens
doors, `Shift` runs, `1` to `7` select a weapon, and `Esc` opens the menu. Saved
games are kept in `~/.doom`. There is no sound or mouse control.
