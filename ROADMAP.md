# Velocity Linux — Roadmap

## Priority 0 (First Tasks)
- [ ] **3D Panorama Skin Inspect Fix** — eliminate black render-target output in `MapItemPreviewPanel`, verify live 3D skin rendering with rotation/zoom in both Main Menu and in-game (`panorama_preview.cpp`, `vulkan_renderer.cpp`).
- [ ] **Real Multithread FPS Boost** — go beyond OS affinity/ConVars into genuine Source 2 `CThreadPool` worker/spin-wait & main/render sync optimizations in `libtier0.so` / `libengine2.so` / `libscenesystem.so` for measurable average FPS gains.

## Priority 1 (Core Overhauls)
- [ ] **Movement & Airstrafe Total Overhaul** — smooth acceleration, zero landing-stop, subtick-aware strafing and edge/jump bug reliability.
- [ ] **Ragebot Overhaul** — resolver, hitchance/spread calibration, multipoints, autostop, doubletap, and backtrack/extrapolation consistency across all weapons (especially scout/awp).
- [ ] **Weather & World Polish** — refine `de_train` volumetric rain (`particles/rain_fx/rain_volume.vpcf`), snow, 3D branching lightning + procedural thunder, and animated skyboxes.

## Included Components
- `velocity-cs2/` — CS2 Linux internal (Vulkan + SDL3 + ImGui/xdraw + GPU post-processing).
- `velocity-loader/` — Qt6 / Qt Quick one-shot safe loader (`cs2.sh` `.arm_once` self-disarming wrapper).
