#pragma once
#include <algorithm>
#include <array>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace features::world::detail {
	// Verified CS2 Linux material/texture helpers (pak01_dir.vpk & libmaterialsystem2.so
	// Build ID a335ba539c12955a7eb8637667db359dee46f3e3).
	inline constexpr const char* k_default_ao = "materials/default/default_ao_tga_559f1ac6.vtex";
	inline constexpr const char* k_default_white = "materials/default/default_mask_tga_fde710a5.vtex";
	inline constexpr const char* k_default_normal_flat = "materials/default/default_normal_tga_7be39f77.vtex";
	inline constexpr const char* k_default_normal_metallic = "materials/default/default_normal_tga_4c6e7391.vtex";
	inline constexpr const char* k_default_roughness_gloss = "materials/default/default_rough_tga_30b0ca31.vtex";

	inline constexpr std::size_t k_material_param_count_offset = 0x18;
	inline constexpr std::size_t k_material_params_offset = 0x20;
	inline constexpr std::size_t k_material_param_stride = 0x40;
	inline constexpr std::size_t k_param_value_offset = 0x00;
	inline constexpr std::size_t k_param_binding_offset = 0x10;
	inline constexpr std::size_t k_param_flags_offset = 0x1e;
	inline constexpr std::size_t k_param_name_offset = 0x28;
	inline constexpr std::size_t k_param_string_offset = 0x30;

	enum class world_material_mode : int {
		remap = 0,
		flat = 1,
		metallic = 2
	};

	enum class surface_class : std::uint8_t {
		skip = 0,
		wall = 1,
		floor = 2
	};

	enum class shader_family : std::uint8_t {
		unsupported = 0,
		lightmapped = 1,
		environment = 2,
		complex = 3
	};

	struct texture_preset {
		const char* label;
		const char* color_vtex;
		const char* normal_vtex;
		bool flat_surface;
		bool metallic_surface;
	};

	// Every .vtex path below was verified present in installed CS2 pak01_dir.vpk.
	inline constexpr std::array<texture_preset, 15> k_presets{{
		{ "original", nullptr, nullptr, false, false },
		{ "snowy brick", "materials/brick/brickwall_snow01_color_psd_6d5d418a.vtex", "materials/brick/brickwall_snow01_normal_psd_d24c9717.vtex", false, false },
		{ "red brick", "materials/shared_base/brick/brick_red_worn_003_color_psd_f57d3808.vtex", "materials/shared_base/brick/brick_red_worn_003_normal_psd_5f339f65.vtex", false, false },
		{ "italy brick", "materials/cbble/brick_wall_12/brick_wall_12a_color_psd_663d61fb.vtex", "materials/cbble/brick_wall_12/brick_wall_12a_normal_psd_19eaa5aa.vtex", false, false },
		{ "plaster", "materials/de_mirage/plaster/interior_plaster_worn_hs01a_color_tga_717eeb21.vtex", "materials/de_mirage/plaster/interior_plaster_worn_hs01a_normal_tga_8b062beb.vtex", false, false },
		{ "tiles", "materials/cbble/tile_floor_6/tile_floor_6_color_psd_2689cab1.vtex", "materials/cbble/tile_floor_6/tile_floor_6_normal_psd_1411d8ec.vtex", false, false },
		{ "cobblestone", "materials/cbble/cobblestone_floor_1/cobblestone_floor_1a_color_psd_cf9d1cd1.vtex", "materials/cbble/cobblestone_floor_1/cobblestone_floor_1a_normal_psd_7f25b4b6.vtex", false, false },
		{ "grass", "materials/de_ancient/hr_ancient_ground_grass_01_color_tga_696ef19.vtex", "materials/de_ancient/hr_ancient_ground_grass_01_normal_tga_16e1657a.vtex", false, false },
		{ "moss", "materials/de_ancient/hr_ancient_ground_moss_01_color_tga_a908415d.vtex", "materials/de_ancient/hr_ancient_ground_moss_01_normal_tga_b1495218.vtex", false, false },
		{ "snow", "materials/cbble/snow/snow_fresh_1_color_psd_c35c81b9.vtex", "materials/cbble/snow/snow_fresh_1_normal_psd_df3fb9f6.vtex", false, false },
		{ "wood planks", "materials/cbble/wood/wood_floor_1_color_psd_5ddfcec3.vtex", "materials/cbble/wood/wood_floor_1_normal_psd_b096d002.vtex", false, false },
		{ "concrete", "materials/ar_baggage/baggage_concrete_floor_01_color_psd_ee6e11c6.vtex", "materials/ar_baggage/baggage_concrete_floor_01_normal_psd_43ee1701.vtex", false, false },
		{ "sand", "materials/de_dust/hr_dust/hr_dust_sand_02_color_psd_755e7eb9.vtex", "materials/de_dust/hr_dust/hr_dust_sand_02_normal_psd_ad4a73ca.vtex", false, false },
		{ "plastic", k_default_white, k_default_normal_flat, true, false },
		{ "metallic", k_default_white, k_default_normal_metallic, false, true }
	}};

	inline constexpr std::array<const char*, k_presets.size( )> k_preset_labels{{
		"original", "snowy brick", "red brick", "italy brick", "plaster",
		"tiles", "cobblestone", "grass", "moss", "snow",
		"wood planks", "concrete", "sand", "plastic", "metallic"
	}};

	struct surface_override {
		bool enabled{ false };
		const char* color_vtex{ nullptr };
		const char* normal_vtex{ nullptr };
		std::array<float, 3> tint{ 1.f, 1.f, 1.f };
		float scale{ 1.f };
		bool flat_surface{ false };
		bool metallic_surface{ false };
	};

	enum class captured_param_kind : std::uint8_t {
		none = 0,
		resource,
		integer,
		boolean,
		floating,
		vector4,
		string
	};

	struct captured_param {
		std::string name;
		captured_param_kind kind{ captured_param_kind::none };
		std::array<float, 4> vec{ };
		int int_val{ 0 };
		std::string str_val;
	};

	// Decodes CS2 CMaterial2 integer params stored either as an integral float
	// or as raw 32-bit int bits inside the float4 parameter slot.
	[[nodiscard]] inline bool decode_param_int( float value, int& out ) noexcept
	{
		if ( std::isfinite( value ) && std::fabs( value ) < 65536.f && std::floor( value ) == value )
		{
			out = static_cast<int>( value );
			return true;
		}
		std::uint32_t bits{ };
		std::memcpy( &bits, &value, sizeof( bits ) );
		if ( bits + 0x10000u > 0x20000u )
		{
			return false;
		}
		out = static_cast<int>( static_cast<std::int32_t>( bits ) );
		return true;
	}

	[[nodiscard]] inline std::string strip_compiled_suffix( std::string_view path )
	{
		if ( path.ends_with( ".vtex_c" ) )
		{
			return std::string( path.substr( 0, path.size( ) - 2 ) );
		}
		if ( path.ends_with( ".vmat_c" ) )
		{
			return std::string( path.substr( 0, path.size( ) - 2 ) );
		}
		return std::string( path );
	}

	[[nodiscard]] inline std::string to_lower_ascii( std::string_view text )
	{
		std::string out;
		out.reserve( text.size( ) );
		for ( char c : text )
		{
			out.push_back( ( c >= 'A' && c <= 'Z' ) ? static_cast<char>( c + ( 'a' - 'A' ) ) : c );
		}
		return out;
	}

	[[nodiscard]] inline shader_family detect_shader_family( std::string_view shader )
	{
		const std::string low = to_lower_ascii( shader );
		if ( low.empty( ) ) return shader_family::unsupported;
		if ( low.find( "glass" ) != std::string::npos ||
			 low.find( "foliage" ) != std::string::npos ||
			 low.find( "water" ) != std::string::npos ||
			 low.find( "effect" ) != std::string::npos ||
			 low.find( "overlay" ) != std::string::npos ||
			 low.find( "decal" ) != std::string::npos ||
			 low.find( "weapon" ) != std::string::npos ||
			 low.find( "character" ) != std::string::npos ||
			 low.find( "sky" ) != std::string::npos ||
			 low.find( "particle" ) != std::string::npos ||
			 low.find( "sprite" ) != std::string::npos ||
			 low.find( "parallax" ) != std::string::npos ||
			 low.find( "unlit" ) != std::string::npos ||
			 low.find( "ui_" ) != std::string::npos ||
			 low.find( "cable" ) != std::string::npos )
		{
			return shader_family::unsupported;
		}
		if ( low.find( "csgo_lightmappedgeneric" ) != std::string::npos ) return shader_family::lightmapped;
		if ( low.find( "csgo_environment" ) != std::string::npos ) return shader_family::environment;
		if ( low.find( "csgo_complex" ) != std::string::npos ||
			 low.find( "csgo_vertexlitgeneric" ) != std::string::npos ||
			 low.find( "csgo_simple" ) != std::string::npos ||
			 low.find( "csgo_generic" ) != std::string::npos ||
			 low.find( "csgo_static" ) != std::string::npos ||
			 low.find( "csgo_world" ) != std::string::npos ||
			 low.find( "csgo_detail" ) != std::string::npos ) return shader_family::complex;
		return shader_family::unsupported;
	}

	[[nodiscard]] inline bool has_word_token( std::string_view text, std::string_view word ) noexcept
	{
		std::size_t pos = 0;
		while ( ( pos = text.find( word, pos ) ) != std::string_view::npos )
		{
			const bool left_ok = ( pos == 0 ) || !( std::isalnum( static_cast<unsigned char>( text[ pos - 1 ] ) ) );
			const std::size_t end = pos + word.size( );
			const bool right_ok = ( end >= text.size( ) ) || !( std::isalnum( static_cast<unsigned char>( text[ end ] ) ) );
			if ( left_ok && right_ok ) return true;
			pos += 1;
		}
		return false;
	}

	[[nodiscard]] inline surface_class classify_world_surface(
		std::string_view material_path,
		std::span<const std::string_view> active_flags,
		shader_family family )
	{
		if ( material_path.empty( ) || family == shader_family::unsupported )
		{
			return surface_class::skip;
		}

		const std::string lower = to_lower_ascii( material_path );
		constexpr std::array<std::string_view, 37> path_vetoes{{
			"sky", "cloud", "/sun/", "sun_", "decal", "overlay", "glass",
			"water", "foliage", "leaf", "leaves", "tree", "palm", "bush", "vine", "ivy",
			"lightbeam", "light_beam", "lightbulb", "streetlight",
			"porch_light", "ceiling_light", "props_lighting", "light_orange", "light_white",
			"lamp", "glow", "dev/", "effects/", "particle", "/sprites/", "/ui/",
			"characters/", "weapons/", "viewmodels/", "arms/", "glove"
		}};
		for ( const auto veto : path_vetoes )
		{
			if ( lower.find( veto ) != std::string::npos ) return surface_class::skip;
		}
		if ( lower.find( "editor/" ) != std::string::npos ||
			 lower.find( "/tools/" ) != std::string::npos ||
			 lower.find( "materials/_" ) != std::string::npos ||
			 lower.find( "materials/velocity/" ) != std::string::npos ||
			 lower.find( "player/" ) != std::string::npos ||
			 lower.find( "sleeve" ) != std::string::npos ||
			 lower.find( "sticker" ) != std::string::npos ||
			 lower.find( "chicken" ) != std::string::npos ||
			 lower.find( "hostage" ) != std::string::npos )
		{
			return surface_class::skip;
		}

		// Under models/, allow static & dynamic map props (crates, boxes, tarps,
		// cables, fences, doors, arches, towers) while skipping plants/emissives.
		if ( lower.find( "models/" ) != std::string::npos )
		{
			constexpr std::array<std::string_view, 4> prop_vetoes{{
				"plant", "flower", "window_illum", "bulb"
			}};
			for ( const auto pv : prop_vetoes )
			{
				if ( lower.find( pv ) != std::string::npos ) return surface_class::skip;
			}
		}

		// Keep transparency/decal/unlit/self-illum vetoes, but allow opaque
		// blended/reflective world & prop materials (F_BLEND_MODE, F_REFLECTION_TYPE).
		constexpr std::array<std::string_view, 13> flag_vetoes{{
			"F_TRANSLUCENT", "F_ALPHA_TEST", "F_DECAL", "F_OVERLAY",
			"F_SELF_ILLUM", "F_ADDITIVE_BLEND", "F_ADDITIVE",
			"F_UNLIT", "F_DISABLE_Z_BUFFERING", "F_DISABLE_Z_WRITE",
			"F_DEPTH_FEATHER", "F_REFRACTION", "F_TEXTURE_ANIMATION"
		}};
		for ( const auto flag : active_flags )
		{
			for ( const auto veto : flag_vetoes )
			{
				if ( flag == veto ) return surface_class::skip;
			}
		}

		// Extract basename without extension.
		std::string_view base = lower;
		if ( const auto slash = base.find_last_of( '/' ); slash != std::string_view::npos )
		{
			base.remove_prefix( slash + 1 );
		}
		if ( const auto dot = base.find_last_of( '.' ); dot != std::string_view::npos )
		{
			base = base.substr( 0, dot );
		}

		// Explicit floor cues beat generic brick/stone words (e.g. brick_path, brick_floor).
		constexpr std::array<std::string_view, 18> strong_floor{{
			"floor", "ground", "pavement", "sidewalk", "walkway", "road", "street",
			"carpet", "rug", "deck", "asphalt", "cobble", "terrace", "plaza",
			"courtyard", "stair", "step", "roof"
		}};
		for ( const auto w : strong_floor )
		{
			if ( base.find( w ) != std::string_view::npos ) return surface_class::floor;
		}
		if ( has_word_token( base, "path" ) || has_word_token( base, "dirt" ) ||
			 has_word_token( base, "sand" ) || has_word_token( base, "snow" ) ||
			 has_word_token( base, "grass" ) || has_word_token( base, "moss" ) ||
			 has_word_token( base, "gravel" ) || has_word_token( base, "mud" ) ||
			 has_word_token( base, "tile" ) || has_word_token( base, "tiles" ) )
		{
			// Wall words take precedence over bare "tile"/"plaster" wall tiles.
			constexpr std::array<std::string_view, 10> wall_override{{
				"wall", "plaster", "trim", "pillar", "panel", "siding", "facade", "arch", "curb", "ceiling"
			}};
			for ( const auto w : wall_override )
			{
				if ( base.find( w ) != std::string_view::npos ) return surface_class::wall;
			}
			return surface_class::floor;
		}

		// Also check parent folder name for floor/ground when basename is generic.
		if ( lower.find( "/ground/" ) != std::string::npos || lower.find( "/floors/" ) != std::string::npos ||
			 lower.find( "/floor/" ) != std::string::npos )
		{
			if ( base.find( "wall" ) == std::string_view::npos ) return surface_class::floor;
		}

		return surface_class::wall;
	}

	[[nodiscard]] inline bool should_skip_copied_param( std::string_view name ) noexcept
	{
		if ( name.empty( ) || name == "shader" || name == "Shader" ) return true;
		if ( name.starts_with( "g_m" ) ) return true;
		if ( name.find( "Xform" ) != std::string_view::npos ||
			 name.find( "ScaleByModel" ) != std::string_view::npos ||
			 name.find( "TexCoordOffset" ) != std::string_view::npos ||
			 name.find( "TexCoordRotation" ) != std::string_view::npos ||
			 name.find( "Detail" ) != std::string_view::npos ||
			 name.find( "TintMask" ) != std::string_view::npos ||
			 name.find( "Height" ) != std::string_view::npos ||
			 name.find( "Parallax" ) != std::string_view::npos ||
			 name.find( "MipBias" ) != std::string_view::npos )
		{
			return true;
		}
		constexpr std::array<std::string_view, 21> skip_exact{{
			"g_nVisualization", "g_bVertexColorEnabled", "g_bRenderBackfaceNormals",
			"g_flMetalness", "g_tAmbientOcclusion", "g_tAmbientOcclusionTexture",
			"g_flMetalness1", "g_flMetalness2", "g_flMetalness3",
			"g_tMetalness", "g_tMetalness1", "g_tMetalness2", "g_tMetalness3",
			"g_tRoughness", "g_tRoughness1", "g_tRoughness2", "g_tRoughness3",
			"g_tLayer1Roughness", "g_tLayer2Roughness", "g_tNormal",
			"F_DETAIL_TEXTURE"
		}};
		for ( const auto s : skip_exact )
		{
			if ( name == s ) return true;
		}
		return false;
	}

	[[nodiscard]] inline std::string format_kv3_float( float v )
	{
		char buf[ 32 ]{ };
		if ( !std::isfinite( v ) ) v = 0.f;
		std::snprintf( buf, sizeof( buf ), "%.6f", v );
		return std::string( buf );
	}

	// Builds a per-original KV3 material that preserves CS2 lightmaps, blend masks,
	// and all untouched parameters while cleanly overriding texture, tint, scale, and AO.
	[[nodiscard]] inline std::string build_remapped_kv3(
		shader_family family,
		std::string_view original_shader,
		std::span<const captured_param> params,
		const surface_override& ov )
	{
		if ( !ov.enabled || !ov.color_vtex || !ov.normal_vtex || family == shader_family::unsupported )
		{
			return { };
		}

		const float r = std::clamp( ov.tint[ 0 ], 0.f, 1.f );
		const float g = std::clamp( ov.tint[ 1 ], 0.f, 1.f );
		const float b = std::clamp( ov.tint[ 2 ], 0.f, 1.f );
		const float scale = std::clamp( std::isfinite( ov.scale ) ? ov.scale : 1.f, 0.125f, 8.f );

		auto has_param = [ & ]( std::string_view key ) {
			return std::ranges::any_of( params, [ & ]( const captured_param& p ) { return p.name == key; } );
		};

		// Collect names we explicitly override so copied params never duplicate them.
		std::vector<std::string_view> overridden;
		overridden.reserve( 28 );
		auto mark_override = [ & ]( std::string_view k ) { overridden.push_back( k ); };

		std::string shader_name = original_shader.empty( )
			? ( family == shader_family::lightmapped ? "csgo_lightmappedgeneric.vfx"
				: family == shader_family::environment ? "csgo_environment.vfx"
				: "csgo_complex.vfx" )
			: std::string( original_shader );

		std::string out;
		out.reserve( 2048 );
		out += "<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n{\n";
		out += "\tshader = \"" + shader_name + "\"\n";

		auto emit_tex = [ & ]( std::string_view key, const char* tex ) {
			mark_override( key );
			out += "\t";
			out += key;
			out += " = resource:\"";
			out += tex;
			out += "\"\n";
		};
		auto emit_vec4 = [ & ]( std::string_view key, float x, float y, float z, float w ) {
			mark_override( key );
			char buf[ 128 ]{ };
			std::snprintf( buf, sizeof( buf ), "\t%.*s = [%.6f, %.6f, %.6f, %.6f]\n",
				int( key.size( ) ), key.data( ), x, y, z, w );
			out += buf;
		};
		auto emit_vec3 = [ & ]( std::string_view key, float x, float y, float z ) {
			mark_override( key );
			char buf[ 128 ]{ };
			std::snprintf( buf, sizeof( buf ), "\t%.*s = [%.6f, %.6f, %.6f]\n",
				int( key.size( ) ), key.data( ), x, y, z );
			out += buf;
		};
		auto emit_vec2 = [ & ]( std::string_view key, float x, float y ) {
			mark_override( key );
			char buf[ 96 ]{ };
			std::snprintf( buf, sizeof( buf ), "\t%.*s = [%.6f, %.6f]\n",
				int( key.size( ) ), key.data( ), x, y );
			out += buf;
		};
		auto emit_int = [ & ]( std::string_view key, int v ) {
			mark_override( key );
			char buf[ 64 ]{ };
			std::snprintf( buf, sizeof( buf ), "\t%.*s = %d\n", int( key.size( ) ), key.data( ), v );
			out += buf;
		};
		auto emit_float = [ & ]( std::string_view key, float v ) {
			mark_override( key );
			char buf[ 64 ]{ };
			std::snprintf( buf, sizeof( buf ), "\t%.*s = %.6f\n", int( key.size( ) ), key.data( ), v );
			out += buf;
		};

		if ( family == shader_family::lightmapped )
		{
			emit_tex( "g_tColor", ov.color_vtex );
			emit_tex( "g_tLayer1NormalRoughness", ov.normal_vtex );
			emit_vec4( "g_vLayer1Tint", r, g, b, 0.f );
			emit_vec4( "g_vLayer1TexCoordScale", scale, scale, 0.f, 0.f );
			emit_int( "F_TEXTURETRANSFORMS", 1 );
			if ( has_param( "g_tLayer2Color" ) )
			{
				emit_tex( "g_tLayer2Color", ov.color_vtex );
				emit_tex( "g_tLayer2NormalRoughness", ov.normal_vtex );
				emit_vec4( "g_vLayer2Tint", r, g, b, 0.f );
				emit_vec4( "g_vLayer2TexCoordScale", scale, scale, 0.f, 0.f );
			}
			emit_tex( "g_tAmbientOcclusion", k_default_ao );
			if ( ov.metallic_surface )
			{
				emit_int( "F_SPECULAR", 1 );
				emit_int( "F_SPECULAR_CUBE_MAP", 1 );
				emit_float( "g_flMetalness", 0.65f );
			}
			else if ( ov.flat_surface )
			{
				// Smooth satin plastic look with gentle dielectric specular sheen.
				emit_int( "F_SPECULAR", 1 );
				emit_int( "F_SPECULAR_CUBE_MAP", 0 );
				emit_float( "g_flMetalness", 0.0f );
				emit_float( "g_flSpecularScale", 0.45f );
			}
			else
			{
				emit_float( "g_flMetalness", 0.0f );
			}
		}
		else if ( family == shader_family::environment )
		{
			emit_tex( "g_tColor1", ov.color_vtex );
			emit_tex( "g_tNormal1", ov.normal_vtex );
			emit_vec4( "g_vColorTint", r, g, b, 1.f );
			emit_vec4( "g_vTextureColorTint1", 1.f, 1.f, 1.f, 1.f );
			emit_int( "g_nColorCorrectionMode1", 0 );
			emit_vec2( "g_vTexCoordScale1", scale, scale );
			if ( has_param( "g_tColor2" ) )
			{
				emit_tex( "g_tColor2", ov.color_vtex );
				emit_tex( "g_tNormal2", ov.normal_vtex );
				emit_vec4( "g_vTextureColorTint2", 1.f, 1.f, 1.f, 1.f );
				emit_int( "g_nColorCorrectionMode2", 0 );
				emit_vec2( "g_vTexCoordScale2", scale, scale );
			}
			if ( has_param( "g_tColor3" ) )
			{
				emit_tex( "g_tColor3", ov.color_vtex );
				emit_tex( "g_tNormal3", ov.normal_vtex );
				emit_vec4( "g_vTextureColorTint3", 1.f, 1.f, 1.f, 1.f );
				emit_int( "g_nColorCorrectionMode3", 0 );
				emit_vec2( "g_vTexCoordScale3", scale, scale );
			}
			emit_tex( "g_tAmbientOcclusion", k_default_ao );
			emit_float( "g_flMetalness1", ov.metallic_surface ? 0.65f : 0.0f );
			if ( has_param( "g_tColor2" ) ) emit_float( "g_flMetalness2", ov.metallic_surface ? 0.65f : 0.0f );
		}
		else // complex / vertexlit
		{
			emit_tex( "g_tColor", ov.color_vtex );
			emit_tex( "g_tNormal", ov.normal_vtex );
			emit_vec3( "g_vColorTint", r, g, b );
			emit_vec2( "g_vTexCoordScale", scale, scale );
			emit_int( "F_TEXTURETRANSFORMS", 1 );
			emit_tex( "g_tAmbientOcclusion", k_default_ao );
			if ( ov.metallic_surface )
			{
				emit_int( "F_SPECULAR", 1 );
				emit_int( "F_SPECULAR_CUBE_MAP", 1 );
				emit_float( "g_flMetalness", 0.65f );
			}
			else
			{
				emit_int( "F_SPECULAR", 0 );
				emit_float( "g_flMetalness", 0.0f );
			}
		}

		// Copy all remaining non-overridden original parameters verbatim.
		for ( const auto& p : params )
		{
			if ( should_skip_copied_param( p.name ) ) continue;
			if ( std::ranges::find( overridden, std::string_view( p.name ) ) != overridden.end( ) ) continue;

			switch ( p.kind )
			{
			case captured_param_kind::resource:
				if ( !p.str_val.empty( ) )
				{
					out += "\t" + p.name + " = resource:\"" + strip_compiled_suffix( p.str_val ) + "\"\n";
				}
				break;
			case captured_param_kind::integer:
			case captured_param_kind::boolean:
				out += "\t" + p.name + " = " + std::to_string( p.int_val ) + "\n";
				break;
			case captured_param_kind::floating:
				out += "\t" + p.name + " = " + format_kv3_float( p.vec[ 0 ] ) + "\n";
				break;
			case captured_param_kind::vector4:
			{
				char buf[ 128 ]{ };
				std::snprintf( buf, sizeof( buf ), "\t%s = [%.6f, %.6f, %.6f, %.6f]\n",
					p.name.c_str( ),
					std::isfinite( p.vec[ 0 ] ) ? p.vec[ 0 ] : 0.f,
					std::isfinite( p.vec[ 1 ] ) ? p.vec[ 1 ] : 0.f,
					std::isfinite( p.vec[ 2 ] ) ? p.vec[ 2 ] : 0.f,
					std::isfinite( p.vec[ 3 ] ) ? p.vec[ 3 ] : 0.f );
				out += buf;
				break;
			}
			case captured_param_kind::string:
				if ( !p.str_val.empty( ) )
				{
					out += "\t" + p.name + " = \"" + p.str_val + "\"\n";
				}
				break;
			default:
				break;
			}
		}

		out += "}\n";
		return out;
	}

	// Builds a single global flat or metallic world override material on csgo_complex.vfx.
	// Metallic uses high metalness (0.85) + smooth gloss roughness texture + specular cubemap
	// so surfaces show crisp metallic reflections without collapsing to pitch black.
	[[nodiscard]] inline std::string build_global_override_kv3( world_material_mode mode, float r, float g, float b )
	{
		const bool metallic = ( mode == world_material_mode::metallic );
		const float cr = std::clamp( std::isfinite( r ) ? r : 1.f, 0.f, 1.f );
		const float cg = std::clamp( std::isfinite( g ) ? g : 1.f, 0.f, 1.f );
		const float cb = std::clamp( std::isfinite( b ) ? b : 1.f, 0.f, 1.f );
		const float level = metallic ? 0.82f : 0.92f;
		char buf[ 1024 ]{ };
		if ( metallic )
		{
			std::snprintf( buf, sizeof( buf ),
				"<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n"
				"{\n"
				"\tshader = \"csgo_complex.vfx\"\n"
				"\tF_SPECULAR = 1\n"
				"\tF_SPECULAR_CUBE_MAP = 1\n"
				"\tg_vColorTint = [%.4f, %.4f, %.4f]\n"
				"\tg_flModelTintAmount = 0.0\n"
				"\tg_flMetalness = 0.85\n"
				"\tg_flSpecularScale = 1.5\n"
				"\tg_bFogEnabled = 1\n"
				"\tg_tColor = resource:\"%s\"\n"
				"\tg_tNormal = resource:\"%s\"\n"
				"\tg_tRoughness = resource:\"%s\"\n"
				"\tg_tAmbientOcclusion = resource:\"%s\"\n"
				"}\n",
				cr * level, cg * level, cb * level,
				k_default_white,
				k_default_normal_metallic,
				k_default_roughness_gloss,
				k_default_ao );
		}
		else
		{
			// Sleek glossy/satin plastic on csgo_complex.vfx: vibrant albedo with clean
			// dielectric specular sheen & subtle environment cubemap highlight (not mirror chrome).
			std::snprintf( buf, sizeof( buf ),
				"<!-- kv3 encoding:text:version{e21c7f3c-8a33-41c5-9977-a76d3a32aa0d} format:generic:version{7412167c-06e9-4698-aff2-e63eb59037e7} -->\n"
				"{\n"
				"\tshader = \"csgo_complex.vfx\"\n"
				"\tF_SPECULAR = 1\n"
				"\tF_SPECULAR_CUBE_MAP = 1\n"
				"\tg_vColorTint = [%.4f, %.4f, %.4f]\n"
				"\tg_flModelTintAmount = 0.0\n"
				"\tg_flMetalness = 0.06\n"
				"\tg_flSpecularScale = 0.70\n"
				"\tg_bFogEnabled = 1\n"
				"\tg_tColor = resource:\"%s\"\n"
				"\tg_tNormal = resource:\"%s\"\n"
				"\tg_tRoughness = resource:\"%s\"\n"
				"\tg_tAmbientOcclusion = resource:\"%s\"\n"
				"}\n",
				cr * level, cg * level, cb * level,
				k_default_white,
				k_default_normal_metallic,
				k_default_roughness_gloss,
				k_default_ao );
		}
		return std::string( buf );
	}

	// Lock-free open-addressing lookup table (single main-thread writer, multi-thread
	// lock-free render-thread readers) + fixed discovery ring for misses.
	template <std::size_t Slots = 16384, std::size_t MaxProbe = 64, std::size_t DiscoverySlots = 4096>
	class material_lookup_table {
		static_assert( ( Slots & ( Slots - 1 ) ) == 0, "Slots must be power of two" );
		static_assert( ( DiscoverySlots & ( DiscoverySlots - 1 ) ) == 0, "DiscoverySlots must be power of two" );

		struct slot_t {
			std::atomic<std::uintptr_t> key{ 0 };
			std::atomic<std::uintptr_t> replacement{ 0 };
		};

		std::array<slot_t, Slots> table_{ };
		std::array<std::atomic<std::uintptr_t>, DiscoverySlots> discovered_{ };

		[[nodiscard]] static std::size_t hash_ptr( std::uintptr_t ptr ) noexcept
		{
			return static_cast<std::size_t>( ( static_cast<std::uint64_t>( ptr ) * 0x9E3779B97F4A7C15ull ) >> 50 );
		}

	public:
		// Lock-free render-thread lookup. On miss, records pointer in discovery ring and returns 0.
		[[nodiscard]] std::uintptr_t lookup_or_discover( std::uintptr_t material ) noexcept
		{
			if ( !material ) return 0;
			const std::size_t start = hash_ptr( material );
			for ( std::size_t probe = 0; probe < MaxProbe; ++probe )
			{
				const auto& slot = table_[ ( start + probe ) & ( Slots - 1 ) ];
				const auto k = slot.key.load( std::memory_order_acquire );
				if ( k == material )
				{
					return slot.replacement.load( std::memory_order_acquire );
				}
				if ( !k ) break;
			}
			discovered_[ start & ( DiscoverySlots - 1 ) ].store( material, std::memory_order_relaxed );
			return 0;
		}

		// Main-thread only: insert or update replacement for `material` (0 = classified as skip).
		bool insert_or_update( std::uintptr_t material, std::uintptr_t replacement ) noexcept
		{
			if ( !material ) return false;
			const std::size_t start = hash_ptr( material );
			for ( std::size_t probe = 0; probe < MaxProbe; ++probe )
			{
				auto& slot = table_[ ( start + probe ) & ( Slots - 1 ) ];
				const auto k = slot.key.load( std::memory_order_relaxed );
				if ( k == material )
				{
					slot.replacement.store( replacement, std::memory_order_release );
					return true;
				}
				if ( !k )
				{
					slot.replacement.store( replacement, std::memory_order_relaxed );
					slot.key.store( material, std::memory_order_release );
					return true;
				}
			}
			return false;
		}

		// Main-thread only: checks if `material` already has a slot.
		[[nodiscard]] bool contains( std::uintptr_t material ) const noexcept
		{
			if ( !material ) return false;
			const std::size_t start = hash_ptr( material );
			for ( std::size_t probe = 0; probe < MaxProbe; ++probe )
			{
				const auto k = table_[ ( start + probe ) & ( Slots - 1 ) ].key.load( std::memory_order_relaxed );
				if ( k == material ) return true;
				if ( !k ) break;
			}
			return false;
		}

		// Main-thread only: drains up to `max_items` unique discovered pointers.
		template <typename Fn>
		void drain_discovered( Fn&& callback )
		{
			for ( auto& cell : discovered_ )
			{
				const auto ptr = cell.exchange( 0, std::memory_order_relaxed );
				if ( ptr ) callback( ptr );
			}
		}

		// Main-thread only: zeroes all replacement values while preserving keys so
		// concurrent lock-free render-thread probes never see probing holes.
		void clear_replacements( ) noexcept
		{
			for ( auto& slot : table_ )
			{
				slot.replacement.store( 0, std::memory_order_release );
			}
		}

		// Main-thread only: clears all slots and pending discoveries (only when feature is idle).
		void clear( ) noexcept
		{
			for ( auto& slot : table_ )
			{
				slot.key.store( 0, std::memory_order_relaxed );
				slot.replacement.store( 0, std::memory_order_relaxed );
			}
			for ( auto& cell : discovered_ )
			{
				cell.store( 0, std::memory_order_relaxed );
			}
		}
	};
} // namespace features::world::detail
