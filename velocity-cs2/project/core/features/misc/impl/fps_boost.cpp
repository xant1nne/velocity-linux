#include <core/features/misc/fps_boost.hpp>
#include <core/settings.hpp>
#include <core/systems/convars.hpp>
#include <utilities/debug_log.hpp>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstring>
#include <dirent.h>
#include <fstream>
#include <sched.h>
#include <set>
#include <string>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/syscall.h>
#include <unistd.h>
#include <vector>

namespace features::misc::fps_boost {
	namespace {
		struct cpu_topology {
			std::vector<int> physical_p_cores;
			std::vector<int> all_primary_ccd;
			cpu_set_t full_mask{ };
			bool discovered{ false };
		};

		cpu_topology g_topo{ };
		std::atomic<pid_t> g_render_tid{ 0 };
		std::atomic<bool> g_render_slack_applied{ false };
		bool g_applied{ false };
		bool g_main_slack_applied{ false };
		std::chrono::steady_clock::time_point g_next_poll{ };

		std::string read_first_line( const std::string& path )
		{
			std::ifstream f( path );
			std::string line;
			if ( f && std::getline( f, line ) )
			{
				return line;
			}
			return { };
		}

		std::vector<int> parse_cpu_list( const std::string& s )
		{
			std::vector<int> out;
			std::size_t pos = 0;
			while ( pos < s.size( ) )
			{
				const auto comma = s.find( ',', pos );
				const auto tok = s.substr( pos, comma == std::string::npos ? std::string::npos : comma - pos );
				const auto dash = tok.find( '-' );
				try
				{
					if ( dash == std::string::npos )
					{
						out.push_back( std::stoi( tok ) );
					}
					else
					{
						const int a = std::stoi( tok.substr( 0, dash ) );
						const int b = std::stoi( tok.substr( dash + 1 ) );
						for ( int c = a; c <= b && c < CPU_SETSIZE; ++c ) out.push_back( c );
					}
				}
				catch ( ... )
				{
				}
				if ( comma == std::string::npos ) break;
				pos = comma + 1;
			}
			return out;
		}

		void discover_topology( )
		{
			if ( g_topo.discovered ) return;
			g_topo.discovered = true;
			CPU_ZERO( &g_topo.full_mask );

			const long ncpu = sysconf( _SC_NPROCESSORS_ONLN );
			const int count = static_cast<int>( std::clamp<long>( ncpu, 1, CPU_SETSIZE ) );
			for ( int c = 0; c < count; ++c ) CPU_SET( c, &g_topo.full_mask );

			// 1. Primary L3 cache domain (keeps Ryzen threads on one CCD)
			const auto l3 = read_first_line( "/sys/devices/system/cpu/cpu0/cache/index3/shared_cpu_list" );
			auto ccd_cpus = parse_cpu_list( l3 );
			if ( ccd_cpus.size( ) < 4 )
			{
				ccd_cpus.clear( );
				for ( int c = 0; c < count; ++c ) ccd_cpus.push_back( c );
			}
			g_topo.all_primary_ccd = ccd_cpus;

			// 2. Find max frequency to prefer P-cores on hybrid Intel CPUs
			long max_freq = 0;
			std::vector<long> freqs( count, 0 );
			for ( int c : ccd_cpus )
			{
				const auto fs = read_first_line( "/sys/devices/system/cpu/cpu" + std::to_string( c ) + "/cpufreq/cpuinfo_max_freq" );
				if ( !fs.empty( ) )
				{
					try
					{
						freqs[ c ] = std::stol( fs );
						max_freq = std::max( max_freq, freqs[ c ] );
					}
					catch ( ... )
					{
					}
				}
			}

			// 3. Deduplicate SMT siblings -> keep first logical CPU per physical core
			std::set<int> seen;
			for ( int c : ccd_cpus )
			{
				if ( seen.contains( c ) ) continue;
				if ( max_freq > 0 && freqs[ c ] > 0 && freqs[ c ] < ( max_freq * 85 ) / 100 )
				{
					continue; // skip E-cores when P-cores are present
				}
				const auto sibs = parse_cpu_list(
					read_first_line( "/sys/devices/system/cpu/cpu" + std::to_string( c ) + "/topology/thread_siblings_list" ) );
				g_topo.physical_p_cores.push_back( c );
				seen.insert( c );
				for ( int s : sibs ) seen.insert( s );
			}
			if ( g_topo.physical_p_cores.empty( ) )
			{
				g_topo.physical_p_cores = ccd_cpus;
			}
			velocity::debug::log( "[fps_boost] topology: %d online, %zu primary-CCD, %zu physical P-cores",
								  count, g_topo.all_primary_ccd.size( ), g_topo.physical_p_cores.size( ) );
		}

