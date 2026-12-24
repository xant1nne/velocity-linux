
// ================================================================================
// Do not re-upload without credits:
// Bot: @imguisource_bot
// ImGui Source: @ImGui_Source_FIXNEY
// shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/systems/particles.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/debug_log.hpp>
#include <algorithm>
#include <span>
#include <core/systems/view.hpp>
#include <core/hooks/utility.hpp>
#include <utilities/addresses/particle_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <limits>
#include <utilities/memory/memory.hpp>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <dlfcn.h>
namespace systems::particles {
	namespace {
		request_queue pending;
		std::atomic<const runtime_bindings*> discovered{};
	} // namespace
	bool request_queue::push( const request& value )
	{
		const auto finite = []( const math::vector3& v ) {
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z );
		};
		if ( ( value.type != effect::tracer && value.type != effect::sparks && value.type != effect::death ) ||
			 !value.pawn || ( value.type == effect::death && !value.victim ) || !finite( value.start ) ||
			 !finite( value.end ) || !finite( value.color ) || value.color.x < 0 || value.color.x > 255 ||
			 value.color.y < 0 || value.color.y > 255 || value.color.z < 0 || value.color.z > 255 ||
			 !std::isfinite( value.time ) || !std::isfinite( value.duration ) || value.duration <= 0 ||
			 value.duration > 10 )
		{
			return false;
		}
		const auto write = m_write.load( std::memory_order_relaxed );
		if ( write - m_read.load( std::memory_order_acquire ) == m_values.size( ) )
		{
			return false;
		}
		m_values[ write % m_values.size( ) ] = value;
		m_write.store( write + 1, std::memory_order_release );
		return true;
	}
	bool request_queue::pop( request& value )
	{
		const auto read = m_read.load( std::memory_order_relaxed );
		if ( read == m_write.load( std::memory_order_acquire ) )
		{
			return false;
		}
		value = m_values[ read % m_values.size( ) ];
		m_read.store( read + 1, std::memory_order_release );
		return true;
	}
	std::uintptr_t client_base( )
	{
		const auto* b = current_bindings();
		return b ? b->client : 0;
	}
	const runtime_bindings* current_bindings() { return discovered.load( std::memory_order_acquire ); }
	void update( )
	{
		if ( current_bindings() ) return;
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now();
		if ( now < retry ) return;
		retry = now + std::chrono::seconds(1);
		const auto module = memory::find_module( "libclient.so" );
		const auto particle_module = memory::find_module( "libparticles.so" );
		if ( !module || !particle_module ) return;
		const auto table = memory::find_vtable_by_rtti( module->base, "CGameParticleManager" );
		const auto effect = memory::find_vtable_by_rtti( module->base, "CNewParticleEffect" );
		const auto create = memory::resolve_in_module( *module, "55 48 89 e5 41 57 41 56 41 55 49 89 f5 41 54 41 89 d4 53 48 89 cb 48 81 ec" );
		const auto create_sse = memory::resolve_in_module( *module, "48 8b bd 58 ff ff ff 31 c0 4c 89 ad 60 ff ff ff 0f 28 05 ?" );
		const auto control_body = memory::resolve_in_module( *module, "48 8b 11 c7 45 dc 00 00 80 3f 0f 28 0d ? ? ? ? 0f 29 4d e0 48 89 55 d0 8b 51 08 89 55 d8" );
		const auto xform_body = memory::resolve_in_module( *module, "49 89 cd 48 63 8f ? ? ? ? 85 c9 7e 22" );
		const auto bind_body = memory::resolve_in_module( *module, "66 0f d6 45 b0 8b 75 10 f3 0f 11 4d b8" );
		const auto bind_walk = memory::resolve_in_module( *module, "49 8b 40 ? 48 85 c0 74 df 4c 8b 68 50 4d 85 ed" );
		const auto destroy_body = memory::resolve_in_module( *module, "48 8b 18 3b 73 ? 74 18" );
		const auto destroy_free = memory::resolve_in_module( *module, "48 8b 43 ? 48 85 c0 74 20 48 8b 53 08 48 85 d2" );
		const auto rel_loop = memory::resolve_in_module( *module, "8b bf ? ? ? ? 85 ff 7e 23 49 8b 94 24 ? ? ? ? 48 63 cf 4c 8d 04 ca 48 89 d0 48 8b 18 39 73 ? 74" );
		const auto rel_free = memory::resolve_in_module( *module, "48 8b 43 ? 48 85 c0 74 1c 48 8b 53 08 48 85 d2 74 56 48 8b 03 48 89 02 48 85 c0 74 08 48 8b 53 08 48 89 50 08 48 89 df 5b be 58 00 00 00 41 5c 5d e9 ? ? ? ?" );
		const auto slot10 = memory::resolve_in_module( *module, "55 48 89 e5 41 56 41 55 41 89 f5 41 54 49 89 fc 53 48 81 ec 50 01 00 00 f3 0f 6f 02 48 8b 42 60 0f 29 85 90 fe ff ff" );
		if ( !table || !effect || !create || create_sse != create + 0x6b || !control_body || !xform_body || !bind_body || bind_walk != bind_body + 0x60 || !destroy_body || destroy_free != destroy_body + 0x110 || !rel_loop || rel_free != rel_loop + 0xf6 || !slot10 ) return;
		const auto control = control_body - 0xd, transform = xform_body - 0x16, bind = bind_body - 0x18, destroy = destroy_body - 0x30, release = rel_loop - 0x1a;
		const auto code = [&]( std::uintptr_t address, const char* pattern, std::size_t length ) {
			if ( !std::any_of( module->segments.begin(), module->segments.end(), [&](const auto& seg){return seg.executable && address>=seg.begin && address<=seg.end && length<=seg.end-address;} ) ) return false;
			return memory::resolve_in_bytes( std::span( reinterpret_cast<const std::byte*>(address), length ), pattern, address ) == address;
		};
		if ( !code(transform,"55 48 89 e5 41 55 41 54 53 89 d3 31 d2 48 83 ec 18 83 fe ff 74 30",22) ||
			 !code(control,"55 48 89 e5 41 54 53 89 d3 48 83 ec 30",13) ||
			 !code(bind,"55 89 f0 48 89 e5 41 57 41 89 d7 31 d2 41 56 41 55 41 54 53 48 83 ec 38",24) ||
			 !code(destroy,"55 48 89 e5 41 56 41 55 41 54 49 89 fc 53 8b bf ? ? ? ?",20) ||
			 !code(release,"83 fe ff 75 0b c3",6) ||
			 !code(transform+0x53e,"48 8b 05 ? ? ? ? 48 63 88 ? ? ? ?",14) ||
			 memory::safe_read<std::uintptr_t>(table+4*8) != release || memory::safe_read<std::uintptr_t>(table+10*8) != slot10 ) return;
		// Derive the shared manager/entry layout from independent traversal and
		// lifecycle paths. Reject changed instruction forms or conflicting fields.
		const auto count=memory::safe_read<std::uint32_t>(rel_loop+2);
		const auto list=memory::safe_read<std::uint32_t>(rel_loop+14);
		const auto index=memory::safe_read<std::uint8_t>(rel_loop+33);
		const auto object=memory::safe_read<std::uint8_t>(bind_walk+3);
		if (!count || !list || !index || !object || *count<8 || *count>0x10000 ||
			*list<8 || *list>0x10000 || (*list%alignof(std::uintptr_t)) || *list<*count+sizeof(int) ||
			!*index || *index>=0x80 || !*object || *object>=0x80 || (*object%alignof(std::uintptr_t)) ||
			memory::safe_read<std::uint32_t>(xform_body+6)!=count ||
			!code(xform_body+0xe,"48 8b 97 ? ? ? ? 89 f0 48 8d 0c ca 4c 8b 22 41 39 44 24 ?",21) ||
			!code(xform_body+0x42,"49 8b 44 24 ? 48 85 c0",8) ||
			memory::safe_read<std::uint32_t>(xform_body+0x11)!=list ||
			memory::safe_read<std::uint8_t>(xform_body+0x22)!=index ||
			memory::safe_read<std::uint8_t>(xform_body+0x46)!=object ||
			memory::safe_read<std::uint32_t>(destroy+16)!=count ||
			memory::safe_read<std::uint32_t>(transform + 0x53e + 10)!=count ||
			memory::safe_read<std::uint8_t>(destroy_body+5)!=index ||
			memory::safe_read<std::uint8_t>(destroy_free+3)!=object ||
			memory::safe_read<std::uint8_t>(rel_free+3)!=object) return;
		const auto displacement=memory::safe_read<std::int32_t>(transform+0x53e + 3);
		if ( !displacement ) return;
		const auto storage=transform+0x53e + 7+*displacement;
		if ( !std::any_of( module->segments.begin(), module->segments.end(), [&](const auto& seg){return seg.writable && storage>=seg.begin && storage<=seg.end && seg.end-storage>=8;} ) ) return;
		unsigned getters{};
		for ( const auto site : memory::find_patterns(*module,"48 8b 05 ? ? ? ? c3") ) {
			const auto d=memory::safe_read<std::int32_t>(site+3);
			if (d && site+7+*d==storage) ++getters;
		}
		if ( getters != 1 || !hooks::utility::initialize() || !dlopen(module->path.c_str(),RTLD_NOW|RTLD_NOLOAD) ) return;
		const auto* found = new runtime_bindings{ module->base, storage, table, effect, create, control, transform, destroy, bind, release, *count, *list, *index, *object };
		discovered.store( found, std::memory_order_release );
		velocity::debug::log( "particles_runtime_ready" );
	}
	bool submit( const request& value )
	{
		return current_bindings() && pending.push( value );
	}
	void poll( )
	{
		const auto* binding = current_bindings();
		if ( !binding )
		{
			return;
		}
		const auto manager = memory::safe_read<std::uintptr_t>( binding->manager_storage ).value_or( 0 );
		const auto local = velocity::game::latest_local_player( );
		const auto time = local ? local->current_time : std::nullopt;
		request value;
		for ( unsigned i = 0; i < 128 && pending.pop( value ); ++i )
		{
			if ( !manager ||
				 memory::safe_read<std::uintptr_t>( manager ) != binding->manager_vtable ||
				 !local || ( value.type == effect::tracer && !local->alive( ) ) || local->in_cinematic ||
				 local->pawn_handle != value.pawn || !time || value.time > *time || *time - value.time > .5f )
			{
				continue;
			}
			std::uintptr_t victim{ };
			if ( value.type == effect::death )
			{
				const auto entities = velocity::game::runtime_entities( );
				const auto* player = velocity::game::current_player_bindings( );
				const auto entity = entities ? entities->by_handle( value.victim ) : std::nullopt;
				if ( !entity || !player ||
					 memory::safe_read<std::uintptr_t>( entity->object ) != player->pawn_vtable )
				{
					continue;
				}
				victim = entity->object;
			}
			const auto path = value.type == effect::tracer	 ? "particles/embedded/tracer.vpcf"
							  : value.type == effect::sparks ? "particles/embedded/sparks.vpcf"
															 : "particles/embedded/fade.vpcf";
			const auto index = reinterpret_cast<unsigned ( * )( void*, const char*, int, void* )>(
				binding->create )( nullptr, path, 8, nullptr );
			if ( index == 0xffffffffu )
			{
				continue;
			}
			const auto control =
				reinterpret_cast<bool ( * )( std::uintptr_t, unsigned, int, const math::vector3*, float )>(
					binding->control );
			if ( value.type != effect::death )
			{
				( void )control( manager, index, 0, &value.start, 0.f );
			}
			if ( value.type == effect::tracer )
			{
				const math::vector3 lifetime{ value.duration, 0, 0 };
				( void ) control( manager, index, 1, &value.end, 0.f );
				( void ) control( manager, index, 2, &value.color, 0.f );
				( void ) control( manager, index, 3, &lifetime, 0.f );
			}
			else if ( value.type == effect::sparks )
			{
				( void ) control( manager, index, 1, &value.color, 0.f );
			}
			else
			{
				( void ) control( manager, index, 2, &value.color, 0.f );
				const auto bind = reinterpret_cast<bool ( * )( std::uintptr_t, unsigned, int, std::uintptr_t, int,
															   const char*, math::vector3, bool, void* )>(
					binding->bind_entity );
				const auto maximum = std::numeric_limits<float>::max( );
				const math::vector3 default_position{ maximum, maximum, maximum };
				( void ) bind( manager, index, 0, victim, 1, nullptr, default_position, true, nullptr );
				( void ) bind( manager, index, 1, victim, 1, nullptr, default_position, true, nullptr );
			}
			reinterpret_cast<void ( * )( std::uintptr_t, unsigned )>( binding->release_index )(
				manager, index );
		}
	}
} // namespace systems::particles
