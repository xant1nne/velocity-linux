#pragma once
#include <core/systems/spread_pattern.hpp>
#include <core/features/combat/accuracy.hpp>
#include <algorithm>
#include <cmath>
#include <optional>
#include <limits>
#include <tuple>
#include <vector>

namespace features::combat {
	struct shot_probability {
		int samples{}, successes{};
		float expected_damage{}, chance{};
		int kills{};
		float effective_damage{}, lethal_chance{};
	};
	// Each seed is one whole trigger pull. Pellet damage accumulates within
	// that shot; an unreadable sample invalidates the estimate, not a miss.
	template<class Pattern, class Damage>
	std::optional<shot_probability> evaluate_shot( int samples, float minimum_damage,
		Pattern&& pattern_for, Damage&& damage_for, float health=std::numeric_limits<float>::infinity(), std::optional<int> successes_needed = {}, bool stop_on_success = true )
	{
		if ( samples < 1 || samples > 256 || !std::isfinite(minimum_damage) || minimum_damage < 0.f ) return {};
		if ( std::isnan(health) || health <= 0.f ||
			(successes_needed && (*successes_needed < 0 || *successes_needed > samples)) ) return {};
		shot_probability result;
		double total = 0., effective_total=0.;
		for ( int seed = 0; seed < samples; ++seed ) {
			// Gate-only callers need a proof of passing or failing the complete
			// set. Ranking callers still consume every sample and its damage.
			if ( successes_needed && ((stop_on_success && result.successes >= *successes_needed) ||
				result.successes + samples - seed < *successes_needed) ) return result;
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
			if ( damage > 0. && damage >= minimum_damage ) ++result.successes;
			if ( damage >= health ) ++result.kills;
			total += damage;
			effective_total += std::min(damage,double(health));
		}
		result.samples = samples;
		result.chance = float(result.successes) / samples;
		result.expected_damage = float(total / samples);
		result.effective_damage = float(effective_total / samples);
		result.lethal_chance = float(result.kills) / samples;
		if ( !std::isfinite(result.expected_damage) || !std::isfinite(result.effective_damage) ) return {};
		return result;
	}

	struct shot_rank {
		bool passes{}, observed{}, lethal{}, center{}, direct{};
		float chance{}, expected_damage{}, fov{};
		int tick{};
		float lethal_chance{};
		bool extrapolated{};
		[[nodiscard]] bool valid() const {
			return std::isfinite(chance) && chance >= 0.f && chance <= 1.f &&
				std::isfinite(expected_damage) && expected_damage >= 0.f && std::isfinite(fov) && fov >= 0.f &&
				std::isfinite(lethal_chance) && lethal_chance >= 0.f && lethal_chance <= 1.f;
		}
	};
	inline bool better_shot( const shot_rank& a, const shot_rank& b )
	{
		if ( !a.valid() ) return false;
		if ( !b.valid() ) return true;
		// Treat a predicted pose as a fallback behind passing observed records.
		return std::tuple(a.passes, !a.extrapolated, a.lethal, a.lethal_chance, a.expected_damage, a.chance, a.observed, a.direct, a.center, -a.fov, a.tick) >
			std::tuple(b.passes, !b.extrapolated, b.lethal, b.lethal_chance, b.expected_damage, b.chance, b.observed, b.direct, b.center, -b.fov, b.tick);
	}
	// The caller supplies sorted unobstructed upper bounds. Preserve that
	// order as each leading candidate receives its traced score.
	template<class Candidate, class Continue, class Assess, class Update>
	bool refine_sorted_shots( std::vector<Candidate>& choices, bool force, Continue&& keep_going, Assess&& assess, Update&& update )
	{
		while (!choices.empty() && keep_going()) {
			auto& choice=choices.front();
			if (!force && !choice.rank.passes) return false;
			if (choice.evaluation) return true;
			const auto result=assess(choice);
			if (!result) { choices.erase(choices.begin()); continue; }
			choice.evaluation=*result;
			update(choice,*result);
			if (!choice.rank.valid()) { choices.erase(choices.begin()); continue; }
			// Fast reaction: if the leading candidate already passes hitchance and
			// is lethal, fire immediately instead of spending more world traces.
			if (choice.rank.passes && choice.rank.lethal) return true;
			// Only the leader changed. Reinsert it before equal ranks, preserving stable-sort ties.
			const auto destination=std::lower_bound(choices.begin()+1,choices.end(),choice,
				[](const auto& a,const auto& b){ return better_shot(a.rank,b.rank); });
			std::rotate(choices.begin(),choices.begin()+1,destination);
		}
		// If the budget expired while checking a higher-upper-bound candidate,
		// still return the best already-evaluated passing candidate instead of
		// dropping the shot.
		auto best_evaluated = choices.end();
		for ( auto it = choices.begin(); it != choices.end(); ++it ) {
			if ( !it->evaluation || !it->rank.valid() ) continue;
			if ( !force && !it->rank.passes ) continue;
			if ( best_evaluated == choices.end() || better_shot(it->rank, best_evaluated->rank) )
				best_evaluated = it;
		}
		if ( best_evaluated != choices.end() ) {
			if ( best_evaluated != choices.begin() )
				std::rotate(choices.begin(), best_evaluated, best_evaluated + 1);
			return true;
		}
		return false;
	}

	enum class shot_decision {
		idle, no_target, unavailable, inaccurate, stopping, scoping, delaying, deferred, rejected, proposed, committed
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
		case shot_decision::deferred:return "scan deferred";
		case shot_decision::rejected:return "command rejected";
		case shot_decision::proposed:return "shot proposed";
		case shot_decision::committed:return "command accepted";
		}
		return "unknown";
	}
}
