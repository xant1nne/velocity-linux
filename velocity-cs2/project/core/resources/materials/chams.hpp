// ================================================================================
// Velocity CS2 Chams Material Definitions
// Every shader here natively multiplies by mesh_primitive::color (or compiles
// per-color g_vOverrideColor for tools_wireframe.vfx).
// Occluded (through-walls) twins are generated automatically in materials.cpp.
// ================================================================================

#pragma once
#include <array>
#include <string_view>

namespace systems::materials::detail {

	// 0: flat — pure vibrant unlit solid color, 100% color-accurate
	inline constexpr char flat[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "solidcolor.vfx"

	F_DISABLE_Z_WRITE = 0

	g_vColorTint = [1.0, 1.0, 1.0]
})#";

	// 1: metallic — real cubemap mirror chrome via csgo_character.vfx, 100% tintable
	inline constexpr char metallic[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_character.vfx"

	F_METALNESS_TEXTURE = 0

	g_bFogEnabled = 0
	g_flMetalness = 1.0
	g_flRoughness = 0.02
	g_flSpecularTint = 3.0
	g_flSelfIllumStrength = 0.0
	g_vColorTint = [2.5, 2.5, 2.5, 1.0]
	g_vSelfIllumTint = [0.0, 0.0, 0.0]

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tNormal = resource:"materials/default/default_normal_tga_1b833b2a.vtex"
	g_tMetalness = resource:"materials/default/default_metal_tga_8fbc2820.vtex"
	g_tAmbientOcclusion = resource:"materials/default/default_ao_tga_79a2e0d0.vtex"
})#";

	// 2: latex — real CS2 glossy latex via csgo_character.vfx, 100% tintable
	inline constexpr char latex[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_character.vfx"

	F_BLEND_MODE = 1
	F_DISABLE_Z_WRITE = 1
	F_DISABLE_Z_PREPASS = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_bFogEnabled = 0
	g_flMetalness = 0.0

	g_tMetalness = resource:"materials/default/default_metal_tga_8fbc2820.vtex"
	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tAmbientOcclusion = resource:"materials/default/default_ao_tga_79a2e0d0.vtex"
	g_tNormal = resource:"materials/default/default_normal_tga_1b833b2a.vtex"
})#";

	// 3: glow — tight neon Fresnel rim glow via csgo_effects.vfx, 100% tintable
	inline constexpr char glow[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1
	F_IGNOREZ = 0
	F_DISABLE_Z_BUFFERING = 0
	F_RENDER_BACKFACES = 0

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flColorBoost = 20.0
	g_flOpacityScale = 0.75
	g_flFresnelExponent = 10.0
	g_flFresnelFalloff = 10.0
	g_flFresnelMax = 0.0
	g_flFresnelMin = 1.0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_344101f8.vtex"
})#";

	// 4: bloom — HDR overbright emissive solid, 100% tintable
	inline constexpr char bloom[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "solidcolor.vfx"

	F_DISABLE_Z_WRITE = 0

	g_vColorTint = [5.5, 5.5, 5.5]
})#";

	// 5: outlines — crisp silhouette contour rim via csgo_effects.vfx, 100% tintable
	inline constexpr char outlines[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.55
	g_flFresnelExponent = 0.8
	g_flFresnelFalloff = 1.0
	g_flFresnelMax = 0.0
	g_flFresnelMin = 1.0
	g_flColorBoost = 2.8
	g_flToolsVisCubemapReflectionRoughness = 1.0
	g_flBeginMixingRoughness = 1.0

	g_tColor = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tSceneDepth = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	// 6: wireframe — native CS2 mesh wireframe lines (tools_wireframe.vfx), per-color g_vOverrideColor
	inline constexpr char wireframe[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "tools_wireframe.vfx"
	F_WIREFRAME = 1
	F_TRANSLUCENT = 1
	F_ALPHA_TEST = 0
	F_NO_ZTEST = 0
	F_NO_CULLING = 0
	g_DepthBiasAmount = 0.0
	g_LineThickness = 1.0
	g_OverrideColorFactor = 1.0
	g_vOverrideColor = [1.0, 1.0, 1.0, 1.0]
})#";

	// 7: liquid — animated flowing water waves via csgo_effects.vfx, 100% tintable
	inline constexpr char liquid[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1
	F_RENDER_BACKFACES = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.85
	g_flFresnelExponent = 1.25
	g_flFresnelFalloff = 2.0
	g_flFresnelMax = 0.32
	g_flFresnelMin = 1.0
	g_flColorBoost = 8.0
	g_vTexCoordScrollSpeed = [0.08, 0.05]
	g_vTexCoordScale = [2.4, 2.4]
	g_flToolsVisCubemapReflectionRoughness = 1.0
	g_flBeginMixingRoughness = 1.0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tMask1 = resource:"materials/dev/water_waves.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tSceneDepth = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	// 8: electric — animated lightning arcs via csgo_effects.vfx, 100% tintable
	inline constexpr char electric[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_RENDER_BACKFACES = 1
	F_TRANSLUCENT = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.9
	g_flColorBoost = 5.0
	g_vTexCoordScrollSpeed = [0.04, -0.06]
	g_vTexCoordScale = [2.2, 2.2]
	g_bFogEnabled = 0

	g_tColor = resource:"materials/particle/electrical/electrical_cracks.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_344101f8.vtex"
})#";

	// 9: hologram — animated scanline hologram with Fresnel rim via csgo_effects.vfx, 100% tintable
	inline constexpr char hologram[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1
	F_RENDER_BACKFACES = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.85
	g_flFresnelExponent = 1.5
	g_flFresnelFalloff = 2.0
	g_flFresnelMin = 1.0
	g_flFresnelMax = 0.35
	g_flColorBoost = 6.5
	g_vTexCoordScrollSpeed = [0.0, -0.18]
	g_vTexCoordScale = [1.0, 2.5]

	g_tColor = resource:"materials/particle/scan_lines.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_344101f8.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_344101f8.vtex"
})#";

	inline constexpr std::size_t k_base_count = 10;
	inline constexpr std::size_t k_total_count = k_base_count * 2;
	inline constexpr int k_wireframe_base = 6;
	inline constexpr std::array<std::string_view, k_base_count> names{
		"flat", "metallic", "latex", "glow", "bloom", "outlines", "wireframe", "liquid", "electric", "hologram"
	};
	inline constexpr std::array<const char*, k_base_count> sources{
		flat, metallic, latex, glow, bloom, outlines, wireframe, liquid, electric, hologram
	};

} // namespace systems::materials::detail
