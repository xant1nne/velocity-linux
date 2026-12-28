# Velocity Linux — Roadmap

## Priority 0 (Current Blockers)
- [ ] **Rage overhaul** — rebuild shot selection and validation across the full pipeline. See the [Rage overhaul checklist](#rage-overhaul).
- [ ] **Legit correctness** — validate that aim drives both normal and silent shots on the recorded Linux build. Keep the shared aim path, silent toggle, and current config behavior. Prior findings are in [COMBAT_AUDIT.md](docs/COMBAT_AUDIT.md).
- [x] **3D Panorama Skin Inspect Fix** — fixed RT capture (`+0x98` color binding vs empty `+0xA0` pp target), Vulkan sRGB → UNORM view aliasing (`vulkan_renderer.cpp`), `de_mirage_vanity` lighting, `RemoveItemModel()` same-weapon skin respawn, `1920x768` + `antialias`, and knife/glove slots (`7`/`8`) + agent close (`e39f850`, `f1c5fbb`, `b248ba2`).
- [ ] **Real Multithread FPS Boost** — move beyond OS affinity/ConVars into genuine Source 2 `CThreadPool` worker/spin-wait & main/render sync optimizations in `libtier0.so` / `libengine2.so` / `libscenesystem.so` for measurable average FPS gains.
- [x] **Patch Resilience (Drop Hardcoded RVAs in `panorama_preview`)** — replaced `build_10955` RVAs in `panorama_preview.cpp` with unique signature matching (`CreateRenderTargets`, `GetDeviceSpecificTexture`), RIP-relative `g_pRenderDevice` + field offset extraction (`color_binding_off`, `uv_scale_x/y`), dynamic `E8` call-site discovery, and Build ID diagnostic logging.

## Priority 1 (QA, Vulkan & Menu Stabilization)
- [ ] **Bug Hunt & Menu Polish** — full pass over menu layout, popups, color pickers, keybinds, clipping, DPI/4:3 stretched scaling, scroll/hover/focus edge cases, drag-and-drop HUD layout, and general stability fixes.
- [ ] **Vulkan Validation & Performance Audit** — verify external `VkImage` layout/sync barriers (`panorama_preview`, `model_preview`, `blur`, `glow`) and swapchain resize/recreate paths under `VK_LAYER_KHRONOS_validation`, plus GPU/CPU overlay profiling.

## Priority 2 (Core Overhauls & Feature Parity)
- [ ] **Full Inventory & Changer Parity** — wear, pattern seed, StatTrak, nametags, stickers & keychains in live game and 3D inspect preview; music kits & medals/pins; seamless `CSGOMainMenu` ↔ `CSGOHud` context handoff.
- [x] **Scripting API (Lua / LuaJIT + FFI)** — embedded LuaJIT 2.1 runtime (`core/systems/lua/`) with native `ffi`, Neverlose-compatible `vector`, `color`, `math.*`, `render`, `ui`, `events`, `entity`, `esp`, `materials`, `network` (async libcurl), `common`, `utils` (`opcode_scan`, `create_interface`, `get_netvar_offset`, `get_vfunc`, `trace_line`, `trace_hull`, `net_channel`), `files`, `json`, `db`, `cvar`, `globals`, `panorama`, top-level **Extensions** tab (`scripts` + interactive `console` REPL), and `docs/LUA_API.md`.
- [ ] **Visuals & Utility Parity** — custom `.vmat` chams material editor (metallic/pearlescent/glow/animated), per-map grenade lineup helper (JSON import/export), stream-proof / capture-bypass mode, and hit/kill sound pack manager.
- [ ] **Config & Theme Ecosystem** — versioned config schema with migration, clipboard/base64 shareable presets, per-map/per-weapon auto-profiles, and hot-reloadable theme packs.
- [ ] **Loader & Engineering Hygiene** — `velocity-loader` build-freshness check and one-click debug log bundle; zero-warning `development` and `release` builds; `ctest` coverage for pure logic (VPK/`items_game` parsers, config serializer, pattern scanner, projection math).
- [x] **Movement & Airstrafe Suite** — fixed landing dead-stop, added subtick `smoothness`, `slide on ramp` + strength, `fast stop`, `fireman`, `pixel surf`, `slidewalk`, and 3D `player trail` (needs live tuning & `m_ModernJump` bhop pass).
- [x] **Weather & World Polish** — `de_train` volumetric rain (`particles/rain_fx/rain_volume.vpcf`), global world wetness shader params, crystalline snow, stars + shooting stars, 3D branching lightning + `thunder.wav`, and animated skyboxes (`Topo Plasma`, `Electric Storm`).

## Rage overhaul

- [ ] **Reproduce and classify misses.** Record the Linux game Build ID and active launcher artifact. Correlate planned shot, committed user command, weapon fire, bullet impact, and hurt. Track rejected and deferred commands separately from shots that actually fired. For fired shots, compare planned and observed tick/fraction, eye position, angles, target pose, seed inputs, predicted damage, and actual damage.
- [ ] **Target selection, scans, and multipoints.** Audit candidate ordering, hitbox transforms and pointscale, center/edge fallback, target changes, weapon profiles, and standing versus peek candidates. Profile visible and occluded multi-target cases. Measure scan and penetration p50/p95/p99, native call counts, and deferred-shot rate against the current release. Verify that time slicing makes progress on later targets and preserves stable ranking.
- [ ] **Damage and autowall.** Trace damage from initial range falloff through material passes, hitgroup, armor, and pellet accumulation. Verify the same effective minimum across scan, hitchance, and the committed ray. Cover the reported 101 minimum on a 100-HP target landing for about 40, health-relative settings, override, low HP, and early versus late surface contacts. Keep historical/predicted penetration gated pending verified engine support.
- [ ] **Backtrack, interpolation, and extrapolation.** Audit record selection, expiry and discontinuities, local and target tick/fraction, pose capture, lag-compensation timing, and replay. Compare predicted position and velocity with observed frames for turns, jumps, landings, stairs, and ramps. Check that the pose and timestamp used for the chosen shot match the ones used in final validation.
- [ ] **Spread, hitchance, and No Spread.** Validate weapon mode, recoil index, punch, spread, inaccuracy, and seed inputs from the final command. Compare predicted rays and impact directions. Check center shots and multipoints, accuracy transitions, scope, R8, and pellet aggregation. Verify early-out decisions against full evaluation and record separate results for sampled hitchance and the emitted ray.
- [ ] **Refine Shot.** Confirm the donor's continuation and candidate-replacement rules, then implement continued search after the first eligible shot while the command is still pending. Revalidate any replacement on the final command and measure hit rate and scan cost with the mode on and off. The existing geometric point adjustment stays a distinct stage.
- [ ] **Fire orchestration and release validation.** Check Auto Stop, Auto Scope, Delay Shot, Duck Peek, Quick Peek, and Double Tap interactions with readiness, timing, and held input. Rebuild the exact revision, publish it to the active launcher path, verify the loaded artifact, then compare miss categories, damage and frame-time distributions on the same Linux build.

Baseline and evidence are in [HANDOFF.md](HANDOFF.md), [RAGE_REWORK.md](docs/RAGE_REWORK.md), and the [cs2_495236.bin analysis](docs/CS2_495236_RAGE.md).

## Movement follow-up

- [ ] **Landing and airborne transitions.** Recheck the landing dead-stop fix, airstrafe smoothness, and input release on land, jump, and direction reversal. Audit the existing `m_ModernJump` bunny-hop path against recorded jump/land sequences.
- [ ] **Ramp and brake tuning.** Validate slide-on-ramp, fast stop, and movement handoff to Rage's Auto Stop in short route replays. Use Route Lab for repeatable cases and compare velocity, ground state, and command timing.

## Included Components
- `velocity-cs2/` — CS2 Linux internal (Vulkan + SDL3 + ImGui/xdraw + GPU post-processing).
- `velocity-loader/` — Qt6 / Qt Quick one-shot safe loader (`cs2.sh` `.arm_once` self-disarming wrapper).
