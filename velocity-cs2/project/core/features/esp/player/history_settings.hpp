#pragma once

#include <core/settings.hpp>

namespace features::esp::player {
	inline bool backtrack_skeleton_enabled( unsigned team )
	{
		if ( team >= settings::g_esp.m_player.m_overlay.size( ) ) return false;
		const auto& overlay = settings::g_esp.m_player.m_overlay[ team ];
		return overlay.enabled.value && overlay.m_skeleton.enabled.value &&
			overlay.m_skeleton.type == settings::esp::player::overlay::skeleton::mode::backtrack;
	}
	inline bool wants_backtrack_history( )
	{
		return settings::g_esp.m_player.m_chams.backtrack.enabled.value ||
			backtrack_skeleton_enabled( 0 ) || backtrack_skeleton_enabled( 1 );
	}
}
