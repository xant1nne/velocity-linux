
// ================================================================================
// ##################################################
// # Bot: t.me/imguisource_bot
// # Main: t.me/ImGui_Source_FIXNEY (ImGui Source)
// # Two: t.me/il2cpp_src (shit src 🧨)
// ##################################################
// ================================================================================

#include <utilities/logging/logging.hpp>
#include <utilities/memory/memory.hpp>
#include <utilities/debug_log.hpp>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
#include <cstring>
#include <cstdint>
#include <string>
namespace logging {
	namespace {
		game_logs* control{ };
	} // namespace
	namespace console {
		bool print_game_raw( std::string_view text, bool miss )
		{
			if ( text.empty( ) || text.size( ) > 2047 || text.find( '\0' ) != std::string_view::npos )
			{
				return false;
			}
			using print_fn = void ( * )( const char*, ... );
			static const auto print =
				reinterpret_cast<print_fn>( memory::get_module_export( "libtier0.so:_Z6ConMsgPKcz" ) );
			using find_fn = int ( * )( const char* );
			using register_fn = int ( * )( const char*, void ( * )( int ), int, int, std::uint32_t );
			using direct_fn = int ( * )( int, int, std::uint32_t, const char* );
			const auto find = reinterpret_cast<find_fn>( memory::get_module_export( "libtier0.so:LoggingSystem_FindChannel" ) );
			const auto register_channel = reinterpret_cast<register_fn>( memory::get_module_export( "libtier0.so:LoggingSystem_RegisterLoggingChannel" ) );
			const auto direct = reinterpret_cast<direct_fn>( memory::get_module_export( "libtier0.so:_Z23LoggingSystem_LogDirecti17LoggingSeverity_t5ColorPKc" ) );
			if ( !print && !( find && register_channel && direct ) )
			{
				velocity::debug::log( "console_delivery kind=%s error=missing_exports print=%d find=%d register=%d direct=%d", miss ? "miss" : "hit", int(print != nullptr), int(find != nullptr), int(register_channel != nullptr), int(direct != nullptr) );
				return false;
			}
			const bool muted = control && control->active( );
			if ( muted && !control->apply( false ) )
			{
				velocity::debug::log( "console_delivery kind=%s error=unmute_failed", miss ? "miss" : "hit" );
				return false;
			}
			int channel = -1;
			if ( find && register_channel && direct )
			{
				channel = find( "velocity" );
				if ( channel < 0 )
				{
					channel = register_channel( "velocity", nullptr, 0, 2, 0xffffc0adu );
				}
			}
			if ( channel >= 0 )
			{
				const std::string line = std::string( text ) + '\n';
				// ConMsg uses severity 2; severity 0 is filtered as a developer message.
				direct( channel, 2, miss ? 0xff6464ffu : 0xffffc0adu, line.c_str( ) );
			}
			else if ( print )
			{
				print( "[velocity] %.*s\n", int( text.size( ) ), text.data( ) );
			}
			const bool restored = !muted || control->apply( true );
			velocity::debug::log( "console_delivery kind=%s channel=%d direct=%d fallback=%d muted=%d restored=%d", miss ? "miss" : "hit", channel, int(direct != nullptr), int(channel < 0 && print != nullptr), int(muted), int(restored) );
			return restored && ( channel >= 0 || print );
		}
	} // namespace console
	bool game_logs::apply( bool disabled )
	{
		if ( !m_functions.push || !m_functions.pop || !m_functions.index )
		{
			return false;
		}
		if ( disabled && m_owner < 0 )
		{
			const auto previous = m_functions.index( false );
			m_functions.push( false, true );
			const auto current = m_functions.index( false );
			if ( current == previous || current < 0 )
			{
				return false;
			}
			m_owner = current;
		}
		else if ( !disabled && m_owner >= 0 )
		{
			if ( m_functions.index( false ) != m_owner )
			{
				return false;
			}
			m_functions.pop( false );
			m_owner = -1;
		}
		return true;
	}
	void update_game_logs( bool disabled )
	{
		if ( !control )
		{
			static auto retry = std::chrono::steady_clock::time_point{ };
			const auto now = std::chrono::steady_clock::now( );
			if ( now < retry )
			{
				return;
			}
			retry = now + std::chrono::seconds( 1 );
			const auto module = memory::find_module( "libtier0.so" );
			if ( !module )
			{
				return;
			}
			const auto symbol = [ & ]( const char* name ) {
				return memory::get_module_export_with_base( module->base, name );
			};
			state_api functions{ reinterpret_cast<void ( * )( bool, bool )>(
									 symbol( "LoggingSystem_PushLoggingState" ) ),
								 reinterpret_cast<void ( * )( bool )>( symbol( "LoggingSystem_PopLoggingState" ) ),
								 reinterpret_cast<int ( * )( bool )>( symbol( "LoggingSystem_CurrentStateIndex" ) ) };
			if ( !functions.push || !functions.pop || !functions.index ||
				 !dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD ) )
			{
				return;
			}
			control = new game_logs( functions );
		}
		( void )control->apply( disabled );
	}
} // namespace logging
