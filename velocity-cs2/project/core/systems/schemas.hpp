
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <cstdint>
#include <optional>
#include <map>
#include <utilities/memory/memory.hpp>
#include <string_view>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/fnv1a.hpp>
namespace systems {
	struct schema_class {
		std::uint32_t size{};
		std::map<std::uint32_t, std::uint32_t> fields;
	};
	// Read compiled Linux schema descriptors; no vtable call or build-specific RVA.
	[[nodiscard]] std::optional<schema_class> discover_schema_class( const memory::module& module, std::string_view name );
	class schemas {
	public:
		// Legacy build-time snapshot. New runtime bindings use try_lookup and reject missing fields.
		[[nodiscard]] static consteval std::uint32_t lookup( std::string_view class_name, std::string_view field_name )
		{
			const auto hash = fnv1a::hash( field_name.data( ), field_name.size( ) );
			std::size_t first = 0, last = linux_schema_data::fields.size( );
			while ( first < last )
			{
				const auto middle = first + ( last - first ) / 2;
				const auto& field = linux_schema_data::fields[ middle ];
				if ( field.class_name < class_name || ( field.class_name == class_name && field.field_hash < hash ) )
				{
					first = middle + 1;
				}
				else
				{
					last = middle;
				}
			}
			if ( first == linux_schema_data::fields.size( ) )
			{
				return 0;
			}
			const auto& field = linux_schema_data::fields[ first ];
			return field.class_name == class_name && field.field_hash == hash ? field.offset : 0;
		}
		[[nodiscard]] static std::optional<std::uint32_t> try_lookup( const char* class_name,
																	  std::uint32_t field_hash );
		[[nodiscard]] static std::uint32_t lookup( const char* class_name, std::uint32_t field_hash );
	};
} // namespace systems
