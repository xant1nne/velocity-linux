
// ================================================================================
// ##################################################
// # Bot: t.me/imguisource_bot
// # Main: t.me/ImGui_Source_FIXNEY (ImGui Source)
// # Two: t.me/il2cpp_src (shit src 🧨)
// ##################################################
// ================================================================================

#include <core/systems/command_protobuf.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <map>
#include <string>

namespace velocity::game {
	namespace {
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && ( !code || segment.executable ) && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		struct wire_field { unsigned number{}, type{}; std::uint64_t integer{}; std::span<const std::byte> bytes; };
		std::optional<std::uint64_t> varint( std::span<const std::byte> bytes, std::size_t& at )
		{
			std::uint64_t value{};
			for ( unsigned shift = 0; shift < 64 && at < bytes.size( ); shift += 7 )
			{
				const auto byte = std::to_integer<unsigned>( bytes[ at++ ] );
				if ( shift == 63 && byte > 1 ) return {};
				value |= std::uint64_t( byte & 127 ) << shift;
				if ( !( byte & 128 ) ) return value;
			}
			return {};
		}
		std::optional<std::vector<wire_field>> fields( std::span<const std::byte> bytes )
		{
			std::vector<wire_field> result;
			std::size_t at{};
			while ( at < bytes.size( ) )
			{
				const auto tag = varint( bytes, at );
				if ( !tag || !*tag || *tag > 0xffffffffu || result.size( ) >= 4096 ) return {};
				wire_field field{ unsigned( *tag >> 3 ), unsigned( *tag & 7 ) };
				if ( field.type == 0 )
				{
					const auto integer = varint( bytes, at );
					if ( !integer ) return {};
					field.integer = *integer;
				}
				else
				{
					std::uint64_t length = field.type == 1 ? 8 : field.type == 5 ? 4 : 0;
					if ( field.type == 2 ) { const auto size = varint( bytes, at ); if ( !size ) return {}; length = *size; }
					else if ( !length ) return {};
					if ( length > bytes.size( ) - at ) return {};
					field.bytes = bytes.subspan( at, length ); at += length;
				}
				result.push_back( field );
			}
			return result;
		}
		std::string text( std::span<const std::byte> bytes ) { return { reinterpret_cast<const char*>( bytes.data( ) ), bytes.size( ) }; }
		struct expected_field { const char* name; unsigned number, type; int bit; std::size_t offset; };
		struct expected_message { const char* name; std::size_t size; std::span<const expected_field> fields; };
		constexpr expected_field fields_in_button_state_pb[]{
			{ "buttonstate1", 1, 4, 0, proto::message_impl_offset + offsetof( proto::in_button_state_pb, m_buttonstate1 ) },
			{ "buttonstate2", 2, 4, 1, proto::message_impl_offset + offsetof( proto::in_button_state_pb, m_buttonstate2 ) },
			{ "buttonstate3", 3, 4, 2, proto::message_impl_offset + offsetof( proto::in_button_state_pb, m_buttonstate3 ) },
		};
		constexpr expected_field fields_subtick_move_step[]{
			{ "button", 1, 4, 0, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_button ) },
			{ "pressed", 2, 8, 1, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_pressed ) },
			{ "when", 3, 2, 2, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_when ) },
			{ "analog_forward_delta", 4, 2, 3, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_analog_forward_delta ) },
			{ "analog_left_delta", 5, 2, 4, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_analog_left_delta ) },
			{ "pitch_delta", 8, 2, 5, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_pitch_delta ) },
			{ "yaw_delta", 9, 2, 6, proto::message_impl_offset + offsetof( proto::subtick_move_step, m_yaw_delta ) },
		};
		constexpr expected_field fields_base_usercmd_pb[]{
			{ "legacy_command_number", 1, 5, 4, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_legacy_command_number ) },
			{ "client_tick", 2, 5, 5, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_client_tick ) },
			{ "prediction_offset_ticks_x256", 17, 13, 14, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_prediction_offset_ticks_x256 ) },
			{ "buttons_pb", 3, 11, 1, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_buttons_pb ) },
			{ "viewangles", 4, 11, 2, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_viewangles ) },
			{ "forwardmove", 5, 2, 6, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_forwardmove ) },
			{ "leftmove", 6, 2, 7, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_leftmove ) },
			{ "upmove", 7, 2, 8, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_upmove ) },
			{ "impulse", 8, 5, 9, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_impulse ) },
			{ "weaponselect", 9, 5, 10, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_weaponselect ) },
			{ "random_seed", 10, 5, 11, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_random_seed ) },
			{ "mousedx", 11, 5, 12, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_mousedx ) },
			{ "mousedy", 12, 5, 13, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_mousedy ) },
			{ "pawn_entity_handle", 14, 13, 17, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_pawn_entity_handle ) },
			{ "subtick_moves", 18, 11, -1, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_subtick_moves ) },
			{ "move_crc", 19, 12, 0, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_move_crc ) },
			{ "consumed_server_angle_changes", 20, 13, 15, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_consumed_server_angle_changes ) },
			{ "cmd_flags", 21, 5, 16, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_cmd_flags ) },
			{ "execution_notes", 22, 11, 3, proto::message_impl_offset + offsetof( proto::base_usercmd_pb, m_execution_notes ) },
		};
		constexpr expected_field fields_csgo_usercmd_pb[]{
			{ "base", 1, 11, 0, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_base ) },
			{ "input_history", 2, 11, -1, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_input_history ) },
			{ "attack1_start_history_index", 6, 5, 5, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_attack1_start_history_index ) },
			{ "attack2_start_history_index", 7, 5, 6, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_attack2_start_history_index ) },
			{ "left_hand_desired", 9, 8, 1, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_left_hand_desired ) },
			{ "is_predicting_body_shot_fx", 11, 8, 2, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_is_predicting_body_shot_fx ) },
			{ "is_predicting_head_shot_fx", 12, 8, 3, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_is_predicting_head_shot_fx ) },
			{ "is_predicting_kill_ragdolls", 13, 8, 4, proto::message_impl_offset + offsetof( proto::csgo_usercmd_pb, m_is_predicting_kill_ragdolls ) },
		};
		constexpr expected_field fields_input_history_entry[]{
			{ "view_angles", 2, 11, 0, proto::message_impl_offset + offsetof( proto::input_history_entry, m_view_angles ) },
			{ "render_tick_count", 4, 5, 9, proto::message_impl_offset + offsetof( proto::input_history_entry, m_render_tick_count ) },
			{ "render_tick_fraction", 5, 2, 10, proto::message_impl_offset + offsetof( proto::input_history_entry, m_render_tick_fraction ) },
			{ "player_tick_count", 6, 5, 11, proto::message_impl_offset + offsetof( proto::input_history_entry, m_player_tick_count ) },
			{ "player_tick_fraction", 7, 2, 12, proto::message_impl_offset + offsetof( proto::input_history_entry, m_player_tick_fraction ) },
			{ "cl_interp", 12, 11, 1, proto::message_impl_offset + offsetof( proto::input_history_entry, m_cl_interp ) },
			{ "sv_interp0", 13, 11, 2, proto::message_impl_offset + offsetof( proto::input_history_entry, m_sv_interp0 ) },
			{ "sv_interp1", 14, 11, 3, proto::message_impl_offset + offsetof( proto::input_history_entry, m_sv_interp1 ) },
			{ "player_interp", 15, 11, 4, proto::message_impl_offset + offsetof( proto::input_history_entry, m_player_interp ) },
			{ "frame_number", 64, 5, 13, proto::message_impl_offset + offsetof( proto::input_history_entry, m_frame_number ) },
			{ "target_ent_index", 65, 5, 14, proto::message_impl_offset + offsetof( proto::input_history_entry, m_target_ent_index ) },
			{ "shoot_position", 66, 11, 5, proto::message_impl_offset + offsetof( proto::input_history_entry, m_shoot_position ) },
			{ "target_head_pos_check", 67, 11, 6, proto::message_impl_offset + offsetof( proto::input_history_entry, m_target_head_pos_check ) },
			{ "target_abs_pos_check", 68, 11, 7, proto::message_impl_offset + offsetof( proto::input_history_entry, m_target_abs_pos_check ) },
			{ "target_abs_ang_check", 69, 11, 8, proto::message_impl_offset + offsetof( proto::input_history_entry, m_target_abs_ang_check ) },
		};
		constexpr expected_field fields_interpolation_info[]{
			{ "src_tick", 1, 5, 1, proto::message_impl_offset + offsetof( proto::interpolation_info, m_src_tick ) },
			{ "dst_tick", 2, 5, 2, proto::message_impl_offset + offsetof( proto::interpolation_info, m_dst_tick ) },
			{ "frac", 3, 2, 0, proto::message_impl_offset + offsetof( proto::interpolation_info, m_frac ) },
		};
		constexpr expected_field fields_interpolation_info_cl[]{
			{ "frac", 3, 2, 0, proto::message_impl_offset + offsetof( proto::interpolation_info_cl, m_frac ) },
		};
		constexpr expected_field fields_msg_qangle[]{
			{ "x", 1, 2, 0, proto::message_impl_offset + offsetof( proto::msg_qangle, m_x ) },
			{ "y", 2, 2, 1, proto::message_impl_offset + offsetof( proto::msg_qangle, m_y ) },
			{ "z", 3, 2, 2, proto::message_impl_offset + offsetof( proto::msg_qangle, m_z ) },
		};
		constexpr expected_field fields_msg_vector[]{
			{ "x", 1, 2, 0, proto::message_impl_offset + offsetof( proto::msg_vector, m_x ) },
			{ "y", 2, 2, 1, proto::message_impl_offset + offsetof( proto::msg_vector, m_y ) },
			{ "z", 3, 2, 2, proto::message_impl_offset + offsetof( proto::msg_vector, m_z ) },
			{ "w", 4, 2, 3, proto::message_impl_offset + offsetof( proto::msg_vector, m_w ) },
		};
		const expected_message messages[]{
			{ "CInButtonStatePB", ( proto::message_impl_offset + sizeof( proto::in_button_state_pb ) + 7 ) & ~std::size_t( 7 ), fields_in_button_state_pb },
			{ "CSubtickMoveStep", ( proto::message_impl_offset + sizeof( proto::subtick_move_step ) + 7 ) & ~std::size_t( 7 ), fields_subtick_move_step },
			{ "CBaseUserCmdPB", ( proto::message_impl_offset + sizeof( proto::base_usercmd_pb ) + 7 ) & ~std::size_t( 7 ), fields_base_usercmd_pb },
			{ "CSGOUserCmdPB", ( proto::message_impl_offset + sizeof( proto::csgo_usercmd_pb ) + 7 ) & ~std::size_t( 7 ), fields_csgo_usercmd_pb },
			{ "CSGOInputHistoryEntryPB", ( proto::message_impl_offset + sizeof( proto::input_history_entry ) + 7 ) & ~std::size_t( 7 ), fields_input_history_entry },
			{ "CSGOInterpolationInfoPB", ( proto::message_impl_offset + sizeof( proto::interpolation_info ) + 7 ) & ~std::size_t( 7 ), fields_interpolation_info },
			{ "CSGOInterpolationInfoPB_CL", ( proto::message_impl_offset + sizeof( proto::interpolation_info_cl ) + 7 ) & ~std::size_t( 7 ), fields_interpolation_info_cl },
			{ "CMsgQAngle", ( proto::message_impl_offset + sizeof( proto::msg_qangle ) + 7 ) & ~std::size_t( 7 ), fields_msg_qangle },
			{ "CMsgVector", ( proto::message_impl_offset + sizeof( proto::msg_vector ) + 7 ) & ~std::size_t( 7 ), fields_msg_vector },
		};
		std::uintptr_t descriptor_table( const memory::module& module, std::uintptr_t table )
		{
			std::uintptr_t result{};
			for ( unsigned i = 0; i < 64; ++i )
			{
				const auto method = memory::safe_read<std::uintptr_t>( table + i * 8 ).value_or( 0 );
				if ( !contains( module, method, 1, true ) ) break;
				if ( !contains( module, method, 26, true ) ) continue;
				const auto bytes = std::span( reinterpret_cast<const std::byte*>( method ), 26 );
				if ( memory::resolve_in_bytes( bytes, "48 8d 15 ? ? ? ? 48 8d 35 ? ? ? ? 48 8d 3d ? ? ? ? e9 ? ? ? ?", method ) != method ) continue;
				const auto getter = memory::resolve_in_bytes( bytes.subspan( 14, 7 ), "48 8d 3d * ? ? ? ?", method + 14 );
				if ( !contains( module, getter, 8, true ) ) return 0;
				const auto code = std::span( reinterpret_cast<const std::byte*>( getter ), 8 );
				if ( memory::resolve_in_bytes( code, "48 8d 05 ? ? ? ? c3", getter ) != getter ) return 0;
				const auto candidate = memory::resolve_in_bytes( code.first( 7 ), "48 8d 05 * ? ? ? ?", getter );
				if ( result && result != candidate ) return 0;
				result = candidate;
			}
			return result;
		}
		bool verify_message( const memory::module& module, const expected_message& expected, std::uintptr_t table )
		{
			// DescriptorTable and MigrationSchema are native protobuf ABI, not game offsets.
			const auto descriptor = descriptor_table( module, table );
			if ( !contains( module, descriptor, 80 ) ) return false;
			const auto size = memory::safe_read<std::uint32_t>( descriptor + 4 ).value_or( 0 );
			const auto serialized = memory::safe_read<std::uintptr_t>( descriptor + 8 ).value_or( 0 );
			const auto count = memory::safe_read<std::uint32_t>( descriptor + 44 ).value_or( 0 );
			const auto schemas = memory::safe_read<std::uintptr_t>( descriptor + 48 ).value_or( 0 );
			const auto defaults = memory::safe_read<std::uintptr_t>( descriptor + 56 ).value_or( 0 );
			const auto offsets = memory::safe_read<std::uintptr_t>( descriptor + 64 ).value_or( 0 );
			if ( !size || size > 1024 * 1024 || !count || count > 512 || !contains( module, serialized, size ) || !contains( module, schemas, count * 16 ) || !contains( module, defaults, count * 8 ) ) return false;
			const auto file = fields( { reinterpret_cast<const std::byte*>( serialized ), size } );
			if ( !file ) return false;
			unsigned index{};
			for ( const auto& message : *file )
			{
				if ( message.number != 4 || message.type != 2 ) continue;
				const auto members = fields( message.bytes );
				if ( !members || index >= count ) return false;
				std::string name;
				std::vector<wire_field> native_fields;
				for ( const auto& member : *members ) { if ( member.number == 1 && member.type == 2 ) name = text( member.bytes ); if ( member.number == 2 && member.type == 2 ) native_fields.push_back( member ); }
				if ( name != expected.name ) { ++index; continue; }
				if ( native_fields.size( ) != expected.fields.size( ) ) return false;
				const auto object = memory::safe_read<std::uintptr_t>( defaults + index * 8 ).value_or( 0 );
				if ( !contains( module, object, expected.size ) || memory::safe_read<std::uintptr_t>( object ) != table ) return false;
				std::array<std::int32_t, 4> schema;
				if ( !memory::copy_read( schemas + index * 16, schema.data( ), sizeof( schema ) ) || schema[ 0 ] < 0 || schema[ 0 ] > 65536 || schema[ 1 ] < 0 || schema[ 1 ] > 65536 || schema[ 2 ] != -1 || schema[ 3 ] != std::int32_t( expected.size ) ) return false;
				const auto field_offsets = offsets + schema[ 0 ] * 4, bits = offsets + schema[ 1 ] * 4;
				if ( !contains( module, field_offsets, ( 6 + native_fields.size( ) ) * 4 ) || !contains( module, bits, native_fields.size( ) * 4 ) || memory::safe_read<std::uint32_t>( field_offsets ) != proto::message_impl_offset || memory::safe_read<std::uint32_t>( field_offsets + 4 ) != 8 ) return false;
				for ( unsigned i = 0; i < native_fields.size( ); ++i )
				{
					const auto definition = fields( native_fields[ i ].bytes );
					if ( !definition ) return false;
					std::string field_name; unsigned number{}, type{};
					for ( const auto& field : *definition ) { if ( field.number == 1 && field.type == 2 ) field_name = text( field.bytes ); if ( field.number == 3 && field.type == 0 ) number = field.integer; if ( field.number == 5 && field.type == 0 ) type = field.integer; }
					const auto wanted = std::find_if( expected.fields.begin( ), expected.fields.end( ), [ & ]( const auto& field ) { return field_name == field.name; } );
					if ( wanted == expected.fields.end( ) || wanted->number != number || wanted->type != type || memory::safe_read<std::int32_t>( bits + i * 4 ) != wanted->bit || memory::safe_read<std::uint32_t>( field_offsets + ( 6 + i ) * 4 ) != wanted->offset ) return false;
				}
				return true;
			}
			return false;
		}
		std::uintptr_t allocator( const memory::module& module, std::uintptr_t table, std::size_t size )
		{
			std::uintptr_t result{};
			for ( unsigned i = 0; i < 64; ++i )
			{
				const auto method = memory::safe_read<std::uintptr_t>( table + i * 8 ).value_or( 0 );
				if ( !contains( module, method, 1, true ) ) break;
				if ( !contains( module, method, 8, true ) ) continue;
				const auto code = std::span( reinterpret_cast<const std::byte*>( method ), 8 );
				if ( memory::resolve_in_bytes( code, "48 89 f7 e9 ? ? ? ?", method ) != method ) continue;
				const auto target = memory::resolve_in_bytes( code.subspan( 3 ), "> e9 ? ? ? ?", method + 3 );
				if ( !contains( module, target, 192, true ) ) return 0;
				const auto body = std::span( reinterpret_cast<const std::byte*>( target ), 192 );
				bool typed = false, sized = false;
				for ( std::size_t j = 0; j + 7 <= body.size( ); ++j )
				{
					if ( ( body[ j ] == std::byte{ 0x48 } || body[ j ] == std::byte{ 0x4c } ) && body[ j + 1 ] == std::byte{ 0x8d } && ( std::to_integer<unsigned>( body[ j + 2 ] ) & 0xc7 ) == 5 )
					{
						std::int32_t displacement{}; std::memcpy( &displacement, body.data( ) + j + 3, 4 );
						if ( target + j + 7 + displacement == table ) typed = true;
					}
					if ( body[ j ] == std::byte{ 0xbe } || body[ j ] == std::byte{ 0xbf } ) { std::uint32_t immediate{}; std::memcpy( &immediate, body.data( ) + j + 1, 4 ); if ( immediate == size ) sized = true; }
				}
				if ( !typed || !sized || result ) return 0;
				result = target;
			}
			return result;
		}
	}
	std::optional<command_protobuf_bindings> discover_command_protobuf( const memory::module& module )
	{
		std::map<std::string_view, std::uintptr_t> tables;
		for ( const auto& expected : messages )
		{
			const auto table = memory::find_vtable_by_rtti( module.base, expected.name );
			if ( !table || !verify_message( module, expected, table ) ) { std::fprintf( stderr, "[velocity] native protobuf layout rejected: %s\n", expected.name ); return {}; }
			tables.emplace( expected.name, table );
		}
		command_protobuf_bindings result;
		auto& functions = result.functions;
		functions.allocate_subtick = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CSubtickMoveStep" ), 56 ) );
		functions.allocate_buttons = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CInButtonStatePB" ), 48 ) );
		result.allocate_base = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CBaseUserCmdPB" ), 136 ) );
		result.allocate_angles = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CMsgQAngle" ), 40 ) );
		result.allocate_vector = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CMsgVector" ), 40 ) );
		result.allocate_interp = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CSGOInterpolationInfoPB" ), 40 ) );
		result.allocate_cl_interp = reinterpret_cast<command_functions::allocate_fn>( allocator( module, tables.at( "CSGOInterpolationInfoPB_CL" ), 32 ) );
		result.vector_vtable = tables.at( "CMsgVector" ); result.interp_vtable = tables.at( "CSGOInterpolationInfoPB" ); result.cl_interp_vtable = tables.at( "CSGOInterpolationInfoPB_CL" );
		if ( !result.allocate_angles || !result.allocate_vector || !result.allocate_interp || !result.allocate_cl_interp ) return {};
		result.delete_base = memory::safe_read<std::uintptr_t>( tables.at( "CBaseUserCmdPB" ) + sizeof( std::uintptr_t ) ).value_or( 0 );
		functions.append = reinterpret_cast<command_functions::append_fn>( memory::resolve_in_module( module, "55 53 48 89 f5 51 48 8b 47 10 48 89 fb 48 85 c0 74 07 8b 4f 0c 39 08 75 0d" ) );
		functions.mutable_string = reinterpret_cast<command_functions::mutable_string_fn>( memory::resolve_in_module( module, "48 8b 07 a8 02 75 05 e9 ? ? ? ? 48 83 e0 fc c3" ) );
		const auto assign = memory::get_module_export_with_base( module.base, "_ZNSs6assignEPKcm" );
		std::fprintf( stderr, "[velocity] native protobuf functions: subtick=%zx buttons=%zx base=%zx delete=%zx append=%zx mutable=%zx assign=%zx\n", reinterpret_cast<std::uintptr_t>( functions.allocate_subtick ) - module.base, reinterpret_cast<std::uintptr_t>( functions.allocate_buttons ) - module.base, reinterpret_cast<std::uintptr_t>( result.allocate_base ) - module.base, result.delete_base - module.base, reinterpret_cast<std::uintptr_t>( functions.append ) - module.base, reinterpret_cast<std::uintptr_t>( functions.mutable_string ) - module.base, assign - module.base );
		if ( !contains( module, assign, 1, true ) || !contains( module, result.delete_base, 1, true ) || !result.allocate_base ) return {};
		functions.assign_string = reinterpret_cast<command_functions::assign_string_fn>( assign );
		return functions.ready( ) ? std::optional{ result } : std::nullopt;
	}
}
