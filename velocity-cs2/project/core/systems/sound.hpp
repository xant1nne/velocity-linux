
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#pragma once
#include <array>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <string_view>
namespace systems::sound {
	inline constexpr std::array<std::string_view, 9> paths{ "sounds/ui/panorama/mainmenu_press_shop_01",
															"sounds/ui/panorama/mainmenu_press_home_01",
															"sounds/training/timer_bell",
															"sounds/ui/killcard_1",
															"sounds/weapons/fx/tink/bullet_casing_07",
															"sounds/ui/coin_pickup_01",
															"sounds/ui/item_drop",
															"sounds/physics/metal/metal_popcan_impact_hard3",
															"sounds/weapons/c4/key_press7" };
	struct request {
		int type{ };
		float volume{ };
	};
	class request_queue {
	public:
		[[nodiscard]] bool push( request value )
		{
			if ( value.type < 0 || std::size_t( value.type ) >= paths.size( ) || !std::isfinite( value.volume ) ||
				 value.volume < 0 || value.volume > 100 )
			{
				return false;
			}
			const auto write = m_write.load( std::memory_order_relaxed );
			if ( write - m_read.load( std::memory_order_acquire ) >= m_values.size( ) )
			{
				return false;
			}
			m_values[ write % m_values.size( ) ] = value;
			m_write.store( write + 1, std::memory_order_release );
			return true;
		}
		[[nodiscard]] bool pop( request& value )
		{
			const auto read = m_read.load( std::memory_order_relaxed );
			if ( read == m_write.load( std::memory_order_acquire ) )
			{
				return false;
			}
			value = m_values[ read % m_values.size( ) ];
			m_read.store( read + 1, std::memory_order_release );
			return true;
		}

	private:
		std::array<request, 16> m_values;
		std::atomic<std::size_t> m_write{ }, m_read{ };
	};
	void update( );
	void poll( );
	[[nodiscard]] bool play( int type, float volume );
} // namespace systems::sound
