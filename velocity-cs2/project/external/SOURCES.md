# Dependencies

- Dear ImGui: https://github.com/ocornut/imgui, tag `v1.91.9b`, MIT.
  Core and Vulkan backend are vendored; `imconfig.h` selects 32-bit indices.
  ImGui widgets are not used for the menu: original xdraw geometry is converted
  into ImDrawData; original xui handles widgets and input.
- Vulkan-Headers: https://github.com/KhronosGroup/Vulkan-Headers,
  tag `v1.4.309`. Headers and licenses are vendored, loader comes from the system.
- stb_image: https://github.com/nothings/stb,
  commit `f0569113c93ad095470c54bf34a17b36646bbbb5`. License is in stb_image.h.
- Portable Velocity headers are in velocity-cs2/project/utilities; embedded fonts
  are in velocity-cs2/project/core/resources/fonts. Copied from the original Windows project.
- nlohmann/json and meshoptimizer: original bundled versions, moved into
  external/ with their existing license files. bc7.hpp is the original
  portable decoder; no Windows graphics dependencies.
- SDL3, FreeType, LZ4 and the Vulkan loader are linked from the system.

- NanoSVG for Linux: copied from original bundled headers to velocity-cs2/project/external/nanosvg.
  Transform temporaries are initialized to identity for malformed transforms;
  the original Windows project is unchanged.

Local ImGui Vulkan backend change: `VelocitySRGBTarget` selects the generated `velocity-cs2/project/core/resources/shaders/gui_srgb.vert` variant to decode encoded GUI colors before sRGB render-target conversion. Upstream shaders remain the default for UNORM targets.
