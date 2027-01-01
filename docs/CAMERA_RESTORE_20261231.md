# Camera lock: native restore ownership — 2026-12-31

> Superseded: the user tested this delivery and reported the camera still locked, now facing down. The commands.cpp experiment described below was reverted to the preceding scan-recovery implementation. The fixture assumed a native physical-camera update that was not verified in the actual engine. See [SDL_MOUSE_CAPTURE_20261231.md](SDL_MOUSE_CAPTURE_20261231.md) for the replacement and current verification limits.

## Report and evidence

The user reports that the camera is locked continuously, without a known relation to targets, firing, strafe or anti-aim. This follow-up changes the camera restoration path in `velocity-cs2/project/core/systems/impl/commands.cpp`.

The installed `libclient.so` has Build ID `a14cb5ccafed788555392ab057e10d798adc3c2c`. The journal's existing runtime discovery reports CCSGOInput's table at ELF image VA `0x44e9f88`, restore slot 9, fallback angle offset `0x688`, and active-record angle offset `0x430`. Reading the table from that ELF resolves slot 9 to image VA `0x1af8a50`. Its normal path calls `0x18db770`, which refreshes the fallback vector at `0x688`/`0x690` from the engine controller state. The subsequent record-maintenance path changes timestamps rather than the angle triplet. These are static image addresses/field offsets for the identified build, not live VAs or newly hardcoded runtime bindings.

Static evidence is saved under `/tmp/velocity-camera-20261231-eopzjojr/{native-restore.asm,native-camera-update.asm,input-journal.log}`. The journal also records menu opening and closing with `relative_before=0`; that alone does not prove an SDL capture fault.

The old hook captured angles before calling native restore. When `preserve_input_angles` was set, it could then write that earlier angle back after native restoration. With no active input record, the verified setter writes directly into the fallback camera vector. Repeated preservation can therefore discard each new mouse update, even without firing a shot.

## Change

The wrapper now releases its one-frame silent snapshot for primary slot zero before forwarding to native restore, and performs no post-restore angle write. The native callback remains responsible for the camera. The obsolete write-only preservation flag, owner/timer fields and assignments were removed. Clearing local state before the callback preserves a fresh silent request created by reentrant processing during that callback.

Other slots are forwarded without clearing primary-slot state. An absent original callback is not called; local primary-slot holds are still released. The wrapper does not touch command-history/active-record shot angles. The actual game binding remains the existing runtime-discovered callback; no new offsets, signatures, guessed setters or game settings were introduced.

## Build and isolated checks

Scratch: `/tmp/velocity-camera-20261231-eopzjojr`. `extract-camera.py` copies the exact before/after restore hook bodies into a bounded fixture using the real input-angle helper and project math. The native callback and input storage are synthetic; the callback models the observed normal-path fallback refresh. Legacy fields remain only in the fixture so it can compile the old hook. These checks do not execute the native game callback or generate real mouse input.

- Previous hook: the 360-frame mouse-motion replay fails its expected-angle assertion, SIGABRT / Python returncode -6.
- Final hook: `camera-after all` exits 0 with AddressSanitizer and UndefinedBehaviorSanitizer. The 360-frame replay follows the expected 90-degree yaw change with zero extra setter calls. Another 10,000 combinations cover active record counts, silent snapshots and camera angles; record angle triplets remain unchanged. Secondary slot, missing callback, reentrant request and unbound-command cases pass.
- Fixture flags: `clang++ -std=c++23 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -ffunction-sections -fdata-sections -Ivelocity-cs2/project`, project `utilities/math/math.cpp`, and `-Wl,--gc-sections`. Runs use `ASAN_OPTIONS=detect_leaks=0`.

The earlier follow-up's temporary build mirror was no longer present. A fresh source mirror was created and configured successfully:

```sh
cmake -S /tmp/velocity-camera-20261231-eopzjojr/work \
  -B /tmp/velocity-camera-20261231-eopzjojr/build \
  -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DCMAKE_BUILD_RPATH=/home/nexz0r/Projects/velocity-linux/bin/release
cmake --build /tmp/velocity-camera-20261231-eopzjojr/build -j8
```

Configure, full build and final incremental build exit 0 with Clang 23.1.5. `configure.log`, `build.log`, and `final-build.log` are in the scratch directory. Full-build warnings from existing unrelated UI/render code remain; the new write-only camera-state warnings were removed with that obsolete state, and the final incremental build has no warnings/errors. Source mirror comparison and `git diff --check` pass. ELF TLS remains 0x52c bytes.

## Delivered artifact and runtime boundary

The final artifact is staged in `bin/camera-restore-20261231-725zbqdc` and atomically published to `bin/release/libvelocity.so`. The previous library (`c18948d8...`) and LuaJIT are backed up in that directory. Final release and launcher-symlink SHA-256:

`3d0e98717a1801d9becbbfe630884e4cdabd1e16ec9769634f5e23c4c4641669`

RUNPATH is `$ORIGIN:/home/nexz0r/Projects/velocity-linux/bin/release`; bundled LuaJIT SHA-256 remains `06637f4dbe1c7a4dec13eea1682f4b490fd399dcea4d1ad2b17a7abc5ae170f0`. Final staged and launcher-symlink Sniper `/usr/bin/true` preload probes exit 0. Loader tracing confirms initialization of the delivered library and bundled LuaJIT. Task-created runtime caches were removed.

CS2 was not restarted, reloaded or tested after publication. A running process keeps its previously mapped library. The next verification requires restarting through the launcher and moving the mouse with no targets, then with strafe/anti-aim and during firing. The isolated replay proves the fixed hook no longer overwrites native camera updates; live camera recovery and silent-shot rendering behavior remain unverified.
