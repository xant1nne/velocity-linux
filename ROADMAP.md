# Velocity Linux — Roadmap

## Priority 0 (Current Blockers)
- [ ] **3D Panorama Skin Inspect Fix** — verify live 3D skin rendering with transparent background (`amphs` `*_vanity` + `SetTransparentBackground` + Vulkan barrier) in both Main Menu and in-game (`panorama_preview.cpp`).
- [ ] **Real Multithread FPS Boost** — move beyond OS affinity/ConVars into genuine Source 2 `CThreadPool` worker/spin-wait & main/render sync optimizations in `libtier0.so` / `libengine2.so` / `libscenesystem.so` for measurable average FPS gains.

## Priority 1 (QA & Menu Stabilization)
- [ ] **Bug Hunt & Menu Polish** — full pass over menu layout, popups, color pickers, keybinds, clipping, DPI/4:3 stretched scaling, scroll/hover/focus edge cases, and general stability fixes before touching combat.

## Priority 2 (Core Overhauls — Neverlose Reference)
- [ ] **Ragebot Overhaul (port from `nl src`)** — full parity with Neverlose's rage pipeline: target selection, multipoint scaling, hitchance/spread accuracy, autostop (`auto_stop.cpp`), doubletap, and backtrack/extrapolation consistency (especially scout/awp).
- [x] **Movement & Airstrafe Suite** — fixed landing dead-stop, added subtick `smoothness`, `slide on ramp` + strength, `fast stop`, `fireman`, `pixel surf`, `slidewalk`, and 3D `player trail` (needs live tuning & `m_ModernJump` bhop pass).
- [x] **Weather & World Polish** — `de_train` volumetric rain (`particles/rain_fx/rain_volume.vpcf`), global world wetness shader params, crystalline snow, stars + shooting stars, 3D branching lightning + `thunder.wav`, and animated skyboxes (`Topo Plasma`, `Electric Storm`).

## Included Components
- `velocity-cs2/` — CS2 Linux internal (Vulkan + SDL3 + ImGui/xdraw + GPU post-processing).
- `velocity-loader/` — Qt6 / Qt Quick one-shot safe loader (`cs2.sh` `.arm_once` self-disarming wrapper).
