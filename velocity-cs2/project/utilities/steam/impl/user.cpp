
// ================================================================================
// Telegram bot: t.me/imguisource_bot
// Telegram channel (ImGui Source): t.me/ImGui_Source_FIXNEY
// Telegram channel (shit src 🧨): t.me/il2cpp_src
// ================================================================================

#include <pch/pch.hpp>
#include <utilities/memory/memory.hpp>

#include <utilities/steam/steam.hpp>

namespace steam {

	namespace detail {

		inline std::uintptr_t user_interface{ };

	} // namespace detail

	bool user::initialize( )
	{
		detail::user_interface =
			memory::call<std::uintptr_t>( MODULE_EXPORT( "libsteam_api.so:SteamAPI_SteamUser_v023" ) );
		return detail::user_interface != 0;
	}

	std::uint64_t user::get_steam_id( )
	{
		return memory::call<std::uint64_t>( MODULE_EXPORT( "libsteam_api.so:SteamAPI_ISteamUser_GetSteamID" ),
											detail::user_interface );
	}

} // namespace steam
