# Dump-based combat follow-up

Further inspection of the missing rebuild stage, including ASM evidence and the prepared semantic insertion helper, is recorded in `HISTORICAL_TRACE_REBUILD.md`. That follow-up does not enable historical wallbangs without the missing Linux module.

Source-only follow-up to the first delivery, 2026-12-26. The cumulative patch still uses base commit `1b0ca9460d6d46c2990b8cc48fa939ee9ae4af88`. No compilation, linking or in-game execution was performed for this follow-up.

## Recovered chain

The supplied archive is Windows machine decompilation with inferred types, incomplete signatures, stack reconstruction artifacts and warnings. Addresses below are archive RVAs, never Linux callable addresses. `combat-dump-dependencies.json` records the inspected function hashes, direct calls and warning comments so the analysis can be revisited against the exact supplied files.

Further analysis corrects the first delivery's broad description of `1518f0`: its candidate branch includes knife slash/stab traces at 66/50 units. The firearm controller is `149c60`.

| Stage | Reference chain | Established behavior and Linux adaptation |
| --- | --- | --- |
| Working state | `149c60` → `158bc0` → `144170`, `142380`, `145ef0` | Collect weapon/player state and normalized firing time; derive aim/spread inputs. Reuse existing Linux schema and command-history readers. No copied Windows object layouts. |
| Spread seed/pattern | `158bc0` → `142bb0`, `142c30` → indirect engine calls | Angle/tick seed callsite, seed + 1 convention, mode/recoil/inaccuracy/spread and bounded pellet arrays. Existing Linux `native_spread_seed` / `native_spread_pattern` remain the ABI bridge. Corrected the prior R8-only mode read: all gun patterns now use the actual checked weapon mode, including sniper modes. |
| Inaccuracy | `158bc0` → `145ca0` | Includes horizontal movement and airborne terms once. Airborne interpolation uses sqrt(abs(vertical speed)) relative to sqrt(jump impulse), clamped to twice initial jump inaccuracy. The portable helper now uses the actual jump-impulse convar. Air-stop prediction asks the existing native inaccuracy method for the full predicted velocity, instead of adding a second air term after a zero-z native estimate. |
| Gather/scan | `149c60` → `16e030` → `1704b0`, `170d70`, `171110` → `172a60`, `175460`, `177cb0` | Prepares scan state and hitbox/record candidates. Existing Linux immutable geometry remains the platform adapter. The large recovered multipoint/temporal policies have not been transplanted wholesale: several field meanings and branches remain inferred. |
| Additional aim refinement | `16e030` → `17aed0`, `17b500` → `17f4c0` → `37c90` | The dump contains 64 spatial probes and a damage-capped mean of successful directions, followed by projection of the candidate point from the shooting eye. Ported the disk generator and weighted projection into `aim_refinement.hpp`, connected to the existing Linux geometry and penetration evaluator. |
| Select candidate | `149c60` → `186ec0` | Recovered comparator has threshold bands, temporal preferences and mode-dependent branches. Existing deterministic rank is retained; ambiguous float/flag fields have not been renamed into guessed behavior. Refined points must improve that rank and cannot lower an already measured chance. |
| Bullet trace | `37c90` → `38220` → `1427d0`, `38590`, `142b10`, `1428a0` | Geometry intersection precedes engine penetration processing; each segment is processed before recognizing a non-exit target contact. Adapted the Linux segment interpreter accordingly: an exhausted penetration counter alone cannot reject a reached target, and exit entries are not accepted as impact entries. Existing Linux create/process bindings are reused. |
| Final command | `149c60` → `159680`, `18bfe0`; `15f630` adjusts the result | Final state/time/aim and command output are separate from scanning. Keep the existing Linux command checkpoint/history writer and native shot-punch call; refresh accuracy, spread and recoil before final verification. The dump's opaque command structs are not copied. |

## Native dependency boundaries

The decompiler often omits register parameters: for example `142bb0` is printed with one argument although its `158bc0` callsite supplies additional angle/time inputs. Its C declaration is not a callable ABI specification.

