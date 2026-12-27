# Supplied rage.cpp adaptation — 2026-12-27

Base: `cc3c30ff5ea59ed50153f40379339a887ccb74d6`. User request: inspect and integrate `/home/nexz0r/Downloads/AyuGram Desktop/rage.cpp` after reports of severe ragebot misses, suspected shoot-position/prediction/extrapolation/multipoint faults.

Reference file: 4,035 lines, SHA-256 `58a6c9e058ff17542369f9bbf04e37f1fc1d8d6b1a65a07b3a959b3fdc8d1781`. Its game build and runtime behavior are unknown. Comments describing its logs or server behavior are reference claims, not observations in this session.

## Integrated behavior

- `core/features/combat/impl/rage.cpp`: adapt the donor's observed-record preference (reference lines 533–545). Generate extrapolated candidates only when no selected observation is inside the existing time window. Linux deliberately keeps a live `current_pose` outside that window; checking only `records.empty()` would largely disable extrapolation. Keep that live collision candidate, existing extrapolation settings/horizon, validation and ranking. This policy does not recover a native prediction simulator or prove that a predicted position matches the server.
- `core/features/combat/multipoints.hpp`: extract the existing pure geometry and adapt the donor's coverage (reference lines 3433–3595): nine extra head points including all four diagonals and a near face, four vertical/lateral body points, five upper-chest points. The center is still scanned separately. Preserve the Linux scale cap, dynamic lateral-coefficient calculation, and scaled limb points. The donor uses `+shoot_dir` for the point it calls near-facing; its intersection starts on that side, so this adaptation uses `-shoot_dir`. Synthetic containment and direction checks establish this geometry, not actual game hitbox mapping.
- Autoscope in `rage.cpp`: associate the synthetic attack2 press with the last available input-history entry and retry after eight tick intervals, following the donor's intent (reference lines 3082–3143). Retain the existing command serializer's synthetic release tracking and CRC/checkpoint path; do not duplicate attack edges or import the donor's scroll-bit behavior. Autoscope still blocks firearm emission until scoped. Runtime acceptance of these inputs remains unverified.

No new game offsets, signatures, vtable indices, native ABI declarations or build claims were introduced. Existing hitbox index meanings remain the project's inherited adapter, not newly verified game data.

## Dependencies that prevent replacing the whole donor file

The donor requires `systems::g_prediction.simulate/pre`, its own entity/schema/command/protobuf interfaces, an undefined `g_shared.res().on_shot_target_hitbox(...)` service, scripting overrides, miss-memory state, extra settings and `g_exploits`. Linux `systems::prediction` currently exposes state capture and movement hulls, not the donor's native simulation API. No implementation of those missing dependencies accompanied the supplied file. The `res()` accessor name does not establish an anti-aim resolver or its purpose; no such subsystem was inferred or added.

The donor's `get_interpolated_shoot_position` implementation is not supplied. The same-named Linux helper selects the existing history candidate or live eye; calling it does not recreate donor interpolation. Shoot-origin correctness and the current native seed/punch bindings therefore remain unresolved.

The donor also contains an unconditional lethal-extrapolation probability bypass, a fixed top-eight candidate reduction and different history stamping. Those were not imported: the current Linux model preserves configured probability gates, alternative points and its existing backtrack writer. Neither donor comments nor source similarity verify server clock/interpolation semantics. Existing historical wallbang gates remain active.

## Verification

Scratch workspace: `/tmp/velocity-rage-port-bmh3f27b`. The source copy isolates build output from existing project libraries. All 401 source/build-input files were byte-compared after the final build: identical.

Pure check source: `check.cpp` in that workspace. It calls the actual new helper and the existing record selector, linked with project `utilities/math/math.cpp`. It checks 38,000 rotated capsule/box cases and 100,000 points using independent local-space containment, near-face direction, disabled/dynamic scales, invalid numeric/bounds inputs and 300 existing record selections.

```sh
g++ -std=c++23 -O2 -Wall -Wextra -Werror -Ivelocity-cs2/project /tmp/velocity-rage-port-bmh3f27b/check.cpp velocity-cs2/project/utilities/math/math.cpp -o /tmp/velocity-rage-port-bmh3f27b/check
/tmp/velocity-rage-port-bmh3f27b/check
g++ -std=c++23 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror -Ivelocity-cs2/project /tmp/velocity-rage-port-bmh3f27b/check.cpp velocity-cs2/project/utilities/math/math.cpp -o /tmp/velocity-rage-port-bmh3f27b/check-sanitized
ASAN_OPTIONS=detect_leaks=0 /tmp/velocity-rage-port-bmh3f27b/check-sanitized
```

All four commands exited 0 after the scratch fixture stopped calling the project's pre-existing constexpr quaternion constructor declared only in a header and defined in a separate translation unit. No quaternion implementation was changed. Leak detection was disabled; no leak-check result is claimed.

Initial CMake configuration with Ninja failed because Ninja is absent. Unix Makefiles configuration succeeded with the installed pkg-config dependencies: SDL3 3.4.22, FreeType 26.7.20 (pkg-config module version), Vulkan 1.4.363, LZ4 1.11.1, D-Bus 1.16.4, LuaJIT 2.1.1795877850.

No game was launched or observed. No claim is made that these source adaptations fix the reported misses. Added multipoints increase scan work; live command time needs measurement. Next runtime verification: record the exact CS2 build ID, loaded library hash and settings, then compare direct shots with force-shot disabled against a stationary target, movement/duck transitions and moving targets. Match command diagnostics to bullet impacts and hurt events before attributing a miss to spread, origin or lag compensation.

## Full build result

Compiler: GCC 16.2.1. Commands:

```sh
cmake -S /tmp/velocity-rage-port-bmh3f27b -B /tmp/velocity-rage-port-bmh3f27b/build-make -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=g++
cmake --build /tmp/velocity-rage-port-bmh3f27b/build-make -j3
```

Configuration succeeded. The full build and the subsequent incremental rebuild of the final `rage.cpp` both exited 0, including shared-library linking. Logs: `configure.log`, `build.log`, `final-build.log`; build exit codes are saved in `build.exit` and `final-build.exit` in the scratch workspace. Neither build log contained `warning:` or `error:` diagnostics.

Artifacts are staged in `bin/rage-port-20261227/`, with bundled LuaJIT and `SHA256SUMS`. Existing `bin/development` and `bin/release` libraries were not overwritten. This is a Debug build; Release optimization and in-game execution were not checked.

Library SHA-256: `e5632810088b835f92c4c0d5b02e920b2d53243f62daf3bb359c6f5f1ad306ed`.

A subsequent combat audit reuses the scratch source/build directory above. Its current contents no longer represent this earlier checkpoint; identify this earlier artifact by its staged path and SHA-256. See `COMBAT_AUDIT.md` for the later tree and verification.