		bool is_worker_comm( const std::string& comm )
		{
			return comm.find( "Job" ) != std::string::npos ||
				   comm.find( "ThreadPool" ) != std::string::npos ||
				   comm.find( "IOService" ) != std::string::npos ||
				   comm.find( "Scene" ) != std::string::npos ||
				   comm.find( "Render" ) != std::string::npos ||
				   comm.find( "Worker" ) != std::string::npos;
		}

		void apply_affinity_and_priority( bool enable )
		{
			discover_topology( );
			const auto& cfg = settings::g_misc.m_fps_boost;
			const pid_t main_tid = getpid( );
			const pid_t render_tid = g_render_tid.load( std::memory_order_acquire );

			DIR* dir = opendir( "/proc/self/task" );
			if ( !dir ) return;

			cpu_set_t main_mask{ };
			cpu_set_t render_mask{ };
			cpu_set_t worker_mask{ };
			CPU_ZERO( &main_mask );
			CPU_ZERO( &render_mask );
			CPU_ZERO( &worker_mask );

			const auto& pool = cfg.p_cores_only.value ? g_topo.physical_p_cores : g_topo.all_primary_ccd;
			if ( !pool.empty( ) )
			{
				CPU_SET( pool[ 0 ], &main_mask );
				if ( pool.size( ) >= 2 )
				{
					CPU_SET( pool[ 1 ], &render_mask );
				}
				else
				{
					CPU_SET( pool[ 0 ], &render_mask );
				}
				// Workers get all remaining cores in the pool (avoiding core 0/1 so main & render aren't preempted)
				const std::size_t worker_start = pool.size( ) >= 4 ? 2 : ( pool.size( ) >= 3 ? 1 : 0 );
				for ( std::size_t i = worker_start; i < pool.size( ); ++i )
				{
					CPU_SET( pool[ i ], &worker_mask );
				}
			}

			while ( const dirent* ent = readdir( dir ) )
			{
				if ( ent->d_name[ 0 ] < '0' || ent->d_name[ 0 ] > '9' ) continue;
				const pid_t tid = static_cast<pid_t>( std::atoi( ent->d_name ) );
				if ( tid <= 0 ) continue;

				if ( !enable )
				{
					( void )sched_setaffinity( tid, sizeof( g_topo.full_mask ), &g_topo.full_mask );
					( void )setpriority( PRIO_PROCESS, static_cast<id_t>( tid ), 0 );
					continue;
				}

				const auto comm = read_first_line( "/proc/self/task/" + std::string( ent->d_name ) + "/comm" );
				if ( cfg.pin_threads.value && !pool.empty( ) )
				{
					if ( tid == main_tid )
					{
						( void )sched_setaffinity( tid, sizeof( main_mask ), &main_mask );
					}
					else if ( render_tid > 0 && tid == render_tid )
					{
						( void )sched_setaffinity( tid, sizeof( render_mask ), &render_mask );
					}
					else if ( is_worker_comm( comm ) )
					{
						( void )sched_setaffinity( tid, sizeof( worker_mask ), &worker_mask );
					}
				}
				if ( cfg.boost_priority.value && ( tid == main_tid || tid == render_tid ) )
				{
					( void )setpriority( PRIO_PROCESS, static_cast<id_t>( tid ), -5 );
				}
			}
			closedir( dir );
		}
	} // namespace

	void record_render_thread( )
	{
		const pid_t tid = static_cast<pid_t>( syscall( SYS_gettid ) );
		if ( g_render_tid.load( std::memory_order_relaxed ) != tid )
		{
			g_render_tid.store( tid, std::memory_order_release );
		}
		const bool want_slack = settings::g_misc.m_fps_boost.enabled.value &&
								settings::g_misc.m_fps_boost.low_timer_slack.value;
		const bool had_slack = g_render_slack_applied.load( std::memory_order_relaxed );
		if ( want_slack != had_slack )
		{
			( void )prctl( PR_SET_TIMERSLACK, want_slack ? 1ul : 50000ul, 0, 0, 0 );
			g_render_slack_applied.store( want_slack, std::memory_order_relaxed );
		}
	}

	void poll_main_thread( )
	{
		const auto& cfg = settings::g_misc.m_fps_boost;
		const bool enabled = cfg.enabled.value;
		velocity::game::apply_fps_boost_convars( enabled );
		const bool want_slack = enabled && cfg.low_timer_slack.value;
		if ( want_slack != g_main_slack_applied )
		{
			( void )prctl( PR_SET_TIMERSLACK, want_slack ? 1ul : 50000ul, 0, 0, 0 );
			g_main_slack_applied = want_slack;
		}

		const auto now = std::chrono::steady_clock::now( );
		if ( enabled )
		{
			if ( !g_applied || now >= g_next_poll )
			{
				apply_affinity_and_priority( true );
				g_applied = true;
				g_next_poll = now + std::chrono::seconds( 2 );
			}
		}
		else if ( g_applied )
		{
			apply_affinity_and_priority( false );
			g_applied = false;
		}
	}
} // namespace features::misc::fps_boost
