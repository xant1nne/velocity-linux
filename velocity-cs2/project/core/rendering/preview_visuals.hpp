
// ================================================================================
// Telegram bot: t.me/imguisource_bot
// Telegram channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Telegram channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
namespace native_preview {

	struct preview_layer {
		int material{ };
		bool enabled{ };
		std::array<float, 4> color{ 1, 1, 1, 1 };
	};
	struct preview_chams {
		bool enabled{ };
		std::array<preview_layer, 3> layers;
	};
	struct visual_options {
		preview_chams body, weapon, arms;
		float opacity{ 1 };
		bool inspect_viewmodel{ false };
		bool shared_weapon_timeline{ false };
		std::uint64_t weapon_animation_started{ };
		std::uint64_t idle_animation_started{ };
		float walk_start_fraction{ };
		float orbit_yaw{ 0.0f };
		float orbit_pitch{ 0.0f };
	};
	struct weapon_animation_clock {
		int weapon{-1};
		std::uint64_t started{};
		std::uint64_t idle_started{};
		bool select(int next, bool available, std::uint64_t now) {
			if (!idle_started) idle_started=now;
			if (!available) return false;
			if (weapon<0) { weapon=next; return false; }
			if (weapon==next) return false;
			weapon=next; started=now; return true;
		}
	};
	struct preview_animation_time { float seconds{}; bool idle{}; };
	inline preview_animation_time animation_time(const visual_options& options, std::uint64_t now,
		std::uint64_t entry_started, std::uint64_t session) {
		const auto start=options.shared_weapon_timeline
			? (options.weapon_animation_started ? options.weapon_animation_started : options.idle_animation_started)
			: entry_started;
		return {start && now>=start ? float(now-start)/1000.f : 0.f,
			options.shared_weapon_timeline ? !options.weapon_animation_started : session==0};
	}

	inline float preview_walk_time( float seconds, float duration, float start_fraction, bool idle_only )
	{
		const auto start = idle_only ? 1.f : std::clamp( start_fraction, 0.f, 1.f );
		return std::max( 0.f, seconds ) + duration * start;
	}

	inline int material_mode( int mode )
	{
		if ( mode == 11 )
		{
			return 0;
		}
		if ( mode == 12 )
		{
			return 2;
		}
		if ( mode == 17 )
		{
			return 8;
		}
		if ( mode == 18 )
		{
			return 9;
		}
		return mode >= 13 ? mode - 10 : mode;
	}
	inline bool emits( const preview_chams& c )
	{
		if ( c.enabled )
		{
			for ( const auto& l : c.layers )
			{
				if ( l.enabled && ( material_mode( l.material ) == 4 || material_mode( l.material ) == 6 ) )
				{
					return true;
				}
			}
		}
		return false;
	}
} // namespace native_preview
