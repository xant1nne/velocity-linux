#include <core/features/world/atmosphere.hpp>
#include <core/settings.hpp>
#include <algorithm>
#include <functional>
#include <vector>

namespace features::world::atmosphere {
	namespace {
		struct saved {
			const void* key{};
			std::function<void( )> restore;
		};

		std::vector<saved> g_snapshot{};
		int g_applied{ -1 };

		bool recorded( const void* key )
		{
			return std::any_of( g_snapshot.begin( ), g_snapshot.end( ),
								[ key ]( const saved& s ) { return s.key == key; } );
		}

		void set_toggle( xui::setting& s, bool enabled )
		{
			if ( !recorded( &s ) )
			{
				g_snapshot.push_back( { &s, [ p = &s, v = s.value, b = s.bind.active ]( ) {
					p->value = v;
					p->bind.active = b;
				} } );
			}
			s.value = enabled;
			s.bind.active = enabled;
		}

		template <typename T>
		void set_raw( T& field, T value )
		{
			if ( !recorded( &field ) )
			{
				g_snapshot.push_back( { &field, [ p = &field, v = field ]( ) { *p = v; } } );
			}
			field = value;
		}

		template <typename T>
		void set_val( config::val<T>& field, T value ) { set_raw( field.value, value ); }
		void set_col( config::col& field, xdraw::color value ) { set_raw( field.value, value ); }

		xdraw::color rgb( int r, int g, int b, int a = 255 )
		{
			return xdraw::color{ static_cast<std::uint8_t>( r ), static_cast<std::uint8_t>( g ),
								 static_cast<std::uint8_t>( b ), static_cast<std::uint8_t>( a ) };
		}

		void restore_snapshot( )
		{
			for ( auto it = g_snapshot.rbegin( ); it != g_snapshot.rend( ); ++it )
			{
				it->restore( );
			}
			g_snapshot.clear( );
		}

		void reset_neutral( )
		{
			auto& sc = settings::g_world.m_scene;
			auto& w = settings::g_world.m_weather;
			auto& pp = settings::g_misc.m_post_process;

			set_toggle( sc.skybox.custom_color, false );
			set_toggle( sc.world_setting, false );
			set_toggle( sc.lighting, false );
			set_toggle( sc.bloom, false );
			set_toggle( sc.exposure_lock, false );
			set_toggle( w.enabled, false );
			set_toggle( w.fog_enabled, false );
			set_toggle( settings::g_misc.m_removals.remove_fog, true );

			set_val( pp.style_preset, 0 );
			set_toggle( pp.gpu_bloom.enabled, false );
			set_toggle( pp.color_grading.enabled, false );
			set_toggle( pp.vignette.enabled, false );
			set_toggle( pp.god_rays.enabled, false );
			set_toggle( pp.rain_droplets.enabled, false );
			set_toggle( pp.film_grain.enabled, false );
		}
	} // namespace

