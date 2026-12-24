
// ================================================================================
// Source Distribution:
//   Bot:     https://t.me/imguisource_bot
//   Primary: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
//   Second:  https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <SDL3/SDL.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <cstring>
namespace velocity {

	// SDL_GETEVENT callers often stop polling on zero. A completely filtered
	// batch must not hide keyboard events that follow it in SDL's queue.
	template<class Read, class Filter>
	int read_filtered_events( SDL_Event* events, int count, Read read, Filter filter )
	{
		if ( !events || count <= 0 ) return read( events, count );
		for ( unsigned batch = 0; batch < 64; ++batch )
		{
			const int result = read( events, count );
			if ( result <= 0 ) return result;
			int kept = 0;
			for ( int i = 0; i < result; ++i )
				if ( !filter( events[ i ] ) ) events[ kept++ ] = events[ i ];
			if ( kept ) return kept;
		}
		return 0;
	}

	class input_queue {
		static constexpr std::size_t capacity = 1024;
		struct cell {
			std::atomic<std::size_t> sequence{ };
			SDL_Event event{ };
			std::array<char, 1024> text{ };
		};
		std::array<cell, capacity> cells_{ };
		std::atomic<std::size_t> write_{ };
		std::size_t read_{ };

	public:
		input_queue( )
		{
			for ( std::size_t i = 0; i < capacity; i++ )
			{
				cells_[ i ].sequence.store( i, std::memory_order_relaxed );
			}
		}
		bool push( const SDL_Event& e )
		{
			auto pos = write_.load( std::memory_order_relaxed );
			for ( ;; )
			{
				auto& c = cells_[ pos % capacity ];
				const auto seq = c.sequence.load( std::memory_order_acquire );
				const auto difference = static_cast<std::intptr_t>( seq - pos );
				if ( difference < 0 )
				{
					return false;
				}
				if ( difference > 0 )
				{
					pos = write_.load( std::memory_order_relaxed );
					continue;
				}
				if ( write_.compare_exchange_weak( pos, pos + 1, std::memory_order_relaxed ) )
				{
					c.event = e;
					const char* text = e.type == SDL_EVENT_TEXT_INPUT	  ? e.text.text
									   : e.type == SDL_EVENT_TEXT_EDITING ? e.edit.text
																		  : nullptr;
					if ( text )
					{
						const auto size = strnlen( text, c.text.size( ) - 1 );
						std::memcpy( c.text.data( ), text, size );
						c.text[ size ] = 0;
					}
					c.sequence.store( pos + 1, std::memory_order_release );
					return true;
				}
			}
		}
		bool pop( SDL_Event& e, std::array<char, 1024>& text )
		{
			auto& c = cells_[ read_ % capacity ];
			if ( c.sequence.load( std::memory_order_acquire ) != read_ + 1 )
			{
				return false;
			}
			e = c.event;
			if ( e.type == SDL_EVENT_TEXT_INPUT || e.type == SDL_EVENT_TEXT_EDITING )
			{
				text = c.text;
				if ( e.type == SDL_EVENT_TEXT_INPUT )
				{
					e.text.text = text.data( );
				}
				else
				{
					e.edit.text = text.data( );
				}
			}
			c.sequence.store( read_ + capacity, std::memory_order_release );
			++read_;
			return true;
		}
	};
} // namespace velocity
