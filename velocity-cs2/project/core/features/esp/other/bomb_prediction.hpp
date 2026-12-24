
// ================================================================================
// Telegram:
// - Bot: https://t.me/imguisource_bot
// - ImGui Source: https://t.me/ImGui_Source_FIXNEY
// - shit src 🧨: https://t.me/il2cpp_src
// ================================================================================

#pragma once
#include <atomic>
#include <cstdint>
#include <optional>
namespace velocity::game {
	struct bomb_runtime_binding {
		std::uintptr_t table{}, predict{};
		std::uint32_t blow{}, length{}, exploded{}, defused{}, defusing{}, site{};
	};
	[[nodiscard]] const bomb_runtime_binding* current_bomb_binding( );
	void update_bomb_prediction( );
	void request_bomb_prediction( std::uint64_t key );
	[[nodiscard]] std::optional<int> latest_bomb_prediction( std::uint64_t key );

	static_assert( std::atomic<std::uint64_t>::is_always_lock_free && std::atomic<int>::is_always_lock_free );

	class bomb_prediction_cache {
		std::atomic<std::uint64_t> sequence_{ }, key_{ }, time_{ };
		std::atomic<int> damage_{ -1 };

	public:
		static constexpr std::uint64_t key( std::uint32_t bomb, std::uint32_t pawn )
		{
			return ( std::uint64_t( bomb ) << 32 ) | pawn;
		}
		void publish( std::uint64_t key, int damage, std::uint64_t now )
		{
			sequence_.fetch_add( 1 );
			key_.store( key );
			damage_.store( damage );
			time_.store( now );
			sequence_.fetch_add( 1 );
		}
		[[nodiscard]] std::optional<int> get( std::uint64_t expected, std::uint64_t now ) const
		{
			if ( !expected )
			{
				return { };
			}
			const auto before = sequence_.load( );
			if ( before & 1 )
			{
				return { };
			}
			const auto key = key_.load( ), time = time_.load( );
			const auto damage = damage_.load( );
			if ( before != sequence_.load( ) || key != expected || now < time || now - time > 250 || damage < 0 ||
				 damage > 255 )
			{
				return { };
			}
			return damage;
		}
	};
} // namespace velocity::game
