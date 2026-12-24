
// ================================================================================
// Bot: @imguisource_bot
// Channel #1: @ImGui_Source_FIXNEY | ImGui Source
// Channel #2: @il2cpp_src | shit src 🧨
// ================================================================================

#pragma once
#include <core/systems/native_bullet_protocol.hpp>
#include <cmath>

namespace velocity::game::native_bullet_protocol {
	enum class segment_status { hit, no_hit, invalid };
	struct segment_result {
		segment_status status{ segment_status::invalid };
		float damage{};
		int hitgroup{}, hitbox{-1};
		bool penetrated{};
		const char* reason{"invalid_input"};
		int entry_index{-1};
	};
	struct hitbox_info { int hitgroup{}, hitbox{-1}; };

	[[nodiscard]] inline bool target_absent( std::span<const trace_element> elements, std::span<const modulation> entries, std::uint32_t target, contact_layout layout )
	{
		for ( const auto& entry : entries )
		{
			const auto contact = decode_contact( elements, entry.surface_end, layout );
			if ( !contact || contact->entity_handle == target ) return false;
		}
		return true;
	}

	// The callbacks encapsulate the engine call and the platform-specific
	// hitbox lookup. This interpreter performs no raw pointer dereference.
	template <class Process, class ReadHitbox>
	[[nodiscard]] segment_result evaluate_segments( trace_data& trace, std::span<const trace_element> elements,
		std::span<modulation> entries, bullet_data& bullet, std::uint32_t target_handle,
		float max_fraction, Process&& process, ReadHitbox&& read_hitbox, contact_layout layout = {} )
	{
		if ( target_handle == 0xffffffffu || !std::isfinite(max_fraction) || max_fraction < 0.f || max_fraction > 1.f ||
			 trace.count < 0 || trace.modulation_count < 0 || std::size_t(trace.count) != elements.size() ||
			 std::size_t(trace.modulation_count) != entries.size() || !std::isfinite(bullet.damage) || bullet.damage < 0.f ) return {};
		bool penetrated = false;
		int index = 0;
		for ( auto& entry : entries )
		{
			if ( !std::isfinite(entry.start_fraction) || !std::isfinite(entry.end_fraction) ||
				 entry.start_fraction < 0.f || entry.end_fraction < entry.start_fraction || entry.end_fraction > 1.f ) return {segment_status::invalid,0,0,-1,false,"invalid_fraction",index};
			if ( entry.end_fraction > max_fraction ) return {segment_status::no_hit,0,0,-1,false,"past_target",index};
			const auto surface = decode_contact(elements, entry.surface_end, layout);
			if ( !surface ) return {segment_status::invalid,0,0,-1,false,"surface_index",index};
			const auto stopped = process(trace, bullet, entry);
			if ( !stopped || !std::isfinite(bullet.damage) ) return {segment_status::invalid,0,0,-1,false,"process_or_damage",index};
			if ( *stopped || bullet.stopped || bullet.penetration_count <= 0 || bullet.damage < 1.f ) return {segment_status::no_hit,0,0,-1,false,"bullet_stopped",index};
			if ( surface->entity_handle == target_handle )
			{
				if ( surface->kind != 1 || !surface->hitbox_data ) return {segment_status::invalid,0,0,-1,false,"missing_hitbox",index};
				const auto hitbox = read_hitbox(surface->hitbox_data);
				if ( !hitbox || hitbox->hitgroup < 1 || hitbox->hitgroup > 8 ) return {segment_status::invalid,0,0,-1,false,"invalid_hitbox",index};
				return {segment_status::hit, bullet.damage, hitbox->hitgroup, hitbox->hitbox, penetrated,"hit",index};
			}
			penetrated |= (entry.flags & 1u) != 0;
			++index;
		}
		return {segment_status::no_hit,0,0,-1,false,"no_target",index};
	}
}
