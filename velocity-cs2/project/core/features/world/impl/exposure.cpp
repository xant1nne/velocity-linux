#include <core/features/world/exposure.hpp>
#include <core/settings.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/debug_log.hpp>
#include <utilities/fnv1a.hpp>
#include <utilities/memory/memory.hpp>
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstdint>

namespace features::world::exposure {
	namespace {
		struct layout_t {
			std::uint32_t cam_services{ };
			std::uint32_t active_pp_vol{ };
			std::uint32_t min_log{ };
			std::uint32_t max_log{ };
			std::uint32_t min_exp{ };
			std::uint32_t max_exp{ };
			std::uint32_t exp_ctrl{ };
			bool ready{ false };
		};

		struct saved_volume {
			std::uintptr_t volume{ };
			float min_log{ };
			float max_log{ };
			float min_exp{ };
			float max_exp{ };
			bool exp_ctrl{ };
		};

		layout_t g_layout{ };
		std::chrono::steady_clock::time_point g_next_discover{ };
		std::array<saved_volume, 8> g_saved{ };
		std::size_t g_saved_count{ 0 };

		std::uint32_t field_off( const systems::schema_class& cls, std::string_view name )
		{
			const auto it = cls.fields.find( fnv1a::hash( name.data( ), name.size( ) ) );
			return it != cls.fields.end( ) ? it->second : 0;
		}

		bool ensure_layout( )
		{
			if ( g_layout.ready ) return true;
			const auto now = std::chrono::steady_clock::now( );
			if ( now < g_next_discover ) return false;
			g_next_discover = now + std::chrono::seconds( 2 );

			const auto client = memory::find_module( "libclient.so" );
			if ( !client ) return false;

			const auto pawn_cls = systems::discover_schema_class( *client, "C_BasePlayerPawn" );
			const auto cam_cls = systems::discover_schema_class( *client, "CPlayer_CameraServices" );
			const auto vol_cls = systems::discover_schema_class( *client, "C_PostProcessingVolume" );
			if ( !pawn_cls || !cam_cls || !vol_cls ) return false;

			layout_t l{ };
			l.cam_services = field_off( *pawn_cls, "m_pCameraServices" );
			l.active_pp_vol = field_off( *cam_cls, "m_hActivePostProcessingVolume" );
			l.min_log = field_off( *vol_cls, "m_flMinLogExposure" );
			l.max_log = field_off( *vol_cls, "m_flMaxLogExposure" );
			l.min_exp = field_off( *vol_cls, "m_flMinExposure" );
			l.max_exp = field_off( *vol_cls, "m_flMaxExposure" );
			l.exp_ctrl = field_off( *vol_cls, "m_bExposureControl" );
			if ( !l.cam_services || !l.active_pp_vol || !l.min_log || !l.max_log || !l.min_exp || !l.max_exp || !l.exp_ctrl )
			{
				return false;
			}
			l.ready = true;
			g_layout = l;
			velocity::debug::log( "[exposure] schema ready cam=0x%x vol=0x%x ctrl=0x%x",
								  l.cam_services, l.active_pp_vol, l.exp_ctrl );
			return true;
		}

		void write_volume( std::uintptr_t vol, float min_log, float max_log, float min_e, float max_e, bool ctrl )
		{
			( void )memory::safe_write<float>( vol + g_layout.min_log, min_log );
			( void )memory::safe_write<float>( vol + g_layout.max_log, max_log );
			( void )memory::safe_write<float>( vol + g_layout.min_exp, min_e );
			( void )memory::safe_write<float>( vol + g_layout.max_exp, max_e );
			( void )memory::safe_write<bool>( vol + g_layout.exp_ctrl, ctrl );
		}

		void restore_all( )
		{
			if ( g_layout.ready )
			{
				for ( std::size_t i = 0; i < g_saved_count; ++i )
				{
					const auto& s = g_saved[ i ];
					if ( s.volume )
					{
						write_volume( s.volume, s.min_log, s.max_log, s.min_exp, s.max_exp, s.exp_ctrl );
					}
				}
			}
			g_saved_count = 0;
		}

		const saved_volume* remember_volume( std::uintptr_t vol )
		{
			for ( std::size_t i = 0; i < g_saved_count; ++i )
			{
				if ( g_saved[ i ].volume == vol ) return &g_saved[ i ];
			}
			if ( g_saved_count >= g_saved.size( ) ) return nullptr;
			const auto min_log = memory::safe_read<float>( vol + g_layout.min_log );
			const auto max_log = memory::safe_read<float>( vol + g_layout.max_log );
			const auto min_e = memory::safe_read<float>( vol + g_layout.min_exp );
			const auto max_e = memory::safe_read<float>( vol + g_layout.max_exp );
			const auto ctrl = memory::safe_read<bool>( vol + g_layout.exp_ctrl );
			if ( !min_log || !max_log || !min_e || !max_e || !ctrl ) return nullptr;

			auto& slot = g_saved[ g_saved_count++ ];
			slot = { vol, *min_log, *max_log, *min_e, *max_e, *ctrl };
			return &slot;
		}
	} // namespace

	void update( )
	{
		const auto& sc = settings::g_world.m_scene;
		const auto local = velocity::game::latest_local_player( );
		const auto entities = velocity::game::runtime_entities( );
		if ( !local || !entities )
		{
			g_saved_count = 0;
			return;
		}
		if ( !sc.exposure_lock.value )
		{
			if ( g_saved_count > 0 ) restore_all( );
			return;
		}
		if ( !ensure_layout( ) ) return;

		const auto pawn = entities->by_handle( local->view_pawn( ) );
		if ( !pawn || !pawn->object ) return;
		const auto cam_srv = memory::safe_read<std::uintptr_t>( pawn->object + g_layout.cam_services ).value_or( 0 );
		if ( !cam_srv ) return;
		const auto vol_handle = memory::safe_read<std::uint32_t>( cam_srv + g_layout.active_pp_vol ).value_or( 0 );
		if ( !vol_handle || vol_handle == 0xffffffffu ) return;
		const auto vol = entities->by_handle( vol_handle );
		if ( !vol || !vol->object ) return;

		const auto* orig = remember_volume( vol->object );
		if ( !orig ) return;

		const float base = ( orig->exp_ctrl && std::isfinite( orig->min_exp ) && orig->min_exp > 0.001f && orig->min_exp < 64.0f )
							   ? orig->min_exp
							   : 1.0f;
		const float factor = std::clamp( sc.exposure_value.value, 0.05f, 3.0f );
		const float locked = std::clamp( base * factor, 0.02f, 16.0f );
		const float locked_log = std::log2( locked );
		write_volume( vol->object, locked_log, locked_log, locked, locked, true );
	}
} // namespace features::world::exposure
