
// ================================================================================
// Оригинал опубликован в @imguisource_bot
// TG: ImGui Source - @ImGui_Source_FIXNEY
// TG: shit src 🧨 - @il2cpp_src
// ================================================================================

#pragma once
#include <atomic>
#include <thread>
namespace velocity {

	class callback_guard {
		inline static std::atomic_flag occupied_ = ATOMIC_FLAG_INIT;
		inline static thread_local unsigned depth_{ };
		bool owns_{ };

	public:
		explicit callback_guard( bool try_only = false )
		{
			if ( depth_ )
			{
				++depth_;
				owns_ = true;
				return;
			}
			if ( try_only )
			{
				if ( occupied_.test_and_set( std::memory_order_acquire ) )
				{
					return;
				}
			}
			else
			{
				while ( occupied_.test_and_set( std::memory_order_acquire ) )
				{
					std::this_thread::yield( );
				}
			}
			depth_ = 1;
			owns_ = true;
		}
		~callback_guard( )
		{
			unlock( );
		}
		callback_guard( const callback_guard& ) = delete;
		bool owns_lock( ) const
		{
			return owns_;
		}
		void unlock( )
		{
			if ( !owns_ )
			{
				return;
			}
			owns_ = false;
			if ( --depth_ == 0 )
			{
				occupied_.clear( std::memory_order_release );
			}
		}
	};
} // namespace velocity
