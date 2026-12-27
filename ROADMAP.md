# Velocity Linux — Roadmap

## Priority 0 (Current Blockers)
- [ ] **Combat correctness (Rage + Legit)** — severe misses/non-working aim reported; source fixes and isolated checks are documented in [COMBAT_AUDIT.md](docs/COMBAT_AUDIT.md). Latest hide-shots/rage changes and staged Debug/MinSizeRel builds: [RAGE_REWORK.md](docs/RAGE_REWORK.md). Legit has one aim path with a silent toggle and no backtrack. Keep open until validation on the recorded Linux game build.
- [x] **3D Panorama Skin Inspect Fix** — fixed RT capture (`+0x98` color binding vs empty `+0xA0` pp target), Vulkan sRGB → UNORM view aliasing (`vulkan_renderer.cpp`), `de_mirage_vanity` lighting, `RemoveItemModel()` same-weapon skin respawn, `1920x768` + `antialias`, and knife/glove slots (`7`/`8`) + agent close (`e39f850`, `f1c5fbb`, `b248ba2`).
- [ ] **Real Multithread FPS Boost** — move beyond OS affinity/ConVars into genuine Source 2 `CThreadPool` worker/spin-wait & main/render sync optimizations in `libtier0.so` / `libengine2.so` / `libscenesystem.so` for measurable average FPS gains.
- [x] **Patch Resilience (Drop Hardcoded RVAs in `panorama_preview`)** — replaced `build_10955` RVAs in `panorama_preview.cpp` with unique signature matching (`CreateRenderTargets`, `GetDeviceSpecificTexture`), RIP-relative `g_pRenderDevice` + field offset extraction (`color_binding_off`, `uv_scale_x/y`), dynamic `E8` call-site discovery, and Build ID diagnostic logging.

## Priority 1 (QA, Vulkan & Menu Stabilization)
- [ ] **Bug Hunt & Menu Polish** — full pass over menu layout, popups, color pickers, keybinds, clipping, DPI/4:3 stretched scaling, scroll/hover/focus edge cases, drag-and-drop HUD layout, and general stability fixes.
- [ ] **Vulkan Validation & Performance Audit** — verify external `VkImage` layout/sync barriers (`panorama_preview`, `model_preview`, `blur`, `glow`) and swapchain resize/recreate paths under `VK_LAYER_KHRONOS_validation`, plus GPU/CPU overlay profiling.

## Priority 2 (Core Overhauls & Feature Parity)
- [ ] **Ragebot Overhaul (port from `nl src`)** — full parity with Neverlose's rage pipeline: target selection, multipoint scaling, hitchance/spread accuracy, autostop (`auto_stop.cpp`), doubletap, and backtrack/extrapolation consistency (especially scout/awp).
- [ ] **Full Inventory & Changer Parity** — wear, pattern seed, StatTrak, nametags, stickers & keychains in live game and 3D inspect preview; music kits & medals/pins; seamless `CSGOMainMenu` ↔ `CSGOHud` context handoff.
- [x] **Scripting API (Lua / LuaJIT + FFI)** — embedded LuaJIT 2.1 runtime (`core/systems/lua/`) with native `ffi`, Neverlose-compatible `vector`, `color`, `math.*`, `render`, `ui`, `events`, `entity`, `esp`, `materials`, `network` (async libcurl), `common`, `utils` (`opcode_scan`, `create_interface`, `get_netvar_offset`, `get_vfunc`, `trace_line`, `trace_hull`, `net_channel`), `files`, `json`, `db`, `cvar`, `globals`, `panorama`, top-level **Extensions** tab (`scripts` + interactive `console` REPL), and `docs/LUA_API.md`.
- [ ] **Visuals & Utility Parity** — custom `.vmat` chams material editor (metallic/pearlescent/glow/animated), per-map grenade lineup helper (JSON import/export), stream-proof / capture-bypass mode, and hit/kill sound pack manager.
- [ ] **Config & Theme Ecosystem** — versioned config schema with migration, clipboard/base64 shareable presets, per-map/per-weapon auto-profiles, and hot-reloadable theme packs.
- [ ] **Loader & Engineering Hygiene** — `velocity-loader` build-freshness check and one-click debug log bundle; zero-warning `development` and `release` builds; `ctest` coverage for pure logic (VPK/`items_game` parsers, config serializer, pattern scanner, projection math).
- [x] **Movement & Airstrafe Suite** — fixed landing dead-stop, added subtick `smoothness`, `slide on ramp` + strength, `fast stop`, `fireman`, `pixel surf`, `slidewalk`, and 3D `player trail` (needs live tuning & `m_ModernJump` bhop pass).
- [x] **Weather & World Polish** — `de_train` volumetric rain (`particles/rain_fx/rain_volume.vpcf`), global world wetness shader params, crystalline snow, stars + shooting stars, 3D branching lightning + `thunder.wav`, and animated skyboxes (`Topo Plasma`, `Electric Storm`).

## Included Components
- `velocity-cs2/` — CS2 Linux internal (Vulkan + SDL3 + ImGui/xdraw + GPU post-processing).
- `velocity-loader/` — Qt6 / Qt Quick one-shot safe loader (`cs2.sh` `.arm_once` self-disarming wrapper).
