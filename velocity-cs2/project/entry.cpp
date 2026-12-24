
// ================================================================================
// Bot: @imguisource_bot
// Channel #1: @ImGui_Source_FIXNEY | ImGui Source
// Channel #2: @il2cpp_src | shit src 🧨
// ================================================================================

#include <core/hooks/hooks.hpp>
#include <core/systems/interfaces.hpp>
#include <core/features/misc/trajectory.hpp>
#include <core/features/misc/camera.hpp>
#include <core/systems/tracing.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/commands.hpp>
#include <core/systems/round_context.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/combat_bindings.hpp>
#include <utilities/debug_log.hpp>

#include <chrono>
#include <cstdio>
#include <dlfcn.h>
#include <exception>
#include <pthread.h>
#include <string_view>
#include <thread>
#include <unistd.h>

namespace {
	void* game_diagnostics( void* )
	{
		velocity::debug::log( "stage: thread start" );

		Dl_info self{ };
		if ( !dladdr( reinterpret_cast<void*>( &game_diagnostics ), &self ) || !self.dli_fname || !dlopen( self.dli_fname, RTLD_NOW | RTLD_NOLOAD ) )
		{
			return nullptr;
		}

		bool first_pass = true;
		for ( ;; )
		{
			try
			{
				if ( first_pass )
					velocity::debug::log( "stage: addresses" );

				velocity::game::poll_interfaces( );
				velocity::game::poll_entity_bindings( );
				velocity::game::poll_entity_lifecycle( );
				velocity::game::poll_command_bindings( );
				velocity::game::poll_round_context( );
				velocity::game::poll_camera_bindings( );
				velocity::game::poll_player_bindings( );
				velocity::game::poll_combat_bindings( );
				velocity::game::update_tracing( );
				velocity::game::poll_trajectory_bindings( );

				if ( first_pass )
				{
					velocity::debug::log( "stage: initial discovery complete; pending modules and interfaces will be retried" );
					first_pass = false;
				}
			}
			catch ( const std::exception& error )
			{
				std::fprintf( stderr, "[velocity] interface diagnostics: %s\n", error.what( ) );
			}
			std::this_thread::sleep_for( std::chrono::seconds( 5 ) );
		}
	}
	__attribute__( ( constructor ) ) void entry( )
	{

		char comm[ 32 ]{ };

		FILE* f = std::fopen( "/proc/self/comm", "r" );
		if ( !f )
		{
			return;
		}

		const bool game = std::fgets( comm, sizeof( comm ), f ) && std::string_view( comm ) == "cs2\n";
		std::fclose( f );
		if ( !game )
		{
			return;
		}

		velocity::debug::install_crash_handlers( );
		velocity::debug::log( "stage: module loaded; pid=%d", static_cast<int>( getpid( ) ) );

		pthread_t diagnostics{ };
		if ( pthread_create( &diagnostics, nullptr, game_diagnostics, nullptr ) == 0 )
		{
			pthread_detach( diagnostics );
		}

		velocity::debug::log( "stage: hooks" );
		hooks::initialize( );
	}
} // namespace
