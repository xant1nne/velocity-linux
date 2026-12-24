
// ================================================================================
// Find more on @imguisource_bot | @ImGui_Source_FIXNEY | @il2cpp_src
// ================================================================================

#pragma once
#include <string>

namespace features::changer::custom_agent {
	enum class validation { pending, valid, invalid };
	validation check( const std::string& path, const std::string& reference );
}
