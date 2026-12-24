
// ================================================================================
// Source provider: @imguisource_bot
// Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Channel: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <utilities/threadpool/threadpool.hpp>
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <exception>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <vector>

namespace threadpool {

	namespace detail {

		struct task_state {
			std::atomic<job_status> status{ job_status::queued };
			std::exception_ptr error;
		};

		struct queued_task {
			std::function<void( )> function;
			std::shared_ptr<task_state> state;
			job_priority priority;
			std::uint64_t sequence;
		};

		struct earlier {
			bool operator( )( const queued_task& a, const queued_task& b ) const
			{
				return a.priority == b.priority ? a.sequence > b.sequence : a.priority < b.priority;
			}
		};

		thread_local bool in_worker = false;

		class worker_pool {
			std::mutex lifecycle, mutex;
			std::condition_variable available;
			std::vector<queued_task> tasks;
			std::vector<std::thread> workers;
			bool stopping = false;
			std::uint64_t next_sequence = 0;

			static void execute( queued_task task )
			{
				task.state->status.store( job_status::running, std::memory_order_relaxed );
				auto status = job_status::idle;

				try
				{
					task.function( );
				}
				catch ( ... )
				{
					task.state->error = std::current_exception( );
					status = job_status::aborted;
				}

				task.state->status.store( status, std::memory_order_release );
				task.state->status.notify_all( );
			}

			void work( )
			{
				in_worker = true;
				for ( ;; )
				{
					queued_task task;
					{
						std::unique_lock lock( mutex );
						available.wait( lock, [ & ] { return stopping || !tasks.empty( ); } );
						if ( tasks.empty( ) )
						{
							break;
						}

						std::pop_heap( tasks.begin( ), tasks.end( ), earlier{ } );
						task = std::move( tasks.back( ) );
						tasks.pop_back( );
					}

					execute( std::move( task ) );
				}

				in_worker = false;
			}

			void join_workers( )
			{
				for ( auto& worker : workers )
				{
					if ( worker.joinable( ) )
					{
						worker.join( );
					}
				}

				workers.clear( );
			}

		public:
			~worker_pool( )
			{
				stop( );
			}

			bool start( )
			{
				std::lock_guard lifetime_lock( lifecycle );
				std::unique_lock lock( mutex );
				if ( !workers.empty( ) )
				{
					return !stopping;
				}

				stopping = false;
				auto count = std::clamp( std::thread::hardware_concurrency( ), 1u, 8u );

				try
				{
					for ( unsigned i = 0; i < count; i++ )
					{
						workers.emplace_back( [ this ] { work( ); } );
					}
				}
				catch ( ... )
				{
					stopping = true;
					lock.unlock( );
					available.notify_all( );
					join_workers( );
					return false;
				}

				return true;
			}

			void stop( )
			{
				if ( in_worker )
				{
					throw std::logic_error( "Worker pool cannot be stopped from a worker" );
				}

				std::lock_guard lifetime_lock( lifecycle );
				{
					std::lock_guard lock( mutex );
					stopping = true;
				}
				available.notify_all( );
				join_workers( );
			}

			job add( std::function<void( )> function, job_priority priority )
			{
				auto state = std::make_shared<task_state>( );

				if ( in_worker )
				{
					execute( { std::move( function ), state, priority, 0 } );
					return job( state );
				}
				if ( !start( ) )
				{
					return { };
				}

				{
					std::lock_guard lock( mutex );
					if ( stopping )
					{
						return { };
					}
					tasks.push_back( { std::move( function ), state, priority, next_sequence++ } );
					std::push_heap( tasks.begin( ), tasks.end( ), earlier{ } );
				}

				available.notify_one( );
				return job( state );
			}

			std::size_t size( ) const
			{
				return std::clamp( std::thread::hardware_concurrency( ), 1u, 8u );
			}
		};

		worker_pool& pool( )
		{
			static worker_pool instance;
			return instance;
		}

		void wait_for_jobs( std::span<const job> jobs, std::exception_ptr error )
		{
			for ( const auto& task : jobs )
			{
				try
				{
					task.wait( );
				}
				catch ( ... )
				{
					if ( !error )
					{
						error = std::current_exception( );
					}
				}
			}

			if ( error )
			{
				std::rethrow_exception( error );
			}
		}

	} // namespace detail

	job_status job::status( ) const
	{
		return m_state ? m_state->status.load( std::memory_order_acquire ) : job_status::idle;
	}

	bool job::complete( ) const
	{
		auto s = status( );
		return s == job_status::idle || s == job_status::aborted;
	}

	void job::wait( ) const
	{
		if ( !m_state )
		{
			return;
		}

		auto& status = m_state->status;
		auto current = status.load( std::memory_order_acquire );
		while ( current == job_status::queued || current == job_status::running )
		{
			status.wait( current, std::memory_order_acquire );
			current = status.load( std::memory_order_acquire );
		}

		if ( m_state->error )
		{
			std::rethrow_exception( m_state->error );
		}
	}

	bool initialize( )
	{
		return detail::pool( ).start( );
	}

	void shutdown( )
	{
		detail::pool( ).stop( );
	}

	job run( std::function<void( )> function, job_priority priority )
	{
		return detail::pool( ).add( std::move( function ), priority );
	}

	void run_sync( std::function<void( )> function, job_priority priority )
	{
		auto task = run( std::move( function ), priority );
		if ( !task )
		{
			throw std::runtime_error( "Worker pool unavailable" );
		}
		task.wait( );
	}

	void parallel_for( int begin, int end, const std::function<void( int, int )>& body, int minimum, job_priority priority )
	{
		if ( begin >= end )
		{
			return;
		}
		if ( !body )
		{
			throw std::invalid_argument( "Missing parallel body" );
		}

		auto total = std::int64_t( end ) - begin;
		auto chunks = std::int64_t( detail::pool( ).size( ) );
		auto size = std::max( ( total + chunks - 1 ) / chunks, std::int64_t( std::max( minimum, 1 ) ) );
		std::vector<job> jobs;
		jobs.reserve( ( total + size - 1 ) / size );

		std::exception_ptr error;
		try
		{
			for ( std::int64_t start = begin; start < end; start += size )
			{
				auto finish = std::min( start + size, std::int64_t( end ) );
				auto task = run( [ &body, start, finish ] { body( int( start ), int( finish ) ); }, priority );
				if ( !task )
				{
					throw std::runtime_error( "Worker pool unavailable" );
				}
				jobs.push_back( std::move( task ) );
			}
		}
		catch ( ... )
		{
			error = std::current_exception( );
		}

		detail::wait_for_jobs( jobs, error );
	}

	void run_batch( std::span<std::function<void( )>> tasks, job_priority priority )
	{
		std::vector<job> jobs;
		jobs.reserve( tasks.size( ) );

		std::exception_ptr error;
		try
		{
			for ( auto& fn : tasks )
			{
				auto task = run( std::move( fn ), priority );
				if ( !task )
				{
					throw std::runtime_error( "Worker pool unavailable" );
				}
				jobs.push_back( std::move( task ) );
			}
		}
		catch ( ... )
		{
			error = std::current_exception( );
		}

		detail::wait_for_jobs( jobs, error );
	}
} // namespace threadpool
