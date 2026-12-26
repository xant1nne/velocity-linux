# Velocity Linux — menu, visual effects and Lua

The requested work was to audit and polish the menu, sort existing pages logically, keep China Hat in Misc outside HUD, remove Bucket, keep Classic as default, add styles, improve all original tracers except Lightning, and expand and optimize the Lua API with Neverlose as a reference. The user rejected a separate 3D Effects page.

## Changes from c9f4bb9

- Menu layout and search live in `core/rendering/impl/menu/menu.core.cpp` and `menu.misc.cpp` under `velocity-cs2/project`. Page indices stayed stable. Misc > General holds China Hat and movement trail. Feedback holds tracers. HUD holds crosshair, scope, velocity, watermark and Spotify.
- `external/xdraw/xui/xui.cpp` owns popup edits until the next frame. Scroll bars use fixed space. Input honors child clipping.
- `core/features/misc/impl/hud.cpp` draws Classic, Lotus, Origami and Eclipse. The former Bucket index selects Lotus. `impacts.render.cpp` keeps Lightning and adds Pulse Rings and Prism Ribbon. No new game offsets.
- `core/systems/lua/impl/lua_extensions.hpp` embeds the Lua helpers. Native bindings and scheduler live alongside it. See `docs/LUA_API.md` for the tested example. Full Neverlose compatibility is unverified.

## Verification

