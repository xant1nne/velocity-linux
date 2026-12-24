# Velocity Linux — Technical Audit (CS2 Build 10955)

## 1. P0 — 3D Panorama Skin Inspect (`panorama_preview.cpp`, `vulkan_renderer.cpp`)
**Observed state:**
- Hook installation succeeds (`8/8 hooks` in `libpanorama.so`), `GetDeviceSpecificTexture` (`librendersystemvulkan.so + 0x5a9140`) returns a valid `VkImage` (`fmt=43` = `VK_FORMAT_R8G8B8A8_SRGB`, `640x256`), and `xdraw::wrap_external_image` succeeds.
- In-game UI displays `drag to rotate | scroll zoom`, confirming the wrapped texture is bound and drawn, yet the rendered image is black.

**Root-cause hypotheses to verify first:**
1. **Parent container visibility / culling:** `velocity_p3d_container` previously had `brightness: 0.0; wash-color: #00000000;` (removed in latest build, pending live verification). If still black with `opacity: 0.001`, Panorama may skip rendering the 3D scene pass when effective opacity is near zero (`<= 0.01`).
2. **Vulkan image layout transition / synchronization:** `wrap_external_image` samples the external `VkImage` assuming `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` without an explicit layout barrier or semaphore sync against Panorama's render pass.
3. **Map / camera initialization:** `ui/acknowledge_item` with `cam_default` may require `OnLoad` / delayed `SetItemItemId` after the scene finishes loading, rather than firing synchronously on the same frame as `$.CreatePanel`.

**Next verification step:**
- Test latest build (without `brightness: 0.0`), temporarily raise container `opacity: 0.25` to distinguish Panorama culling vs Vulkan layout/sync, and inspect `velocity-debug.log`.

---

## 2. P0 — Multithread FPS Boost (`fps_boost.cpp`, `convars.cpp`)
**Observed state:**
- Current `fps_boost.cpp` performs OS-level thread pinning (`sched_setaffinity`), `PR_SET_TIMERSLACK`, `setpriority`, and toggles 16 Source 2 ConVars (`engine_low_latency_sleep_after_client_tick`, `cl_parallel_readpacketentities`, `r_texture_hookup_uses_threadpool`, `r_ui_update_parallel_with_server`, `sc_*`, `panorama_disable_*_shadow`).
- User reported average FPS unchanged.

**Root-cause analysis:**
- On modern Linux kernels (EEVDF) with a single-CCD 8P/16T CPU, OS thread affinity does not increase average FPS because the scheduler already avoids cross-CCD migration.
- Real 30–50% average FPS gains in Source 2 require patching **engine-internal bottlenecks**:
  - `g_pThreadPool` (`libtier0.so + 0x627d78`) worker count cap and `futex` sleep/wake latency between frame job batches (adding short spin-wait before kernel sleep).
  - Main-thread ↔ render-thread stalls (`libengine2.so` / `libscenesystem.so`) and uncapped Panorama UI ticks at 500+ FPS.

**Next verification step:**
- Inspect `CThreadPool` initialization and worker wait loop in `libtier0.so` (build 10955) and benchmark baseline vs patched average FPS on a fixed map spot.

---

## 3. P1 — Ragebot (`rage.cpp`, `shared.cpp`, `extrapolation.cpp`) vs Neverlose (`nl src`)
**Observed state:**
- Previous ports from `nl src` partially updated `rage.cpp`, `shared.cpp`, and `extrapolation.cpp`, but scout/awp still miss noticeably more than Neverlose.
- `extrapolation.cpp:139` has an unused `gap` variable warning, indicating incomplete extrapolation timing integration.

**Key audit gaps to close:**
1. **Autostop (`nl src/cheat/features/misc/auto_stop.cpp`):** verify early-stop, duck-stop, and between-shots velocity clamping match NL's exact tick timing and `max_speed * 0.34` threshold.
2. **Hitchance & Spread (`rage.cpp`, `accuracy.hpp`):** verify `weapon_accuracy_nospread`, seed/ray count, and hitbox capsule intersection against NL's hitchance calculation (especially for low-inaccuracy weapons like SSG-08).
3. **Backtrack & Extrapolation (`extrapolation.cpp`, `history_timing.hpp`):** reconcile tickbase/interp/ping compensation so shots do not miss due to latency.

---

## 4. P1 — Movement & Airstrafe (`airstrafe.cpp`, `bunnyhop.cpp`) vs Neverlose (`nl src`)
**Observed state:**
- User reported airstrafing feels sluggish and causes dead-stops on landing compared to `nl src`.

**Key audit gaps to close:**
1. **Subtick movement & landing transition:** compare `airstrafe.cpp` against `nl src/cheat/features/misc/bhop.cpp` for ground-flag prediction, wish-direction smoothing, and preventing counter-strafe/zero-move on the landing tick.
2. **Air acceleration curve:** ensure optimal `sv_airaccelerate` yaw delta per tick without over-rotating.

---

## 5. P1 — Weather & World (`weather.cpp`, `materials.cpp`)
**Observed state:**
- `weather.cpp` now spawns native `de_train` rain (`particles/rain_fx/rain_volume.vpcf`), snow (`particles/embedded/snow.vpcf`), stars (`particles/embedded/stars.vpcf`), plus standalone 3D branching lightning (`lightning` toggle).
- `materials.cpp` now includes animated Source 2 skyboxes (`Topo Plasma (Anim)`, `Electric Storm (Anim)`).

**Follow-up polish:**
- Verify `rain_volume.vpcf` control points (CP0/CP1) on non-`de_train` maps so rain density/wind responds cleanly everywhere.
- Optional: wire `thunder.wav` (already in `~/.config/velocity/sounds/`) to play with distance delay on each 3D lightning strike.
