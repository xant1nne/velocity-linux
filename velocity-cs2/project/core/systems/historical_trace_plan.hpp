#pragma once
#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <iterator>
#include <optional>
#include <span>
#include <utility>
#include <vector>

namespace velocity::game {
	// Semantic events, not the game's private 0x38-byte wire structure.
	// A Linux decoder must establish fraction/exit/resource fields before
	// constructing these. Windows offsets are deliberately absent here.
	struct historical_trace_event {
		float fraction{};
		std::uint32_t entity_handle{0xffffffffu};
		bool player{}, exit{};
		// Adapter-owned resource identity. Never fabricated or dereferenced here.
		std::uintptr_t resource{};
	};
	struct historical_trace_impact {
		float fraction{};
		std::uint32_t target_handle{0xffffffffu};
		std::uintptr_t resource{};
		int record_tick{}, hitbox{-1}, hitgroup{};
	};
	struct historical_trace_plan {
		static constexpr auto removed=std::numeric_limits<std::size_t>::max();
		std::vector<historical_trace_event> events;
		// Existing modulation indices are invalid after insertion/removal.
		// This map is diagnostic provenance, NOT a substitute for rebuilding.
		std::vector<std::size_t> source_to_event;
		std::size_t impact_event{};
		historical_trace_impact impact;
	};
	enum class historical_plan_error {
		none, invalid_impact, invalid_events, capacity, ambiguous_boundary
	};
	struct historical_plan_result {
		std::optional<historical_trace_plan> plan;
		historical_plan_error error{historical_plan_error::invalid_impact};
	};

	// Port of the insertion/order part of dump 0x38590. That function adds
	// two synthetic contacts at the SAME hit fraction, then invokes native
	// 0x142ac0. It does not describe penetration through a solid player hull.
	// Removing the target's live contacts is the copied-geometry Linux
	// adaptation: the dump also has native mutable record application.
	// This planner is intentionally not connected to firing until the Linux
	// decoder, resource lifetime, serializer and rebuild ABI are established.
	[[nodiscard]] inline historical_plan_result plan_historical_trace(
		std::span<const historical_trace_event> live,const historical_trace_impact& impact,
		std::size_t capacity=4096)
	{
		if (!std::isfinite(impact.fraction) || impact.fraction<=0.f || impact.fraction>=1.f ||
			!impact.target_handle || impact.target_handle==0xffffffffu || !impact.resource || impact.record_tick<=0 ||
			impact.hitbox<0 || impact.hitbox>=20 || impact.hitgroup<1 || impact.hitgroup>8)
			return {{},historical_plan_error::invalid_impact};
		if (capacity<2 || capacity>4096 || live.size()>4096)
			return {{},historical_plan_error::capacity};
		float previous=-1.f;
		std::size_t retained=0;
		for (const auto& event:live) {
			if (!std::isfinite(event.fraction) || event.fraction<0.f || event.fraction>1.f || event.fraction<previous)
				return {{},historical_plan_error::invalid_events};
			previous=event.fraction;
			if (!(event.player && event.entity_handle==impact.target_handle)) {
				// A coplanar world or other-player event has no demonstrated
				// Linux tie policy yet. Keep it unavailable instead of preferring
				// an artificial historical hit on an ambiguous boundary.
				if (std::abs(event.fraction-impact.fraction)<=std::numeric_limits<float>::epsilon())
					return {{},historical_plan_error::ambiguous_boundary};
				++retained;
			}
		}
		if (retained>capacity-2) return {{},historical_plan_error::capacity};
		historical_trace_plan plan;
		plan.impact=impact;
		plan.events.reserve(retained+2);
		plan.source_to_event.assign(live.size(),historical_trace_plan::removed);
		for (std::size_t i=0;i<live.size();++i) {
			const auto& event=live[i];
			if (event.player && event.entity_handle==impact.target_handle) continue;
			plan.events.push_back(event);
		}
		const auto before=std::lower_bound(plan.events.begin(),plan.events.end(),impact.fraction,
			[](const auto& event,float fraction){return event.fraction<fraction;});
		plan.impact_event=std::size_t(before-plan.events.begin());
		const historical_trace_event entry{impact.fraction,impact.target_handle,true,false,impact.resource};
		const historical_trace_event exit{impact.fraction,impact.target_handle,true,true,impact.resource};
		const historical_trace_event pair[]{entry,exit};
		plan.events.insert(before,std::begin(pair),std::end(pair));
		std::size_t retained_index=0;
		for (std::size_t i=0;i<live.size();++i) {
			if (live[i].player && live[i].entity_handle==impact.target_handle) continue;
			plan.source_to_event[i]=retained_index+(retained_index>=plan.impact_event ? 2 : 0);
			++retained_index;
		}
		return {std::move(plan),historical_plan_error::none};
	}
}
