# Historical bullet trace reconstruction: recovered and blocked stages

Source follow-up, 2026-12-26. No compilation, linking or game execution. Historical/predicted wallbangs remain unavailable in the firing path; this update does not claim to have resolved or called the missing Linux native function.

## What the supplied dump actually contains

The archive contains a reconstructed Windows payload PE, its assembly listing and inferred C. No matching Linux `libclient.so` was found in the workspace, archive inventory or two filename searches of saved files (`libclient.so`, `libclient`). The archive is not a dump of the game's native engine module.

`recovered/functions/38590.c` supplies the insertion orchestration. `142900.c`, `142970.c`, `142ac0.c` and `142b10.c` are wrappers around external engine dependencies. The final rebuild implementation is not included in those wrappers.

The full assembly independently confirms the rebuild wrapper:

```asm
180142aca: mov rax, qword ptr [rip + 0x1c2c187]  ; DAT at 0x181d6ec58
180142ad1: add rax, qword ptr [rcx]              ; external module base
180142ad4: mov rcx, rdx                         ; trace argument
180142ad7: mov rdx, r8                          ; adjusted delta argument
180142ada: call rax                             ; engine implementation
```

This establishes the Windows wrapper's two forwarded arguments. It does **not** establish the body of the callee, the corresponding Linux address, SysV aggregate conventions, output ownership, or a Linux callable typedef. A Windows RVA/signature and an invented SysV prototype are not a recovered Linux binding.

## Recovered sequence

| Step | Dump evidence | Current Linux status |
| --- | --- | --- |
| Establish native availability | `1424c0`, `1427d0` require several distinct dependencies | Existing Linux create/process discovery is insufficient for rebuild. |
| Prepare trace and possibly adjust delta | `38590` calls `142900`; temporarily changes filter bits and restores them | External native implementation absent from the payload; no new guessed call. |
| Clip/query entity against the trace | `38590` calls `142970`; that wrapper resolves an external interface and virtual method | No validated Linux interface slot or resource lifetime contract. |
| Find the historical impact | The larger scan pipeline first intersects record hitboxes and applies record state | Existing copied geometry can establish the geometric point, but cannot supply a validated native mutable collision rewind. |
| Insert synthetic impact events | `38590` writes adjacent entry/exit contacts, both at the same fraction, with target handle and hitbox resource | The semantic insertion stage is ported in `historical_trace_plan.hpp`; it is not serialized into private engine bytes. |
| Rebuild derived segments | `38590` calls `142ac0` after insertion changes element count | Requires the external game function; not present in the dump and not resolved for Linux. Reusing/remapping the old modulation list is insufficient. |
| Process penetration and identify impact | `38220` iterates rebuilt modulations through `142b10`, then checks a non-exit target contact | Existing Linux processor is retained; historical inputs are still gated before this stage. |

## Prepared source component

`velocity-cs2/project/core/systems/historical_trace_plan.hpp` reconstructs the portable event-planning step without embedding any Windows offsets or native function pointer types. It accepts already decoded, ordered trace events and a geometrically established impact tied to record tick, target handle and resource identity.

It removes only the chosen player's live contacts, retains world and other-entity events, inserts the synthetic entry/exit pair at the historical fraction and records the original-to-new event mapping. Removing live contacts is an explicit copied-geometry adaptation; the dump also has a native record-application/restore path. Both synthetic contacts intentionally share one fraction, as in `38590`; they are not a guessed physical entry/exit thickness.

The planner validates ordering, fractions, impact metadata and a bounded event capacity. Coplanar world/other-player ambiguity remains unavailable until the Linux tie semantics are known. The index map is provenance only. It is not used to relabel old modulation indices as rebuilt physics output.

The helper has no production caller and performs no native writes. It stages work that can be connected once the engine decoder/serializer and rebuild contract are verified. It cannot enable historical wallbangs by itself.

## Material needed to finish the Linux binding

The matching `game/csgo/bin/linuxsteamrt64/libclient.so` from the user's current CS2 installation is needed, ideally with its build ID. If the rebuild callee or allocation/interface dependencies live in another module, the referenced matching module will also be needed after inspecting the actual ELF imports/calls. A build ID alone identifies a version but supplies no machine code to inspect.

With those bytes, the next work is to trace the validated Linux bullet creation path to its internal update/rebuild call, establish argument passing and wire-field accesses, validate allocation and resource lifetime, and only then connect copied historical contacts to native segment reconstruction. No compiler is required for that static ELF/disassembly work. Runtime equivalence still needs subsequent gameplay validation.

## Validation limits

The new helper is statically parsed, and the cumulative patch is checked by applying it to the exact repository base and comparing source bytes. Those checks do not execute this C++ or establish game compatibility. No active historical gate was removed in this update.
