# Velocity Linux — menu, visual effects and Lua

The requested work was to audit and polish the menu, sort existing pages logically, keep China Hat in Misc outside HUD, remove Bucket, keep Classic as default, add styles, improve all original tracers except Lightning, and expand and optimize the Lua API with Neverlose as a reference. The user rejected a separate 3D Effects page.

## Changes from c9f4bb9

- Menu layout and search live in `core/rendering/impl/menu/menu.core.cpp` and `menu.misc.cpp` under `velocity-cs2/project`. Page indices stayed stable. Misc > General holds China Hat and movement trail. Feedback holds tracers. HUD holds crosshair, scope, velocity, watermark and Spotify.
- `external/xdraw/xui/xui.cpp` owns popup edits until the next frame. Scroll bars use fixed space. Input honors child clipping.
- `core/features/misc/impl/hud.cpp` draws Classic, Lotus, Origami and Eclipse. The former Bucket index selects Lotus. `impacts.render.cpp` keeps Lightning and adds Pulse Rings and Prism Ribbon. No new game offsets.
- `core/systems/lua/impl/lua_extensions.hpp` embeds the Lua helpers. Native bindings and scheduler live alongside it. See `docs/LUA_API.md` for the tested example. Full Neverlose compatibility is unverified.

## Verification

A temporary source copy under `/tmp/velocity-ui.DB8XWu` matched the project via `diff -qr velocity-cs2 /tmp/velocity-ui.DB8XWu/velocity-cs2` and `cmp CMakeLists.txt /tmp/velocity-ui.DB8XWu/CMakeLists.txt`. Both returned 0. The following commands ran in that temporary directory and returned 0.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug -DCMAKE_CXX_COMPILER=g++
cmake --build build -j4
bash run.sh && python3 visual.py && bash visual.sh && bash menu.sh && bash bench.sh
HOME="$PWD" XDG_CONFIG_HOME="$PWD/config" ./check
```

The scratch harnesses exclude the game entry point. LuaJIT executed four frames and 12 reloads. Synthetic CPU checks covered 218 effect cases, popup input, 72 Misc layouts with simulated glyph advances, 210 UTF-8 widths and 3 search routes. Two runs of 15-sample Debug medians compared the old Lua sources with the updated bindings. A frame with 2,000 due timers fell from 16.61–16.70 ms to 0.091–0.095 ms. A frame with 50,000 custom event calls fell from 6.05–7.18 ms to 5.35–5.48 ms. These are isolated workloads.

`bin/menu-lua/libvelocity.so` is the verified copy. SHA-256 is `7716f1eb41d709d8aedfa40d33962f29fa5b36d8e791f38b6ba0425d27ad599d`. The original `bin/development/libvelocity.so` is unchanged.

## Live QA

No CS2 build was observed. No Vulkan device, real game fonts, stretched 4:3 scaling, live map effects or game FPS were verified. The next check needs a running test build using the staged library. Record the build ID, compare Misc at native and stretched resolutions, exercise search and nested pickers near screen edges, then check the four hats in third person and seven tracers. Keep the P1 roadmap item open until live QA.
