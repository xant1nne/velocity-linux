#include <core/systems/convars.hpp>
#include <utilities/atomic_snapshot.hpp>
#include <core/systems/interfaces.hpp>
#include <utilities/addresses/cvar_data.hpp>
#include <utilities/addresses/interface_data.hpp>
#include <utilities/memory/memory.hpp>
#include <array>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <limits>
namespace velocity::game {
	namespace {
		struct list_state {
			std::uint16_t allocation{ };
			std::uint32_t pad{ };
			std::uintptr_t storage{ };
			std::uint16_t head{ };
			bool operator==( const list_state& b ) const
			{
				return allocation == b.allocation && storage == b.storage && head == b.head;
			}
		};

		std::optional<list_state> state( std::uintptr_t registry )
		{
			if ( !registry || registry > std::numeric_limits<std::uintptr_t>::max( ) - 0x60 )
			{
				return { };
			}
			auto allocation = memory::safe_read<std::uint16_t>( registry + linux_cvar_data::capacity_offset );
			auto storage = memory::safe_read<std::uintptr_t>( registry + linux_cvar_data::storage_offset );
			auto head = memory::safe_read<std::uint16_t>( registry + linux_cvar_data::head_offset );
			if ( !allocation || !storage || !head )
			{
				return { };
			}
			return list_state{ *allocation, 0, *storage, *head };
		}
		struct entry {
			std::uintptr_t record{ };
			std::uint16_t generation{ }, next{ };
			std::uint32_t links{ };
		};

		struct scalar_record {
			std::uintptr_t name{ };
			std::array<std::byte, 0x20> metadata{ };
			std::int16_t type{ };
			std::array<std::byte, 0x2e> flags_and_callbacks{ };
			std::array<std::byte, 8> value{ };
		};

