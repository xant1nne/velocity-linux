
// ================================================================================
// Телеграм экосистема:
// - Бот: t.me/imguisource_bot
// - Канал 1: t.me/ImGui_Source_FIXNEY (ImGui Source)
// - Канал 2: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <utilities/debug_log.hpp>
#include <core/systems/sound.hpp>
#include <utilities/addresses/sound_data.hpp>
#include <utilities/memory/memory.hpp>
#include <chrono>
#include <charconv>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <algorithm>
#include <span>
#include <vector>
namespace systems::sound {
	namespace {
		request_queue pending;
		std::atomic<std::uintptr_t> playvol{ }, ready_storage{ }, counter_storage{ };
	} // namespace
	void update( )
	{
		if ( playvol.load( std::memory_order_acquire ) )
		{
			return;
		}
		static auto retry = std::chrono::steady_clock::time_point{ };
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry )
		{
			return;
		}
		retry = now + std::chrono::seconds( 1 );
		const auto module = memory::find_module( "libsoundsystem.so" );
		if ( !module ) return;
		const auto within = [&]( std::uintptr_t a, std::size_t n, bool executable, bool writable ) {
			return std::any_of( module->segments.begin(), module->segments.end(), [&]( const auto& seg ) {
				return seg.readable && (!executable || seg.executable) && (!writable || seg.writable) && a >= seg.begin && a <= seg.end && n <= seg.end - a;
			} );
		};
		const auto relative = [&]( std::uintptr_t a ) -> std::uintptr_t {
			const auto d = memory::safe_read<std::int32_t>( a + 3 );
			return d ? a + 7 + *d : 0;
		};
		std::uintptr_t function{};
		for ( const auto site : memory::find_patterns( *module, "48 8d 15 ? ? ? ? 48 8d 35 ? ? ? ? e8 ? ? ? ?" ) ) {
			const auto name = relative( site + 7 ), candidate = relative( site );
			if ( !within( name, 8, false, false ) || memory::read_string( name, 16 ) != "playvol" || !within( candidate, 0x400, true, false ) ) continue;
			if ( function && function != candidate ) return;
			function = candidate;
		}
		if ( !function ) return;
		const auto find = [&]( std::size_t begin, std::size_t length, const char* signature ) {
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>( function + begin ), length ), signature, function + begin );
		};
		if ( !find( 0, 0x80, "83 be 38 04 00 00 01" ) || !find( 0x80, 0x60, "49 8b 94 24 40 04 00 00" ) ) return;
		const auto ready_insn = find( 0, 0x400, "48 8d 05 ? ? ? ? 48 83 38 00" );
		const auto ready = ready_insn ? relative( ready_insn ) : 0;
		if ( !within( ready, sizeof( std::uintptr_t ), false, true ) || !memory::safe_read<std::uintptr_t>( ready ).value_or( 0 ) ) return;
		// Locate the optional diagnostic counter from matching read and write operands.
		std::uintptr_t counter{};
		for ( std::size_t i = 0; i + 6 <= 0x400; ++i ) {
			const auto read = reinterpret_cast<const unsigned char*>( function + i );
			if ( read[0] != 0x8b || read[1] != 0x05 ) continue;
			const auto rd = memory::safe_read<std::int32_t>( function + i + 2 );
			if ( !rd ) continue;
			const auto address = function + i + 6 + *rd;
			if ( !within( address, 4, false, true ) ) continue;
			for ( std::size_t j = 0; j + 6 <= 0x400; ++j ) {
				const auto write = reinterpret_cast<const unsigned char*>( function + j );
				if ( write[0] != 0x89 || write[1] != 0x15 ) continue;
				const auto wd = memory::safe_read<std::int32_t>( function + j + 2 );
				if ( wd && function + j + 6 + *wd == address ) { if ( counter && counter != address ) return; counter = address; }
			}
		}
		if ( !dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ) ) return;
		ready_storage.store( ready, std::memory_order_relaxed ); counter_storage.store( counter, std::memory_order_relaxed );
		playvol.store( function, std::memory_order_release );
		velocity::debug::log( "sound_runtime_ready" );
	}
	bool play( int type, float volume )
	{
		return playvol.load( std::memory_order_acquire ) && pending.push( { type, volume } );
	}
	void poll( )
	{
		const auto function = playvol.load( std::memory_order_acquire );
		const auto ready = ready_storage.load( std::memory_order_relaxed );
		if ( !function || !memory::safe_read<std::uintptr_t>( ready ).value_or( 0 ) )
		{
			return;
		}
		request value;
		for ( int i = 0; i < 16 && pending.pop( value ); ++i )
		{
			char volume[ 16 ];
			const auto converted = std::to_chars( volume, volume + sizeof( volume ) - 1, value.volume / 100.f,
												  std::chars_format::fixed, 2 );
			if ( converted.ec != std::errc{ } )
			{
				continue;
			}
			*converted.ptr = 0;
			const char* arguments[]{ "playvol", paths[ value.type ].data( ), volume };
			struct native_command {
				std::array<std::byte, linux_sound_data::command_argc_offset> storage{ };
				int count{ 3 };
				std::uint32_t padding{ };
				const char* const* arguments{ };
			} command;
			command.arguments = arguments;
			reinterpret_cast<void ( * )( void*, const native_command* )>( function )(
				nullptr, &command );
		}
	}
} // namespace systems::sound
