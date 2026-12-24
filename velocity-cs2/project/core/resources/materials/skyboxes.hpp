
// ================================================================================
// TG Bot: t.me/imguisource_bot
// Main Channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Reserve Channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once

namespace resources::skyboxes {
	inline constexpr const char* names[]{
		"Default", "Vertigo", "Mirage", "Dust II", "Nuke", "Anubis", "Overpass", "Train",
		"Aztec", "Italy", "Office", "Cloudy", "Rain Night", "Daylight", "Jungle", "Sunset",
		"Topo Plasma (Anim)", "Electric Storm (Anim)"
	};
	inline constexpr const char* textures[]{
		"",
		"materials/skybox/sky_de_vertigo_exr_c70a3937.vtex",
		"materials/skybox/sky_de_mirage_exr_71e5f2a1.vtex",
		"materials/skybox/sky_de_dust2_exr_908a35ba.vtex",
		"materials/skybox/sky_de_nuke_exr_f04e84b2.vtex",
		"materials/skybox/sky_de_annubis_exr_2c5e0b53.vtex",
		"materials/skybox/sky_de_overpass_01_exr_f8534391.vtex",
		"materials/skybox/sky_de_train03_exr_4fdb8a38.vtex",
		"materials/skybox/sky_hr_aztec_02_exr_f84f8de9.vtex",
		"materials/skybox/cs_italy_s2_skybox_sunset_2_exr_e56cedf6.vtex",
		"materials/skybox/sky_cs_office_45_0_exr_d0152542.vtex",
		"materials/skybox/sky_csgo_cloudy01_cube_pfm_f9a0b177.vtex",
		"materials/skybox/sky_rain_night_01_exr_8d775aee.vtex",
		"materials/skybox/sky_cs15_daylight01_hdr_cube_pfm_a4b050d1.vtex",
		"materials/skybox/jungle_cube_pfm_bc16d813.vtex",
		"materials/skybox/tests/src/lightingtest_sky_sunset_light_exr_f7b19a45.vtex",
		"@anim_topo",
		"@anim_electric"
	};
	static_assert( sizeof(names) == sizeof(textures) );
}
