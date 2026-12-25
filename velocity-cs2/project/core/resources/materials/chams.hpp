// ================================================================================
// Velocity CS2 Chams Material Definitions
// All base materials are 100% color-tintable via mesh_primitive::color.
// Occluded (through-walls / ignorez) twins are generated automatically in
// systems::materials::poll().
// ================================================================================

#pragma once
#include <array>
#include <string_view>

namespace systems::materials::detail {

	// 0: matte — clean diffuse lit surface, 100% tintable
	inline constexpr char matte[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_complex.vfx"

	g_vColorTint = [1.0, 1.0, 1.0]
	g_flModelTintAmount = 1.0
	g_flMetalness = 0.0
	g_flAmbientOcclusionMasking = 0.25
	g_bFogEnabled = 0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tNormal = resource:"materials/default/default_normal_tga_7652cb.vtex"
	g_tAmbientOcclusion = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tTintMask = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
})#";

	// 1: flat — pure vibrant unlit solid color, 100% color-accurate
	inline constexpr char flat[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "solidcolor.vfx"

	F_DISABLE_Z_WRITE = 0

	g_vColorTint = [1.0, 1.0, 1.0]
})#";

	// 2: metallic — true glossy chrome/metal PBR surface, 100% tintable
	inline constexpr char metallic[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_complex.vfx"

	F_SPECULAR = 1
	F_METALNESS_TEXTURE = 1

	g_vColorTint = [1.0, 1.0, 1.0]
	g_flModelTintAmount = 1.0
	g_flMetalness = 0.96
	g_flAmbientOcclusionMasking = 0.0
	g_bFogEnabled = 0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tNormal = resource:"materials/default/default_normal_tga_7652cb.vtex"
	g_tMetalness = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tAmbientOcclusion = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tTintMask = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
})#";

	// 3: latex — sleek glossy rubber/vinyl sheen with tight specular highlights, 100% tintable
	inline constexpr char latex[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_complex.vfx"

	F_SPECULAR = 1
	F_TINT_MASK = 1

	g_vColorTint = [1.0, 1.0, 1.0]
	g_flModelTintAmount = 1.0
	g_flMetalness = 0.08
	g_flSpecularScale = 2.8
	g_flAmbientOcclusionMasking = 0.65
	g_bFogEnabled = 0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tNormal = resource:"materials/default/default_normal_tga_7652cb.vtex"
	g_tAmbientOcclusion = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tTintMask = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
})#";

	// 4: glow — real neon Fresnel rim glow (additive), 100% tintable
	inline constexpr char glow[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1
	F_RENDER_BACKFACES = 0

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flFresnelExponent = 2.2
	g_flFresnelFalloff = 1.0
	g_flFresnelMax = 0.0
	g_flFresnelMin = 1.0
	g_flColorBoost = 8.5
	g_flOpacityScale = 0.95
	g_flToolsVisCubemapReflectionRoughness = 1.0
	g_flBeginMixingRoughness = 1.0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tSceneDepth = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	// 5: bloom — HDR overbright emissive solid, 100% tintable
	inline constexpr char bloom[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "solidcolor.vfx"

	F_DISABLE_Z_WRITE = 0

	g_vColorTint = [5.5, 5.5, 5.5]
})#";

	// 6: outlines — crisp sharp silhouette contour rim, 100% tintable
	inline constexpr char outlines[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.65
	g_flFresnelExponent = 0.85
	g_flFresnelFalloff = 1.0
	g_flFresnelMax = 0.0
	g_flFresnelMin = 1.0
	g_flColorBoost = 3.2
	g_flToolsVisCubemapReflectionRoughness = 1.0
	g_flBeginMixingRoughness = 1.0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tSceneDepth = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	// 7: liquid — animated flowing water waves, 100% tintable
	inline constexpr char liquid[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_TRANSLUCENT = 1
	F_RENDER_BACKFACES = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.88
	g_flFresnelExponent = 1.25
	g_flFresnelFalloff = 1.5
	g_flFresnelMax = 0.35
	g_flFresnelMin = 1.0
	g_flColorBoost = 4.5
	g_vTexCoordScrollSpeed = [0.045, 0.03]
	g_vTexCoordScale = [2.2, 2.2]
	g_flToolsVisCubemapReflectionRoughness = 1.0
	g_flBeginMixingRoughness = 1.0

	g_tColor = resource:"materials/dev/primary_white_color_tga_21186c76.vtex"
	g_tMask1 = resource:"materials/dev/water_waves.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tSceneDepth = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	// 8: electric — animated lightning arcs, 100% tintable
	inline constexpr char electric[] = R"#(<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d}
format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->
{
	shader = "csgo_effects.vfx"

	F_ADDITIVE_BLEND = 1
	F_BLEND_MODE = 1
	F_RENDER_BACKFACES = 1
	F_TRANSLUCENT = 1

	g_vColorTint = [1.0, 1.0, 1.0, 1.0]
	g_flOpacityScale = 0.95
	g_flFresnelExponent = 1.0
	g_flFresnelFalloff = 1.0
	g_flFresnelMin = 1.0
	g_flFresnelMax = 1.0
	g_flColorBoost = 6.5
	g_vTexCoordScrollSpeed = [0.05, -0.07]
	g_vTexCoordScale = [2.2, 2.2]
	g_bFogEnabled = 0

	g_tColor = resource:"materials/particle/electrical/electrical_cracks.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	// 9: hologram — animated scanline hologram with Fresnel rim, 100% tintable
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
	g_flColorBoost = 5.5
	g_vTexCoordScrollSpeed = [0.0, -0.18]
	g_vTexCoordScale = [1.0, 2.5]
	g_flToolsVisCubemapReflectionRoughness = 1.0
	g_flBeginMixingRoughness = 1.0

	g_tColor = resource:"materials/particle/scan_lines.vtex"
	g_tMask1 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask2 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tMask3 = resource:"materials/default/default_mask_tga_fde710a5.vtex"
	g_tSceneDepth = resource:"materials/default/default_mask_tga_fde710a5.vtex"
})#";

	inline constexpr std::size_t k_base_count = 10;
	inline constexpr std::size_t k_total_count = k_base_count * 2;
	inline constexpr std::array<std::string_view, k_base_count> names{
		"matte", "flat", "metallic", "latex", "glow", "bloom", "outlines", "liquid", "electric", "hologram"
	};
	inline constexpr std::array<const char*, k_base_count> sources{
		matte, flat, metallic, latex, glow, bloom, outlines, liquid, electric, hologram
	};

} // namespace systems::materials::detail
