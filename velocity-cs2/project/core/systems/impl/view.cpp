
// ================================================================================
// Source Distribution:
//   Bot:     https://t.me/imguisource_bot
//   Primary: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
//   Second:  https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/view.hpp>
#include <core/systems/schemas.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/memory/memory.hpp>
#include <cmath>
#include <algorithm>
#include <array>
#include <mutex>
#include <chrono>
#include <utilities/fnv1a.hpp>
#include <utilities/debug_log.hpp>
#include <cstdio>
#include <cstdlib>

namespace velocity::game {
	std::optional<input_angle_binding> current_input_angle_binding( )
	{
		static std::mutex mutex;
		static std::optional<input_angle_binding> cached;
		static auto retry = std::chrono::steady_clock::time_point{};
		std::lock_guard lock(mutex);
		if ( cached ) return cached;
		const auto now=std::chrono::steady_clock::now(); if(now<retry) return {}; retry=now+std::chrono::seconds(1);
		const auto module=memory::find_module("libclient.so"); if(!module) return {};
		cached=discover_input_angles(*module);
		return cached;
	}

	bool set_camera_thirdperson( bool enabled, std::uint32_t pawn_handle, const math::vector3& angles, float distance, bool firstperson_override )
	{
		struct camera_state {
			std::uintptr_t input{ };
			math::vector3 offset{ };
			std::uint32_t pawn{ 0xffffffff };
			int update{ };
			bool active{ }, enabled{ };
		};
		static camera_state saved;
		if ( !enabled && !saved.active )
		{
			return true;
		}
		struct thirdperson_binding { input_angle_binding input; std::uintptr_t changed{}; std::uint32_t service{}, mode{}, offset{}, update{}; };
		static std::optional<thirdperson_binding> binding;
		static auto retry = std::chrono::steady_clock::time_point{};
		if (!binding) {
			const auto now=std::chrono::steady_clock::now(); if(now<retry) return false; retry=now+std::chrono::seconds(1);
			const auto module=memory::find_module("libclient.so"); const auto input_binding=current_input_angle_binding(); const auto* player=current_player_bindings();
			if(!module || !input_binding || !player) return false;
			const auto setup=memory::resolve_in_module(*module,"c6 87 ? ? ? ? 01 c7 87 ? ? ? ? 00 00 f0 41 48 89 87 ? ? ? ? c7 87 ? ? ? ? 00 00 00 00 c3");
			const auto changed=memory::resolve_in_module(*module,"48 8b b7 ? ? ? ? 8b 4e 4c 83 f9 ff");
			const auto service=systems::schemas::try_lookup("C_CSPlayerPawn",fnv1a::runtime_hash("m_pHostageServices"));
			if(!setup || !changed || !service || memory::safe_read<std::uint32_t>(changed+3)!=*service) return false;
			const auto mode=memory::safe_read<std::uint32_t>(setup+2), distance=memory::safe_read<std::uint32_t>(setup+9), offset=memory::safe_read<std::uint32_t>(setup+20), update=memory::safe_read<std::uint32_t>(setup+26);
			if(!mode || !distance || !offset || !update || *mode<8 || *mode>=*offset || *offset%4 || *distance!=*offset+8 || *update<*offset+12 || *update>0x4000) return false;
			std::array<std::byte,55> preceding{};
			if (!memory::copy_read(setup-55,preceding.data(),preceding.size()) ||
				memory::resolve_in_bytes(preceding,"8b 87 ? ? ? ? 48 8d 97 ? ? ? ? 85 c0 74 ? 83 e8 01 48 98 48 69 c0 ? ? ? ? 48 03 87 ? ? ? ? 48 8d 90 ? ? ? ? 80 bf ? ? ? ? 00 75 ? 48 8b 02",setup-55)!=setup-55 ||
				memory::safe_read<std::uint32_t>(setup-55+2)!=input_binding->layout.count || memory::safe_read<std::uint32_t>(setup-55+9)!=input_binding->layout.fallback ||
				memory::safe_read<std::uint32_t>(setup-55+25)!=input_binding->layout.stride || memory::safe_read<std::uint32_t>(setup-55+32)!=input_binding->layout.records ||
				memory::safe_read<std::uint32_t>(setup-55+39)!=input_binding->layout.record_angles || memory::safe_read<std::uint32_t>(setup-55+45)!=*mode) return false;
			unsigned matches{};
			const auto modules=memory::loaded_modules();
			for (std::size_t i=0;i<512;++i) {
				const auto method=memory::safe_read<std::uintptr_t>(player->pawn_vtable+i*sizeof(std::uintptr_t));
				if (!method || !*method) break;
				bool executable=false;
				for (const auto& owner : modules) for (const auto& segment : owner.segments)
					if (segment.executable && *method>=segment.begin && *method<segment.end) executable=true;
				if (!executable) break;
				if (*method==changed) ++matches;
			}
			if(matches!=1) return false;
			binding=thirdperson_binding{*input_binding,changed,*service,*mode,*offset,*update};
		}
		const auto input = memory::safe_read<std::uintptr_t>( binding->input.storage ).value_or( 0 );
		if ( !input || memory::safe_read<std::uintptr_t>( input ) != binding->input.layout.vtable )
		{
			return false;
		}
		if ( saved.active && saved.input != input )
		{
			saved = { };
		}
		const auto current = memory::safe_read<std::uint8_t>( input + binding->mode );
		if ( !current || *current > 1 )
		{
			return false;
		}
		bool changed = false;
		if ( enabled )
		{
			if ( !saved.active )
			{
				const auto offset=memory::safe_read<math::vector3>(input+binding->offset);
				const auto update=memory::safe_read<int>(input+binding->update);
				if (!offset || !update) return false;
				saved={input,*offset,pawn_handle,*update,true,*current!=0};
			}
			const auto mode=std::uint8_t(!firstperson_override);
			changed=*current!=mode || saved.pawn!=pawn_handle;
			if (!std::isfinite(angles.x) || !std::isfinite(angles.y) || !std::isfinite(distance)) return false;
			if (!memory::safe_write(input+binding->offset, math::vector3{angles.x,angles.y,std::clamp(distance,0.f,200.f)}) ||
				!memory::safe_write(input+binding->update,0) ||
				!memory::safe_write(input+binding->mode,mode)) return false;
			saved.pawn=pawn_handle;
		}
		else
		{
			if ( !saved.active )
			{
				return false;
			}
			changed = ( *current != 0 ) != saved.enabled;
			( void )memory::safe_write( input + binding->mode,
										std::uint8_t( saved.enabled ) );
			( void )memory::safe_write( input + binding->offset, saved.offset );
			( void )memory::safe_write( input + binding->update, saved.update );
			pawn_handle = saved.pawn;
			saved = { };
		}
		if ( !changed )
		{
			return true;
		}
		const auto entities = runtime_entities( );
		const auto pawn = entities ? entities->by_handle( pawn_handle ) : std::nullopt;
		const auto* player=current_player_bindings();
		if ( pawn && player && memory::safe_read<std::uintptr_t>( pawn->object ) == player->pawn_vtable &&
			 memory::safe_read<std::uintptr_t>( pawn->object + binding->service ).value_or( 0 ) )
		{
			using changed_fn = void ( * )( std::uintptr_t, bool );
			reinterpret_cast<changed_fn>( binding->changed )( pawn->object, enabled && !firstperson_override );
		}
		return true;
	}
	std::optional<math::vector3> read_eye_position( const entity_record& pawn )
	{
		static std::mutex mutex; static std::optional<eye_position_layout> cached; static auto retry=std::chrono::steady_clock::time_point{};
		if (!pawn.object) return {};
		eye_position_layout fields{};
		{
			std::lock_guard lock{mutex};
			if (!cached) {
				const auto now=std::chrono::steady_clock::now(); if(now<retry) return {}; retry=now+std::chrono::seconds(1);
				const std::array<std::pair<const char*,const char*>,6> names{{
					{"C_BaseEntity","m_pGameSceneNode"},{"CGameSceneNode","m_vecAbsOrigin"},{"C_BaseModelEntity","m_vecViewOffset"},
					{"CNetworkViewOffsetVector","m_vecX"},{"CNetworkViewOffsetVector","m_vecY"},{"CNetworkViewOffsetVector","m_vecZ"}}};
				std::array<std::uint32_t,6> values{};
				for(std::size_t i=0;i<names.size();++i) {
					const auto v=systems::schemas::try_lookup(names[i].first,fnv1a::runtime_hash(names[i].second));
					if(!v) { velocity::debug::log("eye_schema_missing class=%s field=%s",names[i].first,names[i].second); return {}; }
					values[i]=*v;
				}
				cached=eye_position_layout{values[0],values[1],values[2],values[3],values[4],values[5]};
				velocity::debug::log("eye_schema_runtime fields=%zu",values.size());
			}
			fields=*cached;
		}
		return read_eye_position(pawn,fields);
	}
	std::optional<math::vector3> read_eye_position( const entity_record& pawn, const eye_position_layout& fields )
	{
		if (!pawn.object) return {};
		const auto scene=fields.scene, origin=fields.origin, view=fields.view, x=fields.x, y=fields.y, z=fields.z;
		const auto node = memory::safe_read<std::uintptr_t>( pawn.object + scene );
		if ( !node || !*node )
		{
			return { };
		}
		const auto position = memory::safe_read<math::vector3>( *node + origin );
		const auto dx = memory::safe_read<float>( pawn.object + view + x );
		const auto dy = memory::safe_read<float>( pawn.object + view + y );
		const auto dz = memory::safe_read<float>( pawn.object + view + z );
		if ( !position || !dx || !dy || !dz || !std::isfinite( position->x ) || !std::isfinite( position->y ) ||
			 !std::isfinite( position->z ) || !std::isfinite( *dx ) || !std::isfinite( *dy ) || !std::isfinite( *dz ) ||
			 std::abs( *dx ) > 64.f || std::abs( *dy ) > 64.f || *dz < 0.f || *dz > 128.f )
		{
			return { };
		}
		return *position + math::vector3{ *dx, *dy, *dz };
	}
} // namespace velocity::game
