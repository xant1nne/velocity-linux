
// ================================================================================
// Watermark:
// t.me/imguisource_bot
// t.me/ImGui_Source_FIXNEY (ImGui Source)
// t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/math/math.hpp>
#include <array>
#include <atomic>
#include <cstdint>
namespace systems::particles {
	enum class effect {
		tracer,
		sparks,
		death
	};
	struct request {
		effect type{ };
		math::vector3 start{ }, end{ }, color{ };
		float duration{ }, time{ };
		std::uint32_t pawn{ }, victim{ };
	};
	class request_queue {
	public:
		[[nodiscard]] bool push( const request& value );
		[[nodiscard]] bool pop( request& value );

	private:
		std::array<request, 128> m_values;
		std::atomic<std::size_t> m_write{ }, m_read{ };
	};
	struct runtime_bindings {
		std::uintptr_t client{}, manager_storage{}, manager_vtable{}, effect_vtable{};
		std::uintptr_t create{}, control{}, transform{}, destroy{}, bind_entity{}, release_index{};
		std::uint32_t list_count{}, list_data{}, entry_index{}, entry_object{};
	};
	[[nodiscard]] const runtime_bindings* current_bindings( );
	[[nodiscard]] std::uintptr_t client_base( );
	void update( );
	void poll( );
	[[nodiscard]] bool submit( const request& value );
} // namespace systems::particles
