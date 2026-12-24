
// ================================================================================
// Source code from @imguisource_bot
// Primary: t.me/ImGui_Source_FIXNEY (ImGui Source)
// Secondary: t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <vector>
namespace memory {
	struct segment {
		std::uintptr_t begin{ }, end{ };
		bool readable{ }, writable{ }, executable{ };
	};
	struct module {
		std::string path, name;
		std::uintptr_t base{ };
		std::vector<segment> segments;
		std::string build_id;
	};
	[[nodiscard]] std::vector<module> loaded_modules( );
	[[nodiscard]] std::optional<module> find_module( std::string_view name );
	[[nodiscard]] std::uintptr_t get_module_base( std::string_view name );
	[[nodiscard]] std::uintptr_t get_module_size( std::uintptr_t base );
	[[nodiscard]] std::uintptr_t get_module_export( std::string_view qualified_name );
	[[nodiscard]] std::uintptr_t get_module_export_with_base( std::uintptr_t base, std::string_view name );
	[[nodiscard]] std::uintptr_t get_module_interface( std::string_view qualified_name );
	[[nodiscard]] std::uintptr_t resolve_pattern( std::string_view qualified_pattern );
	[[nodiscard]] std::vector<std::uintptr_t> find_patterns( const module& owner, std::string_view pattern );
	[[nodiscard]] std::uintptr_t resolve_in_module( const module& owner, std::string_view pattern );
	[[nodiscard]] std::uintptr_t resolve_in_bytes( std::span<const std::byte> bytes, std::string_view pattern,
												   std::uintptr_t virtual_base );
	[[nodiscard]] std::uintptr_t find_vtable_by_rtti( std::uintptr_t base, std::string_view class_name );
	[[nodiscard]] std::uintptr_t find_global_instance_by_vtable( std::uintptr_t base, std::uintptr_t vtable );
	[[nodiscard]] std::uintptr_t find_instance_by_rtti( std::uintptr_t base, std::string_view class_name );
	[[nodiscard]] std::uintptr_t get_vfunc( std::uintptr_t object, std::size_t index );
	[[nodiscard]] std::string read_string( std::uintptr_t address, std::size_t max_length = 256 );
	[[nodiscard]] bool copy_read( std::uintptr_t address, void* destination, std::size_t size ) noexcept;
	[[nodiscard]] bool copy_write( std::uintptr_t address, const void* source, std::size_t size ) noexcept;
	template <class T>
		requires std::is_trivially_copyable_v<T>
	[[nodiscard]] std::optional<T> safe_read( std::uintptr_t address ) noexcept
	{
		T value{ };
		if ( !copy_read( address, &value, sizeof( T ) ) )
		{
			return { };
		}
		return value;
	}
	template <class T>
		requires std::is_trivially_copyable_v<T>
	[[nodiscard]] bool safe_write( std::uintptr_t address, const T& value ) noexcept
	{
		return copy_write( address, &value, sizeof( T ) );
	}
	template <class T> [[nodiscard]] T read( std::uintptr_t address )
	{
		return *reinterpret_cast<const T*>( address );
	}
	template <class T> void write( std::uintptr_t address, const T& value )
	{
		*reinterpret_cast<T*>( address ) = value;
	}
	template <class T, class... Args> T call( std::uintptr_t address, Args... args )
	{
		if ( !address )
		{
			if constexpr ( !std::is_void_v<T> )
			{
				return T{ };
			}
			else
			{
				return;
			}
		}

		return reinterpret_cast<T ( * )( Args... )>( address )( args... );
	}
	template <class T, class... Args> T call_vfunc( std::uintptr_t object, std::size_t index, Args... args )
	{
		return call<T>( get_vfunc( object, index ), object, args... );
	}
} // namespace memory