		std::optional<scalar_record> read_record( const convar_ref& ref )
		{
			auto current = state( ref.registry );
			if ( !current || current->storage != ref.storage || ref.index >= ( current->allocation & 0x7fff ) ||
				 !ref.record )
			{
				return { };
			}
			if ( current->storage >
				 std::numeric_limits<std::uintptr_t>::max( ) - std::uintptr_t( ref.index ) * sizeof( entry ) )
			{
				return { };
			}
			const auto address = current->storage + std::uintptr_t( ref.index ) * sizeof( entry );
			auto identity = memory::safe_read<entry>( address );
			if ( !identity || identity->record != ref.record || identity->generation != ref.generation )
			{
				return { };
			}
			auto data = memory::safe_read<scalar_record>( ref.record );
			if ( !data || data->name != ref.name || data->type != ref.type )
			{
				return { };
			}
			auto after = memory::safe_read<entry>( address );
			auto after_state = state( ref.registry );
			if ( !after || after->record != ref.record || after->generation != ref.generation || !after_state ||
				 after_state->storage != current->storage )
			{
				return { };
			}
			return data;
		}
		atomic_snapshot<convar_frame> published_convars;
		std::array<convar_ref, 34> references;
		std::optional<bool> boolean_or_integer( const convar_ref& ref )
		{
			if ( const auto value = ref.boolean( ) ) return value;
			if ( const auto value = ref.integer( ) ) return *value != 0;
			return {};
		}
	} // namespace
	std::vector<convar_ref> find_convars( std::uintptr_t registry, std::span<const std::string_view> names )
	{
		std::vector<convar_ref> result( names.size( ) );
		auto header = state( registry );
		if ( !header )
		{
			return result;
		}
		const auto capacity = header->allocation & 0x7fff;
		if ( !capacity || !header->storage || header->head == 0xffff )
		{
			return result;
		}
		if ( header->storage > std::numeric_limits<std::uintptr_t>::max( ) - std::size_t( capacity ) * sizeof( entry ) )
		{
			return result;
		}
		std::vector<entry> entries( capacity );
		if ( !memory::copy_read( header->storage, entries.data( ), entries.size( ) * sizeof( entry ) ) )
		{
			return result;
		}
		std::vector<bool> visited( capacity );
		auto index = header->head;
		while ( index != 0xffff )
		{
			if ( index >= capacity || visited[ index ] )
			{
				return std::vector<convar_ref>( names.size( ) );
			}
			visited[ index ] = true;
			const auto& entry = entries[ index ];
			if ( entry.record )
			{
				if ( auto data = memory::safe_read<scalar_record>( entry.record ) )
				{
					const auto name = memory::read_string( data->name, 127 );
					for ( std::size_t i = 0; i < names.size( ); i++ )
					{
						if ( name == names[ i ] )
						{
							result[ i ] = { registry, header->storage,	entry.record, data->name,
											index,	  entry.generation, data->type };
						}
					}
				}
			}
			index = entry.next;
		}
		auto after = state( registry );
		if ( !after || !( *after == *header ) )
		{
			return std::vector<convar_ref>( names.size( ) );
		}
		return result;
	}
	std::optional<std::uint64_t> convar_ref::flags( ) const
	{
		if ( !read_record( *this ) )
		{
			return { };
		}
		return memory::safe_read<std::uint64_t>( record + linux_cvar_data::flags_offset );
	}
	bool convar_ref::set_flags( std::uint64_t value ) const
	{
		return read_record( *this ) && memory::safe_write( record + linux_cvar_data::flags_offset, value );
	}
	convar_ref player_name_convar( )
	{
		return references[ 21 ];
	}
	std::optional<bool> convar_ref::boolean( ) const
	{
		if ( type != linux_cvar_data::bool_type )
		{
			return { };
		}
		const auto value = read_record( *this );
		if ( !value )
		{
			return { };
		}
		const auto result = std::to_integer<std::uint8_t>( value->value[ 0 ] );
		return result <= 1 ? std::optional<bool>{ bool( result ) } : std::nullopt;
	}
	bool convar_ref::set_boolean( bool wanted ) const
	{
		const auto current = boolean( );
		if ( !current )
		{
			return false;
		}
		if ( *current == wanted )
		{
			return true;
		}

		if ( !boolean( ) || !memory::safe_write( record + linux_cvar_data::value_offset, std::uint8_t( wanted ) ) )
		{
			return false;
		}
		return boolean( ) == wanted;
	}
	bool convar_ref::set_integer( int wanted ) const
	{
		const auto current = integer( );
		if ( !current )
		{
			return false;
		}
		if ( *current == wanted )
		{
			return true;
		}
		if ( !memory::safe_write( record + linux_cvar_data::value_offset, wanted ) )
		{
			return false;
		}
		return integer( ) == wanted;
	}
	bool convar_ref::set_real( float wanted ) const
	{
		const auto current = real( );
		if ( !current )
		{
			return false;
		}
		if ( *current == wanted )
		{
			return true;
		}
		if ( !memory::safe_write( record + linux_cvar_data::value_offset, wanted ) )
		{
			return false;
		}
		return real( ) == wanted;
	}
	bool boolean_override::apply( const convar_ref& ref, std::optional<bool> forced )
	{
		if ( !( owner_ == ref ) )
		{
			owner_ = ref;
			original_.reset( );
			applied_.reset( );
		}
		if ( forced )
		{
			const auto value = ref.boolean( );
			if ( !value )
			{
				return false;
			}
			if ( !original_ )
			{
				original_ = *value;
			}
			if ( !ref.set_boolean( *forced ) )
			{
				return false;
			}
			applied_ = *forced;
			return true;
		}
		if ( !original_ )
		{
			return true;
		}
		const auto value = ref.boolean( );
		if ( !value )
		{
			return false;
		}
		if ( applied_ && *value == *applied_ && !ref.set_boolean( *original_ ) )
		{
			return false;
		}
		original_.reset( );
		applied_.reset( );
		return true;
	}
	static std::atomic<std::uintptr_t> g_cvar_registry{ 0 };

