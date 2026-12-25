#pragma once
#include <cstdint>
#include <optional>

namespace features::changer::agent_models {
	struct lifetime {
		std::uintptr_t scene{};
		std::optional<float> spawn_time;

		bool operator==( const lifetime& ) const = default;
	};

	// ModelName is changed by SetModel; an old override must never be saved as the new team's original.
	constexpr std::uintptr_t original( std::uintptr_t current, std::uintptr_t model_name, std::uintptr_t previous_override, std::uintptr_t desired, std::uintptr_t fallback )
	{
		return model_name && model_name == current && current != previous_override && current != desired ? current : fallback;
	}
	constexpr std::uintptr_t transition_target( std::uintptr_t model_name, std::uintptr_t previous_override, std::uintptr_t fallback )
	{
		return model_name && model_name != previous_override ? model_name : fallback;
	}
}
