# Velocity Linux — Roadmap

## Priority 0 (First Tasks)
- [ ] **3D Panorama Skin Inspect Fix** — resolve black render-target output in `MapItemPreviewPanel` and verify live 3D skin rendering with rotation/zoom in both Main Menu and in-game (`panorama_preview.cpp`, `vulkan_renderer.cpp`).
- [ ] **Real Multithread FPS Boost** — move beyond OS affinity/ConVars into genuine Source 2 `CThreadPool` worker/spin-wait & main/render sync optimizations in `libtier0.so` / `libengine2.so` / `libscenesystem.so` for measurable average FPS gains.

## Priority 1 (Core Overhauls — Neverlose Reference)
- [ ] **Ragebot Overhaul (port from `nl src`)** — full parity with Neverlose's rage pipeline: target selection, multipoint scaling, hitchance/spread accuracy, autostop (`auto_stop.cpp`), doubletap, and backtrack/extrapolation consistency (especially scout/awp).
- [ ] **Movement & Airstrafe Overhaul (port from `nl src`)** — port Neverlose's smooth subtick airstrafe & bhop (`bhop.cpp`) to eliminate landing dead-stops and maximize air acceleration.
- [ ] **Weather & World Polish** — refine `de_train` volumetric rain (`particles/rain_fx/rain_volume.vpcf`), snow, 3D branching lightning + procedural thunder, and animated skyboxes.

## Included Components
- `velocity-cs2/` — CS2 Linux internal (Vulkan + SDL3 + ImGui/xdraw + GPU post-processing).
- `velocity-loader/` — Qt6 / Qt Quick one-shot safe loader (`cs2.sh` `.arm_once` self-disarming wrapper).
