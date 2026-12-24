
// ================================================================================
// Source Distribution:
//   Bot:     https://t.me/imguisource_bot
//   Primary: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
//   Second:  https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <utilities/debug_log.hpp>

#include <atomic>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <fcntl.h>
#include <mutex>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/uio.h>
#include <unistd.h>
#include <ucontext.h>

namespace velocity::debug {
	namespace {
		std::mutex log_mutex;
		std::string module_directory( )
		{
			Dl_info info{};
			if ( dladdr( reinterpret_cast<void*>( &module_directory ), &info ) && info.dli_fname && *info.dli_fname )
			{
				std::string path{ info.dli_fname };
				const auto slash = path.find_last_of( '/' );
				return slash == std::string::npos ? "." : path.substr( 0, slash );
			}
			return ".";
		}
		const std::string& log_path( )
		{
			static const std::string path = [ ] {
				const auto directory = module_directory( );
				return directory == "." ? std::string{ "/tmp/velocity-debug.log" } : directory + "/velocity-debug.log";
			}( );
			return path;
		}
		const char* fallback_log_path( )
		{
			return "/tmp/velocity-debug.log";
		}
		const std::string& crash_prefix( )
		{
			static const std::string path = module_directory( ) + "/velocity-crash-";
			return path;
		}
		long thread_id( )
		{
			return static_cast<long>( syscall( SYS_gettid ) );
		}
		void write_all( int fd, const char* data, std::size_t size )
		{
			while ( size )
			{
				const auto written = write( fd, data, size );
				if ( written <= 0 ) return;
				data += written;
				size -= static_cast<std::size_t>( written );
			}
		}
		void crash_handler( int sig, siginfo_t* info, void* context )
		{
			char path[ 512 ]{};
			const auto pid = static_cast<long>( getpid( ) );
			const auto path_length = std::snprintf( path, sizeof( path ), "%s%ld.log", crash_prefix( ).c_str( ), pid );
			if ( path_length > 0 && static_cast<std::size_t>( path_length ) < sizeof( path ) )
			{
				auto fd = open( path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600 );
				if ( fd < 0 )
				{
					std::snprintf( path, sizeof( path ), "/tmp/velocity-crash-%ld.log", pid );
					fd = open( path, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0600 );
				}
				if ( fd >= 0 )
				{
					char line[ 1024 ]{};
					const auto tid = static_cast<long>( syscall( SYS_gettid ) );
					const auto length = std::snprintf( line, sizeof( line ),
						"fatal signal=%d pid=%ld tid=%ld\n", sig, pid, tid );
					if ( length > 0 ) write_all( fd, line, static_cast<std::size_t>( length ) );
					const auto* state = static_cast<const ucontext_t*>( context );
					if ( state )
					{
						const auto pc = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RIP ] );
						const auto sp = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RSP ] );
						const auto bp = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RBP ] );
						const auto rdi = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RDI ] );
						const auto rsi = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RSI ] );
						const auto rdx = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RDX ] );
						const auto rcx = static_cast<unsigned long long>( state->uc_mcontext.gregs[ REG_RCX ] );
						const auto n = std::snprintf( line, sizeof( line ),
							"rip=%#llx rsp=%#llx rbp=%#llx rdi=%#llx rsi=%#llx rdx=%#llx rcx=%#llx\n",
							pc, sp, bp, rdi, rsi, rdx, rcx );
						if ( n > 0 ) write_all( fd, line, static_cast<std::size_t>( n ) );
						const auto fault = reinterpret_cast<std::uintptr_t>( info ? info->si_addr : nullptr );
						const auto f = std::snprintf( line, sizeof( line ), "fault_address=%#zx\n", fault );
						if ( f > 0 ) write_all( fd, line, static_cast<std::size_t>( f ) );
						std::uintptr_t stack[ 48 ]{};
						iovec local{ stack, sizeof( stack ) }, remote{ reinterpret_cast<void*>( sp ), sizeof( stack ) };
						const auto bytes = syscall( SYS_process_vm_readv, getpid( ), &local, 1, &remote, 1, 0 );
						if ( bytes > 0 )
						{
							constexpr char header[] = "--- stack words ---\n";
							write_all( fd, header, sizeof( header ) - 1 );
							for ( std::size_t i = 0; i < static_cast<std::size_t>( bytes ) / sizeof( stack[ 0 ] ); ++i )
							{
								const auto s = std::snprintf( line, sizeof( line ), "%zu: %#zx\n", i, stack[ i ] );
								if ( s > 0 ) write_all( fd, line, static_cast<std::size_t>( s ) );
							}
						}
					}
					const auto maps_fd = open( "/proc/self/maps", O_RDONLY | O_CLOEXEC );
					if ( maps_fd >= 0 )
					{
						write_all( fd, "--- maps ---\n", 13 );
						char buffer[ 4096 ];
						for ( ;; )
						{
							const auto count = read( maps_fd, buffer, sizeof( buffer ) );
							if ( count <= 0 ) break;
							write_all( fd, buffer, static_cast<std::size_t>( count ) );
						}
						close( maps_fd );
					}
					close( fd );
				}
			}
			::signal( sig, SIG_DFL );
			syscall( SYS_kill, getpid( ), sig );
			_exit( 128 + sig );
		}
	} // namespace

	void vlog( const char* format, std::va_list arguments )
	{
		if ( !format ) return;
#ifndef VELOCITY_DEVELOPMENT
		const std::string_view message{ format };
		if ( !message.starts_with( "stage:" ) && !message.starts_with( "[error]" ) &&
			 !message.contains( "_schema_missing" ) && !message.contains( "error=" ) ) return;
#endif
		std::lock_guard lock{ log_mutex };
		static bool primary_started{}, fallback_started{};
		FILE* file = std::fopen( log_path( ).c_str( ), primary_started ? "a" : "w" );
		if ( file ) primary_started=true;
		else {
			file = std::fopen( fallback_log_path( ), fallback_started ? "a" : "w" );
			if ( file ) fallback_started=true;
		}
		if ( !file ) return;
		struct timespec now{};
		clock_gettime( CLOCK_REALTIME, &now );
		std::fprintf( file, "[%lld.%03ld tid=%ld] ", static_cast<long long>( now.tv_sec ), now.tv_nsec / 1000000L, thread_id( ) );
		std::vfprintf( file, format, arguments );
		std::fputc( '\n', file );
		std::fflush( file );
		std::fclose( file );
	}
	void log( const char* format, ... )
	{
		std::va_list arguments;
		va_start( arguments, format );
		vlog( format, arguments );
		va_end( arguments );
	}
	void install_crash_handlers( )
	{
		static std::atomic<bool> installed{};
		if ( installed.exchange( true, std::memory_order_acq_rel ) ) return;
		// Resolve the output path before a possible signal. The normal logger is
		// not used from the signal handler because stdio and malloc are unsafe.
		(void)log_path( );
		(void)crash_prefix( );
		for ( const auto signal_number : { SIGSEGV, SIGABRT, SIGBUS, SIGILL, SIGFPE } )
		{
			struct sigaction action{};
			action.sa_sigaction = &crash_handler;
			action.sa_flags = SA_SIGINFO | SA_RESETHAND;
			sigemptyset( &action.sa_mask );
			(void)sigaction( signal_number, &action, nullptr );
		}
	}
} // namespace velocity::debug
