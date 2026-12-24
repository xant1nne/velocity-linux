
// ================================================================================
// [METADATA]
// BOT=https://t.me/imguisource_bot
// MAIN_CHANNEL=https://t.me/ImGui_Source_FIXNEY
// EXTRA_CHANNEL=https://t.me/il2cpp_src
// ================================================================================

#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <span>
#include <utility>

namespace threadpool {

	enum class job_priority : std::uint8_t {
		low = 0,
		normal = 1,
		high = 2,
		urgent = 3
	};

	enum class job_status : int {
		idle = 0,
		queued = 1,
		running = 2,
		aborted = 3,
		reset = 4
	};

	namespace detail {
		struct task_state;
	}

	class job {
	public:
		job( ) = default;
		explicit job( std::shared_ptr<detail::task_state> state ) : m_state( std::move( state ) ) {}
		[[nodiscard]] bool valid( ) const
		{
			return bool( m_state );
		}
		[[nodiscard]] explicit operator bool( ) const
		{
			return valid( );
		}
		[[nodiscard]] std::uintptr_t get( ) const
		{
			return reinterpret_cast<std::uintptr_t>( m_state.get( ) );
		}
		[[nodiscard]] job_status status( ) const;
		[[nodiscard]] bool complete( ) const;
		void wait( ) const;

	private:
		std::shared_ptr<detail::task_state> m_state;
	};

	bool initialize( );
	void shutdown( );
	job run( std::function<void( )> function, job_priority priority = job_priority::normal );
	void run_sync( std::function<void( )> function, job_priority priority = job_priority::normal );
	void parallel_for( int begin, int end, const std::function<void( int, int )>& body, int min_chunk_size = 1, job_priority priority = job_priority::normal );
	void run_batch( std::span<std::function<void( )>> tasks, job_priority priority = job_priority::normal );
} // namespace threadpool
