#include <core/systems/hitboxes.hpp>
#include <core/systems/hitbox_schema.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/combat_bindings.hpp>
#include <utilities/memory/memory.hpp>
#include <cmath>
#include <cstring>
#include <mutex>
#include <algorithm>
#include <atomic>
#include <chrono>
#include <limits>
#include <memory>

namespace velocity::game {
	namespace {
		std::optional<hitbox_schema_layout> runtime_hitbox_layout() {
			static std::mutex guard;
			static std::optional<hitbox_schema_layout> cached;
			static std::atomic<bool> published{false};
			if ( published.load(std::memory_order_acquire) ) return cached;
			static auto retry=std::chrono::steady_clock::time_point{};
			const std::lock_guard lock{guard};
			if (cached) return cached;
			const auto now=std::chrono::steady_clock::now();
			if (now<retry) return {};
			retry=now+std::chrono::seconds(1);
			const auto module=memory::find_module("libanimationsystem.so");
			if (!module) return {};
			const auto type=systems::discover_schema_class(*module,"CHitBox");
			if (type) cached=decode_hitbox_schema(*type);
			if (cached) published.store(true,std::memory_order_release);
			return cached;
		}
	}
	hitbox_set query_hitboxes( std::uintptr_t game_scene_node )
	{
		hitbox_set result{ };
		if ( !game_scene_node || !combat_bindings_ready( ) ) return result;
		const auto layout = runtime_hitbox_layout();
		if (!layout) return result;
		const auto state_offset = combat_offset( { "CSkeletonInstance", "m_modelState" } );
		const auto handle_offset = combat_offset( { "CModelState", "m_hModel" } );
		if ( !state_offset )
		{
			return result;
		}

		const auto model_handle = memory::safe_read<std::uintptr_t>( game_scene_node + state_offset + handle_offset ).value_or( 0 );
		if ( !model_handle )
		{
			return result;
		}

		const auto cmodel = memory::safe_read<std::uintptr_t>( model_handle ).value_or( 0 );
		if ( !cmodel )
		{
			return result;
		}

		// Cache decoded hitbox_set per CModel pointer (a model's hitboxes are immutable
		// for its lifetime) so repeated rage/autowall queries cost 2 reads instead of ~30.
		struct hitbox_cache_entry {
			std::uintptr_t cmodel{ };
			hitbox_set set{ };
		};
		static thread_local auto cache_ptr = std::make_unique<std::array<hitbox_cache_entry, 32>>( );
		auto& cache_slot = ( *cache_ptr )[ ( cmodel >> 6 ) & 31u ];
		if ( cache_slot.cmodel == cmodel && cache_slot.set.count > 0 )
		{
			return cache_slot.set;
		}

		const auto render_mesh_array = memory::safe_read<std::uintptr_t>( cmodel + 0x78 ).value_or( 0 );
		if ( !render_mesh_array )
		{
			return result;
		}

		const auto render_meshes = memory::safe_read<std::uintptr_t>( render_mesh_array ).value_or( 0 );
		if ( !render_meshes )
		{
			return result;
		}

		std::uintptr_t hitbox_set_ptr{ };
		const auto set_count = memory::safe_read<int>( render_meshes + 0x174 ).value_or( 0 );
		if ( set_count > 0 && set_count <= 32 )
		{
			const auto storage_flags = memory::safe_read<std::uint32_t>( render_meshes + 0x164 ).value_or( 0 );
			hitbox_set_ptr = ( storage_flags & 0x7fffffff )
				? memory::safe_read<std::uintptr_t>( render_meshes + 0x168 ).value_or( 0 )
				: render_meshes + 0x168;
		}

		if ( !hitbox_set_ptr )
		{
			hitbox_set_ptr = memory::safe_read<std::uintptr_t>( render_meshes + 0x150 ).value_or( 0 );
		}

		if ( !hitbox_set_ptr )
		{
			return result;
		}

		const auto count = memory::safe_read<int>( hitbox_set_ptr + 0x28 ).value_or( 0 );
		if ( count <= 0 || count > 20 )
		{
			return result;
		}

		const auto array_ptr = memory::safe_read<std::uintptr_t>( hitbox_set_ptr + 0x30 ).value_or( 0 );
		if ( !array_ptr )
		{
			return result;
		}

		const auto remap_count = memory::safe_read<int>( cmodel + 0x220 ).value_or( 0 );
		const auto remap_table = memory::safe_read<std::uintptr_t>( cmodel + 0x228 ).value_or( 0 );
		const auto mesh_a = memory::safe_read<std::uintptr_t>( cmodel + 0x240 ).value_or( 0 );
		const auto mesh_b = memory::safe_read<std::uintptr_t>( cmodel + 0x2f0 ).value_or( 0 );

		if ( remap_count <= 0 || remap_count > 65536 )
		{
			return result;
		}

		const auto ofs_a = mesh_a ? memory::safe_read<std::uint16_t>( mesh_a ).value_or( 0 ) : 0;
		const auto ofs_b = mesh_b ? memory::safe_read<std::uint16_t>( mesh_b ).value_or( 0 ) : 0;

		const auto required = std::max({layout->mins+12u,layout->maxs+12u,layout->radius+4u,
			layout->shape+1u,layout->translation+1u,layout->index+2u});
		const auto bytes = std::size_t(count-1)*layout->stride + required;
		std::array<std::byte,4096> packed;
		const bool packed_ok = bytes <= packed.size() && memory::copy_read(array_ptr,packed.data(),bytes);
		// Pre-fetch remap_table slice in one copy_read when all slots fit in a contiguous window.
		std::array<std::int16_t, 512> remap_buf{};
		std::size_t remap_base = 0, remap_len = 0;
		if ( packed_ok && remap_table && mesh_a && mesh_b )
		{
			std::size_t min_slot = std::numeric_limits<std::size_t>::max( ), max_slot = 0;
			for ( auto i = 0; i < count; ++i )
			{
				std::uint16_t hb_idx{};
				std::memcpy( &hb_idx, packed.data( ) + std::size_t( i ) * layout->stride + layout->index, sizeof( hb_idx ) );
				const auto slot = static_cast<std::size_t>( hb_idx + ofs_a + ofs_b );
				if ( slot < static_cast<std::size_t>( remap_count ) )
				{
					min_slot = std::min( min_slot, slot );
					max_slot = std::max( max_slot, slot );
				}
			}
			if ( min_slot <= max_slot && ( max_slot - min_slot + 1 ) <= remap_buf.size( ) )
			{
				const auto span_count = max_slot - min_slot + 1;
				if ( memory::copy_read( remap_table + 2 * min_slot, remap_buf.data( ), span_count * sizeof( std::int16_t ) ) )
				{
					remap_base = min_slot;
					remap_len = span_count;
				}
			}
		}
		std::array<std::byte,4096> single;
		for ( auto i = 0; i < count; ++i )
		{
			const auto offset = std::size_t(i)*layout->stride;
			const auto base = array_ptr + offset;
			const bool copied = packed_ok || memory::copy_read(base,single.data(),required);
			const auto* raw = packed_ok ? packed.data()+offset : single.data();
			const auto read = [&]<class T>( std::size_t offset ) -> std::optional<T> {
				if (!copied) return memory::safe_read<T>(base+offset);
				T value{}; std::memcpy(&value,raw+offset,sizeof(value)); return value;
			};
			auto bone = -1;

			if ( remap_table && mesh_a && mesh_b )
			{
				const auto hb_idx = read.template operator()<std::uint16_t>( layout->index ).value_or( 0 );
				const auto slot = static_cast<std::size_t>( hb_idx + ofs_a + ofs_b );

				if ( slot < static_cast<std::size_t>( remap_count ) )
				{
					if ( remap_len > 0 && slot >= remap_base && slot < remap_base + remap_len )
						bone = remap_buf[ slot - remap_base ];
					else
						bone = memory::safe_read<std::int16_t>( remap_table + 2 * slot ).value_or( -1 );
				}
			}

			if ( bone < 0 || bone >= 128 )
			{
				continue;
			}

			const auto radius = read.template operator()<float>( layout->radius ).value_or( -1.0f );
			if ( !std::isfinite( radius ) || radius < 0.0f || radius > 100.0f )
			{
				continue;
			}

			const auto mins = read.template operator()<math::vector3>( layout->mins );
			const auto maxs = read.template operator()<math::vector3>( layout->maxs );
			if ( !mins || !maxs || !std::isfinite( mins->x ) || !std::isfinite( mins->y ) || !std::isfinite( mins->z ) ||
				 !std::isfinite( maxs->x ) || !std::isfinite( maxs->y ) || !std::isfinite( maxs->z ) )
			{
				continue;
			}

			auto& hb = result.entries[ result.count ];
			hb.index = i;
			hb.bone = bone;
			hb.mins = *mins;
			hb.maxs = *maxs;
			hb.radius = radius;
			hb.shape_type = read.template operator()<std::uint8_t>( layout->shape ).value_or( 0 );
			hb.translation_only = read.template operator()<std::uint8_t>( layout->translation ).value_or( 0 ) != 0;
			++result.count;
		}
		if ( result.count > 0 )
		{
			cache_slot = { cmodel, result };
		}

		return result;
	}

	int hitgroup_from_hitbox( int hitbox )
	{
		switch ( hitbox )
		{
		case 0: return 1;
		case 1: return 8;
		case 2:
		case 3: return 3;
		case 4:
		case 5:
		case 6: return 2;
		case 7:
		case 9:
		case 11: return 7;
		case 8:
		case 10:
		case 12: return 6;
		case 13:
		case 15:
		case 16: return 5;
		case 14:
		case 17:
		case 18: return 4;
		default: return 0;
		}
	}

	const char* hitgroup_to_name( int hitgroup )
	{
		constexpr const char* k_names[]{ "body", "head", "chest", "stomach", "left arm", "right arm", "left leg", "right leg", "neck" };
		return hitgroup >= 0 && hitgroup < 9 ? k_names[ hitgroup ] : "unknown";
	}
} // namespace velocity::game
