#pragma once
#include <core/systems/spread_pattern.hpp>
#include <core/features/combat/accuracy.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <tuple>
#include <vector>

namespace features::combat {
	struct shot_probability {
		int samples{}, successes{};
		float expected_damage{}, chance{};
	};
	// Each seed is one whole trigger pull. Pellet damage accumulates within
	// that shot; an unreadable sample invalidates the estimate, not a miss.
	template<class Pattern, class Damage>
	std::optional<shot_probability> evaluate_shot( int samples, float minimum_damage,
		Pattern&& pattern_for, Damage&& damage_for )
	{
		if ( samples < 1 || samples > 256 || !std::isfinite(minimum_damage) || minimum_damage <= 0.f ) return {};
		shot_probability result;
		double total = 0.;
		for ( int seed = 0; seed < samples; ++seed ) {
			const auto pattern = pattern_for(seed);
			if ( !pattern || pattern->count < 1 || pattern->count > velocity::game::spread_pattern::capacity ) return {};
			double damage = 0.;
			for ( int pellet = 0; pellet < pattern->count; ++pellet ) {
				const auto& offset = pattern->offsets[pellet];
				if ( !std::isfinite(offset.x) || !std::isfinite(offset.y) ) return {};
				const auto value = damage_for(seed, pellet, offset);
				if ( !value || !std::isfinite(*value) || *value < 0.f ) return {};
				damage += *value;
			}
			if ( damage >= minimum_damage ) ++result.successes;
			total += damage;
		}
		result.samples = samples;
		result.chance = float(result.successes) / samples;
		result.expected_damage = float(total / samples);
		if ( !std::isfinite(result.expected_damage) ) return {};
		return result;
	}

	struct shot_rank {
		bool passes{}, observed{}, lethal{}, center{}, direct{};
		float chance{}, expected_damage{}, fov{};
		int tick{};
		[[nodiscard]] bool valid() const {
			return std::isfinite(chance) && chance >= 0.f && chance <= 1.f &&
				std::isfinite(expected_damage) && expected_damage >= 0.f && std::isfinite(fov) && fov >= 0.f;
		}
	};
	inline bool better_shot( const shot_rank& a, const shot_rank& b )
	{
		if ( !a.valid() ) return false;
		if ( !b.valid() ) return true;
		return std::tuple(a.passes, a.observed, a.lethal, a.expected_damage, a.chance, a.direct, a.center, -a.fov, a.tick) >
			std::tuple(b.passes, b.observed, b.lethal, b.expected_damage, b.chance, b.direct, b.center, -b.fov, b.tick);
	}
	// Unevaluated ranks are unobstructed upper bounds. Refine the leading
	// bound until the leader has an actual result; no fixed top-K cut-off.
	template<class Candidate, class Assess, class Update>
	bool refine_shots( std::vector<Candidate>& choices, bool force, Assess&& assess, Update&& update )
	{
		while (!choices.empty()) {
			std::stable_sort(choices.begin(),choices.end(),[](const auto& a,const auto& b){ return better_shot(a.rank,b.rank); });
			auto& choice=choices.front();
			if (!force && !choice.rank.passes) return false;
			if (choice.evaluation) return true;
			const auto result=assess(choice);
			if (!result) { choices.erase(choices.begin()); continue; }
			choice.evaluation=*result;
			update(choice,*result);
			if (!choice.rank.valid()) choices.erase(choices.begin());
		}
		return false;
	}

	enum class shot_decision {
		idle, no_target, unavailable, inaccurate, stopping, scoping, delaying, rejected, proposed, committed
	};
	inline const char* shot_decision_name(shot_decision decision) {
		switch(decision) {
		case shot_decision::idle:return "idle";
		case shot_decision::no_target:return "no target";
		case shot_decision::unavailable:return "model unavailable";
		case shot_decision::inaccurate:return "insufficient chance";
		case shot_decision::stopping:return "stopping";
		case shot_decision::scoping:return "scoping";
		case shot_decision::delaying:return "fire delay";
		case shot_decision::rejected:return "command rejected";
		case shot_decision::proposed:return "shot proposed";
		case shot_decision::committed:return "command accepted";
		}
		return "unknown";
	}
}
