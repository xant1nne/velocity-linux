#include <pch/platform.hpp>
#include <core/settings.hpp>
#include <core/systems/materials.hpp>
#include <core/features/world/world_material.hpp>
#include <core/rendering/rendering.hpp>
namespace rendering {

	void menu::draw_world( float group_w ) const
	{
		auto& w = settings::g_world;

		const auto wx = this->m_x;
		const auto wy = this->m_y;
		const auto content_x = this->m_body_x;
		const auto body_y = this->m_body_y;
		const auto content_w = this->m_body_w;
		const auto col_w = ( content_w - tokens::gap ) * 0.5f;
		const auto right_x = content_x + col_w + tokens::gap;

		const auto subtab = this->m_subtab;

		xui::layout::set_cursor( content_x - wx, body_y - wy );

		if ( subtab == 0 )
		{
			auto& item = settings::g_esp.m_item;
			auto& proj = settings::g_esp.m_projectile;
			auto& other = settings::g_esp.m_other;

			constexpr const char* display_types[]{ "text", "icon", "text + icon" };
			constexpr const char* cham_material_names[]{
				"flat", "metallic", "latex", "glow", "bloom", "outlines", "wireframe", "liquid", "electric", "hologram"
			};
			constexpr auto cham_material_count = static_cast<int>( settings::esp::cham_ids::count );

			auto draw_chams_layer = [ & ]( const char* label, const char* popup_id,
										   settings::esp::chams_layer& layer ) {
				xui::checkbox( label, layer.enabled );
				if ( xui::begin_popup( popup_id, 220.0f ) )
				{
					xui::combo( "material", layer.material.value, cham_material_names, cham_material_count );
					xui::checkbox( "through walls", layer.ignorez );
					xui::color_picker( "color", layer.color );
					xui::end_popup( );
				}
			};

			xui::layout::set_cursor( content_x - wx, body_y - wy );

			if ( xui::begin_child( "##esp_items", col_w ) )
			{
				static int item_group{ };
				xui::combo( "group##item_sel", item_group, settings::esp::item::k_group_names,
							settings::esp::item::k_group_count );

				xui::layout::separator( );

				xui::checkbox( "item esp", item.m_overlay.group_toggle( item_group ) );
				if ( xui::begin_popup( "##ie_grp_cfg", 220.0f ) )
				{
					auto& g = item.m_overlay.groups[ item_group ];

					char id_d[ 32 ]{ }, id_m[ 32 ]{ }, id_t[ 32 ]{ }, id_i[ 32 ]{ };
					std::snprintf( id_d, sizeof( id_d ), "display##ie%d", item_group );
					std::snprintf( id_m, sizeof( id_m ), "max dist##ie%d", item_group );
					std::snprintf( id_t, sizeof( id_t ), "text color##ie%d", item_group );
					std::snprintf( id_i, sizeof( id_i ), "icon color##ie%d", item_group );

					xui::combo( id_d, g.display.value, display_types, 3 );
					xui::slider_float( id_m, g.max_distance, 1.0f, 200.0f, "%.0fm" );
					xui::color_picker( id_t, g.text_color );
					xui::color_picker( id_i, g.icon_color );
					xui::end_popup( );
				}

				xui::checkbox( "item chams", item.m_chams.group_toggle( item_group ) );
				if ( xui::begin_popup( "##ic_grp_cfg", 220.0f ) )
				{
					auto& g = item.m_chams.groups[ item_group ];

					char id_p[ 48 ]{ }, id_pp[ 48 ]{ }, id_s[ 48 ]{ }, id_sp[ 48 ]{ };
					std::snprintf( id_p, sizeof( id_p ), "primary##ic%d", item_group );
					std::snprintf( id_pp, sizeof( id_pp ), "##ic_p%d", item_group );
					std::snprintf( id_s, sizeof( id_s ), "secondary##ic%d", item_group );
					std::snprintf( id_sp, sizeof( id_sp ), "##ic_s%d", item_group );

					draw_chams_layer( id_p, id_pp, g.primary );
					draw_chams_layer( id_s, id_sp, g.secondary );
					xui::end_popup( );
				}

				xui::checkbox( "item glow", item.m_glow.group_toggle( item_group ) );
				if ( xui::begin_popup( "##ig_grp_cfg", 220.0f ) )
				{
					char id[ 32 ]{ };
					std::snprintf( id, sizeof( id ), "color##ig%d", item_group );
					xui::color_picker( id, item.m_glow.groups[ item_group ].color );
					xui::end_popup( );
				}

				xui::end_child( );
			}

			xui::layout::set_cursor( right_x - wx, body_y - wy );

			if ( xui::begin_child( "##esp_projectiles", col_w ) )
			{
				static auto proj_group{ 0 };
				xui::combo( "group##proj_sel", proj_group, settings::esp::projectile::k_group_names,
							settings::esp::projectile::k_group_count );

				xui::layout::separator( );

				const auto is_inferno = ( proj_group == 5 );

				xui::checkbox( is_inferno ? "inferno esp" : "projectile esp",
							   proj.m_overlay.group_toggle( proj_group ) );

				if ( !is_inferno )
				{
					if ( xui::begin_popup( "##pe_grp_cfg", 220.0f ) )
					{
						auto& g = proj.m_overlay.groups[ proj_group ];

						char id_d[ 32 ]{ }, id_m[ 32 ]{ }, id_t[ 32 ]{ }, id_i[ 32 ]{ };
						std::snprintf( id_d, sizeof( id_d ), "display##pe%d", proj_group );
						std::snprintf( id_m, sizeof( id_m ), "max dist##pe%d", proj_group );
						std::snprintf( id_t, sizeof( id_t ), "text color##pe%d", proj_group );
						std::snprintf( id_i, sizeof( id_i ), "icon color##pe%d", proj_group );

						xui::combo( id_d, g.display.value, display_types, 3 );
						xui::slider_float( id_m, g.max_distance, 1.0f, 200.0f, "%.0fm" );
						xui::color_picker( id_t, g.text_color );
						xui::color_picker( id_i, g.icon_color );
						xui::end_popup( );
					}
				}
				else
				{
					if ( xui::begin_popup( "##inferno_cfg", 220.0f ) )
					{
						xui::checkbox( "3d fire area##inf", proj.m_overlay.m_infernos.area_3d );
						if ( proj.m_overlay.m_infernos.area_3d.value )
						{
							xui::slider_float( "3d height##inf", proj.m_overlay.m_infernos.area_3d_height, 16.0f, 96.0f,
											   "%.0fu" );
						}
						xui::color_picker( "fill color##inf", proj.m_overlay.m_infernos.fill_color );
						xui::color_picker( "outline color##inf", proj.m_overlay.m_infernos.outline_color );
						xui::slider_float( "outline thickness##inf", proj.m_overlay.m_infernos.outline_thickness, 0.5f,
										   5.0f, "%.1f" );
						xui::checkbox( "glow##inf", proj.m_overlay.m_infernos.glow );
						xui::slider_float( "glow strength##inf", proj.m_overlay.m_infernos.glow_strength, 0.1f, 1.0f,
										   "%.2f" );
						xui::end_popup( );
					}
				}

				const auto indicator_id = proj_group == 0 ? 0 : proj_group == 3 ? 1 : proj_group == 5 ? 2 : -1;
				if ( indicator_id >= 0 )
				{
					xui::checkbox( is_inferno ? "indicator" : "landing indicator",
								   proj.m_overlay.m_indicator.get_group( indicator_id ).enabled );
					if ( xui::begin_popup( "##ind_grp_cfg", 220.0f ) )
					{
						auto& g = proj.m_overlay.m_indicator.get_group( indicator_id );

						char id_a[ 32 ]{ }, id_i[ 32 ]{ }, id_b[ 32 ]{ }, id_g[ 32 ]{ }, id_gs[ 32 ]{ };
						std::snprintf( id_a, sizeof( id_a ), "arc color##ind%d", indicator_id );
						std::snprintf( id_i, sizeof( id_i ), "icon color##ind%d", indicator_id );
						std::snprintf( id_b, sizeof( id_b ), "background##ind%d", indicator_id );
						std::snprintf( id_g, sizeof( id_g ), "glow##ind%d", indicator_id );
						std::snprintf( id_gs, sizeof( id_gs ), "glow strength##ind%d", indicator_id );

						xui::color_picker( id_a, g.arc_color );
						xui::color_picker( id_i, g.icon_color );
						xui::color_picker( id_b, g.background_color );
						xui::checkbox( id_g, g.glow );
						xui::slider_float( id_gs, g.glow_strength, 0.1f, 1.0f, "%.2f" );
						xui::end_popup( );
					}
				}

				xui::end_child( );
			}

			if ( xui::begin_child( "##esp_other", col_w ) )
			{
				xui::checkbox( "bomb timer", other.bomb_timer );
				xui::checkbox( "spectator list", other.spectator_list );

				xui::end_child( );
			}
		}

		if ( subtab == 1 )
		{
			auto& scene = w.m_scene;
			auto& weather = w.m_weather;
			auto& pp = settings::g_misc.m_post_process;

			if ( xui::begin_child( "##world_ambience_left", col_w ) )
			{
				xui::checkbox( "skybox material", scene.skybox.custom_skybox );
				if ( xui::begin_popup( "##skybox_popup", 220.0f ) )
				{
					const auto names = systems::materials::skybox_names( );
					xui::combo( "skybox", scene.skybox.selected_skybox.value, names.data( ), int( names.size( ) ) );
					xui::end_popup( );
				}

				xui::checkbox( "skybox color", scene.skybox.custom_color );
				if ( xui::begin_popup( "##skycolor_popup", 220.0f ) )
				{
					xui::color_picker( "sky color", scene.skybox.skybox_color, 0.0f, false );
					xui::color_picker( "cloud color", scene.skybox.cloud_color );
					xui::color_picker( "sun color", scene.skybox.sun_color );
					xui::end_popup( );
				}

				xui::checkbox( "world color", scene.world_setting );
				if ( xui::begin_popup( "##worldcolor_popup", 220.0f ) )
				{
					xui::color_picker( "color##world", scene.world_color );
					xui::end_popup( );
				}

				xui::checkbox( "world material", scene.world_material_enabled );
				if ( xui::begin_popup( "##worldmat_popup", 240.0f ) )
				{
					constexpr const char* mat_modes[]{ "texture remap", "plastic", "metallic" };
					xui::combo( "mode##worldmat", scene.world_material_mode.value, mat_modes, 3 );
					if ( scene.world_material_mode.value == 0 )
					{
						const auto presets = features::world::world_material_preset_names( );
						xui::combo( "walls##worldmat", scene.world_wall_preset.value, presets.data( ), int( presets.size( ) ) );
						if ( scene.world_wall_preset.value > 0 )
						{
							xui::color_picker( "wall tint##worldmat", scene.world_wall_tint, 0.0f, false );
							xui::slider_float( "wall scale##worldmat", scene.world_wall_scale, 0.25f, 4.0f, "%.2fx" );
						}
						xui::combo( "floors##worldmat", scene.world_floor_preset.value, presets.data( ), int( presets.size( ) ) );
						if ( scene.world_floor_preset.value > 0 )
						{
							xui::color_picker( "floor tint##worldmat", scene.world_floor_tint, 0.0f, false );
							xui::slider_float( "floor scale##worldmat", scene.world_floor_scale, 0.25f, 4.0f, "%.2fx" );
						}
					}
					else
					{
						xui::color_picker( "material color##worldmat", scene.world_override_color, 0.0f, false );
					}
					xui::end_popup( );
				}

				xui::checkbox( "lighting", scene.lighting );
				if ( xui::begin_popup( "##lighting_popup", 220.0f ) )
				{
					xui::slider_float( "intensity##light", scene.lighting_intensity, 0.0f, 2.0f, "%.2f" );
					xui::color_picker( "color##light", scene.lighting_color, 0.0f, false );
					xui::end_popup( );
				}

				xui::layout::separator( );

				xui::checkbox( "weather", weather.enabled );
				if ( xui::begin_popup( "##weather_popup", 230.0f ) )
				{
					constexpr const char* weather_types[]{ "snow", "rain", "stars" };
					xui::combo( "type", weather.type.value, weather_types, 3 );
					xui::slider_float( "density##weather", weather.density, 0.2f, 2.0f, "%.2fx" );
					xui::slider_float( "particle size##weather", weather.particle_size, 0.4f, 2.5f, "%.2fx" );
					xui::slider_float( "fall speed##weather", weather.fall_speed, 0.3f, 2.5f, "%.2fx" );
					xui::color_picker( "color##weather", weather.color );
					xui::end_popup( );
				}

				xui::checkbox( "wind", weather.wind );
				if ( xui::begin_popup( "##wind_popup", 220.0f ) )
				{
					xui::slider_float( "strength##wind", weather.wind_strength, 0.0f, 5.0f, "%.1f" );
					xui::slider_float( "direction##wind", weather.wind_direction, 0.0f, 360.0f, "%.0f" );
					xui::slider_float( "turbulence##wind", weather.wind_turbulence, 0.0f, 5.0f, "%.1f" );
					xui::end_popup( );
				}

				xui::checkbox( "remove horizon fog", settings::g_misc.m_removals.remove_fog );
				xui::checkbox( "fog", weather.fog_enabled );
				if ( xui::begin_popup( "##fog_popup", 220.0f ) )
				{
					xui::slider_float( "density##fog", weather.fog_density, 0.0f, 1.0f, "%.2f" );
					xui::slider_float( "anisotropy", weather.fog_anisotropy, 0.0f, 1.0f, "%.2f" );
					xui::slider_float( "start distance", weather.fog_start, 0.0f, 8000.0f, "%.0f" );
					xui::slider_float( "draw distance", weather.fog_draw_distance, 500.0f, 20000.0f, "%.0f" );
					xui::color_picker( "color##fog", weather.fog_color );
					xui::end_popup( );
				}

				xui::checkbox( "surface effects", weather.surface_effects );
				if ( xui::begin_popup( "##surface effects_popup", 220.0f ) )
				{
					constexpr const char* surface_types[]{ "wetness", "frost" };
					xui::combo( "mode##surface", weather.surface_mode.value, surface_types, 2 );
					if ( weather.surface_mode.value == decltype( weather.surface_mode.value )::frost )
					{
						xui::slider_float( "coverage##frost", weather.frost_coverage, 0.0f, 1.0f, "%.2f" );
						xui::slider_float( "grow time##frost", weather.frost_grow_time, 0.0f, 15.0f, "%.1f s" );
					}
					else
					{
						xui::slider_float( "density##wet", weather.wetness_density, 0.0f, 5.0f, "%.1f" );
						xui::slider_float( "speed##wet", weather.wetness_speed, 0.0f, 3.0f, "%.1f" );
					}
					xui::end_popup( );
				}

				xui::layout::separator( );

				xui::checkbox( "world bloom", scene.bloom );
				if ( xui::begin_popup( "##bloom_popup", 220.0f ) )
				{
					xui::slider_float( "value##bloom", scene.bloom_value, 0.0f, 3.0f, "%.2f" );
					xui::end_popup( );
				}

				xui::checkbox( "world gamma", scene.gamma );
				if ( xui::begin_popup( "##gamma_popup", 220.0f ) )
				{
					xui::slider_float( "value##gamma", scene.gamma_value, 0.5f, 5.0f, "%.1f" );
					xui::end_popup( );
				}

				xui::checkbox( "exposure lock", scene.exposure_lock );
				if ( xui::begin_popup( "##exposure_popup", 220.0f ) )
				{
					xui::slider_float( "factor##exp", scene.exposure_value, 0.1f, 2.5f, "%.2fx" );
					xui::end_popup( );
				}

				xui::checkbox( "depth of field", scene.dof );
				if ( xui::begin_popup( "##dof_popup", 220.0f ) )
				{
					xui::slider_float( "near blurry", scene.dof_near_blurry, 0.0f, 50.0f, "%.0f" );
					xui::slider_float( "near crisp", scene.dof_near_crisp, 0.0f, 100.0f, "%.0f" );
					xui::slider_float( "far crisp", scene.dof_far_crisp, 100.0f, 2000.0f, "%.0f" );
					xui::slider_float( "far blurry", scene.dof_far_blurry, 200.0f, 5000.0f, "%.0f" );
					xui::end_popup( );
				}

				xui::end_child( );
			}

			xui::layout::set_cursor( right_x - wx, body_y - wy );

			if ( xui::begin_child( "##world_ambience_right", col_w ) )
			{
				constexpr const char* preset_names[]{
					"none", "vibrant", "cyberpunk", "cinema", "noir",
					"sunset", "arctic", "vaporwave", "night vision", "bleach bypass"
				};
				xui::combo( "style preset##pp", pp.style_preset.value, preset_names, 10 );
				if ( pp.style_preset.value > 0 )
				{
					xui::slider_float( "preset blend##pp", pp.preset_strength, 0.05f, 1.0f, "%.2f" );
				}

				xui::layout::separator( );

				xui::checkbox( "motion blur", pp.motion_blur.enabled );
				if ( xui::begin_popup( "##mblur_popup", 240.0f ) )
				{
					xui::slider_float( "strength##mblur", pp.motion_blur.strength, 0.1f, 3.0f, "%.2f" );
					xui::slider_float( "turn scale##mblur", pp.motion_blur.rotation_scale, 0.2f, 3.0f, "%.2f" );
					xui::slider_float( "forward speed##mblur", pp.motion_blur.forward_blur, 0.0f, 2.0f, "%.2f" );
					xui::slider_float( "center safe##mblur", pp.motion_blur.center_safe, 0.0f, 1.0f, "%.2f" );
					xui::slider_float( "threshold##mblur", pp.motion_blur.falling_min, 0.0f, 40.0f, "%.0f" );
					xui::slider_int( "samples##mblur", pp.motion_blur.samples.value, 6, 20, "%d taps" );
					xui::end_popup( );
				}

				xui::checkbox( "chromatic aberration", pp.m_chromatic_aberration.enabled );
				if ( xui::begin_popup( "##ca_popup", 240.0f ) )
				{
					constexpr const char* ca_modes[]{ "radial", "horizontal", "prism" };
					xui::combo( "mode##ca", pp.m_chromatic_aberration.mode.value, ca_modes, 3 );
					xui::slider_float( "intensity##ca", pp.m_chromatic_aberration.intensity, 0.001f, 0.035f, "%.3f" );
					xui::slider_float( "edge falloff##ca", pp.m_chromatic_aberration.edge_falloff, 0.3f, 3.0f, "%.2f" );
					xui::slider_float( "motion boost##ca", pp.m_chromatic_aberration.motion_boost, 0.0f, 1.5f, "%.2f" );
					xui::end_popup( );
				}

				xui::checkbox( "gpu bloom", pp.gpu_bloom.enabled );
				if ( xui::begin_popup( "##gpubloom_popup", 240.0f ) )
				{
					xui::slider_float( "intensity##gbl", pp.gpu_bloom.intensity, 0.05f, 2.5f, "%.2f" );
					xui::slider_float( "threshold##gbl", pp.gpu_bloom.threshold, 0.1f, 1.2f, "%.2f" );
					xui::slider_float( "soft knee##gbl", pp.gpu_bloom.soft_knee, 0.05f, 0.8f, "%.2f" );
					xui::slider_float( "radius##gbl", pp.gpu_bloom.radius, 0.5f, 3.0f, "%.2f" );
					xui::color_picker( "tint##gbl", pp.gpu_bloom.tint );
					xui::end_popup( );
				}

				xui::checkbox( "sharpen & clarity", pp.sharpen.enabled );
				if ( xui::begin_popup( "##sharpen_popup", 230.0f ) )
				{
					xui::slider_float( "sharpen (cas)##shp", pp.sharpen.strength, 0.0f, 1.5f, "%.2f" );
					xui::slider_float( "clarity##shp", pp.sharpen.clarity, 0.0f, 1.0f, "%.2f" );
					xui::end_popup( );
				}

				xui::checkbox( "color grading", pp.color_grading.enabled );
				if ( xui::begin_popup( "##cgrade_popup", 248.0f ) )
				{
					xui::slider_float( "exposure##cg", pp.color_grading.exposure, -1.5f, 1.5f, "%.2f EV" );
					xui::slider_float( "contrast##cg", pp.color_grading.contrast, 0.5f, 1.8f, "%.2f" );
					xui::slider_float( "saturation##cg", pp.color_grading.saturation, 0.0f, 2.2f, "%.2f" );
					xui::slider_float( "vibrance##cg", pp.color_grading.vibrance, -1.0f, 1.5f, "%.2f" );
					xui::slider_float( "temperature##cg", pp.color_grading.temperature, -1.0f, 1.0f, "%.2f" );
					xui::slider_float( "tint (g/m)##cg", pp.color_grading.tint_gm, -1.0f, 1.0f, "%.2f" );
					xui::slider_float( "shadows##cg", pp.color_grading.shadows, -1.0f, 1.0f, "%.2f" );
					xui::slider_float( "highlights##cg", pp.color_grading.highlights, -1.0f, 1.0f, "%.2f" );
					xui::slider_float( "gamma##cg", pp.color_grading.gamma, 0.5f, 2.2f, "%.2f" );
					xui::layout::separator( );
					xui::color_picker( "filter color##cg", pp.color_grading.tint );
					xui::slider_float( "filter strength##cg", pp.color_grading.intensity, 0.0f, 0.8f, "%.2f" );
					xui::checkbox( "preserve luma##cg", pp.color_grading.preserve_luma );
					xui::end_popup( );
				}

				xui::layout::separator( );

				xui::checkbox( "vignette", pp.vignette.enabled );
				if ( xui::begin_popup( "##vignette_popup", 230.0f ) )
				{
					xui::slider_float( "strength##vig", pp.vignette.strength, 0.05f, 1.5f, "%.2f" );
					xui::slider_float( "radius##vig", pp.vignette.size, 0.2f, 1.1f, "%.2f" );
					xui::slider_float( "softness##vig", pp.vignette.softness, 0.05f, 0.95f, "%.2f" );
					xui::color_picker( "color##vig", pp.vignette.color );
					xui::end_popup( );
				}

				xui::checkbox( "film grain", pp.film_grain.enabled );
				if ( xui::begin_popup( "##grain_popup", 230.0f ) )
				{
					xui::slider_float( "intensity##grn", pp.film_grain.intensity, 0.01f, 0.35f, "%.2f" );
					xui::slider_float( "grain size##grn", pp.film_grain.size, 1.0f, 4.0f, "%.1f px" );
					xui::checkbox( "colored grain", pp.film_grain.colored );
					xui::end_popup( );
				}

				xui::checkbox( "lens & crt", pp.lens_crt.enabled );
				if ( xui::begin_popup( "##lenscrt_popup", 230.0f ) )
				{
					xui::slider_float( "lens distortion##lc", pp.lens_crt.distortion, -0.35f, 0.35f, "%.2f" );
					xui::slider_float( "scanlines##lc", pp.lens_crt.scanlines, 0.0f, 0.6f, "%.2f" );
					xui::slider_float( "scanline density##lc", pp.lens_crt.scanline_density, 0.5f, 3.0f, "%.2f" );
					xui::end_popup( );
				}

				xui::checkbox( "cinematic bars", pp.cinematic_bars.enabled );
				if ( xui::begin_popup( "##cinematic_popup", 230.0f ) )
				{
					xui::slider_float( "height##cinematic", pp.cinematic_bars.height, 0.02f, 0.22f, "%.2f" );
					xui::slider_float( "edge softness##cinematic", pp.cinematic_bars.softness, 0.0f, 0.03f, "%.3f" );
					xui::end_popup( );
				}

				xui::layout::separator( );

				xui::checkbox( "rain droplets", pp.rain_droplets.enabled );
				if ( xui::begin_popup( "##raindrop_popup", 230.0f ) )
				{
					xui::slider_float( "intensity##rd", pp.rain_droplets.intensity, 0.1f, 1.8f, "%.2f" );
					xui::slider_float( "scale##rd", pp.rain_droplets.scale, 0.5f, 2.0f, "%.2f" );
					xui::slider_float( "speed##rd", pp.rain_droplets.speed, 0.3f, 2.5f, "%.2f" );
					xui::checkbox( "auto with rain", pp.rain_droplets.auto_with_rain );
					xui::end_popup( );
				}

				xui::checkbox( "god rays", pp.god_rays.enabled );
				if ( xui::begin_popup( "##godrays_popup", 235.0f ) )
				{
					xui::slider_float( "intensity##gr", pp.god_rays.intensity, 0.1f, 1.8f, "%.2f" );
					xui::slider_float( "decay##gr", pp.god_rays.decay, 0.82f, 0.98f, "%.2f" );
					xui::slider_float( "light x##gr", pp.god_rays.sun_x, 0.05f, 0.95f, "%.2f" );
					xui::slider_float( "light y##gr", pp.god_rays.sun_y, 0.0f, 0.65f, "%.2f" );
					xui::color_picker( "tint##gr", pp.god_rays.tint );
					xui::end_popup( );
				}

				xui::checkbox( "kill shockwave", pp.kill_shockwave.enabled );
				if ( xui::begin_popup( "##shockwave_popup", 235.0f ) )
				{
					xui::slider_float( "strength##ks", pp.kill_shockwave.strength, 0.2f, 2.0f, "%.2f" );
					xui::slider_float( "duration##ks", pp.kill_shockwave.duration, 0.25f, 1.5f, "%.2f s" );
					xui::checkbox( "desaturate world", pp.kill_shockwave.desaturate );
					xui::color_picker( "ring color##ks", pp.kill_shockwave.ring_color );
					xui::end_popup( );
				}

				xui::checkbox( "thermal vision", pp.thermal.enabled );
				if ( xui::begin_popup( "##thermal_popup", 230.0f ) )
				{
					xui::slider_float( "intensity##th", pp.thermal.intensity, 0.1f, 1.0f, "%.2f" );
					xui::slider_float( "contrast##th", pp.thermal.contrast, 0.6f, 2.2f, "%.2f" );
					xui::end_popup( );
				}

				xui::checkbox( "psychedelic", pp.psychedelic.enabled );
				if ( xui::begin_popup( "##psych_popup", 235.0f ) )
				{
					xui::slider_float( "swirl##psy", pp.psychedelic.swirl, 0.0f, 1.2f, "%.2f" );
					xui::slider_float( "wave##psy", pp.psychedelic.wave, 0.0f, 1.2f, "%.2f" );
					xui::slider_float( "kaleidoscope##psy", pp.psychedelic.kaleidoscope, 0.0f, 1.0f, "%.2f" );
					xui::slider_float( "hue shift##psy", pp.psychedelic.hue_shift, 0.0f, 2.0f, "%.2f" );
					xui::end_popup( );
				}

				xui::end_child( );
			}
		}
	}

} // namespace rendering
