
// ================================================================================
// Get latest sources from @imguisource_bot
// Join ImGui Source: t.me/ImGui_Source_FIXNEY
// Join shit src 🧨: t.me/il2cpp_src
// ================================================================================

#pragma once
#include <array>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <utilities/math/math.hpp>

// Layout under investigation for the native Source 2 bullet trace. Merely
// defining these structures does not bind or call any game function: offsets,
// allocation ownership, hitgroup conversion and the SysV ABI must all be
// validated before a runtime integration can use them.
namespace velocity::game::native_bullet_protocol {
	struct trace_element { std::array<std::byte, 0x38> bytes{}; };
	struct modulation {
		float start_fraction{}, end_fraction{}, damage{};
		int remaining{};
		std::uint16_t surface_start{}, surface_end{};
		std::uint8_t flags{};
		std::array<std::byte, 3> padding{};
	};
	struct alignas(16) trace_data {
		std::int32_t count{};
		float max_distance{};
		trace_element* elements{};
		std::int32_t capacity{};
		std::uint32_t allocation_flags{};
		std::array<trace_element, 128> inline_elements{};
		std::uint8_t state{};
		std::array<std::byte, 7> padding0{};
		std::int32_t modulation_count{};
		std::array<std::byte, 4> padding1{};
		modulation* entries{};
		std::int32_t modulation_capacity{};
		std::uint32_t modulation_allocation_flags{};
		std::array<modulation, 8> inline_entries{};
		math::vector3 start{}, delta{};
		float fraction{};
		std::uint8_t trace_state{};
		std::array<std::byte, 0x4b> padding2{};
	};
	struct bullet_data {
		float damage{}, penetration{}, range_modifier{}, tail_length{};
		std::int32_t penetration_count{};
		bool stopped{};
		std::array<std::byte, 3> padding{};
	};
	static_assert( sizeof(trace_element) == 0x38 && sizeof(modulation) == 0x18 );
	static_assert( offsetof(trace_data, inline_elements) == 0x18 );
	static_assert( offsetof(trace_data, modulation_count) == 0x1c20 );
	static_assert( offsetof(trace_data, entries) == 0x1c28 );
	static_assert( offsetof(trace_data, start) == 0x1cf8 );
	static_assert( offsetof(trace_data, delta) == 0x1d04 );
	static_assert( offsetof(trace_data, fraction) == 0x1d10 && sizeof(trace_data) == 0x1d60 );
	static_assert( offsetof(bullet_data, penetration_count) == 0x10 && sizeof(bullet_data) == 0x18 );

	inline void initialize_inline( trace_data& trace )
	{
		trace = {};
		trace.max_distance = 52.f;
		trace.elements = trace.inline_elements.data();
		trace.capacity = int(trace.inline_elements.size());
		trace.allocation_flags = 0x80000000u;
		trace.entries = trace.inline_entries.data();
		trace.modulation_capacity = int(trace.inline_entries.size());
		trace.modulation_allocation_flags = 0x80000000u;
		trace.fraction = 1.f;
	}

	// The game keeps inline storage external to its allocator. It frees a
	// replacement only when its allocation flags indicate owned memory.
	template <class Release>
	void release_owned( trace_data& trace, Release&& release )
	{
		if ( trace.entries && trace.entries != trace.inline_entries.data() && trace.modulation_allocation_flags <= 0x3fffffffu )
			release(static_cast<void*>(trace.entries));
		if ( trace.elements && trace.elements != trace.inline_elements.data() && trace.allocation_flags <= 0x3fffffffu )
			release(static_cast<void*>(trace.elements));
		trace.entries=nullptr;
		trace.elements=nullptr;
	}

	struct contact {
		std::uint32_t entity_handle{};
		std::uintptr_t hitbox_data{};
		std::uint8_t kind{};
	};
	struct contact_layout { std::uint8_t handle{0x2c}, kind{0x33}, hitbox{0x10}; };

	// Decode only fields confirmed in the Linux client's own handling of trace
	// elements. The hitbox pointer is meaningful only for kind 1; its layout
	// and lifetime remain to be verified independently before dereferencing.
	[[nodiscard]] inline std::optional<contact> decode_contact( std::span<const trace_element> elements,
		std::uint16_t encoded_index, contact_layout layout = {} )
	{
		const auto index = std::size_t(encoded_index & 0x7fffu);
		if ( index >= elements.size() || layout.handle > 0x34 || layout.kind >= 0x38 || layout.hitbox > 0x30 ||
			(layout.handle < layout.hitbox + 8 && layout.handle + 4 > layout.hitbox) || (layout.kind >= layout.hitbox && layout.kind < layout.hitbox + 8) ||
			(layout.kind >= layout.handle && layout.kind < layout.handle + 4) ) return {};
		const auto& bytes = elements[index].bytes;
		contact result{};
		std::memcpy(&result.entity_handle, bytes.data()+layout.handle, sizeof(result.entity_handle));
		result.kind = std::to_integer<std::uint8_t>(bytes[layout.kind]);
		if ( result.kind == 1 ) std::memcpy(&result.hitbox_data, bytes.data()+layout.hitbox, sizeof(result.hitbox_data));
		return result;
	}
}
