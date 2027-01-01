# SDL mouse capture and camera-lock follow-up — 2026-12-31

The user reports the preceding camera delivery still locks the view, now facing down, and disabling anti-aim makes no difference. The preceding commands.cpp camera-restoration experiment is reverted. This is a source-level SDL input repair; live camera recovery is not yet verified.

## Evidence and change

The previous SDL path conflated the game's requested relative-mouse mode with the mode observed after GUI capture. Its event watch could publish capture before the renderer opened the menu. A game request for relative mode true was intercepted while captured; the renderer subsequently overwrote the saved request with the actual false mode. Closing the menu restored false. An actual-function fixture reproduces this ordering. The latest journal's menu relative_before=0 is consistent with this failure, but does not prove it was the only cause of the live lock/downward view.

Installed SDL3 3.4.22 headers require the window-relative mouse and related window operations on SDL's main thread. The old renderer changed mouse/cursor/text state directly. Installed game libSDL3.so.0 exports SDL_IsMainThread, SDL_GetWindowRelativeMouseMode and SDL_SetWindowRelativeMouseMode (verified using nm -D). Installed libclient.so Build ID remains a14cb5ccafed788555392ab057e10d798adc3c2c. No new game offsets or signatures were added.

Production files under velocity-cs2/project:

- core/hooks/impl/vulkan.cpp: keep per-window game requests separately from capture snapshots; schedule GUI mouse/cursor/text synchronization through main-thread polling; preserve queued-toggle capture ownership; remove the extra event-filter capture latch; handle failed mode changes by retrying, and discard destroyed-window ownership. Diagnostic lines record game requests and menu capture/release.
- core/systems/impl/commands.cpp: restore the scan-recovery implementation from before the unsuccessful camera experiment, including its prior snapshot handling. Other scan/movement changes are retained.
- core/features/misc/impl/camera.cpp: add rate-limited native/input/recoil angle diagnostics around the existing recoil-removal path; its angle calculation is unchanged.

## Build and isolated verification

Scratch: /tmp/velocity-camera-owner-20261231-lt7e6jk5. The valid source mirror/build are /tmp/velocity-camera-20261231-eopzjojr/work and /tmp/velocity-camera-20261231-eopzjojr/build. Compiler: Clang 23.1.5, C++23, MinSizeRel.

Exact native command: `cmake --build /tmp/velocity-camera-20261231-eopzjojr/build -j8`, exit 0. Final incremental log: final-build.log; repeated unchanged verification: verification-build.log. Source mirror comparison and git diff --check passed.

extract-sdl.py extracts production set_visible, filter_game_event, SDL_SetWindowRelativeMouseMode and the new synchronization function into an SDL-declaration fixture. SDL backend functions and main/render phase scheduling are synthetic; this is a logical interleaving check, not native SDL execution or multithreaded stress.

Fixture compile: `clang++ -std=c++23 -O1 -g -DAFTER -fsanitize=address,undefined -fno-omit-frame-pointer /tmp/velocity-camera-owner-20261231-lt7e6jk5/sdl-after.cpp -o /tmp/velocity-camera-owner-20261231-lt7e6jk5/sdl-after`, exit 0. Before source uses sdl-before.cpp without -DAFTER.

Old fixture modes race and affinity both abort (SIGABRT, Python returncode -6): relative=true is lost and SDL mode changes occur in the simulated renderer phase. `ASAN_OPTIONS=detect_leaks=0 /tmp/velocity-camera-owner-20261231-lt7e6jk5/sdl-after all`, exit 0. Results: opening race restores true; render/main handoff reports two mode changes with zero wrong-thread calls; 16 state combinations plus queued toggles, unrelated windows, canonical filtering, failed-mode retry and destroyed-window cases pass. Final output is in sdl-after-results.log and verification-fixture.log.

## Delivery and limits

Artifact: bin/input-capture-20261231-wdgd8n11; atomically delivered bin/release/libvelocity.so. Previous library/LuaJIT are backed up in the artifact directory. Release and existing launcher-link SHA-256: 788b21fce4ae747b91840f7a2b73a3d839b10c6c64aee2c94a6a8c8bcfad0a85. LuaJIT SHA-256: 06637f4dbe1c7a4dec13eea1682f4b490fd399dcea4d1ad2b17a7abc5ae170f0. RUNPATH: $ORIGIN:/home/nexz0r/Projects/velocity-linux/bin/release. TLS MemSiz: 0x52c.

Staged and actual launcher-link preloads into /usr/bin/true inside Sniper exited 0, including the final repeated probes recorded in verification.json. Loader traces confirm initialization of the exact module path and bundled LuaJIT. Probe command form: `PRESSURE_VESSEL_VARIABLE_DIR=<task-cache> <SteamLinuxRuntime_sniper>/_v2-entry-point --verb=run -- /usr/bin/env LD_PRELOAD=<library> LD_DEBUG=libs /usr/bin/true`. Task caches were created inside project build/ and removed. One repeat initially passed --verb=run to the legacy run wrapper, which rejected the option; corrected to _v2-entry-point and both probes passed. These are loader checks, not renderer/game tests.

CS2 was not restarted/reloaded or modified in memory. No claim that the live camera or silent-shot behavior is fixed. Next verification: restart through the existing launcher, move the mouse before and after one menu open/close. Compare `game mouse request ... relative=1` with `menu mouse released ... relative=1`; if input is restored but pitch still sticks, correlate `[camera] recoil_view native=... input=... correction=...` rather than assuming SDL is the only cause. No new commit or push.