A temporary source copy under `/tmp/velocity-ui.DB8XWu` matched the project via `diff -qr velocity-cs2 /tmp/velocity-ui.DB8XWu/velocity-cs2` and `cmp CMakeLists.txt /tmp/velocity-ui.DB8XWu/CMakeLists.txt`. Both returned 0. The following commands ran in that temporary directory and returned 0.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=g++
cmake --build build -j4
bash run.sh && python3 visual.py && bash visual.sh && bash menu.sh && bash bench.sh
HOME="$PWD" XDG_CONFIG_HOME="$PWD/config" ./check
```

The scratch harnesses exclude the game entry point. LuaJIT executed four frames and 12 reloads. Synthetic CPU checks covered 218 effect cases, popup input, 72 Misc layouts with simulated glyph advances, 210 UTF-8 widths and 3 search routes. Two runs of 15-sample Debug medians compared the old Lua sources with the updated bindings. A frame with 2,000 due timers fell from 16.61–16.70 ms to 0.091–0.095 ms. A frame with 50,000 custom event calls fell from 6.05–7.18 ms to 5.35–5.48 ms. These are isolated workloads.

`bin/menu-lua/libvelocity.so` is the verified copy. SHA-256 is `7716f1eb41d709d8aedfa40d33962f29fa5b36d8e791f38b6ba0425d27ad599d`. The original `bin/development/libvelocity.so` is unchanged.

## Live QA

No CS2 build was observed. No Vulkan device, real game fonts, stretched 4:3 scaling, live map effects or game FPS were verified. The next check needs a running test build using the staged library. Record the build ID, compare Misc at native and stretched resolutions, exercise search and nested pickers near screen edges, then check the four hats in third person and seven tracers. Keep the P1 roadmap item open until live QA.


# Combat repair — 2026-12-26

This section describes an earlier checkpoint. Its sampling, coverage and compilation statements do not describe the final delivery. See `docs/REWORK_NOTES.md` for the authoritative source-delivery status.

## Request and status

The user reports broken hide-shots, a missing spinbot, misses across extrapolation, lag compensation, prediction, hitbox scanning/selection, hitchance/spread and missed wallbangs. Earlier they also reported unwanted stops at higher ping. Work is based on repository commit `1b0ca94`, branch `master`. The changes are local and have not been pushed. This is a source repair with isolated verification, not an in-game completion claim.

The user confirmed hide-shots means retaining the anti-aim pose while firing and clarified that misses affect all weapons on the latest CS2 Linux build. A server-side tick-shift exploit was not requested, implemented or claimed. The exact build ID, ping, game binaries and runtime logs have not been supplied. The old audit's build number is not evidence of the user's current build.

## Files and behavior

Paths below are relative to `velocity-cs2/project`.

- `core/settings.hpp`, `core/rendering/impl/menu/menu.ragebot.cpp`, `core/features/combat/antiaim_logic.hpp`: append a spin yaw enum without changing saved existing enum values, expose a 30–1440 degrees/second slider, derive phase from simulation time, keep manual yaw offsets and knife avoidance. Rename the previous unverified pitch-flip mode to opposite yaw; emitted pitch stays within -89 to 89 degrees.
- `core/systems/impl/commands.cpp`, `core/features/combat/combat.hpp`, `core/features/combat/impl/rage.cpp`: pass the current full anti-aim pose to the firing command instead of reading an up-to-250-ms-old indicator yaw. Preserve actual firing history and spread-correction roll; reuse the pose for the ordinary non-firing anti-aim path.
- `core/features/combat/shot_geometry.hpp`, `core/features/combat/impl/shared.cpp`: share finite-segment box/capsule geometry between scanning and hitchance. Use double intermediate calculations for the capsule quadratic, include initial overlap and endpoint hits. Remove arbitrary capsule shrinking and the unconditional 100% low-spread shortcut. Hitchance uses the weapon range and still intersects a zero-spread ray with the hitbox. Native spread generation and its resolver remain unchanged.
- `core/features/combat/impl/rage.cpp`: retain multipoints after a center trace; evaluate all gathered hit points instead of stopping after the first viable point among eight; calculate hitchance against the first intersected hitbox, and prefer passing observed records over extrapolated estimates. Refresh accuracy/spread at firing and recheck hitchance on ground as well as in air. Reuse the shared backtrack writer instead of erasing fractional render time and setting interpolation endpoints to -1.
- `core/features/combat/network_timing.hpp`, `core/features/combat/history_timing.hpp`, `core/features/combat/impl/shared.cpp`, `core/features/combat/impl/extrapolation.cpp`: record the local time at which a simulation timestamp was first observed and preserve it on repeated snapshots. Extrapolate actual locally stalled updates rather than the entire network age; do not add RTT again after a discontinuity. A stall of up to one tick is ignored; an update beyond the configured representable horizon or marked as a discontinuity is not extrapolated.
- `core/systems/convars.hpp`, `core/systems/impl/convars.cpp`, `core/features/combat/history_timing.hpp`: resolve `sv_maxunlag` through the existing convar reader instead of asserting a fixed 200-ms server window. If the value is unavailable, the historical window stays conservatively at one tick. The existing RTT/2 approximation is still an approximation, not a measured server clock.
- `core/features/combat/impl/rage.cpp`: reset per-command stop/fire outputs before early exits, and request ordinary autostop only when the predicted stopped shot reaches the configured hitchance.
- `core/features/combat/impl/shared.cpp`: allow the native live-pose penetration trace to evaluate an obstruction before generic all-solid/3000-unit rejections. Preserve optional native tracing for callers that permit the older fallback. Use the actual aimed point as the native ray endpoint and reject non-finite scaled minimum damage.
- `core/features/combat/impl/rage.cpp`: account for wall spread during selection, so alternative points can compete before the final fire gate. Extend the existing final wall spread check beyond the Scout to other guns. Wall probability uses the existing 16 stratified samples; this is a coarse estimate, not exact server probability.

No game offsets, vtable slots, structure layouts or function signatures were invented or updated. Runtime compatibility of the existing resolvers remains unverified.

## Verification from this session

The host has GCC 14.2.0. Temporary, real upstream headers were used for compilation only:

- SDL: `61f7bf4e344051d45f7ab6440f5434e931d835ca` under `/tmp/velocity-combat-checks/SDL`.
- LZ4: `e78280db449312d8ad0d81ac9609a35d3146dfc1` under `/tmp/velocity-combat-checks/lz4`.
- CMake 4.5.1 was installed into `/tmp/velocity-combat-checks/tools`; no system packages were installed.

Full configure command:

```sh
/tmp/velocity-combat-checks/tools/cmake/data/bin/cmake -S . -B /tmp/velocity-combat-checks/build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=g++
```

Exit 1: required `sdl3` pkg-config package is missing. The earlier pkg-config inventory also found no development packages for freetype2, vulkan, liblz4, dbus-1 or luajit. No full library was linked or delivered.

Object compilation harness:

```sh
python3 /tmp/velocity-combat-checks/compile.py
```

Exit 0: all six changed translation units compiled separately in both `VELOCITY_DEVELOPMENT=1` and `NDEBUG` modes with GCC. The harness records each exact compiler command and exit code in `/tmp/velocity-combat-checks/compile.log`. These are object checks at `-O0`, not a Release optimization or linker check. Final edits were rechecked with `python3 /tmp/velocity-combat-checks/recompile.py`, `python3 /tmp/velocity-combat-checks/recompile-shared.py` and `python3 /tmp/velocity-combat-checks/recompile-rage.py`. Each harness recorded exit 0 for both preprocessor modes; logs use the matching `.log` basenames. The final rage recheck includes the standalone hide-shot fallback when ordinary anti-aim is disabled. `git diff --check` also exited 0.

Isolated executable checks:

```sh
g++ -std=c++23 -O2 -Wall -Wextra -Werror -Ivelocity-cs2/project /tmp/velocity-combat-checks/check.cpp velocity-cs2/project/utilities/math/math.cpp -o /tmp/velocity-combat-checks/check
/tmp/velocity-combat-checks/check
```

Both commands exited 0. The executable compares 9,989 capsule cases against an independent long-double distance minimization reference (11 generated cases near the comparison boundary are skipped). It also checks grazing/end/overlap/degenerate/invalid segments, boxes, spin phase/replay, manual and knife precedence, hide-shot pitch/roll preservation, movement correction, received-update timing, history windows, stop eligibility and wall-sample thresholds.

```sh
g++ -std=c++23 -O2 -Ivelocity-cs2/project /tmp/velocity-combat-checks/baseline.cpp velocity-cs2/project/utilities/math/math.cpp -o /tmp/velocity-combat-checks/baseline
/tmp/velocity-combat-checks/baseline
```

Both commands exited 0. The original capsule function was extracted from `HEAD` for comparison: a ray from `(0,0,0)` with delta `(8192,0,0)` against endpoints `(8100,3.0001,-2)` and `(8100,3.0001,2)`, radius 3, falsely reports a hit in the original and correctly misses in the patch. This proves a numerical fault in isolation, not the cause of every reported in-game miss.

```sh
g++ -std=c++23 -O1 -g -fsanitize=address,undefined -fno-omit-frame-pointer -Wall -Wextra -Werror -Ivelocity-cs2/project /tmp/velocity-combat-checks/check.cpp velocity-cs2/project/utilities/math/math.cpp -o /tmp/velocity-combat-checks/check-sanitized
ASAN_OPTIONS=detect_leaks=0 /tmp/velocity-combat-checks/check-sanitized
```

Both commands exited 0. The first sanitizer execution with default leak checking exited 1 because LeakSanitizer cannot run under this runner's ptrace setup; address/undefined checks passed with leak detection disabled. Scratch checks were deliberately kept out of the project test tree. Their files are temporary.

## Remaining runtime validation

Not verified in-game. No claim is made that server observers hide the shot, that misses are eliminated, or that the native spread/bullet bindings match a current CS2 build. Historical/predicted wallbangs remain gated because the native collision trace operates on the live pose; removing the gate without a verified collision rewind would fabricate confidence. The shared backtrack writer also needs verification against the actual server's interpolation semantics.

Scanning more points and performing wall spread checks at selection increases work; live frame/command timing must be measured. Full prediction, shotgun pellet aggregation and native resolver correctness were not established by the pure geometry tests. The shortest next check is to build the shared library on a host with the required development dependencies, record the CS2 build ID and server settings, then compare fixed-map shots with force-shot disabled at low ping and the reported problematic ping. Include weapon/scoping state, shot logs and matching `weapon_fire`/`bullet_impact`/`player_hurt` events, and compare hide-shots from a remote observer/demo. Test direct, thin-wall, multi-surface and corner shots separately.
