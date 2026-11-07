# Retro Recompilation Frontend

A reusable menu / display / input / audio / save-state frontend for native recompilation projects, with DoDonPachi
(Cave, 1997) as the first adapter. Original artwork and UI design (inspired by the polish of commercial retro
re-releases, not copying any proprietary asset or layout). Not an emulator: the frontend wraps a runtime through the
adapter interface in `frontend/fe_adapter.h`.

## Using it
```
retro-frontend [path/to/ddonpach.zip] [--game ID] [--size WxH] [--fullscreen] [--start]
```
* With no path the frontend scans the current folder, the program folder and `~/Downloads` (and remembers your choice).
  ROM sets are recognised by their **contents** (file names and sizes from the profile), not by the zip's name.
* Esc / controller **Guide** (or **Back+Start**) opens the in-game menu. F5 / F7 quick save / load, F11 fullscreen, F12 screenshot.
* Default keys: arrows / WASD move, Z shot, X bomb, C button 3, Enter / 1 start, 5 coin. Everything is remappable in
  Controller Settings. Player 2 = second gamepad. Steam Deck: fullscreen is automatic under Steam.
* Settings, bindings, saves and screenshots live in `~/.config/retro-frontend` and `~/.local/share/retro-frontend`
  (`%APPDATA%\retro-frontend` on Windows). `RETRO_FE_HOME` overrides both.

## Feature status
| Feature | Status |
|---|---|
| Main menu, in-game menu, settings pages, mouse / keyboard / gamepad navigation | implemented, tested with screenshots |
| ROM picker (auto-detect, file browser, content validation) | implemented, tested |
| Controller remapping (keys, pad buttons, presets, dead zone, menu button, hot-plug) | implemented; remap + persistence tested with injected events; **hot-plug not tested (no device)** |
| Display: aspect modes, integer scaling, filters, gamma / brightness, wallpaper, bezel, CRT (scanlines, curvature, mask, vignette, phosphor) | implemented; CRT checked visually on the real game |
| Audio: volume, mute, device choice, latency / buffer | implemented; volume / device UI not verified on real hardware |
| Gadgets: FPS, frame time, input display, playtime, positioning + sizing | implemented, checked visually |
| Game-data gadgets (score, lives, ...) | **API exists; DoDonPachi provides none** (no validated memory source) |
| Save states | implemented as **replay states** (see below); deterministic on DoDonPachi, tested |
| Autosave / Continue | implemented, tested |
| Screenshots | implemented |
| Gameplay recording, rewind | **not implemented** |
| Gameplay preview behind the menu, Vulkan / OpenGL back-ends | **not implemented** |
| Windows | cross-compiled with MinGW; only run under Wine |
| Steam Deck hardware | **not tested** |

## Save states
A recompiled program keeps its position on the C call stack, so a memory snapshot is not possible. A state is stored as
*NVRAM at power-on + the input log + a state hash*. Loading restarts the runtime and replays the inputs without
video / audio / pacing (about 80x real time on the test machine), then verifies the hash. Only deterministic adapters
(`FE_CAP_REPLAY_STATE`) offer states.

## Source upload scope

This source upload excludes ROMs, BIOS files, CMake files, and the ROM-derived
`adapters/ddp/game.c` translation. Generate the game translation locally from your
own legally obtained ROM using the appropriate adapter toolchain. The root
repository translator targets a different runtime interface; its output is not a
drop-in replacement for this adapter. The original build instructions below are
retained for reference and require local build configuration and generated code.
This upload has not been compiled or gameplay-tested.

## Building
Linux: `cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build` (needs SDL2 and zlib dev packages;
the generated `game.c` takes ~2 minutes). Or `make -f Makefile.test fe_ddp`.
Windows (MinGW cross build): see `docs/BUILD_WINDOWS.md`.
AppImage: `docs/PACKAGING.md`.

## Writing an adapter
Implement `FeAdapter` (`fe_adapter.h`): `start()` runs the game and calls `host->frame_end()` once per frame at a safe point,
pulls input with `host->get_input()`, pushes audio with `host->audio_push()` and returns when `frame_end` says STOP.
Declare only the capabilities you truly have. Add a JSON profile (see `assets/profiles/ddonpach.json`): title, platform, theme,
display preferences, requested features, control list and the ROM file list. `adapters/demo_adapter.c` is a complete
example built as a shared library.
