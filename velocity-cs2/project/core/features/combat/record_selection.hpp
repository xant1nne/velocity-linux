
// ================================================================================
// TG: @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#pragma once
#include <array>
#include <algorithm>
#include <cmath>
#include <optional>
#include <utility>
#include <vector>

namespace features::combat {
	// Native bullet validation currently operates only on the live collision pose.
	inline bool record_passes_penetration_gate( bool penetrated, bool current_pose )
	{
		return !penetrated || current_pose;
	}
	// Reuse geometry only for results that the destination record can fire.
	// Copy by index so vector growth cannot invalidate a source reference.
	template<class Hit, class Record>
	void append_reused_record_hits( std::vector<Hit>& hits, std::size_t begin, std::size_t count, Record* record )
	{
		if ( !record || begin > hits.size( ) || count > hits.size( ) - begin ) return;
		for ( std::size_t i = 0; i < count; ++i )
		{
			auto hit = hits[ begin + i ];
			if ( !record_passes_penetration_gate( hit.penetrated, record->current_pose ) ) continue;
			hit.record = record;
			hits.push_back( std::move( hit ) );
		}
	}
	inline bool direct_record_satisfies_hitchance( bool penetrated, std::optional<float> chance, float required )
	{
		return !penetrated && chance && std::isfinite( *chance ) && std::isfinite( required ) && *chance >= required;
	}
	inline bool scan_more_hitchance_points( int evaluated, int fast_limit, bool found_viable )
	{
		return evaluated < fast_limit || !found_viable;
	}

	template<class Probe>
	bool wall_samples_pass( int percent, Probe&& probe )
	{
		constexpr int samples = 16;
		int needed = ( std::clamp( percent, 0, 100 ) * samples + 99 ) / 100;
		for ( int i = 0; needed > 0 && i < samples; ++i )
		{
			if ( probe( 8 + i * 16 ) ) --needed;
			if ( needed > samples - i - 1 ) return false;
		}

		return needed == 0;
	}

	// Records are newest first; an extrapolated pose may precede observations.
	template<std::size_t N>
	int select_record_indices( int count, bool first_extrapolated, std::array<int, N>& indices )
	{
		if (count <= 0 || N == 0) return 0;
		int used = 0;
		const int first = first_extrapolated ? 1 : 0;
		const auto append = [&]( int index ) {
			if ( index < 0 || index >= count || used >= int(N) ) return;
			for ( int i=0; i<used; ++i ) if ( indices[i] == index ) return;
			indices[used++] = index;
		};
		append(first);
		// Prefer an observed direct hit; prediction is an estimate and should
		// only be scanned when the current pose did not provide one.
		if (first) append(0);
		const int last = count-1;
		if (last > first) {
			// Include freshest consecutive ticks for jiggle/quick-peekers + oldest backtrack + midpoints
			append(first + 1);
			append(last);
			const int span=last-first;
			append(first+span/2);
			append(first + 2);
			append(first+span/4);
			append(first+3*span/4);
		}
		return used;
	}
}
