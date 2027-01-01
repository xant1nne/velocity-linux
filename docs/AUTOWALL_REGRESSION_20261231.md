# Autowall regression and accuracy-input recovery — 2026-12-31

## Trigger and measured facts

The user tested the preceding delivery and reported that autowall no longer scans and misses remain. The preceding delivered release SHA-256 was `af98e2643b19ae74b632d7d34574d2d167f4e6f8bd3177d7c921e5f8db353f61`. The log contains its new `scan_inaccuracy` format, but the loaded process's exact ELF hash was not independently established.

Saved log: `/tmp/velocity-autowall-regression-20261231-5cc2bcr4/input.log`. There are 17 `prediction error` miss entries, all with matching `spread-input` mismatch reports. Planned inaccuracy spans 0.008720–0.014443; the observed client spread calls use 0.041675–0.092505. Median difference is 0.047721. For example, command 65440 uses 0.008721 in the proposed shot and 0.057211 in the observed spread call, followed by fire/impact/miss. These are client hook observations, not server-side measurements.

This invalidates the preceding change's assumption that querying the unrefreshed getter was an adequate firing input. The previous isolated checks did not test agreement with the native shot phase.

## Source regression and repair

Moving LoS classification out of point collection changed the input to equivalent-record reuse. A blocked live point still carried `penetrated=false` when history aliases were copied. Those historical aliases therefore passed the historical-wall policy at reuse time. Ranking's new center-first ordering then spent a `(pawn, hitbox)` quota on the current center and a historical center. Rejecting the historical point after its line trace did not refund the quota. The live edge multipoint was never considered. The earlier rank-only fixture, which used many different pawn IDs without equivalent history records, did not cover this pipeline interaction.

Changes relative to the preceding delivery:

- `core/features/combat/impl/rage.cpp`: restore LoS classification in point collection and restore the stable snapshot's ranking function. Occluded history aliases are filtered before rank quotas are consumed. Do not restore the generic material cutoff before native penetration. Existing geometry/world deadlines remain; this restoration can perform more preliminary LoS work than the rejected optimization.
- Restore `get_inaccuracy(true)` in both scan context and final firing validation. Keep `get_inaccuracy(false)` only as an additional diagnostic sample at final validation. The ray log now includes `unrefreshed_inaccuracy` alongside scan/final values.
- Pilot checks use the existing optional damage result directly, distinguishing unavailable data from known zero damage. Unavailable pilot data increments the unavailable counter. Positive damage and the configured minimum are still required.
- `core/systems/impl/combat_bindings.cpp`: when observed spread inputs disagree, record planned/observed local flags and absolute velocity as `accuracy-state`. The local pawn is resolved by its current entity handle before reading it; finite/range checks apply. `before_valid`/`actual_valid` indicate successful validated snapshots. `scoped` says whether the observed callback is inside the expected command's prediction scope; an unscoped observation retains the existing seed/time correlation limits.

Paths above are relative to `velocity-cs2/project`. No minimum damage or hitchance setting was reduced, no game offsets/prototypes were added, and historical wall support was not enabled. Prior movement fixes, native material delegation and gate-only success early-out remain.

## Verification

Scratch root: `/tmp/velocity-autowall-regression-20261231-5cc2bcr4`.

`extract-pipeline.py` copies the actual `scan_players`, `scan_player`, `rank_targets`, `trace_scan_point` and `refine_best` bodies from the before/after source into fixture translation units using the real project types, pose-reuse helper and selector. Engine trace/damage, point-generation and geometry-probability providers are synthetic. Math is the real project implementation. This exercises the point collection → equivalent-record reuse → ranking → world-pilot selection interaction; it does not execute native engine tracing or a game shot.

Both fixtures compile with Clang C++23, `-O0 -g -fno-access-control -fsanitize=address,undefined -fno-omit-frame-pointer -ffunction-sections -fdata-sections`, project/SDL3/Freetype includes and `-Wl,--gc-sections`. The first attempts lacked the fixture's `history_timing.hpp` include; the corrected builds exit 0. All executions use `ASAN_OPTIONS=detect_leaks=0`.

| Case | Before | After |
| --- | --- | --- |
| One live pose + three equivalent history poses, obstructed centers, valid live edge, HP 100 / minimum 101 | Assertion failure, SIGABRT / Python returncode -6: no passing edge plan | Exit 0: three live hits retained and a current-pose multipoint selected |
| Clear center/history | Not used as the regression assertion | Exit 0: center selected |
| Unavailable trace/damage | Not used as the regression assertion | Exit 0: no plan; unavailable counter 2 |
| Native damage 20 versus configured minimum 101 | Not used as the regression assertion | Exit 0: no plan |

The source mirror is `/tmp/velocity-improve-20261231-bwumt9fd/work`, with the existing Clang 23.1.5 MinSizeRel configuration. Both builds below exited 0; the final log has no warning/error diagnostics:

```sh
cmake --build /tmp/velocity-improve-20261231-bwumt9fd/build -j8
```

Logs: `build.log` and `final-build.log` in this follow-up's scratch root. Source mirror comparison and `git diff --check` exit 0. ELF TLS MemSiz is now 0x52c bytes, including the added diagnostic snapshot.

## Delivery and remaining runtime boundary

Staged directory: `bin/scan-recovery-20261231-t7959azw`, including the preceding library/LuaJIT backup. The verified release is atomically published to `bin/release/libvelocity.so`, and the existing launcher symlink resolves to it. SHA-256:

`c18948d81b94b6b3872e240a411825db325d9609ec3744059f8267aa827df239`

RUNPATH is `$ORIGIN:/home/nexz0r/Projects/velocity-linux/bin/release`. Bundled LuaJIT SHA-256 remains `06637f4dbe1c7a4dec13eea1682f4b490fd399dcea4d1ad2b17a7abc5ae170f0`. Staged and launcher-symlink `/usr/bin/true` preloads in Steam Linux Runtime Sniper exit 0. Loader tracing confirms initialization of the delivered module and the release's LuaJIT. The nine libsystemd symbol-probe messages are identical to those with the previous release. The task-created runtime cache was removed.

The exact scan regression is reproduced and repaired in the isolated real-function pipeline. Real wall penetration and correspondence of refreshed inaccuracy with the eventual native firing state are not verified after this delivery. Restoring refresh is not a complete native future-subtick predictor and must not be reported as eliminating all prediction errors. CS2 was not launched, restarted or reloaded by this task.

Next check: restart through the launcher and repeat the same obstructed target. If a miss remains, match the command's `unrefreshed_inaccuracy`, final ray inaccuracy and `spread-input` with the new `accuracy-state` flags/velocity/scope. This distinguishes stale weapon accuracy from a movement/landing transition between command planning and the native shot phase without inventing a future state.
