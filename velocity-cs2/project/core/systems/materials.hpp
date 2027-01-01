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

	// Direct main-thread helpers for runtime world material remapping (call only from game main thread).
	[[nodiscard]] bool precache_texture( const char* path );
	[[nodiscard]] std::uintptr_t create_runtime_material( const char* name, const char* kv3_source );
	[[nodiscard]] std::uintptr_t material_vtable( );
}
