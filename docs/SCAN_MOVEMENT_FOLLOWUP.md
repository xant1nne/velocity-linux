# Scan, firing inputs and movement — 2026-12-31

The user reported an autowall regression and continued misses after this delivery. The deferred-LoS/center-first scan change and unrefreshed firing inputs described below were subsequently reversed. See [AUTOWALL_REGRESSION_20261231.md](AUTOWALL_REGRESSION_20261231.md) for the pipeline reproducer, current repair and replacement artifact. The checks below describe the earlier delivery and did not establish in-game correctness.

## Request and evidence

Improve poor autowall scanning, prediction-error misses, intermittent long scans/bhop interruption, and missing ramp sliding. Baseline is `f66d8f76f82f404370f332194d591dacd7ba14d4` (`stable v 1.0`). No new offsets, signatures, native prototypes or convars were introduced.

The saved input log is `/tmp/velocity-improve-20261231-bwumt9fd/baseline-velocity-debug.log`. It contains three throttled slow-scan reports: 4328, 5800 and 7441 microseconds, one `prediction error` miss, four `unknown` misses and two spread-input mismatch reports. This is not a complete frame-time distribution. The loaded game artifact for that session was not established. The release on disk at the start hashed to `7e3fc905acec52863a67b2de2e3b160ce57ea4e62d625f9c8efacb98181a9486`, different from the last hash recorded in HANDOFF.md.

The installed `game/csgo/bin/linuxsteamrt64/libclient.so` still has Build ID `a14cb5ccafed788555392ab057e10d798adc3c2c`. Static inspection of its shot path at ELF virtual address `0x147b011` confirms an inaccuracy getter call with null optional output pointers. This is an image address relative to ELF load bias, not a runtime VA or a new binding.

## Changes

- `combat/impl/rage.cpp`: point generation does geometry/damage bounds without tracing every multipoint. Ranking traces at most 24 candidate center rays and evaluates at most 12 geometric distributions, with the existing cooperative deadlines. Centers precede edge points. Geometry alone no longer suppresses all wall candidates after four passing direct candidates or a presumed lethal direct candidate. World checks still determine whether a candidate can fire.
- `combat/impl/shared.cpp`: removed the material-penetration cutoff before the authoritative native bullet processor. A low generic material coefficient does not establish native rejection, particularly with material overrides. Native hit/no-hit/unavailable handling and the historical-wall gate are preserved; the older non-native fallback policy is unchanged.
- `combat/shot_evaluation.hpp`, `combat/impl/rage.cpp`: the normal firing search accepts the first world-validated candidate in geometric priority order. Gate-only evaluation can stop once the required integer success count is proven. Partial results are conservative bounds, not full-distribution ranks. This deliberately favors decision latency over finding the globally highest-damage passing candidate. Final emitted-ray validation and a refreshed final hitchance gate remain.
- `combat/impl/rage.cpp`: scan/final firing inputs read native inaccuracy without invoking `UpdateAccuracyPenalty` ahead of the attack sample. Explicit stop-position forecasts retain their existing prediction path. The ray log records both scan and final inaccuracy. This is not a complete native future-subtick simulation, so it does not prove that all prediction-error misses are fixed.
- `movement/impl/bunnyhop.cpp`, `systems/impl/commands.cpp`: the remaining jump penalty is enforced even when the previous synthetic jump was already released. The last press survives commands without a new press, and elapsed command intervals continue to consume its cooldown. Older replays cannot overwrite newer press bookkeeping. Press bookkeeping is published after CRC/size processing, rather than before it. A throttled `bhop_plan` log exposes proposed timing, held state, ground flag and remaining penalty.
- `movement/impl/bunnyhop.cpp`: future surf probes retain their detected fraction rather than becoming time-zero contacts. Tick-end surf contacts are not pulled back to `63/64`.
- `movement/impl/airstrafe.cpp`: all three modes split at the contact fraction and activate the ramp at interval start. Analog and subtick-angle modes apply the same projected gravity used for ramp scoring. Subtick-angle steering retains its terminal lateral input on a ramp. Coordinates are the existing Source world coordinates, Z up; movement time is seconds and command fractions, yaw is degrees.
- `systems/impl/commands.cpp`: free-flight chained velocity is discarded when a contact is detected and is not carried forward from contact plans. This avoids feeding a free-fall vertical forecast through a ramp/landing contact.

The relevant source paths above are relative to `velocity-cs2/project/core`. Existing user configuration, gameplay offsets, historical-wall restrictions and feature switches remain in place.

`scan_perf` counters count preliminary ranking lines, geometry distributions, world distributions and rejected pilot probes. `world` is not the number of individual spread rays or native calls.

## Build and isolated checks

Scratch root: `/tmp/velocity-improve-20261231-bwumt9fd`. Scratch checks are not permanent repository tests.

```sh
cmake -S /tmp/velocity-improve-20261231-bwumt9fd/work \
  -B /tmp/velocity-improve-20261231-bwumt9fd/build \
  -G 'Unix Makefiles' -DCMAKE_BUILD_TYPE=MinSizeRel \
  -DCMAKE_CXX_COMPILER=/usr/bin/clang++ \
  -DCMAKE_BUILD_RPATH=/home/nexz0r/Projects/velocity-linux/bin/release
cmake --build /tmp/velocity-improve-20261231-bwumt9fd/build -j8
```

