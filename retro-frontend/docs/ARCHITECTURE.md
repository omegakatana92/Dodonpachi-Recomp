# Retro Recompilation Frontend - architecture

## Findings from inspecting the existing DoDonPachi recompilation (the first game)
* Language/build: C11; generated `game.c` (68000 -> C) + hand written hardware layer (`hw/*.c`); built with gcc.
* Window/render/input/audio: SDL2 (software `fb[320*240]` ARGB uploaded to an SDL texture; keyboard + SDL_GameController; SDL audio callback + ring buffer).
* Game loop: the recompiled code never returns; control comes back to the host at a *frame boundary* (one per 278016 CPU cycles) inside deeply nested C calls.
  That boundary is the only safe place to pause, draw a menu, stop or snapshot.
* Saves: only the 93C46 EEPROM (high scores) -> `<rom>.nv`.
* No existing menu / configuration system.

## Integration plan
The frontend owns: window, renderer, input devices, audio device, config, menus, overlays.
The game runtime is an *adapter* (`fe_adapter.h`, plain C ABI) that:
* `start()` runs the game (blocking) and calls `host->frame_end()` once per emulated frame at a safe point;
* pulls input with `host->get_input()`, pushes audio with `host->audio_push()`, paces with `host->pace()`;
* declares capabilities (`FE_CAP_*`), which are intersected with what the JSON profile *requests*; unsupported UI is hidden;
* may expose *validated* gadget values (never guessed addresses).
Adapters can be linked in (DoDonPachi) or loaded as shared libraries (`dlopen`/`LoadLibrary`, symbol `fe_adapter_entry`).

```
 main -> FrontendManager --+-- ConfigManager (JSON: frontend.json, per-game, profiles, themes)
                           +-- ThemeManager   (JSON themes, procedural art)
                           +-- Ui (menus, pages, picker, quick menu, transitions)
                           +-- InputManager   (keyboard, SDL_GameController, hotplug, bindings, presets)
                           +-- Display        (scaling, filters, CRT, gamma, wallpaper, bezel)
                           +-- AudioManager   (device, volume, mute, ring buffer, audio-clock pacing)
                           +-- GadgetManager  (built-in + adapter-supplied gadgets)
                           +-- StateManager   (replay save states, autosave)
                           +-- Adapter  <== game runtime
```

## Save states (honest design note)
A statically recompiled game keeps its live position on the C call stack, so there is no safe memory snapshot.
Where the adapter is deterministic (`FE_CAP_REPLAY_STATE`) a state is stored as *initial NVRAM + recorded input log + state hash*;
loading restarts the runtime and fast-forwards (no video/audio/pacing) to the saved frame, then verifies the hash.
Adapters without determinism simply do not get save states. Rewind is not offered.
