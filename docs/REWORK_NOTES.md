# Combat and movement source rework — 2026-12-26

Base: repository commit `1b0ca94` on `master`. Local source changes only; no push or new compiled library. This document supersedes the earlier combat checkpoint in `HANDOFF.md` where their descriptions differ.

Follow-up dump-based combat changes are described in `COMBAT_DUMP_PORT.md`, with reference hashes and direct call relationships in `combat-dump-dependencies.json`. The follow-up is also uncompiled by explicit user request.

The next source follow-up stages historical contact insertion and documents the external rebuild blocker in `HISTORICAL_TRACE_REBUILD.md`. It does not claim an active Linux rebuild binding or enabled historical wallbangs.

A subsequent startup-hang report led to the separate, uncompiled Vulkan startup mitigation documented in `STARTUP_HANG.md`. It defers early native hooks and narrows lock scopes; successful startup has not been verified.

## Delivery and validation status

The user requested source ZIP and patch, and explicitly stopped further compilation. Final movement, accuracy, multipoint and melee edits have **not been compiled**. Earlier checkpoints compiled eight affected translation units separately under development and release preprocessor modes, without linking. A full earlier CMake configure failed because development dependencies including SDL3 were unavailable. Those earlier checks do not establish that the delivered final tree builds.

Earlier isolated executable checks covered finite segment/capsule geometry (9,989 cases compared with an independent numerical reference), per-trigger pellet damage/probability, unknown-versus-zero results, lazy-versus-exhaustive shot ranking (1,000 pools), braking (2,002 cases), readiness, delay state and command rollback. Address/undefined sanitizer checks passed with leak detection disabled because the runner cannot run LeakSanitizer under ptrace. The command rollback fixture required a test-only memory adapter: the production self-memory reader returned EPERM in this environment. No production memory-reader integration is claimed. Scratch harnesses and downloaded headers are not included in the source delivery.

Final delivery checks are source whitespace, patch applicability against the exact base, byte comparison of patched files against this tree, and ZIP CRC/content verification. These are packaging and static checks, not C++ compilation or gameplay tests.

No running CS2 process, exact current Linux build ID or server was available. No claim is made that all reported misses are fixed, that server observers retain the requested hidden shot pose, or that current engine bindings are compatible. No new game offsets, vtable slots or ABI signatures were taken from the Windows dump.

## Combat changes

Paths below are relative to `velocity-cs2/project/core`.

| Area | Source behavior |
| --- | --- |
| Shot selection | `features/combat/impl/rage.cpp`, `shot_evaluation.hpp`: one gun scan/rank/refine/fire path, alternative targets remain eligible, lazy obstruction refinement uses optimistic geometry bounds rather than a fixed top-K cut. |
| Probability and spread | `systems/spread_pattern.hpp`, `systems/impl/combat_bindings.cpp`, `features/combat/impl/shared.cpp`: preserve all native pellets; cache 256 seed patterns; add pellet damage per trigger before testing minimum damage. Missing native results remain unknown, distinct from a blocked shot. |
| Geometry | `shot_geometry.hpp`: shared finite-segment capsule/box intersection with double intermediates and overlap/end-point handling; prepared world hitboxes are reused within the matching target record. |
| Multipoints | `impl/rage.cpp`: retain competing points after a center trace, use actual capsule radius and box half extents, bounded configured scale, and dynamic residual radius after the spread cone. |
| Walls | `impl/shared.cpp`: native live-pose penetration runs before old generic obstruction vetoes; selection and final gates share the same probability model. Historical/predicted wallbangs remain gated because live collision does not establish a rewound target trace. |
| Timing | `network_timing.hpp`, `history_timing.hpp`, `impl/extrapolation.cpp`: extrapolate locally stalled updates rather than the entire network age; preserve receive time for unchanged snapshots, reject discontinuities and excessive stalls, read server max-unlag through existing convars. RTT/2 remains an approximation. |
| Stop and readiness | `movement_prediction.hpp`, `impl/rage.cpp`, `impl/commands.cpp`: shared friction/acceleration braking, engine primary-ready tick plus local cycle, per-command stop reset, final weapon/target/readiness revalidation. Ground force accuracy also requires a native stationary estimate. |
| Revolver | Explicit primary/secondary selection in settings and menu, checked native mode access/restoration, existing cocking path retained. Hitchance no longer selects the firing mode. |
| Knife and Zeus | Preserve their existing live trace paths; recheck live target identity, health/node and trace before emission. Knife attack readiness is checked again. No historical melee rewind is claimed. |
| AA and hide-shot | `antiaim_logic.hpp`, `impl/commands.cpp`: time-based spin mode; current AA pose passed to firing rather than the delayed indicator. Hide-shot here means preserving the base AA pose while real shot aim remains in history, as requested; no tick-shift implementation. |
| Command state | `systems/command_checkpoint.hpp`, `impl/commands.cpp`: restore logical command fields on failure while retaining grown arena capacity; publish fire cooldown/replay state only after successful command serialization. |

