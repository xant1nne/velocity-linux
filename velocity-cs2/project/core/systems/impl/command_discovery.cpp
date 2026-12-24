
// ================================================================================
// @project     ImGui Source
// @bot         t.me/imguisource_bot
// @channel_1   t.me/ImGui_Source_FIXNEY (ImGui Source)
// @channel_2   t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/command_discovery.hpp>
#include <utilities/debug_log.hpp>
#include <algorithm>
#include <array>
#include <cstdio>

namespace velocity::game {
	namespace {
		constexpr std::string_view ring_index = "48 63 d3 89 d9 48 69 d2 ? ? ? ? c1 f9 1f 48 c1 fa ? 29 ca 69 ca ? ? ? ? 89 da 29 ca 48 63 d2 48 69 d2 ? ? ? ? 48 01 d0 31 d2 3b 58 ?";
		constexpr std::string_view ring_head = "48 8b 1d ? ? ? ? e8 ? ? ? ? 89 c6 31 c0 83 fe ff 0f 95 c0 48 89 df 29 c6 e8 ? ? ? ? 48 8b 5d ? 8b 80 ? ? ? ? c9 c3";
		constexpr std::string_view kind_test = "e8 ? ? ? ? 84 c0 0f 85 ? ? ? ? 41 83 bf ? ? ? ? 02 0f 84 ? ? ? ?";
		constexpr std::string_view held_store = "49 8b 17 41 83 c4 01 49 89 96 ? ? ? ? 49 8b 57 08 49 09 96 ? ? ? ? 49 8b 57 10 49 09 96 ? ? ? ?";
		constexpr std::string_view command_init = "48 8d 05 ? ? ? ? c7 45 ? ff ff ff ff 48 89 85 ? ? ? ? 48 83 c0 ? 48 89 85 ? ? ? ?";
		std::uint32_t operand( std::span<const std::byte> bytes, std::size_t offset )
		{
			std::uint32_t value{};
			std::memcpy( &value, bytes.data( ) + offset, 4 );
			return value;
		}
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code = false, bool write = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && ( !code || segment.executable ) && ( !write || segment.writable ) && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		std::uintptr_t nearby( const memory::module& module, std::uintptr_t start, std::size_t length, std::string_view pattern )
		{
			if ( !start || length > std::numeric_limits<std::uintptr_t>::max( ) - start ) return 0;
			auto region = module;
			for ( auto& segment : region.segments ) { segment.begin = std::max( segment.begin, start ); segment.end = std::min( segment.end, start + length ); }
			return memory::resolve_in_module( region, pattern );
		}
		struct method { std::uintptr_t address{}; std::uint32_t slot{}; };
		std::optional<method> find_method( const memory::module& module, std::uintptr_t table, std::string_view pattern )
		{
			std::optional<method> result;
			// The patterns here use one token per byte, without parser operations.
			const auto width = std::count( pattern.begin( ), pattern.end( ), ' ' ) + 1;
			for ( unsigned i = 0; i < 1024; ++i )
			{
				if ( !table || table > std::numeric_limits<std::uintptr_t>::max( ) - i * sizeof( std::uintptr_t ) || !contains( module, table + i * 8, 8 ) ) return {};
				const auto target = memory::safe_read<std::uintptr_t>( table + i * 8 ).value_or( 0 );
				if ( !contains( module, target, 1, true ) ) return result;
				if ( !contains( module, target, width, true ) ) continue;
				if ( memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( target ), width ), pattern, target ) != target ) continue;
				if ( result ) return {};
				result = method{ target, i };
			}
			return {};
		}
		std::uintptr_t call_target( const memory::module& module, std::uintptr_t site )
		{
			std::array<std::byte, 5> code;
			return contains( module, site, code.size( ), true ) && memory::copy_read( site, code.data( ), code.size( ) ) ? memory::resolve_in_bytes( code, "> e8 ? ? ? ?", site ) : 0;
		}
	}
	std::optional<command_ring_layout> decode_command_ring( std::span<const std::byte> index, std::span<const std::byte> head, std::span<const std::byte> kind )
	{
		if ( index.size( ) != 49 || head.size( ) != 44 || kind.size( ) != 27 || memory::resolve_in_bytes( index, ring_index, 1 ) != 1 || memory::resolve_in_bytes( head, ring_head, 1 ) != 1 || memory::resolve_in_bytes( kind, kind_test, 1 ) != 1 ) return {};
		const command_ring_layout ring{ operand( index, 23 ), operand( index, 37 ), operand( head, 38 ), std::to_integer<std::uint8_t>( index[ 48 ] ), operand( kind, 16 ) };
		if ( !valid_command_ring_layout( ring ) ) return {};
		// Prove this signed multiply/shift quotient is exact for every positive int.
		const auto magic = operand( index, 8 ), shift = std::to_integer<unsigned>( index[ 18 ] );
		if ( !magic || magic > std::uint32_t( std::numeric_limits<int>::max( ) ) || shift < 1 || shift > 62 ) return {};
		const auto scale = std::uint64_t( 1 ) << shift;
		if ( magic != ( scale + ring.count - 1 ) / ring.count ) return {};
		const auto error = std::uint64_t( magic ) * ring.count - scale;
		if ( std::uint64_t( std::numeric_limits<int>::max( ) / ring.count ) * error + std::uint64_t( magic ) * ( ring.count - 1 ) >= scale ) return {};
		return ring;
	}
	std::optional<std::uint32_t> decode_held_buttons_offset( std::span<const std::byte> code )
	{
		if ( code.size( ) != 36 || memory::resolve_in_bytes( code, held_store, 1 ) != 1 ) return {};
		const auto first = operand( code, 10 );
		return first >= 8 && first < 0x100000 - 24 && first % 8 == 0 && operand( code, 21 ) == first + 8 && operand( code, 32 ) == first + 16 ? std::optional{ first } : std::nullopt;
	}
	std::optional<std::uintptr_t> command_secondary_vtable( const memory::module& module, std::uintptr_t primary, std::span<const std::byte> initializer, std::uintptr_t address )
	{
		if ( initializer.size( ) != 32 || !primary || primary < 16 || memory::resolve_in_bytes( initializer, command_init, address ) != address ) return {};
		if ( memory::resolve_in_bytes( initializer.first( 7 ), "48 8d 05 * ? ? ? ?", address ) != primary ) return {};
		const auto displacement = std::to_integer<unsigned>( initializer[ 24 ] );
		if ( displacement < 16 || displacement >= 128 || displacement % 8 || primary > std::numeric_limits<std::uintptr_t>::max( ) - displacement ) return {};
		if ( std::int64_t( std::int32_t( operand( initializer, 28 ) ) ) - std::int32_t( operand( initializer, 17 ) ) != offsetof( native_command, proto_vtable ) ) return {};
		const auto secondary = primary + displacement;
		if ( !contains( module, primary - 8, 8 ) || !contains( module, secondary - 16, 24 ) ) return {};
		const auto type = memory::safe_read<std::uintptr_t>( primary - 8 ).value_or( 0 );
		const auto top = memory::safe_read<std::intptr_t>( secondary - 16 );
		const auto first = memory::safe_read<std::uintptr_t>( secondary ).value_or( 0 );
		if ( !type || !top || *top != -std::intptr_t( offsetof( native_command, proto_vtable ) ) || memory::safe_read<std::uintptr_t>( secondary - 8 ) != type || !contains( module, first, 1, true ) ) return {};
		return secondary;
	}
	std::optional<command_bindings> discover_command_bindings( const memory::module& module )
	{
		const auto reject = []( const char* reason ) -> std::optional<command_bindings> { std::fprintf( stderr, "[velocity] native command discovery rejected: %s\n", reason ); return {}; };
		command_bindings binding;
		binding.base = module.base;
		const auto input = discover_input_angles( module );
		if ( !input ) return reject( "input angle layout/storage not verified" );
		binding.input = *input;
		std::fprintf( stderr,
			"[velocity] input angles: storage=%zx getter=%zx setter=%zx record=%zx vtable=%zx fallback=%x count=%x records=%x stride=%x record_angles=%x\n",
			binding.input.storage - module.base, binding.input.getter - module.base,
			binding.input.setter - module.base, binding.input.record_writer - module.base,
			binding.input.layout.vtable - module.base, binding.input.layout.fallback,
			binding.input.layout.count, binding.input.layout.records, binding.input.layout.stride,
			binding.input.layout.record_angles );
		velocity::debug::log( "input_angles storage=%#zx getter=%#zx setter=%#zx record=%#zx vtable=%#zx fallback=%#x count=%#x records=%#x stride=%#x record_angles=%#x",
			binding.input.storage - module.base, binding.input.getter - module.base, binding.input.setter - module.base,
			binding.input.record_writer - module.base, binding.input.layout.vtable - module.base, binding.input.layout.fallback,
			binding.input.layout.count, binding.input.layout.records, binding.input.layout.stride, binding.input.layout.record_angles );
		binding.movement_vtable = memory::find_vtable_by_rtti( module.base, "CCSPlayer_MovementServices" );
		const auto create = find_method( module, input->layout.vtable, "55 48 89 e5 41 57 41 56 41 55 41 54 53 48 81 ec ? ? ? ? 89 95 ? ? ? ? 85 f6 74 ?" );
		const auto restore = find_method( module, input->layout.vtable, "55 48 89 e5 53 48 89 fb 48 83 ec 08 e8 ? ? ? ? 48 8b 05 ? ? ? ? c6 83 ? ? ? ? 00 48 c7 83 ? ? ? ? ff ff ff ff" );
		const auto finalize = find_method( module, input->layout.vtable, "55 48 89 e5 41 57 49 89 ff 41 56 49 89 d6 41 55 41 54 53 89 f3 48 81 ec ? ? ? ?" );
		const auto setup = find_method( module, binding.movement_vtable, "55 48 89 e5 41 57 41 56 41 55 49 89 f5 41 54 49 89 fc 53 48 89 d3 48 83 ec ? e8" );
		if ( !create || !restore || !finalize || !setup || create->slot == restore->slot || create->slot == finalize->slot || restore->slot == finalize->slot ) return reject( "input/movement virtual methods missing or ambiguous" );
		binding.create_move = create->address; binding.create_slot = create->slot;
		binding.restore = restore->address; binding.restore_slot = restore->slot;
		binding.finalize = finalize->address; binding.finalize_slot = finalize->slot;
		binding.setup = setup->address; binding.setup_slot = setup->slot;
		auto& layout = binding.layout;
		layout.command_vtable = memory::find_vtable_by_rtti( module.base, "CUserCmd" );
		layout.buttons_vtable = memory::find_vtable_by_rtti( module.base, "CInButtonState" );
		layout.base_vtable = memory::find_vtable_by_rtti( module.base, "CBaseUserCmdPB" );
		layout.angles_vtable = memory::find_vtable_by_rtti( module.base, "CMsgQAngle" );
		layout.buttons_proto_vtable = memory::find_vtable_by_rtti( module.base, "CInButtonStatePB" );
		layout.subtick_vtable = memory::find_vtable_by_rtti( module.base, "CSubtickMoveStep" );
		layout.history_vtable = memory::find_vtable_by_rtti( module.base, "CSGOInputHistoryEntryPB" );
		if ( !layout.command_vtable || !layout.buttons_vtable || !layout.base_vtable || !layout.angles_vtable || !layout.buttons_proto_vtable || !layout.subtick_vtable || !layout.history_vtable ) return reject( "command/protobuf RTTI missing" );
		const auto initializer = nearby( module, binding.create_move, 0x1000, command_init );
		std::array<std::byte, 32> initializer_code;
		if ( !initializer || !memory::copy_read( initializer, initializer_code.data( ), initializer_code.size( ) ) ) return reject( "command constructor missing" );
		const auto secondary = command_secondary_vtable( module, layout.command_vtable, initializer_code, initializer );
		if ( !secondary ) return reject( "secondary command vtable/header not verified" );
		layout.command_proto_vtable = *secondary;
		const auto head = memory::resolve_in_module( module, ring_head ), index = memory::resolve_in_module( module, ring_index ), kind = memory::resolve_in_module( module, kind_test );
		std::array<std::byte, 44> head_code;
		std::array<std::byte, 49> index_code;
		std::array<std::byte, 27> kind_code;
		if ( !head || !index || !kind || !memory::copy_read( head, head_code.data( ), head_code.size( ) ) || !memory::copy_read( index, index_code.data( ), index_code.size( ) ) || !memory::copy_read( kind, kind_code.data( ), kind_code.size( ) ) ) return reject( "ring/head/kind code missing or ambiguous" );
		const auto ring = decode_command_ring( index_code, head_code, kind_code );
		if ( !ring ) return reject( "command ring/layout quotient not verified" );
		layout.ring = *ring;
		binding.manager_storage = memory::resolve_in_bytes( std::span( head_code ).first( 7 ), "48 8b 1d * ? ? ? ?", head );
		if ( !contains( module, binding.manager_storage, sizeof( std::uintptr_t ), false, true ) || binding.manager_storage % 8 ) return reject( "command manager storage invalid" );
		const auto selector = memory::resolve_in_module( module, "4c 8b 25 ? ? ? ? 53 89 f3 e8 ? ? ? ? 83 f8 ff 89 c6 0f 95 c0 4c 89 e7 0f b6 c0 29 c6 e8 ? ? ? ? 85 db 7e ?" );
		std::array<std::byte, 7> selector_storage;
		if ( !selector || selector + 40 != index || !memory::copy_read( selector, selector_storage.data( ), selector_storage.size( ) ) || memory::resolve_in_bytes( selector_storage, "4c 8b 25 * ? ? ? ?", selector ) != binding.manager_storage ) return reject( "ring paths use different managers" );
		const auto select_ring = call_target( module, head + 27 );
		if ( !select_ring || select_ring != call_target( module, selector + 31 ) || call_target( module, head + 7 ) != call_target( module, selector + 10 ) || !nearby( module, select_ring, 48, "48 8b 04 c7" ) ) return reject( "ring/controller selection ABI changed" );
		const auto held = memory::resolve_in_module( module, held_store );
		std::array<std::byte, 36> held_code;
		if ( !held || !memory::copy_read( held, held_code.data( ), held_code.size( ) ) ) return reject( "native held-button stores missing" );
		const auto held_offset = decode_held_buttons_offset( held_code );
		if ( !held_offset ) return reject( "native held-button stores disagree" );
		binding.held_buttons = *held_offset;
		binding.validate_call = kind;
		binding.validate = call_target( module, kind );
		if ( !binding.validate || !nearby( module, binding.validate, 48, "48 8b 56 40 48 85 d2 0f 84 ? ? ? ? 48 63 42 20 83 f8 20 0f 8f ? ? ? ? 55 48 89 e5" ) ) return reject( "subtick validator ABI changed" );
		const auto proto = memory::find_vtable_by_rtti( module.base, "CSGOUserCmdPB" );
		const auto size = find_method( module, proto, "55 48 89 e5 41 56 41 55 41 54 49 89 fc 53 4c 8b 6f 28 4c 63 77 20" );
		if ( !size ) return reject( "command protobuf size method missing or ambiguous" );
		binding.command_size = size->address;
		const auto protobuf = discover_command_protobuf( module );
		if ( !protobuf ) return reject( "protobuf metadata/functions not verified" );
		binding.protobuf = *protobuf;
		return binding;
	}
}