	void apply_render_convar_removals( bool remove_skybox )
	{
		static boolean_override skybox;
		( void )skybox.apply( references[ 6 ], !remove_skybox );
	}
	void apply_world_material_texture_convars( bool enabled )
	{
		struct tex_bool_cvar {
			std::string_view name;
			bool target;
		};
		static constexpr tex_bool_cvar k_bools[] = {
			{ "r_texture_nonstreaming_load", true },
			{ "r_texture_eager_eviction", false },
			{ "r_texture_budget_dynamic", false },
		};
		constexpr std::size_t k_bool_count = sizeof( k_bools ) / sizeof( k_bools[ 0 ] );
		static std::array<convar_ref, k_bool_count> bool_refs{ };
		static std::array<boolean_override, k_bool_count> bool_overrides{ };
		static convar_ref mip_bias_ref{ };
		static std::optional<float> orig_mip_real{ };
		static std::optional<int> orig_mip_int{ };
		static bool resolved = false;
		static bool last_state = false;

		const auto reg = g_cvar_registry.load( std::memory_order_acquire );
		if ( !reg ) return;

		if ( !resolved )
		{
			std::array<std::string_view, k_bool_count + 1> names{ };
			for ( std::size_t i = 0; i < k_bool_count; ++i ) names[ i ] = k_bools[ i ].name;
			names[ k_bool_count ] = "r_texture_stream_mip_bias";
			auto found = find_convars( reg, names );
			if ( found.size( ) == names.size( ) )
			{
				for ( std::size_t i = 0; i < k_bool_count; ++i ) bool_refs[ i ] = found[ i ];
				mip_bias_ref = found[ k_bool_count ];
				resolved = true;
			}
			else
			{
				return;
			}
		}

		if ( enabled == last_state && !enabled ) return;
		last_state = enabled;

		for ( std::size_t i = 0; i < k_bool_count; ++i )
		{
			if ( !bool_refs[ i ].record ) continue;
			( void )bool_overrides[ i ].apply(
				bool_refs[ i ],
				enabled ? std::optional<bool>( k_bools[ i ].target ) : std::nullopt );
		}

		if ( mip_bias_ref.record )
		{
			if ( enabled )
			{
				if ( const auto fv = mip_bias_ref.real( ); fv )
				{
					if ( !orig_mip_real ) orig_mip_real = *fv;
					if ( *fv != 0.f ) ( void )mip_bias_ref.set_real( 0.f );
				}
				else if ( const auto iv = mip_bias_ref.integer( ); iv )
				{
					if ( !orig_mip_int ) orig_mip_int = *iv;
					if ( *iv != 0 ) ( void )mip_bias_ref.set_integer( 0 );
				}
			}
			else
			{
				if ( orig_mip_real )
				{
					( void )mip_bias_ref.set_real( *orig_mip_real );
					orig_mip_real.reset( );
				}
				if ( orig_mip_int )
				{
					( void )mip_bias_ref.set_integer( *orig_mip_int );
					orig_mip_int.reset( );
				}
			}
		}
	}
	void apply_fps_boost_convars( bool enabled )
	{
		struct boost_cvar {
			std::string_view name;
			bool target;
		};
		static constexpr boost_cvar k_list[] = {
			{ "engine_low_latency_sleep_after_client_tick", false },
			{ "cl_parallel_readpacketentities", true },
			{ "r_texture_hookup_uses_threadpool", true },
			{ "r_ui_update_parallel_with_server", true },
			{ "r_hair_shadowtile", false },
			{ "sc_allow_dynamic_constant_batching", true },
			{ "sc_batch_layer_cb_updates", true },
			{ "sc_mesh_allow_batch_across_primitives", true },
			{ "sc_mesh_shadows_batch_across_materials", true },
			{ "sc_instanced_mesh_shadows_batch_across_materials", true },
			{ "sc_aggregate_gpu_culling", true },
			{ "sc_aggregate_gpu_occlusion_culling", true },
			{ "sc_instanced_mesh_gpu_culling", true },
			{ "sc_instanced_mesh_gpu_occlusion_culling", true },
			{ "sc_instanced_mesh_gpu_vis_culling", true },
			{ "sc_mesh_gpu_occlusion_culling", true },
			{ "sc_mesh_gpu_volume_culling", true },
			{ "sc_mesh_backface_culling", true },
			{ "sc_disable_spotlight_shadows", true },
			{ "sc_fog_cull", true },
			{ "panorama_disable_box_shadow", true },
			{ "panorama_disable_draw_text_shadow", true },
			{ "panorama_box_shadow_no_comp_layer", true },
		};
		constexpr std::size_t k_count = sizeof( k_list ) / sizeof( k_list[ 0 ] );
		static std::array<convar_ref, k_count> refs{ };
		static std::array<boolean_override, k_count> overrides{ };
		static bool resolved = false;
		static bool last_state = false;

		const auto reg = g_cvar_registry.load( std::memory_order_acquire );
		if ( !reg ) return;

		if ( !resolved )
		{
			std::array<std::string_view, k_count> names{ };
			for ( std::size_t i = 0; i < k_count; ++i ) names[ i ] = k_list[ i ].name;
			auto found = find_convars( reg, names );
			if ( found.size( ) == k_count )
			{
				for ( std::size_t i = 0; i < k_count; ++i ) refs[ i ] = found[ i ];
				resolved = true;
			}
			else
			{
				return;
			}
		}

		if ( enabled == last_state && !enabled ) return;
		const bool state_changed = ( enabled != last_state );
		last_state = enabled;
		int applied_bool = 0;
		for ( std::size_t i = 0; i < k_count; ++i )
		{
			if ( !refs[ i ].record ) continue;
			if ( overrides[ i ].apply( refs[ i ], enabled ? std::optional<bool>( k_list[ i ].target ) : std::nullopt ) )
			{
				++applied_bool;
			}
		}

		if ( state_changed )
		{
			std::fprintf( stderr, "[fps_boost] convars %s: %d/%zu bool\n",
				enabled ? "enabled" : "restored", applied_bool, k_count );
		}
		// Integer engine multithread / low-latency ConVars
		struct boost_int_cvar {
			std::string_view name;
			int target;
		};
		static constexpr boost_int_cvar k_int_list[] = {
			{ "cl_parallel_readpacketentities_threshold", 1 },
			{ "engine_no_focus_sleep", 0 },
		};
		constexpr std::size_t k_int_count = sizeof( k_int_list ) / sizeof( k_int_list[ 0 ] );
		static std::array<convar_ref, k_int_count> int_refs{ };
		static std::array<std::optional<int>, k_int_count> int_originals{ };
		static bool int_resolved = false;
		if ( !int_resolved )
		{
			std::array<std::string_view, k_int_count> int_names{ };
			for ( std::size_t i = 0; i < k_int_count; ++i ) int_names[ i ] = k_int_list[ i ].name;
			auto found = find_convars( reg, int_names );
			if ( found.size( ) == k_int_count )
			{
				for ( std::size_t i = 0; i < k_int_count; ++i ) int_refs[ i ] = found[ i ];
				int_resolved = true;
			}
		}
		if ( int_resolved )
		{
			for ( std::size_t i = 0; i < k_int_count; ++i )
			{
				if ( !int_refs[ i ].record ) continue;
				if ( enabled )
				{
					if ( !int_originals[ i ] ) int_originals[ i ] = int_refs[ i ].integer( );
					( void )int_refs[ i ].set_integer( k_int_list[ i ].target );
				}
				else if ( int_originals[ i ] )
				{
					( void )int_refs[ i ].set_integer( *int_originals[ i ] );
					int_originals[ i ].reset( );
				}
			}
		}
	}
	std::optional<int> convar_ref::integer( ) const
	{
		if ( type != linux_cvar_data::int32_type )
		{
			return { };
		}
		auto value = read_record( *this );
		if ( !value )
		{
			return { };
		}
		int result;
		std::memcpy( &result, value->value.data( ), sizeof( result ) );
		return result;
	}
	std::optional<float> convar_ref::real( ) const
	{
		if ( type != linux_cvar_data::float32_type )
		{
			return { };
		}
		auto value = read_record( *this );
		if ( !value )
		{
			return { };
		}
		float result;
		std::memcpy( &result, value->value.data( ), sizeof( result ) );
		return std::isfinite( result ) ? std::optional<float>( result ) : std::nullopt;
	}
	void poll_convars( )
	{
		convar_frame frame{};
		struct publisher {
			const convar_frame& value;
			~publisher() { published_convars.publish( value ); }
		} publish_on_exit{ frame };
		static void* hold = nullptr;
		static std::uintptr_t registry = 0;
		static auto next_scan = std::chrono::steady_clock::time_point{ };
		if ( registry )
		{
			g_cvar_registry.store( registry, std::memory_order_release );
			frame.game_type = references[ 0 ].integer( );
			frame.game_mode = references[ 1 ].integer( );
			frame.zoom_sensitivity = references[ 2 ].real( );
			frame.jump_impulse = references[ 4 ].real( );
			frame.quantized_movement = references[ 7 ].boolean( );
			frame.acceleration = references[ 8 ].real( );
			frame.friction = references[ 9 ].real( );
			frame.stop_speed = references[ 10 ].real( );
			frame.gravity = references[ 11 ].real( );
			frame.standable_normal = references[ 12 ].real( );
			frame.jump_spam_penalty = references[ 13 ].real( );
			frame.auto_bunnyhopping = references[ 14 ].boolean( );
			frame.air_acceleration = references[ 15 ].real( );
			frame.air_max_wishspeed = references[ 16 ].real( );
			frame.max_speed = references[ 17 ].real( );
			frame.stamina_recovery = references[ 18 ].real( );
			frame.subtick_movement_angles = references[ 19 ].boolean( );
			frame.unlimited_bunnyhopping = references[ 20 ].boolean( );
			frame.molotov_max_slope = references[ 22 ].real( );
			frame.damage_scale_ct_head = references[ 23 ].real( );
			frame.damage_scale_t_head = references[ 24 ].real( );
			frame.damage_scale_ct_body = references[ 25 ].real( );
			frame.damage_scale_t_body = references[ 26 ].real( );
			frame.weapon_accuracy_nospread = boolean_or_integer( references[ 27 ] );
			frame.accelerate_use_weapon_speed = boolean_or_integer( references[ 28 ] );
			frame.max_unlag = references[ 29 ].real( );
			frame.stamina_land_cost = references[ 30 ].real( );
			frame.stamina_jump_cost = references[ 31 ].real( );
			frame.bhop_time_window = references[ 32 ].real( );
			frame.stamina_maximum = references[ 33 ].real( );
		}
		const auto now = std::chrono::steady_clock::now( );
		if ( ( !frame.game_type || !frame.game_mode || !frame.zoom_sensitivity || !frame.jump_impulse ||
			   !references[ 5 ].boolean( ) || !references[ 6 ].boolean( ) || !frame.gravity ||
			   !frame.standable_normal || !frame.jump_spam_penalty || !frame.auto_bunnyhopping ||
			   !frame.air_acceleration || !frame.air_max_wishspeed || !frame.max_speed || !frame.stamina_recovery ||
			   !frame.subtick_movement_angles || !frame.unlimited_bunnyhopping || !frame.molotov_max_slope ||
			   !frame.damage_scale_ct_head || !frame.damage_scale_t_head || !frame.damage_scale_ct_body || !frame.damage_scale_t_body || !frame.max_unlag ||
			   !frame.stamina_land_cost || !frame.stamina_jump_cost || !frame.stamina_maximum ) &&
			 now >= next_scan )
		{
			next_scan = now + std::chrono::seconds( 1 );
			if ( !hold )
			{
				auto module = memory::find_module( "libtier0.so" );
				if ( !module )
				{
					return;
				}
				constexpr auto binding = []( ) {
					for ( auto& b : linux_interface_data::bindings )
					{
						if ( b.name == "VEngineCvar007" )
						{
							return b;
						}
					}
					return linux_interface_data::binding{ };
				}( );
				const auto found = inspect_native_interfaces( std::span( &binding, 1 ) );
				if ( found.size( ) != 1 || found[ 0 ].state != interface_state::available ) return;
				const auto object = found[ 0 ].object;
				const auto table = memory::find_vtable_by_rtti( module->base, "CCvar" );
				if ( !table || found[ 0 ].vtable != table ) return;
				const auto getter = memory::safe_read<std::uintptr_t>( table + 41 * 8 ).value_or( 0 );
				std::array<std::byte, 384> code{ };
				if ( !getter || !memory::copy_read( getter, code.data( ), code.size( ) ) ||
					 !memory::resolve_in_bytes( code, "31 d2 66 f7 43 4a ff 7f 74 04 48 8b 53 50 45 0f b7 e4 49 c1 e4 04 4e 8b 24 22", getter ) ||
					 !memory::resolve_in_bytes( code, "0f b7 43 58", getter ) ) return;
				auto* retained = dlopen( module->path.c_str( ), RTLD_NOLOAD | RTLD_NOW );
				if ( !retained )
				{
					return;
				}
				auto pinned = memory::find_module( module->path );
				if ( !pinned || pinned->base != module->base || pinned->build_id != module->build_id ||
					 memory::safe_read<std::uintptr_t>( object ).value_or( 0 ) !=
						 table )
				{
					dlclose( retained );
					return;
				}
				hold = retained;
				registry = object;
			}
			constexpr std::array<std::string_view, 34> names{ "game_type",
															  "game_mode",
															  "zoom_sensitivity_ratio",
															  "fps_max",
															  "sv_jump_impulse",
															  "crosshair",
															  "r_draw3dskybox",
															  "sv_quantize_movement_input",
															  "sv_accelerate",
															  "sv_friction",
															  "sv_stopspeed",
															  "sv_gravity",
															  "sv_standable_normal",
															  "sv_jump_spam_penalty_time",
															  "sv_autobunnyhopping",
															  "sv_airaccelerate",
															  "sv_air_max_wishspeed",
															  "sv_maxspeed",
															  "sv_staminarecoveryrate",
															  "sv_subtick_movement_view_angles",
															  "sv_enablebunnyhopping",
															  "name",
															  "weapon_molotov_maxdetonateslope",
															  "mp_damage_scale_ct_head", "mp_damage_scale_t_head",
															  "mp_damage_scale_ct_body", "mp_damage_scale_t_body", "weapon_accuracy_nospread",
															  "sv_accelerate_use_weapon_speed", "sv_maxunlag"
													  , "sv_staminalandcost", "sv_staminajumpcost", "sv_bhop_time_window", "sv_staminamax"
			};
			auto found = find_convars( registry, names );
			std::copy( found.begin( ), found.end( ), references.begin( ) );
			frame.game_type = references[ 0 ].integer( );
			frame.game_mode = references[ 1 ].integer( );
			frame.zoom_sensitivity = references[ 2 ].real( );
			frame.jump_impulse = references[ 4 ].real( );
			frame.quantized_movement = references[ 7 ].boolean( );
			frame.acceleration = references[ 8 ].real( );
			frame.friction = references[ 9 ].real( );
			frame.stop_speed = references[ 10 ].real( );
			frame.gravity = references[ 11 ].real( );
			frame.standable_normal = references[ 12 ].real( );
			frame.jump_spam_penalty = references[ 13 ].real( );
			frame.auto_bunnyhopping = references[ 14 ].boolean( );
			frame.air_acceleration = references[ 15 ].real( );
			frame.air_max_wishspeed = references[ 16 ].real( );
			frame.max_speed = references[ 17 ].real( );
			frame.stamina_recovery = references[ 18 ].real( );
			frame.subtick_movement_angles = references[ 19 ].boolean( );
			frame.unlimited_bunnyhopping = references[ 20 ].boolean( );
			frame.damage_scale_ct_head = references[ 23 ].real( );
			frame.damage_scale_t_head = references[ 24 ].real( );
			frame.damage_scale_ct_body = references[ 25 ].real( );
			frame.damage_scale_t_body = references[ 26 ].real( );
			frame.weapon_accuracy_nospread = boolean_or_integer( references[ 27 ] );
			frame.accelerate_use_weapon_speed = boolean_or_integer( references[ 28 ] );
			frame.max_unlag = references[ 29 ].real( );
			frame.stamina_land_cost = references[ 30 ].real( );
			frame.stamina_jump_cost = references[ 31 ].real( );
			frame.bhop_time_window = references[ 32 ].real( );
			frame.stamina_maximum = references[ 33 ].real( );
		}
	}
	convar_ref find_convar( std::string_view name )
	{
		const auto reg = g_cvar_registry.load( std::memory_order_acquire );
		if ( !reg || name.empty( ) ) return {};
		const std::array<std::string_view, 1> list{ name };
		const auto found = find_convars( reg, list );
		return found.empty( ) ? convar_ref{} : found[ 0 ];
	}
	convar_frame latest_convars( )
	{
		thread_local convar_frame previous{};
		if ( const auto current = published_convars.read() ) previous = *current;
		return previous;
	}
} // namespace velocity::game