Configure, full build and final incremental build exited 0 with Clang 23.1.5. Logs are `build.log` and `final-build.log` in the scratch root. `diff -qr velocity-cs2 /tmp/velocity-improve-20261231-bwumt9fd/work/velocity-cs2` and the CMakeLists comparison exited 0. The full build reported five existing warnings outside these edits: three float-to-int conversions in impacts, an unused menu function, and a dangling temporary/string-view warning in `external/xdraw/xui/xui.cpp:4686`. These were not changed.

All final sanitizer checks use `ASAN_OPTIONS=detect_leaks=0`; AddressSanitizer and UndefinedBehaviorSanitizer remain enabled. Native functions and memory providers are fixture data; the game engine is not executed.

| Check | Actual code exercised | Result |
| --- | --- | --- |
| `movement-check all` | Real bunnyhop emitter, contact predictor, all three airstrafe modes, math and protobuf setters; bounded fixture memory/messages/traces | Exit 0: 16,386 held/penalty cases, 50 presses in a synthetic 128-command cooldown sequence, three late-ground cases, a future surf contact at 0.5, and 1,080 ramp gravity/timeline cases. |
| `clock-check` | Cooldown calculation extracted verbatim from the real command adapter | Exit 0: 200,000 input combinations plus command gaps, owner replacement and old-replay cases. Full callback/engine execution is not covered. |
| `combat-check all` | Verbatim native trace-damage/scale/surface-exit and ranking bodies; real shot evaluator/selector; substituted engine providers | Exit 0: 15 low-coefficient material cases reach native processing; no-hit/unavailable/history gates preserved; 25,856 full-versus-gate comparisons; first-passing selection needs one assessment; ranking respects 12 geometric/24 line bounds, including unavailable traces. |

The initial combat fixture link failed because it duplicated `record::is_valid` while linking all of shared.cpp. The corrected fixture extracts the exact relevant production bodies and substitutes external providers. The corrected build and execution both exited 0. This fixture does not validate native ABI or collision state.

The saved baseline sources compile in the movement fixture. Separate baseline runs reproduce assertions for ignored cooldown after release, a future surf probe reported at zero, and missing projected gravity (SIGABRT, Python returncode -6). The baseline native trace-damage body also rejects a synthetic valid low-coefficient native hit before calling its provider. The baseline selector takes two assessments in the example where the updated gate-only selector takes one. Ranking's trace stage moved between functions, so per-function baseline ranking line counts are not an end-to-end performance comparison.

`gate-bench.cpp` is compiled with `clang++ -std=c++23 -O2 -Ivelocity-cs2/project`. Three runs compare old threshold evaluation without success early-out against gate-only early-out on the same 20 × 25,856 synthetic queries. Old times: 60,568 / 60,213 / 61,400 us; gate times: 38,221 / 39,424 / 36,733 us. Pellet evaluations fall from 28,199,720 to 16,642,560, with identical 364,640 passing decisions. These are CPU fixture costs, not native trace times or game FPS.

## Delivery and live verification

Release is staged under `bin/scan-movement-20261231-ohun5g1o` and published atomically to `bin/release/libvelocity.so`. The staged copy's CMake `RPATH_CHANGE` removes the temporary build directory and retains `$ORIGIN` plus the permanent release directory. Release and launcher symlink hash:

`af98e2643b19ae74b632d7d34574d2d167f4e6f8bd3177d7c921e5f8db353f61`

The delivery directory contains `previous-libvelocity.so`, previous LuaJIT, and delivery metadata. Bundled LuaJIT SHA-256 is `06637f4dbe1c7a4dec13eea1682f4b490fd399dcea4d1ad2b17a7abc5ae170f0`. ELF static TLS remains 0x51c bytes. Preloading the staged library into `/usr/bin/true` inside Steam Linux Runtime Sniper exited 0. The launcher-symlink preload also exited 0, and its loader trace confirms initialization of the delivered library and the LuaJIT in `bin/release`. This does not run CS2.

`LD_DEBUG=libs` shows nine runtime symbol-probe diagnostics from libsystemd. A separate preload of the saved previous release produces the identical set and also exits 0; no preload/dependency-load failure was found. Logs are `sniper-preload.log` and `sniper-previous-release.log` in the scratch root. The temporary 1.8-GiB runtime cache created for the probes was removed; fixture sources, logs and build remain.

The game was not launched, reloaded or tested. Real wallbang availability/damage, prediction-input agreement, repeated bhop on the actual jump implementation, ramp retention and scan p50/p95/p99 remain unverified. Historical/extrapolated wallbangs still require the verified Linux collision/rebuild support described in HISTORICAL_TRACE_REBUILD.md. A native call can still overrun a cooperative budget.

Shortest next check: restart through the launcher, replay the same visible/obscured-target route and the same flat-ground/ramp bhop route. Match `[rage] ray` (including `scan_inaccuracy`), `spread-input`, fire/impact/hurt, `scan_perf` (lines/geometry/world/pilot_rej), and `[movement] bhop_plan` by command number in `~/.local/lib/velocity/velocity-debug.log`. Record the loaded artifact/build identity; a menu display or preload probe does not establish a working shot or jump.
