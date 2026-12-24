
// ================================================================================
// Do not re-upload without credits:
// Bot: @imguisource_bot
// ImGui Source: @ImGui_Source_FIXNEY
// shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/systems/render_discovery.hpp>
#include <algorithm>
#include <array>
#include <cstring>
#include <set>
#include <vector>
namespace velocity::game {
	namespace {
		bool contains( const memory::module& m, std::uintptr_t a, std::size_t n, bool write = false )
		{
			for ( const auto& s : m.segments )
			{
				if ( s.readable && ( !write || s.writable ) && a >= s.begin && a < s.end && n <= s.end - a )
				{
					return true;
				}
			}
			return false;
		}
		std::int32_t displacement( std::uintptr_t a )
		{
			return memory::safe_read<std::int32_t>( a ).value_or( 0 );
		}
		std::uintptr_t rip( std::uintptr_t a, std::size_t offset, std::size_t length )
		{
			return a + length + displacement( a + offset );
		}
		std::vector<std::uintptr_t> matches( const memory::module& m, std::string_view pattern )
		{

			std::vector<int> bytes;
			auto hex = []( char c ) {
				return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1;
			};
			for ( std::size_t i = 0; i < pattern.size( ); )
			{
				if ( pattern[ i ] == ' ' )
				{
					++i;
					continue;
				}
				if ( pattern[ i ] == '?' )
				{
					bytes.push_back( -1 );
					++i;
					continue;
				}
				if ( i + 1 >= pattern.size( ) )
				{
					return { };
				}
				auto a = hex( pattern[ i ] ), b = hex( pattern[ i + 1 ] );
				if ( a < 0 || b < 0 )
				{
					return { };
				}
				bytes.push_back( a * 16 + b );
				i += 2;
			}
			std::vector<std::uintptr_t> found;
			if ( bytes.empty( ) )
			{
				return found;
			}
			for ( const auto& s : m.segments )
			{
				if ( s.readable && s.executable && s.end - s.begin >= bytes.size( ) )
				{
					auto* p = reinterpret_cast<const unsigned char*>( s.begin );
					for ( std::size_t i = 0; i + bytes.size( ) <= s.end - s.begin; ++i )
					{
						if ( bytes[ 0 ] >= 0 && p[ i ] != bytes[ 0 ] )
						{
							continue;
						}
						bool same = true;
						for ( std::size_t j = 1; j < bytes.size( ); ++j )
						{
							if ( bytes[ j ] >= 0 && p[ i + j ] != bytes[ j ] )
							{
								same = false;
								break;
							}
						}
						if ( same )
						{
							found.push_back( s.begin + i );
						}
					}
				}
			}
			return found;
		}
		bool offset( std::uint32_t a, unsigned alignment )
		{
			return a >= 8 && a < 1024 * 1024 && a % alignment == 0;
		}
	} // namespace
	std::map<std::string, std::uintptr_t, std::less<>> discover_vulkan_slots( const memory::module& m )
	{
		const std::set<std::string, std::less<>> wanted{ "vkQueuePresentKHR",	  "vkCreateSwapchainKHR",
														 "vkDestroySwapchainKHR", "vkDestroyDevice",
														 "vkAcquireNextImageKHR", "vkGetDeviceQueue",
														 "vkGetDeviceQueue2",	  "vkCreateDevice",
														 "vkCreateInstance", "vkCmdBlitImage", "vkCmdCopyImage", "vkCmdBlitImage2", "vkCmdCopyImage2" };
		std::map<std::string, std::set<std::uintptr_t>, std::less<>> candidates;
		for ( auto a : matches( m, "48 8d 35 ????" ) )
		{
			const auto name_address = rip( a, 3, 7 );
			if ( !contains( m, name_address, 4 ) )
			{
				continue;
			}
			const auto name = memory::read_string( name_address, 80 );
			if ( !wanted.contains( name ) )
			{
				continue;
			}

			std::array<unsigned char, 80> code{ };
			if ( !contains( m, a, code.size( ) ) || !memory::copy_read( a, code.data( ), code.size( ) ) )
			{
				continue;
			}
			std::size_t call = 0;
			for ( std::size_t j = 7; j < 32; ++j )
			{
				if ( code[ j ] == 0xff && code[ j + 1 ] == 0x15 )
				{
					call = j + 6;
					break;
				}
				if ( code[ j ] == 0xe8 )
				{
					call = j + 5;
					break;
				}
			}
			if ( !call )
			{
				continue;
			}
			for ( std::size_t j = call; j + 7 <= std::min( call + 32, code.size( ) ); ++j )
			{
				if ( ( code[ j ] == 0xff && code[ j + 1 ] == 0x15 ) || code[ j ] == 0xe8 )
				{
					break;
				}
				if ( code[ j ] == 0x48 && code[ j + 1 ] == 0x89 && code[ j + 2 ] == 0x05 )
				{
					auto slot = rip( a + j, 3, 7 );
					if ( slot % 8 == 0 && contains( m, slot, 8, true ) )
					{
						candidates[ name ].insert( slot );
					}
					break;
				}
			}
		}
		std::map<std::string, std::uintptr_t, std::less<>> result;
		for ( const auto& [ name, slots ] : candidates )
		{
			if ( slots.size( ) == 1 )
			{
				result[ name ] = *slots.begin( );
			}
		}
		return result;
	}
	std::optional<native_render_layout> discover_native_renderer( const memory::module& m )
	{
		native_render_layout r;
		r.slots = discover_vulkan_slots( m );
		for ( auto name : { "vkQueuePresentKHR", "vkCreateSwapchainKHR", "vkDestroySwapchainKHR", "vkDestroyDevice",
							"vkAcquireNextImageKHR", "vkGetDeviceQueue", "vkCreateDevice", "vkCmdBlitImage", "vkCmdCopyImage" } )
		{
			if ( !r.slots.contains( name ) )
			{
				return { };
			}
		}
		r.device_vtable = memory::find_vtable_by_rtti( m.base, "CRenderDeviceVulkan" );
		r.manager_vtable = memory::find_vtable_by_rtti( m.base, "CRenderDeviceMgrVulkan" );
		if ( !r.device_vtable || !r.manager_vtable )
		{
			return { };
		}

		std::set<std::pair<std::uint32_t, std::uint32_t>> devices;
		for ( auto a : matches( m, "48 8d 05 ???? 48 8d 8b ???? 31 d2 48 8b bb ???? 48 8d b5 ???? ff 10" ) )
		{
			if ( rip( a, 3, 7 ) == r.slots.at( "vkCreateDevice" ) )
			{
				devices.emplace( std::uint32_t( displacement( a + 10 ) ), std::uint32_t( displacement( a + 19 ) ) );
			}
		}
		if ( devices.size( ) != 1 )
		{
			return { };
		}
		r.device_offset = devices.begin( )->first;
		r.physical_offset = devices.begin( )->second;

		std::set<std::pair<std::uint32_t, std::uint32_t>> queues;
		for ( auto a : matches( m, "4c 8d 2d ???? 48 8d 8b ???? 31 d2 8b b3 ???? 48 8b bb ???? 41 ff 55 00" ) )
		{
			if ( rip( a, 3, 7 ) == r.slots.at( "vkGetDeviceQueue" ) &&
				 std::uint32_t( displacement( a + 25 ) ) == r.device_offset )
			{
				queues.emplace( std::uint32_t( displacement( a + 10 ) ), std::uint32_t( displacement( a + 18 ) ) );
			}
		}
		if ( queues.size( ) != 1 )
		{
			return { };
		}
		r.queue_offset = queues.begin( )->first;
		r.family_offset = queues.begin( )->second;
		std::set<std::uint32_t> instances;
		for ( auto a : matches( m, "48 8b bd ???? 44 89 8d ???? 48 8b 9d ???? 48 89 bb ????" ) )
		{
			instances.insert( std::uint32_t( displacement( a + 24 ) ) );
		}
		if ( instances.size( ) != 1 )
		{
			return { };
		}
		r.instance_offset = *instances.begin( );
		if ( !offset( r.device_offset, 8 ) || !offset( r.physical_offset, 8 ) || !offset( r.queue_offset, 8 ) ||
			 !offset( r.family_offset, 4 ) || !offset( r.instance_offset, 8 ) )
		{
			return { };
		}

		std::set<std::pair<std::uintptr_t, std::uintptr_t>> roots;
		for ( auto a : matches( m, "48 8d 05 ???? 48 8d 0d ???? 48 8b 00 48 8b 11 0f b6 80 ????" ) )
		{
			const auto first = rip( a, 3, 7 ), second = rip( a + 7, 3, 7 );
			if ( first % 8 || second % 8 || !contains( m, first, 8, true ) || !contains( m, second, 8, true ) )
			{
				continue;
			}

			for ( const auto& [ device, manager ] : { std::pair{ first, second }, std::pair{ second, first } } )
			{
				const auto d = memory::safe_read<std::uintptr_t>( device ).value_or( 0 ),
						   g = memory::safe_read<std::uintptr_t>( manager ).value_or( 0 );
				if ( !d && !g )
				{
					continue;
				}
				if ( d && memory::safe_read<std::uintptr_t>( d ) != r.device_vtable )
				{
					continue;
				}
				if ( g && memory::safe_read<std::uintptr_t>( g ) != r.manager_vtable )
				{
					continue;
				}
				roots.emplace( device, manager );
			}
		}
		if ( roots.size( ) != 1 )
		{
			return { };
		}
		r.device_root = roots.begin( )->first;
		r.manager_root = roots.begin( )->second;
		return r;
	}
} // namespace velocity::game