	void apply( int preset )
	{
		preset = std::clamp( preset, 0, k_count - 1 );
		if ( preset == g_applied ) return;
		g_applied = preset;

		if ( preset == off )
		{
			restore_snapshot( );
			return;
		}

		reset_neutral( );

		auto& sc = settings::g_world.m_scene;
		auto& w = settings::g_world.m_weather;
		auto& pp = settings::g_misc.m_post_process;

		switch ( preset )
		{
		case real_night:
			set_toggle( sc.skybox.custom_color, true );
			set_col( sc.skybox.skybox_color, rgb( 18, 24, 48 ) );
			set_toggle( sc.world_setting, true );
			set_col( sc.world_color, rgb( 55, 65, 95 ) );
			set_toggle( sc.lighting, true );
			set_col( sc.lighting_color, rgb( 95, 120, 185 ) );
			set_val( sc.lighting_intensity, 0.55f );
			set_toggle( sc.exposure_lock, true );
			set_val( sc.exposure_value, 0.60f );

			set_toggle( settings::g_misc.m_removals.remove_fog, false );
			set_toggle( w.fog_enabled, true );
			set_val( w.fog_density, 0.35f );
			set_val( w.fog_anisotropy, 0.25f );
			set_val( w.fog_start, 600.0f );
			set_val( w.fog_draw_distance, 6500.0f );
			set_col( w.fog_color, rgb( 16, 22, 38 ) );

			set_toggle( w.enabled, true );
			set_raw( w.type.value, settings::world::weather::weather_type::stars );
			set_col( w.color, rgb( 175, 200, 255, 210 ) );
			set_val( w.density, 1.1f );

			set_toggle( pp.gpu_bloom.enabled, true );
			set_val( pp.gpu_bloom.intensity, 0.55f );
			set_val( pp.gpu_bloom.threshold, 0.65f );
			set_col( pp.gpu_bloom.tint, rgb( 185, 210, 255 ) );

			set_toggle( pp.color_grading.enabled, true );
			set_val( pp.color_grading.exposure, -0.35f );
			set_val( pp.color_grading.contrast, 1.14f );
			set_val( pp.color_grading.saturation, 0.92f );
			set_val( pp.color_grading.temperature, -0.25f );
			set_val( pp.color_grading.shadows, -0.18f );

			set_toggle( pp.vignette.enabled, true );
			set_val( pp.vignette.strength, 0.55f );
			set_val( pp.vignette.size, 0.58f );
			set_col( pp.vignette.color, rgb( 4, 6, 14 ) );
			break;

		case neon:
			set_toggle( sc.skybox.custom_color, true );
			set_col( sc.skybox.skybox_color, rgb( 135, 35, 195 ) );
			set_toggle( sc.world_setting, true );
			set_col( sc.world_color, rgb( 80, 75, 130 ) );
			set_toggle( sc.lighting, true );
			set_col( sc.lighting_color, rgb( 125, 175, 255 ) );
			set_val( sc.lighting_intensity, 0.95f );
			set_toggle( sc.exposure_lock, true );
			set_val( sc.exposure_value, 0.80f );

			set_toggle( settings::g_misc.m_removals.remove_fog, false );
			set_toggle( w.fog_enabled, true );
			set_val( w.fog_density, 0.30f );
			set_val( w.fog_anisotropy, 0.30f );
			set_val( w.fog_start, 500.0f );
			set_val( w.fog_draw_distance, 5500.0f );
			set_col( w.fog_color, rgb( 95, 24, 135 ) );

			set_val( pp.style_preset, 2 ); // cyberpunk
			set_val( pp.preset_strength, 0.65f );

			set_toggle( pp.gpu_bloom.enabled, true );
			set_val( pp.gpu_bloom.intensity, 1.05f );
			set_val( pp.gpu_bloom.threshold, 0.52f );
			set_val( pp.gpu_bloom.radius, 1.6f );
			set_col( pp.gpu_bloom.tint, rgb( 220, 145, 255 ) );

			set_toggle( pp.color_grading.enabled, true );
			set_val( pp.color_grading.exposure, -0.10f );
			set_val( pp.color_grading.contrast, 1.18f );
			set_val( pp.color_grading.saturation, 1.25f );
			set_val( pp.color_grading.vibrance, 0.45f );

			set_toggle( pp.vignette.enabled, true );
			set_val( pp.vignette.strength, 0.45f );
			set_col( pp.vignette.color, rgb( 18, 4, 28 ) );
			break;

		case blood_moon:
			set_toggle( sc.skybox.custom_color, true );
			set_col( sc.skybox.skybox_color, rgb( 165, 24, 32 ) );
			set_toggle( sc.world_setting, true );
			set_col( sc.world_color, rgb( 85, 42, 46 ) );
			set_toggle( sc.lighting, true );
			set_col( sc.lighting_color, rgb( 215, 65, 65 ) );
			set_val( sc.lighting_intensity, 0.75f );
			set_toggle( sc.exposure_lock, true );
			set_val( sc.exposure_value, 0.72f );

			set_toggle( settings::g_misc.m_removals.remove_fog, false );
			set_toggle( w.fog_enabled, true );
			set_val( w.fog_density, 0.42f );
			set_val( w.fog_anisotropy, 0.30f );
			set_val( w.fog_start, 350.0f );
			set_val( w.fog_draw_distance, 4600.0f );
			set_col( w.fog_color, rgb( 88, 12, 16 ) );

			set_toggle( pp.gpu_bloom.enabled, true );
			set_val( pp.gpu_bloom.intensity, 0.85f );
			set_val( pp.gpu_bloom.threshold, 0.55f );
			set_col( pp.gpu_bloom.tint, rgb( 255, 85, 85 ) );

			set_toggle( pp.color_grading.enabled, true );
			set_val( pp.color_grading.exposure, -0.25f );
			set_val( pp.color_grading.contrast, 1.22f );
			set_val( pp.color_grading.saturation, 1.10f );
			set_val( pp.color_grading.temperature, 0.25f );
			set_val( pp.color_grading.shadows, -0.20f );

			set_toggle( pp.vignette.enabled, true );
			set_val( pp.vignette.strength, 0.65f );
			set_val( pp.vignette.size, 0.52f );
			set_col( pp.vignette.color, rgb( 28, 2, 4 ) );
			break;

		case summer_night:
			set_toggle( sc.skybox.custom_color, true );
			set_col( sc.skybox.skybox_color, rgb( 48, 56, 112 ) );
			set_toggle( sc.world_setting, true );
			set_col( sc.world_color, rgb( 105, 112, 148 ) );
			set_toggle( sc.lighting, true );
			set_col( sc.lighting_color, rgb( 170, 165, 225 ) );
			set_val( sc.lighting_intensity, 0.82f );
			set_toggle( sc.exposure_lock, true );
			set_val( sc.exposure_value, 0.75f );

			set_toggle( settings::g_misc.m_removals.remove_fog, true );
			set_toggle( w.fog_enabled, false );

			set_toggle( w.enabled, true );
			set_raw( w.type.value, settings::world::weather::weather_type::stars );
			set_col( w.color, rgb( 255, 220, 170, 220 ) );
			set_val( w.density, 1.2f );

			set_toggle( pp.gpu_bloom.enabled, true );
			set_val( pp.gpu_bloom.intensity, 0.50f );
			set_val( pp.gpu_bloom.threshold, 0.68f );
			set_col( pp.gpu_bloom.tint, rgb( 255, 225, 195 ) );

			set_toggle( pp.color_grading.enabled, true );
			set_val( pp.color_grading.exposure, -0.08f );
			set_val( pp.color_grading.contrast, 1.08f );
			set_val( pp.color_grading.saturation, 1.12f );
			set_val( pp.color_grading.vibrance, 0.28f );
			set_val( pp.color_grading.temperature, 0.14f );

			set_toggle( pp.vignette.enabled, true );
			set_val( pp.vignette.strength, 0.35f );
			set_col( pp.vignette.color, rgb( 10, 12, 26 ) );
			break;

		default:
			break;
		}
	}

} // namespace features::world::atmosphere
