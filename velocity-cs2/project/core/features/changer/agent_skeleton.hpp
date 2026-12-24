
// ================================================================================
// Source Distribution:
//   Bot:     https://t.me/imguisource_bot
//   Primary: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
//   Second:  https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <algorithm>
#include <array>
#include <cctype>
#include <string>
#include <unordered_map>
#include <vector>

namespace features::changer::agent_skeleton {
	inline bool compatible( const std::vector<std::string>& names, const std::vector<int>& parents,
		const std::vector<std::string>& reference_names, const std::vector<int>& reference_parents )
	{
		constexpr std::array required{ "root_motion", "pelvis", "spine_0", "spine_1", "spine_2", "spine_3", "neck_0", "head_0",
			"clavicle_l", "arm_upper_l", "arm_lower_l", "hand_l", "clavicle_r", "arm_upper_r", "arm_lower_r", "hand_r",
			"leg_upper_l", "leg_lower_l", "ankle_l", "leg_upper_r", "leg_lower_r", "ankle_r", "wpnpivot", "wpn" };
		const auto index = []( const auto& ns, const auto& ps ) -> std::unordered_map<std::string, int> {
			std::unordered_map<std::string, int> result;
			if ( ns.empty() || ns.size() != ps.size() || ns.size() > 4096 ) return {};
			for ( std::size_t i = 0; i < ns.size(); ++i ) {
				auto name = ns[i];
				std::transform( name.begin(), name.end(), name.begin(), []( unsigned char c ) { return char( std::tolower( c ) ); } );
				if ( name.empty() || ps[i] < -1 || ps[i] >= int( ns.size() ) || !result.emplace( name, int( i ) ).second ) return {};
			}
			return result;
		};
		const auto model = index( names, parents ), reference = index( reference_names, reference_parents );
		if ( model.empty() || reference.empty() ) return false;
		for ( const auto name : required ) {
			const auto candidate = model.find( name ), standard = reference.find( name );
			if ( candidate == model.end() || standard == reference.end() ) return false;
			// Compare the closest required ancestor, allowing extra helper bones.
			const auto ancestor = [&]( const auto& ns, const auto& ps, int i ) -> std::string {
				for ( std::size_t count = 0; count < ns.size() && ( i = ps[i] ) >= 0; ++count ) {
					auto parent = ns[i];
					std::transform( parent.begin(), parent.end(), parent.begin(), []( unsigned char c ) { return char( std::tolower( c ) ); } );
					if ( std::find( required.begin(), required.end(), parent ) != required.end() ) return parent;
				}
				return {};
			};
			if ( ancestor( names, parents, candidate->second ) != ancestor( reference_names, reference_parents, standard->second ) ) return false;
		}
		return true;
	}
}