| Dump dependency | Linux counterpart or blocker |
| --- | --- |
| `142bb0`, indirect `DAT_17211d6ebd0` | Existing angle/tick seed resolver. Required for spread correction; no new signature guessed. |
| `142c30`, indirect `DAT_17211d6ebf0` | Existing native spread generator. Checked mode 0/1, finite nonnegative recoil and 1–32 pellets. Spatial probes never substitute for this RNG in hit chance or final shot verification. |
| `1427d0`, indirect `DAT_17211d6e968` | Existing Linux bullet filter constructor. The recovered filter requests mask `0x1c300b`, layer 3, consistent with the existing bullet path; Windows object construction ABI is not reused. |
| `142b10`, indirect `DAT_17211d6ec40` | Existing Linux bullet segment processor. Its process result still takes precedence over target recognition. No native stop is overridden. |
| `1428a0`, field dependency `DAT_17211d6eb98` | Linux currently reads hitgroup using the existing local hitbox adapter. The Windows byte offset and Linux integer offset are distinct contracts; runtime compatibility remains unverified. |
| `38590` → `142ac0`, indirect `DAT_17211d6ec58` | **Unresolved Linux dependency.** The dump inserts paired synthetic target intersections into the trace element list and calls a native trace-update/rebuild function. That is how it can combine historical hitboxes with world penetration. This project discovers create/process, but has no validated rebuild call or mutation/allocator contract. Historical/predicted wallbangs therefore remain gated. Merely writing entries into the trace without rebuilding is not equivalent. |
| `1408d0` → `144a50`, `144a90`; paired restore `140a10` | Temporarily applies record transform/bounds/bone state through native setters, then restores it. Linux uses copied world geometry. No unverified mutable collision rewind is installed. |
| Aim-punch/history services | Existing Linux `native_shot_punch`, `prepare_command_history`, and backtrack writer remain necessary. Init diagnostics now distinguish missing shot-punch (fire unavailable) from missing spread seed (spread correction unavailable), instead of only printing the ordinary punch resolver. |
| Allocator and Windows execution helpers | Existing Linux ownership cleanup remains in use. Windows TLS, PE addresses, exception helpers, task scheduling and stack-dependent decompiler artifacts are not portable functions. |

## Refinement integration and differences

Refinement follows scan → evaluate → weighted probe cloud → project → re-evaluate. It runs for at most one selected plan per command when dynamic pointscale and nonzero pointscale are enabled, for single-projectile guns with spread correction disabled. That includes the requested Deagle, R8, Scout, AWP and AK-47 through their common path; this is not weapon-by-weapon gameplay verification.

The 64 probe disk is reconstructed from the dump's coefficient pattern with radius sqrt((i+1)/64) and golden-angle rotation. All 128 recovered coefficients were compared arithmetically: maximum absolute difference is below 0.00001, reflecting the original rounded float constants. The weighted mean/projection follows `17f4c0`; the Linux adaptation caps damage weights by target health and uses the sum of current inaccuracy and spread as its probe cone. The dump's opaque cone-scaling/mode choices are not claimed as an exact port.

The new ray must remain inside the configured core of the selected hitbox, respect FOV, and have a valid center trace meeting minimum damage. A full evaluation with the existing 256 native spread patterns then checks the adjustment. It must improve the existing shot rank without lowering an already measured hit chance. Unknown probe/verification results retain the original plan. Shotguns keep the existing per-trigger pellet model and skip this point-refinement adaptation. The extra trace cost needs live profiling.

## Validation

No compiler or build command was run. Tree-sitter parsed the changed implementation files and new helper without syntax errors; pre-existing grammar gaps in optional/default arguments in headers were compared with the previous delivered tree. This parser does not check C++ types, overloads, linking or game ABI. Source whitespace, cumulative/incremental patch reconstruction and archive content are checked for delivery. The arithmetic disk comparison is a Python reference comparison against the supplied coefficients, not execution of the new C++.

No claim of firing identically to the dumped build is justified yet: historical trace reconstruction, native mutable collision rewind, parts of the recovered selection policy and current Linux ABI compatibility remain unresolved. The delivered changes reconstruct and connect the identified portable chains; they do not fill those dependencies with guessed addresses.
