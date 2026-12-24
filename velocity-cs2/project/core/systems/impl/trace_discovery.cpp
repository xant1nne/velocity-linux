
// ================================================================================
// Uploaded to @imguisource_bot
// Sub: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Sub: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/trace_discovery.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <algorithm>
#include <array>
#include <cstdio>
#include <limits>

namespace velocity::game {
	namespace {
		constexpr std::string_view player_setup = "48 8d 05 ? ? ? ? 48 89 85 ? ? ? ? 0f b7 85 ? ? ? ? c7 85 ? ? ? ? ff ff ff ff 48 c7 85 ? ? ? ? 00 00 04 00 66 25 fd 00 66 0d 02 01 66 89 85 ? ? ? ?";
		std::optional<std::uintptr_t> relative( std::uintptr_t next, std::int32_t delta )
		{
			if ( delta < 0 )
			{
				const auto amount = std::uint64_t( -std::int64_t( delta ) );
				return next >= amount ? std::optional{ next - amount } : std::nullopt;
			}
			return next <= std::numeric_limits<std::uintptr_t>::max( ) - std::uint32_t( delta ) ? std::optional{ next + std::uint32_t( delta ) } : std::nullopt;
		}
		std::int32_t operand( std::span<const std::byte> bytes, std::size_t offset )
		{
			std::int32_t value{};
			std::memcpy( &value, bytes.data( ) + offset, 4 );
			return value;
		}
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code, bool write = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) {
				return segment.readable && ( !code || segment.executable ) && ( !write || segment.writable ) && address >= segment.begin && address < segment.end && size <= segment.end - address;
			} );
		}
		std::uintptr_t rip( const memory::module& module, std::uintptr_t instruction, unsigned displacement, unsigned length )
		{
			if ( !contains( module, instruction, length, true ) ) return 0;
			const auto delta = memory::safe_read<std::int32_t>( instruction + displacement );
			return delta ? relative( instruction + length, *delta ).value_or( 0 ) : 0;
		}
		std::uintptr_t nearby( const memory::module& module, std::uintptr_t start, std::size_t maximum, std::string_view pattern )
		{
			if ( !start || maximum > std::numeric_limits<std::uintptr_t>::max( ) - start ) return 0;
			auto region = module;
			for ( auto& segment : region.segments )
			{
				segment.begin = std::max( segment.begin, start );
				segment.end = std::min( segment.end, start + maximum );
			}
			return memory::resolve_in_module( region, pattern );
		}
		bool owns_method( const memory::module& module, std::uintptr_t table, std::uintptr_t target )
		{
			unsigned matches = 0;
			for ( unsigned i = 0; i < 1024; ++i )
			{
				if ( table > std::numeric_limits<std::uintptr_t>::max( ) - i * sizeof( std::uintptr_t ) ) return false;
				const auto entry = table + i * sizeof( std::uintptr_t );
				if ( !contains( module, entry, sizeof( std::uintptr_t ), false ) ) return false;
				const auto method = memory::safe_read<std::uintptr_t>( entry ).value_or( 0 );
				if ( !contains( module, method, 1, true ) ) return matches == 1;
				matches += method == target;
			}
			return false;
		}
	}
	std::optional<player_trace_filter_layout> decode_player_trace_filter( std::span<const std::byte> code, std::uintptr_t address )
	{
		if ( code.size( ) != 57 || address > std::numeric_limits<std::uintptr_t>::max( ) - code.size( ) || memory::resolve_in_bytes( code, player_setup, address ) != address || !address ) return {};
		const auto table = relative( address + 7, operand( code, 3 ) );
		const auto base = std::int64_t( operand( code, 10 ) );
		const auto flags = std::int64_t( operand( code, 17 ) ) - base, interacts_as = std::int64_t( operand( code, 34 ) ) - base;
		if ( !table || !*table || operand( code, 53 ) != operand( code, 17 ) || flags < 8 || flags > 0x50 - 2 || interacts_as < 8 || interacts_as > 0x50 - 8 || interacts_as % 8 ) return {};
		if ( flags < interacts_as + 8 && interacts_as < flags + 2 ) return {};
		return player_trace_filter_layout{ *table, static_cast<std::uint32_t>( interacts_as ), static_cast<std::uint32_t>( flags ) };
	}
	std::optional<trace_bindings> discover_trace_bindings( const memory::module& module )
	{
		const auto reject = []( const char* reason ) -> std::optional<trace_bindings> {
			std::fprintf( stderr, "[velocity] native trace discovery rejected: %s\n", reason );
			return {};
		};
		trace_bindings binding;
		binding.player_bbox = memory::resolve_in_module( module, "55 48 89 e5 41 57 49 89 d7 41 56 41 55 49 89 f5 41 54 49 89 fc 53 48 89 cb 48 81 ec ? ? ? ? 48 8d 05 ? ? ? ? 4c 89 85 ? ? ? ? 4c 8b 71 10 48 8b 38" );
		binding.shape = memory::resolve_in_module( module, "55 48 8d 05 ? ? ? ? 48 89 e5 41 57 49 89 f7 41 56 48 8d 35 ? ? ? ? 49 89 ce 41 55 4d 89 c5 41 54 49 89 d4 53 4c 89 cb" );
		binding.filter_constructor = memory::resolve_in_module( module, "48 b8 00 00 00 00 ff ff 00 00 55 66 0f ef c0 48 89 e5 41 56 41 55 49 89 d5 41 54 49 89 f4 53 48 89 fb" );
		if ( !binding.player_bbox || !binding.shape || !binding.filter_constructor ) return reject( "entry signatures missing or ambiguous" );
		binding.manager_storage = rip( module, binding.player_bbox + 32, 3, 7 );
		if ( !contains( module, binding.manager_storage, sizeof( std::uintptr_t ), false, true ) || binding.manager_storage % alignof( std::uintptr_t ) ) return reject( "manager storage is not writable/aligned" );
		const auto bbox_call = nearby( module, binding.player_bbox, 0x1000, "4c 8b 8d ? ? ? ? 49 89 d8 4c 89 e9 4c 89 e2 48 8d 85 ? ? ? ? 48 89 c6 48 89 85 ? ? ? ? e8 ? ? ? ?" );
		if ( !bbox_call || rip( module, bbox_call + 33, 1, 5 ) != binding.shape ) return reject( "bbox six-register call does not reach TraceShape" );
		binding.filter_vtable = memory::find_vtable_by_rtti( module.base, "CCSTraceFilterSimple" );
		binding.player_filter_vtable = memory::find_vtable_by_rtti( module.base, "CTraceFilterPlayerMovementCS" );
		binding.pawn_vtable = memory::find_vtable_by_rtti( module.base, "C_CSPlayerPawn" );
		if ( !binding.filter_vtable || !binding.player_filter_vtable || !binding.pawn_vtable ) return reject( "trace/pawn RTTI missing" );
		const auto filter_table = nearby( module, binding.filter_constructor, 0x400, "48 8d 05 ? ? ? ? 4c 89 e7 48 89 03 49 8b 04 24 ff 90 ? ? ? ?" );
		const auto filter_init = nearby( module, binding.filter_constructor, 0x400, "0f 11 47 ? 66 0f 76 c0 88 4f ? 0f 11 47 ? 48 89 57 ? 48 89 07 c6 47 ? 00 c6 47 ? 0f" );
		const auto filter_flags = nearby( module, binding.filter_constructor, 0x400, "48 89 47 ? b8 00 49 00 00 66 89 47 ? 48 8d 05 ? ? ? ?" );
		if ( !filter_table || rip( module, filter_table, 3, 7 ) != binding.filter_vtable || !filter_init || !filter_flags ) return reject( "filter constructor layout/RTTI changed" );
		std::array<std::uint8_t, 30> initial_fields;
		std::array<std::uint8_t, 20> initial_flags;
		if ( !memory::copy_read( filter_init, initial_fields.data( ), initial_fields.size( ) ) || !memory::copy_read( filter_flags, initial_flags.data( ), initial_flags.size( ) ) ) return reject( "unreadable filter initialization" );
		binding.player_exclude = initial_fields[ 3 ];
		if ( binding.player_exclude < 8 || binding.player_exclude > 0x50 - 16 || binding.player_exclude % 8 || initial_fields[ 14 ] > 0x50 - 16 || initial_fields[ 18 ] > 0x50 - 8 || initial_fields[ 10 ] > 0x50 - 2 || initial_fields[ 24 ] >= 0x50 || initial_fields[ 28 ] >= 0x50 || initial_flags[ 3 ] > 0x50 - 8 || initial_flags[ 12 ] > 0x50 - 2 ) return reject( "filter writes exceed native frame" );
		if ( std::uint32_t( initial_fields[ 18 ] ) + 8 != binding.player_exclude || initial_fields[ 10 ] != initial_flags[ 12 ] || initial_fields[ 24 ] != initial_flags[ 12 ] + 2 || initial_fields[ 28 ] != initial_flags[ 3 ] + 7 ) return reject( "filter initialization fields disagree" );
		const auto shape_store = nearby( module, binding.shape, 0x1000, "48 89 df e8 ? ? ? ? 49 8b 04 24 48 89 43 78 41 8b 44 24 08 89 83 80 00 00 00 49 8b 06 48 89 83 84 00 00 00 41 8b 46 08 89 83 8c 00 00 00 41 0f b6 47 28 88 83 ba 00 00 00" );
		const auto conversion_call = nearby( module, binding.shape, 0x1000, "e8 ? ? ? ? 41 f6 45 08 02 0f 85 ? ? ? ?" );
		if ( !shape_store || !conversion_call ) return reject( "ray/result marshalling changed" );
		const auto initialize = rip( module, shape_store + 3, 1, 5 ), convert = rip( module, conversion_call, 1, 5 );
		if ( !nearby( module, initialize, 0x200, "48 c7 43 08 00 00 00 00 ba ff ff ff ff 66 89 83 bb 00 00 00" ) || !nearby( module, initialize, 0x200, "48 89 83 a8 00 00 00" ) || !nearby( module, initialize, 0x200, "0f 29 43 30 66 0f 6f 40 10 0f 29 43 40" ) ) return reject( "trace result initializer ABI changed" );
		if ( !nearby( module, convert, 0x600, "49 8b 54 24 1c 48 89 93 90 00 00 00 41 8b 54 24 24 89 93 98 00 00 00" ) || !nearby( module, convert, 0x600, "f3 41 0f 10 44 24 34 f3 0f 11 83 ac 00 00 00 41 0f b6 54 24 40 88 93 bb 00 00 00" ) ) return reject( "trace result normal/fraction/solid ABI changed" );
		binding.player_mask = memory::resolve_in_module( module, "b8 11 30 0c 00 c3" );
		if ( !binding.player_mask || !owns_method( module, binding.pawn_vtable, binding.player_mask ) ) return reject( "pawn collision-mask getter missing or ambiguous" );
		unsigned player_setups = 0;
		for ( const auto site : memory::find_patterns( module, player_setup ) )
		{
			std::array<std::byte, 57> code;
			if ( !memory::copy_read( site, code.data( ), code.size( ) ) ) return reject( "unreadable player filter setup" );
			const auto layout = decode_player_trace_filter( code, site );
			if ( !layout ) return reject( "invalid player filter setup" );
			if ( layout->vtable != binding.player_filter_vtable ) continue;
			if ( player_setups && ( binding.player_interacts_as != layout->interacts_as || binding.player_flags != layout->flags ) ) return reject( "player filter setups disagree" );
			binding.player_interacts_as = layout->interacts_as;
			binding.player_flags = layout->flags;
			++player_setups;
		}
		if ( !player_setups || binding.player_interacts_as != binding.player_exclude + 8 || binding.player_flags != std::uint32_t( initial_flags[ 12 ] ) + 1 ) return reject( "player filter layout not verified" );
		static_assert( offsetof( trace_ray_wire, type ) == 0x28 && offsetof( trace_result_wire, start ) == 0x78 && offsetof( trace_result_wire, normal ) == 0x90 && offsetof( trace_result_wire, fraction ) == 0xac && offsetof( trace_result_wire, all_solid ) == 0xbb );
		return binding;
	}
}
