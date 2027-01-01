#pragma once
#include <core/features/esp/primitive_buffer.hpp>
#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace features::world {
	// Main-thread frame poll (called from on_frame_stage_notify right after systems::materials::poll).
	void poll_world_materials( );

	// Lock-free render-thread check (single atomic load when disabled).
	[[nodiscard]] bool world_materials_active( ) noexcept;

	// Lock-free render-thread lookup (returns replacement CMaterial2* or 0).
	[[nodiscard]] std::uintptr_t lookup_world_material( std::uintptr_t original ) noexcept;

	[[nodiscard]] std::span<const char* const> world_material_preset_names( ) noexcept;

	// Stack-allocated RAII swap/restore guard for DrawArray hooks (zero heap
	// allocations for count <= 256, zero work when feature is off).
	class world_material_swap_guard {
	public:
		struct saved_entry {
			std::uintptr_t material{ };
			std::uintptr_t key{ };
		};

		world_material_swap_guard( features::esp::detail::mesh_primitive* primitives, int count ) noexcept
		{
			if ( !world_materials_active( ) || !primitives || count <= 0 || count > ( 1 << 16 ) )
			{
				return;
			}
			primitives_ = primitives;
			count_ = count;
			saved_entry* dst = inline_saved_.data( );
			if ( count > int( inline_saved_.size( ) ) )
			{
				overflow_saved_.resize( static_cast<std::size_t>( count ) );
				dst = overflow_saved_.data( );
			}
			std::uintptr_t last_mat = 0;
			std::uintptr_t last_rep = 0;
			for ( int i = 0; i < count; ++i )
			{
				const auto mat = primitives[ i ].material;
				const auto key = primitives[ i ].material_copy;
				dst[ i ] = { mat, key };
				if ( mat != last_mat )
				{
					last_mat = mat;
					last_rep = mat ? lookup_world_material( mat ) : 0;
				}
				if ( last_rep )
				{
					primitives[ i ].material = last_rep;
					primitives[ i ].material_copy = last_rep;
					swapped_ = true;
				}
			}
			if ( !swapped_ )
			{
				primitives_ = nullptr;
				count_ = 0;
			}
		}

		~world_material_swap_guard( ) noexcept
		{
			if ( !swapped_ || !primitives_ ) return;
			const saved_entry* src = overflow_saved_.empty( ) ? inline_saved_.data( ) : overflow_saved_.data( );
			for ( int i = 0; i < count_; ++i )
			{
				primitives_[ i ].material = src[ i ].material;
				primitives_[ i ].material_copy = src[ i ].key;
			}
		}

		world_material_swap_guard( const world_material_swap_guard& ) = delete;
		world_material_swap_guard& operator=( const world_material_swap_guard& ) = delete;

	private:
		features::esp::detail::mesh_primitive* primitives_{ };
		int count_{ };
		bool swapped_{ };
		std::array<saved_entry, 256> inline_saved_{ };
		std::vector<saved_entry> overflow_saved_{ };
	};
} // namespace features::world
