
// ================================================================================
// Bot: @imguisource_bot | TG: @ImGui_Source_FIXNEY & @il2cpp_src
// ================================================================================

#pragma once
#include <string_view>
namespace logging {
	namespace console {
		[[nodiscard]] bool print_game_raw( std::string_view text, bool miss = false );
	} // namespace console
	struct state_api {
		void ( *push )( bool, bool ){ };
		void ( *pop )( bool ){ };
		int ( *index )( bool ){ };
	};
	class game_logs {
	public:
		explicit game_logs( state_api functions ) : m_functions( functions ) {}
		[[nodiscard]] bool apply( bool disabled );
		[[nodiscard]] bool active( ) const
		{
			return m_owner >= 0;
		}

	private:
		state_api m_functions;
		int m_owner{ -1 };
	};
	void update_game_logs( bool disabled );
} // namespace logging
