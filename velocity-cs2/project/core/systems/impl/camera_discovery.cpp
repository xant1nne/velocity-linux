
// ================================================================================
// Release channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Second channel: t.me/il2cpp_src (shit src 🧨)
// Telegram bot: t.me/imguisource_bot
// ================================================================================

#include <core/systems/camera_discovery.hpp>
#include <algorithm>
#include <core/systems/schemas.hpp>
#include <utilities/fnv1a.hpp>
#include <array>
#include <limits>
namespace velocity::game {
	namespace {
		constexpr std::string_view render_prefix = "55 48 89 e5 41 55 41 54 4c 8d 65 ? 53 48 89 fb 4c 8d 6b ? 48 83 ec ?";
		constexpr std::string_view projection_fields = "f6 83 ? ? ? ? ? 0f 84 ? ? ? ? f3 0f 10 93 ? ? ? ? 48 8b 83 ? ? ? ? 4c 89 ef f3 0f 10 83 ? ? ? ? 0f 28 c8 f3 0f 10 83 ? ? ? ? 66 0f 3a 21 8b ? ? ? ? 10";
		constexpr std::string_view angles_copy = "48 8b 83 ? ? ? ? 0f 29 83 ? ? ? ? 48 89 43 1c 8b 83 ? ? ? ? 89 43 24";
		constexpr std::string_view vector_tail = "48 8b 83 ? ? ? ? c6 83 ? ? ? ? 00 48 89 05 ? ? ? ? 8b 83 ? ? ? ? 89 05 ? ? ? ? 48 8b 83 ? ? ? ? 48 89 05 ? ? ? ? 8b 83 ? ? ? ? 5b 41 5c 5d 89 05 ? ? ? ? c3";
		constexpr std::string_view setup_view = "48 8d 73 ? 48 89 c7 48 8b 00 ff 90 ? ? ? ?";
		std::uint32_t word( std::span<const std::byte> code, unsigned offset ) { std::uint32_t value{}; std::memcpy( &value, code.data( ) + offset, 4 ); return value; }
		bool contains( const memory::module& module, std::uintptr_t address, std::size_t size, bool code = false, bool write = false )
		{
			return std::any_of( module.segments.begin( ), module.segments.end( ), [ & ]( const auto& segment ) { return segment.readable && ( !code || segment.executable ) && ( !write || segment.writable ) && address >= segment.begin && address < segment.end && size <= segment.end - address; } );
		}
		std::uintptr_t nearby( const memory::module& module, std::uintptr_t start, unsigned length, std::string_view pattern )
		{
			if ( !start || start > std::numeric_limits<std::uintptr_t>::max( ) - length ) return 0;
			auto region = module;
			for ( auto& segment : region.segments ) { segment.begin = std::max( segment.begin, start ); segment.end = std::min( segment.end, start + length ); }
			return memory::resolve_in_module( region, pattern );
		}
	}
	std::optional<camera_view_layout> decode_camera_layout( std::span<const std::byte> prefix, std::span<const std::byte> projection, std::span<const std::byte> setup )
	{
		if ( prefix.size( ) != 24 || projection.size( ) != 60 || setup.size( ) != 16 || memory::resolve_in_bytes( prefix, render_prefix, 1 ) != 1 || memory::resolve_in_bytes( projection, projection_fields, 1 ) != 1 || memory::resolve_in_bytes( setup, setup_view, 1 ) != 1 ) return {};
		const auto view = std::to_integer<std::uint32_t>( prefix[ 19 ] ), fov = word( projection, 46 ), aspect = word( projection, 17 ), flags = word( projection, 2 );
		const auto mask = std::to_integer<std::uint8_t>( projection[ 6 ] );
		if ( view < 8 || view >= 128 || view % 8 || std::to_integer<unsigned>( setup[ 3 ] ) != view || !mask || ( mask & ( mask - 1 ) ) ) return {};
		if ( fov <= view || fov >= 0x10000 || fov % 4 || aspect <= view || aspect >= 0x10000 || aspect % 4 || fov == aspect || flags <= view || flags >= 0x10000 || ( flags >= fov && flags < fov + 4 ) || ( flags >= aspect && flags < aspect + 4 ) ) return {};
		return camera_view_layout{ view, fov - view, aspect - view, flags - view, mask };
	}
	std::optional<camera_view_layout> decode_camera_vectors( const camera_view_layout& view, std::span<const std::byte> projection, std::span<const std::byte> angles, std::span<const std::byte> setup )
	{
		if ( !view.view || projection.size( ) != 60 || angles.size( ) != 27 || setup.size( ) != 64 || memory::resolve_in_bytes( projection, projection_fields, 1 ) != 1 || memory::resolve_in_bytes( angles, angles_copy, 1 ) != 1 || memory::resolve_in_bytes( setup, vector_tail, 1 ) != 1 ) return {};
		const auto origin = word( projection, 24 ), rotation = word( angles, 3 );
		if ( origin <= view.view || rotation <= view.view || origin >= 0x10000 || rotation >= 0x10000 || origin % 4 || rotation % 4 || word( setup, 3 ) != origin || word( setup, 23 ) != origin + 8 || word( setup, 36 ) != rotation || word( setup, 49 ) != rotation + 8 || word( angles, 20 ) != rotation + 8 ) return {};
		const auto overlaps = []( unsigned a, unsigned width, unsigned b, unsigned size ) { return a < b + size && b < a + width; };
		for ( const auto vector : { origin, rotation } )
			if ( overlaps( vector, 12, view.view + view.fov, 4 ) || overlaps( vector, 12, view.view + view.aspect, 4 ) || overlaps( vector, 12, view.view + view.flags, 1 ) ) return {};
		if ( overlaps( origin, 12, rotation, 12 ) ) return {};
		auto result = view; result.origin = origin - view.view; result.angles = rotation - view.view; return result;
	}
	std::optional<camera_binding> discover_camera_binding( const memory::module& module )
	{
		camera_binding binding; binding.base = module.base;
		binding.vtable = memory::find_vtable_by_rtti( module.base, "CViewRender" );
		if ( !binding.vtable ) return {};
		std::array<std::uintptr_t, 256> methods{};
		for ( ; binding.slots < methods.size( ); ++binding.slots )
		{
			const auto slot = binding.vtable + binding.slots * 8;
			if ( !contains( module, slot, 8 ) ) return {};
			const auto target = memory::safe_read<std::uintptr_t>( slot ).value_or( 0 );
			if ( !contains( module, target, 1, true ) ) break;
			methods[ binding.slots ] = target;
		}
		if ( !binding.slots || binding.slots == methods.size( ) ) return {};
		bool found{};
		for ( unsigned slot = 0; slot < binding.slots; ++slot )
		{
			std::array<std::byte, 24> prefix;
			if ( !contains( module, methods[ slot ], prefix.size( ), true ) || !memory::copy_read( methods[ slot ], prefix.data( ), prefix.size( ) ) || memory::resolve_in_bytes( prefix, render_prefix, methods[ slot ] ) != methods[ slot ] ) continue;
			const auto fields = nearby( module, methods[ slot ], 512, projection_fields );
			const auto call = nearby( module, methods[ slot ], 256, "48 8b 03 48 89 df ff 90 ? ? ? ? 4c 89 e7 e8 ? ? ? ?" );
			std::array<std::byte, 20> call_code;
			if ( !fields || !call || !memory::copy_read( call, call_code.data( ), call_code.size( ) ) ) return {};
			const auto displacement = word( call_code, 8 );
			if ( displacement % 8 || displacement / 8 >= binding.slots || displacement / 8 == slot ) return {};
			binding.setup_slot = displacement / 8; binding.setup = methods[ binding.setup_slot ];
			if ( !nearby( module, binding.setup, 16, "55 48 89 e5 41 54 4c 8d 25 ? ? ? ? 53 48 89" ) ) return {};
			const auto view = nearby( module, binding.setup, 128, setup_view );
			std::array<std::byte, 60> projection;
			std::array<std::byte, 16> setup;
			if ( !view || !memory::copy_read( fields, projection.data( ), projection.size( ) ) || !memory::copy_read( view, setup.data( ), setup.size( ) ) ) return {};
			const auto layout = decode_camera_layout( prefix, projection, setup );
			if ( !layout || found ) return {};
			const auto angle_site = nearby( module, methods[ slot ], 512, angles_copy ), tail_site = nearby( module, binding.setup, 512, vector_tail );
			std::array<std::byte, 27> angle_code;
			std::array<std::byte, 64> tail_code;
			if ( !angle_site || !tail_site || !memory::copy_read( angle_site, angle_code.data( ), angle_code.size( ) ) || !memory::copy_read( tail_site, tail_code.data( ), tail_code.size( ) ) ) return {};
			const auto vectors = decode_camera_vectors( *layout, projection, angle_code, tail_code );
			if ( !vectors ) return {};
			binding.layout = *vectors;
			const auto outputs = nearby( module, methods[ slot ], 256, "4c 8d 05 ? ? ? ? 4c 89 ee 48 8d 0d ? ? ? ? 48 8d 15 ? ? ? ? 48 8b 38 e8 ? ? ? ?" );
			std::array<std::byte, 32> output_code;
			if ( !outputs || !memory::copy_read( outputs, output_code.data( ), output_code.size( ) ) || !contains( module, memory::resolve_in_bytes( std::span( output_code ).subspan( 27, 5 ), "> e8 ? ? ? ?", outputs + 27 ), 1, true ) ) return {};
			std::array<std::uintptr_t, 3> targets{
				memory::resolve_in_bytes( std::span( output_code ).first( 7 ), "4c 8d 05 * ? ? ? ?", outputs ),
				memory::resolve_in_bytes( std::span( output_code ).subspan( 10, 7 ), "48 8d 0d * ? ? ? ?", outputs + 10 ),
				memory::resolve_in_bytes( std::span( output_code ).subspan( 17, 7 ), "48 8d 15 * ? ? ? ?", outputs + 17 ) };
			for ( const auto target : targets ) if ( target % 16 || !contains( module, target, 64, false, true ) ) return {};
			if ( targets[ 0 ] == targets[ 1 ] || targets[ 0 ] == targets[ 2 ] || targets[ 1 ] == targets[ 2 ] ) return {};
			for ( const auto getter : memory::find_patterns( module, "48 8d 05 ? ? ? ? c3" ) )
			{
				std::array<std::byte, 8> code;
				if ( !memory::copy_read( getter, code.data( ), code.size( ) ) ) return {};
				const auto target = memory::resolve_in_bytes( code, "48 8d 05 * ? ? ? ? c3", getter );
				if ( std::find( targets.begin( ), targets.end( ), target ) == targets.end( ) ) continue;
				if ( binding.matrix && binding.matrix != target ) return {};
				binding.matrix = target;
			}
			if ( !binding.matrix ) return {};
			found = true;
		}
		if ( !found ) return {};
		const auto entity = systems::discover_schema_class( module, "C_BaseEntity" ), node = systems::discover_schema_class( module, "CGameSceneNode" );
		if ( !entity || !node ) return {};
		const auto scene = entity->fields.find( fnv1a::runtime_hash( "m_pGameSceneNode" ) ), origin = node->fields.find( fnv1a::runtime_hash( "m_vecAbsOrigin" ) );
		if ( entity->size < 8 || node->size < 12 || scene == entity->fields.end( ) || origin == node->fields.end( ) || scene->second > entity->size - 8 || origin->second > node->size - 12 ) return {};
		binding.scene_node = scene->second; binding.node_origin = origin->second;
		const auto constructor = memory::resolve_in_module( module, "55 48 8d 05 ? ? ? ? 48 89 e5 41 56 41 55 49 bd ? ? ? ? ? ? ? ? 41 54 49 bc ? ? ? ? ? ? ? ? 53 48 89 fb 48 89 07 48 8d 7f ? e8 ? ? ? ?" );
		std::array<std::byte, 8> entry;
		if ( !constructor || !memory::copy_read( constructor, entry.data( ), entry.size( ) ) || memory::resolve_in_bytes( entry, "55 48 8d 05 * ? ? ? ?", constructor ) != binding.vtable ) return {};
		for ( const auto site : memory::find_patterns( module, "4c 8d 3d ? ? ? ? e8 ? ? ? ? 4c 89 ff e8 ? ? ? ? 4c 89 fe 48 89 da 48 8d 3d ? ? ? ?" ) )
		{
			std::array<std::byte, 33> code;
			if ( !memory::copy_read( site, code.data( ), code.size( ) ) ) return {};
			if ( memory::resolve_in_bytes( std::span( code ).subspan( 15, 5 ), "> e8 ? ? ? ?", site + 15 ) != constructor ) continue;
			const auto object = memory::resolve_in_bytes( std::span( code ).first( 7 ), "4c 8d 3d * ? ? ? ?", site );
			const auto extent = binding.layout.view + std::max( { binding.layout.flags + 1, binding.layout.fov + 4, binding.layout.aspect + 4, binding.layout.origin + 12, binding.layout.angles + 12 } );
			if ( !contains( module, object, extent, false, true ) || ( binding.object && binding.object != object ) ) return {};
			binding.object = object;
		}
		return binding.object && memory::safe_read<std::uintptr_t>( binding.object ) == binding.vtable ? std::optional{ binding } : std::nullopt;
	}
}
