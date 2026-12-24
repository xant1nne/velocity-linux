
// ================================================================================
// Source provider: @imguisource_bot
// Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Channel: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/hooks/utility.hpp>
#include <core/resources/particles/effects.hpp>
#include <core/resources/particles/weather.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <utilities/memory/memory.hpp>
#include <array>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <chrono>
#include <span>
#include <limits>
#include <utilities/debug_log.hpp>
namespace hooks {
	namespace {
		auto* read_hook = new hooking::dispatch;
		auto* job_hook = new hooking::dispatch;
		resource_reader reader;
		void service_read( std::uintptr_t request )
		{
			const auto original = read_hook->original( );
			if ( !utility::supply_resource( request, reader ) )
			{
				reinterpret_cast<void ( * )( std::uintptr_t )>( original )( request );
			}
		}
		void service_job( std::uintptr_t job )
		{
			const auto original = job_hook->original( );
			if ( !reader.job_offset || job < reader.job_offset ||
				 !utility::supply_resource( job - reader.job_offset, reader ) )
			{
				reinterpret_cast<void ( * )( std::uintptr_t )>( original )( job );
			}
		}
	} // namespace
	std::span<const unsigned char> utility::embedded_particle( std::string_view name )
	{
		if ( name.size( ) > 511 || name.find( '\0' ) != std::string_view::npos ||
			 name.find( ".." ) != std::string_view::npos || name.find( '\\' ) != std::string_view::npos )
		{
			return { };
		}
		const auto match = [ & ]( std::string_view path ) {
			return name == path || ( name.size( ) > path.size( ) && name.ends_with( path ) &&
									 name[ name.size( ) - path.size( ) - 1 ] == '/' );
		};
		if ( match( "particles/embedded/tracer.vpcf_c" ) || match( "particles/embedded/tracer.vpcf" ) )
		{
			return resources::particles::effects::tracer;
		}
		if ( match( "particles/embedded/sparks.vpcf_c" ) || match( "particles/embedded/sparks.vpcf" ) )
		{
			return resources::particles::effects::sparks;
		}
		if ( match( "particles/embedded/fade.vpcf_c" ) || match( "particles/embedded/fade.vpcf" ) )
		{
			return resources::particles::effects::fade;
		}
		if ( match( "particles/embedded/snow.vpcf_c" ) || match( "particles/embedded/snow.vpcf" ) )
		{
			return resources::particles::weather::snow;
		}
		if ( match( "particles/embedded/rain.vpcf_c" ) || match( "particles/embedded/rain.vpcf" ) )
		{
			return resources::particles::weather::rain;
		}
		if ( match( "particles/embedded/snow_impact.vpcf_c" ) || match( "particles/embedded/snow_impact.vpcf" ) )
		{
			return resources::particles::weather::snow_impact;
		}
		if ( match( "particles/embedded/rain_impact.vpcf_c" ) || match( "particles/embedded/rain_impact.vpcf" ) )
		{
			return resources::particles::weather::rain_impact;
		}
		if ( match( "particles/embedded/stars.vpcf_c" ) || match( "particles/embedded/stars.vpcf" ) )
		{
			return resources::particles::weather::stars;
		}
		return { };
	}
	bool utility::supply_resource( std::uintptr_t request, const resource_reader& api )
	{
		if ( !request || !api.request_vtable || !api.async_vtable || !api.allocate || !api.release || !api.complete ||
			 !api.layout.name_flags || !api.layout.name || !api.layout.async || !api.layout.cancel ||
			 !api.layout.executor || !api.layout.offset || !api.layout.length || !api.layout.buffer ||
			 !api.layout.capacity || !api.layout.bytes ||
			 memory::safe_read<std::uintptr_t>( request ) != api.request_vtable )
		{
			return false;
		}
		const auto flags = memory::read<std::uint32_t>( request + api.layout.name_flags );
		const auto length = flags & 0x3fffffffu;
		if ( !length || length > 511 )
		{
			return false;
		}
		const auto name = flags & 0x40000000u
							  ? request + api.layout.name
							  : memory::read<std::uintptr_t>( request + api.layout.name );
		std::array<char, 512> path{ };
		if ( !name || !memory::copy_read( name, path.data( ), length ) )
		{
			return false;
		}
		const auto bytes = embedded_particle( std::string_view( path.data( ), strnlen( path.data( ), length ) ) );
		if ( bytes.empty( ) )
		{
			return false;
		}
		const auto filesystem = memory::read<std::uintptr_t>( request + api.layout.async );
		if ( !filesystem || memory::safe_read<std::uintptr_t>( filesystem ) != api.async_vtable ||
			 memory::read<bool>( request + api.layout.cancel ) ||
			 memory::read<std::uintptr_t>( request + api.layout.executor ) )
		{
			return false;
		}
		const auto offset = memory::read<std::int64_t>( request + api.layout.offset );
		const auto wanted = memory::read<std::uint64_t>( request + api.layout.length );
		if ( offset < 0 || std::uint64_t( offset ) > bytes.size( ) )
		{
			return false;
		}
		const auto available = bytes.size( ) - std::size_t( offset );
		const auto size = wanted ? std::min<std::uint64_t>( wanted, available ) : available;
		auto buffer = memory::read<std::uintptr_t>( request + api.layout.buffer );
		const bool allocated = !buffer;
		if ( buffer && memory::read<std::uint64_t>( request + api.layout.capacity ) < size )
		{
			return false;
		}
		if ( allocated )
		{
			buffer = reinterpret_cast<std::uintptr_t>( api.allocate( filesystem, size, path.data( ) ) );
		}
		if ( !buffer && size )
		{
			return false;
		}
		if ( size && !memory::copy_write( buffer, bytes.data( ) + offset, size ) )
		{
			if ( allocated && buffer )
			{
				api.release( filesystem, reinterpret_cast<void*>( buffer ) );
			}
			return false;
		}
		memory::write( request + api.layout.buffer, buffer );
		if ( allocated )
		{
			memory::write( request + api.layout.capacity, std::uint64_t( size ) );
		}
		memory::write( request + api.layout.bytes, std::uint64_t( size ) );
		api.complete( request, 0 );
		return true;
	}
	bool utility::initialize( )
	{
		if ( read_hook->active( ) && job_hook->active( ) )
		{
			return true;
		}
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now();
		if ( now < retry ) return false;
		retry = now + std::chrono::seconds(1);
		const auto module = memory::find_module( "libfilesystem_stdio.so" );
		if ( !module ) return false;
		const auto read_table = memory::find_vtable_by_rtti( module->base, "CAsyncFileSystem2::CReadRequestHandle" );
		const auto async_table = memory::find_vtable_by_rtti( module->base, "CAsyncFileSystem2" );
		const auto complete = memory::resolve_in_module( *module, "55 48 8d 05 ? ? ? ? 48 89 e5 41 57 4c 8d 7d b0 41 56 41 55 4c 89 fa 41 89 f5 41 54 48 8d 35 ? ? ? ? 53 48 89 fb 48 8d 3d ? ? ? ? 48 83 ec 48" );
		if ( !read_table || !async_table || !complete ) return false;
		const auto read = read_hook->active() ? read_hook->original() :
			memory::safe_read<std::uintptr_t>( read_table + 12 * 8 ).value_or( 0 );
		const auto allocate = memory::safe_read<std::uintptr_t>( async_table + 22 * 8 ).value_or( 0 );
		const auto release = memory::safe_read<std::uintptr_t>( async_table + 23 * 8 ).value_or( 0 );
		const auto type = read_table >= 16 ? memory::safe_read<std::uintptr_t>( read_table - 8 ).value_or( 0 ) : 0;
		const auto code = [&]( std::uintptr_t addr, const char* pattern, std::size_t size ) {
			if ( !std::any_of( module->segments.begin(), module->segments.end(), [&](const auto& seg){ return seg.executable && addr >= seg.begin && addr <= seg.end && size <= seg.end-addr; } ) ) return false;
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>(addr), size ), pattern, addr ) == addr;
		};
		if ( !type || !read || !allocate || !release ) return false;
		std::uintptr_t job_table{}, job{};
		std::uint32_t job_offset{};
		unsigned matches{};
		for ( std::size_t delta = 16; delta <= 0x800; delta += sizeof( std::uintptr_t ) )
		{
			if ( read_table > std::numeric_limits<std::uintptr_t>::max() - delta ) break;
			const auto candidate = read_table + delta;
			const bool readable = std::any_of( module->segments.begin(), module->segments.end(), [&](const auto& seg) {
				return seg.readable && candidate >= seg.begin + 16 && candidate <= seg.end && sizeof(std::uintptr_t) <= seg.end-candidate;
			} );
			if ( !readable || memory::safe_read<std::uintptr_t>(candidate-8) != type ) continue;
			const auto adjustment = memory::safe_read<std::intptr_t>(candidate-16);
			const auto installed = memory::safe_read<std::uintptr_t>(candidate).value_or(0);
			const auto target = job_hook->active() && installed == reinterpret_cast<std::uintptr_t>(&service_job)
				? job_hook->original() : installed;
			if ( !adjustment || *adjustment >= 0 || *adjustment < -0x10000 ||
				 !code(target,"48 81 ef ? ? ? ? e9 ? ? ? ?",12) ) continue;
			const auto immediate = memory::safe_read<std::int32_t>(target+3);
			const auto relative = memory::safe_read<std::int32_t>(target+8);
			if ( !immediate || *immediate != -*adjustment || !relative ||
				 std::uintptr_t(std::intptr_t(target+12)+*relative) != read ) continue;
			++matches; job_table=candidate; job=target; job_offset=std::uint32_t(*immediate);
		}
		if ( matches != 1 ) return false;
		if (
			 !code(allocate,"48 8b 05 ? ? ? ? 48 8b 38 48 8b 07 ff 60 10",16) ||
			 !code(release,"48 8b 05 ? ? ? ? 48 8b 38 48 8b 07 ff 60 20",16) ||
			 !code(read+0x4b,"4c 8b a3 ? ? ? ?",7) ||
			 !code(read+0xcc,"48 8d 73 ? f6 43 ? 40 75 14 48 8d 35 ? ? ? ? f7 43 ? ff ff ff 3f 0f 85 76 03 00 00",30) ||
			 !code(read+0x13f,"4c 8b a3 ? ? ? ? 31 c0 4c 89 ee 49 8b 3f 4d 85 e4 4c 0f",20) ||
			 !code(read+0x15e,"48 8b 8b ? ? ? ? 49 39 c4 48 89 c2 49 0f 46 d4 48 29 d0 48 85 c9 48 0f 44 c8 48 83 bb ? ? ? ?",34) ||
			 !code(read+0x204,"48 83 bb ? ? ? ? 00 0f 84 ae 01 00 00 4c 8b bb ? ? ? ?",21) ||
			 !code(complete+0xd3,"48 8b bb 58 01 00 00 b8 01 00 00 00 66 89 83 15 01 00 00",19) ||
			 !code(complete+0x1ad,"48 83 bf ? ? ? ? 00 74 59",10) ||
			 !code(complete+0x1f2,"48 89 83 ? ? ? ?",7) ||
			 !code(complete+0x210,"48 89 8b ? ? ? ? 48 8b bf ? ? ? ? 48 8d 4b ? 48 8b 07 48 8b 80 b0 00 00 00",28) ) return false;
		if ( !code(read+0x8c,"80 bb ? ? ? ? 00 66 41 89 44 24 4c 0f 85 ? ? ? ? 66 85 c0",22) ||
			 !code(read+0x183,"48 8b 83 ? ? ? ? 48 39 c1 48 0f 47 c8",14) ) return false;
		const auto get32 = [&](std::uintptr_t address) { return memory::safe_read<std::uint32_t>(address); };
		const auto get8 = [&](std::uintptr_t address) { return memory::safe_read<std::uint8_t>(address); };
		const auto name_flags=get8(read+0xcc+19), name=get8(read+0xcc+3), flag_byte=get8(read+0xcc+6);
		const auto async=get32(read+0x4b+3), cancel=get32(read+0x8c+2), executor=get32(read+0x204+3);
		const auto offset=get32(read+0x13f+3), length=get32(read+0x15e + 3), buffer=get32(read+0x15e + 30);
		const auto capacity=get32(read+0x183+3), bytes=get32(complete+0x1f2+3);
		if (!name_flags || !name || !flag_byte || !async || !cancel || !executor || !offset || !length ||
			!buffer || !capacity || !bytes || *name_flags>=0x7d || *name>=0x80 || *flag_byte != *name_flags+3 ||
			get8(complete+0x210+17)!=name || get32(read+0x204+17)!=async || get32(complete+0x210+10)!=async ||
			get32(complete+0x1ad+3)!=buffer || get32(complete+0x210+3)!=capacity) return false;
		const resource_layout fields{*name_flags,*name,*async,*cancel,*executor,*offset,*length,*buffer,*capacity,*bytes};
		std::array<std::pair<std::uint32_t,std::uint32_t>,10> ranges{{
			{fields.name_flags,4},{fields.name,8},{fields.async,8},{fields.cancel,1},{fields.executor,8},
			{fields.offset,8},{fields.length,8},{fields.buffer,8},{fields.capacity,8},{fields.bytes,8}}};
		std::sort(ranges.begin(),ranges.end());
		for (std::size_t i=0;i<ranges.size();++i) {
			const auto [start,size]=ranges[i];
			if (start<8 || start>0x10000-size || (i && ranges[i-1].first+ranges[i-1].second>start)) return false;
		}
		if ( !read_hook->active() && !job_hook->active() ) reader = { read_table, async_table, reinterpret_cast<decltype(reader.allocate)>(allocate), reinterpret_cast<decltype(reader.release)>(release), reinterpret_cast<decltype(reader.complete)>(complete), job_offset, fields };
		const bool ok = ( read_hook->active() || read_hook->install_readonly( *module, read_table-module->base + 12*8, read, reinterpret_cast<std::uintptr_t>( &service_read ) ) ) &&
			( job_hook->active() || job_hook->install_readonly( *module, job_table-module->base, job, reinterpret_cast<std::uintptr_t>( &service_job ) ) );
		if ( ok ) velocity::debug::log( "particle_filesystem_runtime_ready" );
		return ok;
	}
} // namespace hooks
