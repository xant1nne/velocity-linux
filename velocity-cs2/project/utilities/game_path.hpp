
// ================================================================================
// Telegram:
// - Bot: https://t.me/imguisource_bot
// - ImGui Source: https://t.me/ImGui_Source_FIXNEY
// - shit src 🧨: https://t.me/il2cpp_src
// ================================================================================

#pragma once
#include <pch/platform.hpp>
#include <filesystem>
#include <utilities/memory/memory.hpp>
namespace game_path {
	inline std::optional<std::filesystem::path> csgo_directory( )
	{
		if ( auto client = memory::find_module( "libclient.so" ) )
		{
			return std::filesystem::path( client->path ).parent_path( ).parent_path( ).parent_path( );
		}
		if ( auto root = std::getenv( "VELOCITY_GAME_ROOT" ) )
		{
			return std::filesystem::path( root ) / "csgo";
		}
		if ( auto home = std::getenv( "HOME" ) )
		{
			auto path = std::filesystem::path( home ) /
						".local/share/Steam/steamapps/common/Counter-Strike Global Offensive/game/csgo";
			if ( std::filesystem::is_regular_file( path / "pak01_dir.vpk" ) )
			{
				return path;
			}
		}
		return { };
	}
	inline std::uint64_t ticks( )
	{
		return std::chrono::duration_cast<std::chrono::milliseconds>(
				   std::chrono::steady_clock::now( ).time_since_epoch( ) )
			.count( );
	}
} // namespace game_path