The primary requested weapons are Deagle, R8 revolver, Scout, AWP and AK-47. They use the shared gun pipeline; R8 has the explicit mode controls and snipers retain scope/readiness handling. This is not a claim of weapon-by-weapon runtime verification or new weapon offsets.

Force-shot, ground/air force controls, automatic revolver, knife/Zeus, configured multipoints, autostop and scope paths remain present. Force-shot can bypass the configured probability threshold; unavailable native state is not treated as a guaranteed shot. On-shot visualization remains an auxiliary path and has not been verified against rejected command serialization.

## Supplied dump and movement adaptation

Reference: user-provided `second-dump-audit-20261205.rar`. Read as data; executable content was not run. Its recovered functions are Ghidra pseudocode and assembly from a Windows PE, not original Linux source. Recovery metadata reports warnings and failed functions. RVAs below identify reference material only and are not Linux addresses.

| Reference | Adaptation or limitation |
| --- | --- |
| `recovered/functions/2cd420.c`, `2cd860.c` | Strafe wishspeed includes squared stamina scale and continuous duck amount. |
| `2cd4c0.c`, `2cdde0.c` | Reverse input uses the available subtick acceleration budget; fixed AA yaw disables adaptive strafe yaw. Ordinary landing cuts off further air acceleration. |
| `2d2040.c`, `2d21f0.c`, `2d35c0.c` | Jumpbug reference tests cloned simulation states and selects successful candidates. This rework uses the existing Linux trace path, ballistic contact time and descending candidate fractions (63/64, then 15/16 through 1/16), with a finer trace-based fallback. It does **not** port the recovered SimState simulator or prove fall-damage avoidance. Jump press and duck release share a fraction; native held duck can be restored one 1/64 fraction later. |
| `recovered/functions/149c60.c`, `1518f0.c` | Follow-up analysis distinguishes the firearm controller (`149c60`) from the knife candidate/trace branch (`1518f0`, including 66/50 ranges). Both have native dependency failure paths. Config keys alone do not establish recovered algorithms; see `COMBAT_DUMP_PORT.md` for the inspected chains and actual adaptations. |

Movement edits are in `features/movement/impl/airstrafe.cpp`, `impl/jumpbug.cpp`, `movement.hpp`, new `contact_timing.hpp`, and `systems/impl/commands.cpp`. Pre-crouch traces successive ballistic tick segments; jumpbug rejects contacts reachable only through the probe padding after the current tick. Fall-assist and strafe command changes use rollback guards; strafe state is published after successful serialization.

## Remaining game checks

Build the delivered tree on the intended host, record the exact CS2 build ID and server settings, and validate native binding resolution before enabling automated fire. Compare direct and obstructed shots for each requested weapon with force-shot disabled, including the reported ping. Match command decisions to weapon-fire, impact and hurt events. Check R8 primary/secondary/cocking transitions, sniper scope and moving-to-stop transitions, target/weapon changes and reloads. Inspect AA from a remote observer or demo. Measure command time under dense multipoint and wall scans. Test strafe with partial duck and fixed AA, ordinary landing, and jumpbug across several fall speeds and surfaces. No performance or gameplay improvement is asserted without those checks.
