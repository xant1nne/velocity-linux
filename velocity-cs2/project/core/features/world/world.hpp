
// ================================================================================
// Сурс взят из бота @imguisource_bot
// Подпишись на ImGui Source: t.me/ImGui_Source_FIXNEY
// Подпишись на shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <atomic>
#include <chrono>
#include <cstdint>
namespace xdraw {
	class draw_list;
}
namespace features::world {
	struct weather_options {
		bool enabled{ }, wind{ };
		int type{ };
		float strength{ }, direction{ }, turbulence{ };
		math::vector3 origin{ }, color{ };
		float time{ }, round_start{ };
		std::uint32_t pawn{ };
	};
	struct alignas( 16 ) particle_transform {
		math::vector3 position;
		float padding{ };
		math::vector4 rotation{ 0, 0, 0, 1 };
	};
	class weather {
	public:
		void update( weather_options options );
		void on_frame_stage_notify( );
		void on_render( xdraw::draw_list& list );
		void release( );
		[[nodiscard]] static bool valid( const weather_options& options );
		[[nodiscard]] static particle_transform wind_transform( const weather_options& options, double seconds );

	private:
		[[nodiscard]] bool update_precipitation( std::uintptr_t pawn, std::chrono::steady_clock::time_point now );

		weather_options m_pending_options, m_options;
		std::atomic<bool> m_pending{ };
		std::chrono::steady_clock::time_point m_updated{ }, m_retry{ };
		std::chrono::steady_clock::time_point m_next_precipitation_sample{ };
		std::uint32_t m_precipitation_random{ 0xc573a6e1u };
		std::uintptr_t m_client{ }, m_manager{ }, m_object{ };
		std::uint32_t m_effect_index{ 0xffffffff }, m_last_pawn{ };
		int m_last_particle_type{ -1 };
		float m_last_round_start_time{ }, m_last_time{ };
	};
	inline weather g_weather;
} // namespace features::world
