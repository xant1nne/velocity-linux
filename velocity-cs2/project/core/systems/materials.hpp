#pragma once
#include <cstdint>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>
namespace systems::materials {
	void request( );
	void poll( );
	void request_skybox( int id );
	[[nodiscard]] std::span<const char* const> skybox_names();
	[[nodiscard]] std::uintptr_t skybox_binding( int id );
	[[nodiscard]] std::uintptr_t find( int id );
	[[nodiscard]] std::uintptr_t find_colored( int id, std::uint32_t color );

	// Custom runtime KV3 materials for Lua API (created safely on game poll thread)
	void request_custom( std::string name, std::string kv3_source );
	[[nodiscard]] std::uintptr_t find_custom( std::string_view name );
	[[nodiscard]] std::vector<std::pair<std::string, std::uintptr_t>> snapshot_all( );
}
