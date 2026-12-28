#include <core/systems/tracing.hpp>
#include <core/systems/tracing_protocol.hpp>
#include <core/systems/trace_discovery.hpp>
#include <core/systems/native_bullet_discovery.hpp>
#include <core/systems/native_bullet_segments.hpp>
#include <utilities/memory/memory.hpp>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>

namespace velocity::game {
	namespace {
		std::atomic<bool> ready{};
		trace_bindings bindings;
		std::optional<native_bullet_bindings> bullet_bindings;
		constexpr std::array<std::uint64_t, 2> guard{ 0x61d72c4ba98503ef, 0xc5b7018eda4f9263 };
		bool finite( const math::vector3& v )
		{
			return std::isfinite( v.x ) && std::isfinite( v.y ) && std::isfinite( v.z ) && std::abs( v.x ) <= 1048576 &&
				   std::abs( v.y ) <= 1048576 && std::abs( v.z ) <= 1048576;
		}
		struct alignas( 16 ) filter_frame {
			std::array<std::uint64_t, 2> before{ guard };
			alignas( 16 ) std::array<std::byte, 0x50> filter{ };
			std::array<std::uint64_t, 2> after{ guard };
		};
		struct alignas( 16 ) result_frame {
			std::array<std::uint64_t, 2> before{ guard };
			trace_result_wire result{ };
			std::array<std::uint64_t, 2> after{ guard };
		};

		std::optional<trace_backend> current_backend( )
		{
			if ( !ready.load( std::memory_order_acquire ) ) return {};
			const auto manager = memory::safe_read<std::uintptr_t>( bindings.manager_storage ).value_or( 0 );
			if ( !manager || !memory::safe_read<std::uintptr_t>( manager ).value_or( 0 ) ) return {};
			return trace_backend{ manager, bindings.filter_vtable, reinterpret_cast<trace_backend::filter_fn>( bindings.filter_constructor ), reinterpret_cast<trace_backend::shape_fn>( bindings.shape ) };
		}
	} // namespace
	std::optional<trace_backend> acquire_trace_backend( ) { return current_backend( ); }
	namespace {
		std::optional<trace_result> execute_filtered( const trace_backend& backend, const trace_ray_wire& ray,
			const math::vector3& start, const math::vector3& end, const void* filter )
		{
			if ( !backend.manager || !backend.filter_vtable || !backend.make_filter || !backend.query || !filter || !finite(start) ||
				 !finite(end) || !finite(ray.mins) || !finite(ray.maxs) || (ray.type != 0 && ray.type != 2) ||
				 ray.mins.x > ray.maxs.x || ray.mins.y > ray.maxs.y || ray.mins.z > ray.maxs.z ) return {};
			result_frame output;
			const bool hit = backend.query( backend.manager, &ray, &start, &end, filter, &output.result );
			const auto& result = output.result;
			if ( output.before != guard || output.after != guard || !std::isfinite(result.fraction) ||
				 result.fraction < 0 || result.fraction > 1 || result.all_solid > 1 || result.position_flag > 1 ||
				 !finite(result.start) || !finite(result.end) || !finite(result.normal) ||
				 (result.start-start).length_sqr() > .0001f || result.normal.length_sqr() > 100.f ||
				 hit != (result.fraction < 1.f || result.all_solid != 0) ) return {};
			const auto expected = start + (end-start)*result.fraction;
			const auto tolerance = std::max(.01f,(end-start).length()*.0001f);
			if ((result.end-expected).length_sqr() > tolerance*tolerance) return {};
			return trace_result{result.hit_entity,result.end,result.normal,result.fraction,hit,result.all_solid != 0,result.surface,result.position_flag != 0};
		}
	}

	std::optional<trace_result> execute_trace( const trace_backend& backend, const trace_ray_wire& ray,
											   const math::vector3& start, const math::vector3& end,
											   std::uintptr_t skip, std::uint64_t mask, std::uint8_t layer )
	{
		if ( !backend.manager || !backend.filter_vtable || !backend.make_filter || !backend.query || !finite( start ) ||
			 !finite( end ) || !finite( ray.mins ) || !finite( ray.maxs ) || ( ray.type != 0 && ray.type != 2 ) ||
			 ray.mins.x > ray.maxs.x || ray.mins.y > ray.maxs.y || ray.mins.z > ray.maxs.z )
		{
			return { };
		}
		filter_frame filter;
		backend.make_filter( filter.filter.data( ), skip, mask, layer );
		std::uintptr_t table{ };
		std::memcpy( &table, filter.filter.data( ), sizeof( table ) );
		if ( table != backend.filter_vtable || filter.before != guard || filter.after != guard )
		{
			return { };
		}
		const auto result = execute_filtered( backend, ray, start, end, filter.filter.data() );
		return filter.before == guard && filter.after == guard ? result : std::nullopt;
	}
	bool prepare_trace_line_batch( trace_line_batch& batch, const trace_backend& backend, std::uintptr_t skip, std::uint64_t mask, std::uint8_t layer )
	{
		if (!backend.manager || !backend.filter_vtable || !backend.make_filter || !backend.query) return {};
		batch.backend=backend; batch.before=guard; batch.after=guard; batch.skip=skip; batch.mask=mask; batch.layer=layer;
		backend.make_filter(batch.filter.data(),skip,mask,layer);
		std::uintptr_t table{}; std::memcpy(&table,batch.filter.data(),sizeof(table));
		if (table != backend.filter_vtable || batch.before != guard || batch.after != guard) return {};
		batch.initial=batch.filter; batch.reusable=true; return true;
	}
	std::optional<trace_result> execute_trace_line_batch( trace_line_batch& batch, const math::vector3& start, const math::vector3& end )
	{
		if (!batch.reusable) return execute_trace(batch.backend,{},start,end,batch.skip,batch.mask,batch.layer);
		if (batch.before != guard || batch.after != guard || batch.filter != batch.initial) { batch.reusable=false; return {}; }
		const auto result=execute_filtered(batch.backend,{},start,end,batch.filter.data());
		if (batch.before != guard || batch.after != guard) { batch.reusable=false; return {}; }
		if (batch.filter != batch.initial) batch.reusable=false;
		return result;
	}

	void update_tracing( )
	{
		if ( ready.load( std::memory_order_acquire ) ) return;
		static auto retry = std::chrono::steady_clock::time_point{};
		static std::uintptr_t rejected_base{};
		static std::string rejected_build;
		const auto now = std::chrono::steady_clock::now( );
		if ( now < retry ) return;
		retry = now + std::chrono::seconds( 1 );
		const auto module = memory::find_module( "libclient.so" );
		if ( !module || ( module->base == rejected_base && module->build_id == rejected_build ) ) return;
		auto* held = dlopen( module->path.c_str( ), RTLD_NOW | RTLD_NOLOAD );
		if ( !held ) return;
		const auto retained = memory::find_module( module->path );
		if ( !retained || retained->base != module->base || retained->build_id != module->build_id ) { dlclose( held ); return; }
		std::optional<trace_bindings> discovered;
		try { discovered = discover_trace_bindings( *retained ); }
		catch ( ... ) { dlclose( held ); throw; }
		if ( !discovered )
		{
			rejected_base = retained->base;
			rejected_build = retained->build_id;
			dlclose( held );
			return;
		}
		bindings = *discovered;
		const auto bullet_candidates = discover_native_bullet_candidates( *retained );
		bullet_bindings = bullet_candidates;
		
		// Keep the successful module reference for the lifetime of these callbacks.
		ready.store( true, std::memory_order_release );
		std::fprintf( stderr, "[velocity] native tracing bound through runtime code/RTTI/ABI discovery in %.2f ms\n", std::chrono::duration<double, std::milli>( std::chrono::steady_clock::now( ) - now ).count( ) );
	}
	bool tracing_bound( )
	{
		return ready.load( std::memory_order_acquire );
	}
	std::optional<native_bullet_context> prepare_native_bullet_context( )
	{
		if ( !ready.load( std::memory_order_acquire ) || !bullet_bindings ) return {};
		const auto backend = current_backend();
		struct allocator_cache { std::uintptr_t symbol{}, allocator{}, free_fn{}; };
		static thread_local allocator_cache cached;
		if ( !cached.symbol ) cached.symbol = memory::get_module_export("libtier0.so:g_pMemAlloc");
		const auto allocator = cached.symbol ? memory::safe_read<std::uintptr_t>(cached.symbol).value_or(0) : 0;
		const auto table = allocator ? memory::safe_read<std::uintptr_t>(allocator).value_or(0) : 0;
		const auto free_fn = table ? memory::safe_read<std::uintptr_t>(table+0x20).value_or(0) : 0;
		if ( !backend || !allocator || !free_fn ) return {};
		if ( allocator != cached.allocator || free_fn != cached.free_fn ) {
			const auto tier0 = memory::find_module("libtier0.so");
			if ( !tier0 || !std::any_of(tier0->segments.begin(),tier0->segments.end(),[&](const auto& s){return s.executable && free_fn>=s.begin && free_fn<s.end;}) ) return {};
			cached.allocator=allocator; cached.free_fn=free_fn;
		}
		return native_bullet_context{ *backend, allocator, free_fn };
	}

	std::optional<native_bullet_observation> observe_native_bullet( int command, const math::vector3& start, const math::vector3& end, std::uintptr_t shooter, std::uint32_t target_handle, int shooter_team, float damage, float penetration, float range_modifier, float range, const native_bullet_context* context )
	{
		using namespace native_bullet_protocol;
		if ( !ready.load(std::memory_order_acquire) || !bullet_bindings || !shooter || !finite(start) || !finite(end) ||
			 !std::isfinite(damage) || damage <= 0 || !std::isfinite(penetration) || penetration <= 0 ||
			 !std::isfinite(range_modifier) || range_modifier <= 0 || range_modifier > 1 || !std::isfinite(range) || range <= 0 || range > 32768 ) return {};
		const auto direction = end-start;
		const auto distance = direction.length();
		if ( !std::isfinite(distance) || distance < 1.f || distance >= range ) return {};
		const auto resolved = context ? std::optional{ *context } : prepare_native_bullet_context( );
		if ( !resolved || !resolved->allocator || !resolved->free_fn || resolved->backend.filter_vtable != bindings.filter_vtable ||
			reinterpret_cast<std::uintptr_t>( resolved->backend.make_filter ) != bindings.filter_constructor ) return {};
		const auto& backend = resolved->backend;
		const auto allocator = resolved->allocator, free_fn = resolved->free_fn;
		filter_frame filter;
		backend.make_filter(filter.filter.data(),shooter,0x1c300b,3);
		std::uintptr_t filter_table{};
		std::memcpy(&filter_table,filter.filter.data(),sizeof(filter_table));
		if ( filter_table != backend.filter_vtable || filter.before != guard || filter.after != guard ) return {};
		struct guarded_trace { std::array<std::uint64_t,2> before{guard}; trace_data trace{}; std::array<std::uint64_t,2> after{guard}; } storage;
		auto& trace=storage.trace;
		initialize_inline(trace);
		struct cleanup {
			trace_data& trace; std::uintptr_t allocator, free_fn;
			~cleanup() { release_owned(trace,[&](void* p){ reinterpret_cast<void(*)(std::uintptr_t,void*)>(free_fn)(allocator,p); }); }
		} owner{trace,allocator,free_fn};
		const auto delta = direction * ( range / distance );
		using create_fn=math::vector3(*)(trace_data*,const math::vector3*,const math::vector3*,void*,int);
		(void)reinterpret_cast<create_fn>(bullet_bindings->create)(&trace,&start,&delta,filter.filter.data(),4);
		if ( storage.before != guard || storage.after != guard || filter.before != guard || filter.after != guard ||
			 trace.count < 0 || trace.count > 4096 || trace.capacity < trace.count || trace.capacity > 65536 ||
			 trace.modulation_count < 0 || trace.modulation_count > 4096 || trace.modulation_capacity < trace.modulation_count || trace.modulation_capacity > 65536 ||
			 (trace.count && !trace.elements) || (trace.modulation_count && !trace.entries) ) return {};
		const auto element_count = static_cast<std::size_t>( trace.count );
		const auto entry_count = static_cast<std::size_t>( trace.modulation_count );
		const bool own_elements = trace.elements == trace.inline_elements.data( );
		const bool own_entries = trace.entries == trace.inline_entries.data( );
		if ( ( own_elements && element_count > trace.inline_elements.size( ) ) || ( own_entries && entry_count > trace.inline_entries.size( ) ) ) return {};


		bullet_data bullet{};
		bullet.damage=damage; bullet.penetration=penetration; bullet.range_modifier=range_modifier;
		const auto trace_length = trace.delta.length( );
		bullet.tail_length = trace_length;
		bullet.penetration_count = 5;
		if ( !std::isfinite(bullet.tail_length) || bullet.tail_length < 1.f ) return {};
		const auto target_fraction=std::min(1.f,(distance+8.f)/bullet.tail_length);

		if ( distance > bullet.tail_length + 8.f )
		{

			return native_bullet_observation{int(segment_status::no_hit)};
		}

		const contact_layout contacts{ bullet_bindings->contact_handle, bullet_bindings->contact_kind, bullet_bindings->contact_hitbox };
		const bool reject_absent = command < 0 && context;
		if ( reject_absent && own_elements && own_entries &&
			target_absent(std::span(trace.inline_elements.data(),element_count),
				std::span(trace.inline_entries.data(),entry_count),target_handle,contacts) )
			return native_bullet_observation{int(segment_status::no_hit)};

		std::array<trace_element, 128> element_snapshot;
		std::array<modulation, 8> entry_snapshot;
		std::vector<trace_element> extra_elements;
		std::vector<modulation> extra_entries;
		if ( element_count > element_snapshot.size( ) ) extra_elements.resize( element_count );
		if ( entry_count > entry_snapshot.size( ) ) extra_entries.resize( entry_count );
		const std::span elements{ extra_elements.empty( ) ? element_snapshot.data( ) : extra_elements.data( ), element_count };
		const std::span entries{ extra_entries.empty( ) ? entry_snapshot.data( ) : extra_entries.data( ), entry_count };
		if ( element_count )
		{
			if ( own_elements ) std::copy_n( trace.inline_elements.begin( ), element_count, elements.begin( ) );
			else if ( !memory::copy_read( reinterpret_cast<std::uintptr_t>( trace.elements ), elements.data( ), elements.size_bytes( ) ) ) return {};
		}
		if ( entry_count )
		{
			if ( own_entries ) std::copy_n( trace.inline_entries.begin( ), entry_count, entries.begin( ) );
			else if ( !memory::copy_read( reinterpret_cast<std::uintptr_t>( trace.entries ), entries.data( ), entries.size_bytes( ) ) ) return {};
		}
		using process_fn=bool(*)(trace_data*,bullet_data*,modulation*,int,void*);
		const auto process=[&](trace_data& data,bullet_data& value,modulation& entry)->std::optional<bool> {
			const auto stopped = reinterpret_cast<process_fn>(bullet_bindings->process)(&data,&value,&entry,shooter_team,nullptr);

			return stopped;
		};
		const auto hitbox=[](std::uintptr_t pointer)->std::optional<hitbox_info> {
			const auto group=memory::safe_read<int>(pointer+0x38);
			if (!group) return {};
			return hitbox_info{*group,-1};
		};
		if ( reject_absent && (!own_elements || !own_entries) && target_absent(elements,entries,target_handle,contacts) )
			return native_bullet_observation{ int( segment_status::no_hit ) };

		const auto result = evaluate_segments( trace, elements, entries, bullet, target_handle, target_fraction, process, hitbox, contacts );

		return native_bullet_observation{int(result.status),result.hitgroup,result.hitbox,result.damage,result.penetrated};
	}
	std::optional<trace_result> trace_player_bbox( const math::vector3& start, const math::vector3& end,
												   const math::vector3& mins, const math::vector3& maxs,
												   std::uintptr_t pawn )
	{
		const auto backend = current_backend( );
		if ( !backend || !pawn ||
			 memory::safe_read<std::uintptr_t>( pawn ) != bindings.pawn_vtable ||
			 !finite( start ) || !finite( end ) || !finite( mins ) || !finite( maxs ) || mins.x > maxs.x ||
			 mins.y > maxs.y || mins.z > maxs.z )
		{
			return { };
		}
		filter_frame filter;
		const auto mask =
			reinterpret_cast<std::uint64_t ( * )( std::uintptr_t )>( bindings.player_mask )( pawn );
		backend->make_filter( filter.filter.data( ), pawn, mask, 11 );
		std::uintptr_t table{ };
		std::memcpy( &table, filter.filter.data( ), sizeof( table ) );
		if ( table != backend->filter_vtable || filter.before != guard || filter.after != guard )
		{
			return { };
		}
		table = bindings.player_filter_vtable;
		std::memcpy( filter.filter.data( ), &table, sizeof( table ) );
		const std::uint64_t exclude = 0, interacts_as = 0x40000;
		std::memcpy( filter.filter.data( ) + bindings.player_exclude, &exclude, sizeof( exclude ) );
		std::memcpy( filter.filter.data( ) + bindings.player_interacts_as, &interacts_as, sizeof( interacts_as ) );
		std::uint16_t flags{ };
		std::memcpy( &flags, filter.filter.data( ) + bindings.player_flags, sizeof( flags ) );
		flags = ( flags & 0xfd ) | 0x102;
		std::memcpy( filter.filter.data( ) + bindings.player_flags, &flags, sizeof( flags ) );
		const std::array<math::vector3, 2> bbox{ mins, maxs };
		result_frame output;
		using query_fn =
			void ( * )( const math::vector3*, const math::vector3*, const void*, void*, trace_result_wire* );
		reinterpret_cast<query_fn>( bindings.player_bbox )( &start, &end, bbox.data( ), filter.filter.data( ), &output.result );
		const auto& result = output.result;
		if ( output.before != guard || output.after != guard || filter.before != guard || filter.after != guard ||
			 !std::isfinite( result.fraction ) || result.fraction < 0 || result.fraction > 1 || result.all_solid > 1 ||
			 result.position_flag > 1 || !finite( result.start ) || !finite( result.end ) || !finite( result.normal ) ||
			 result.normal.length_sqr( ) > 100.f )
		{
			return { };
		}
		return trace_result{ result.hit_entity,
							 result.end,
							 result.normal,
							 result.fraction,
							 result.fraction < 1 || result.all_solid != 0,
							 result.all_solid != 0, result.surface, result.position_flag != 0 };
	}
	std::optional<trace_result> trace_line( const math::vector3& start, const math::vector3& end, std::uintptr_t skip,
											std::uint64_t mask, std::uint8_t layer )
	{
		const auto backend = current_backend( );
		return backend ? execute_trace( *backend, { }, start, end, skip, mask, layer ) : std::nullopt;
	}
	std::optional<trace_result> trace_hull( const math::vector3& start, const math::vector3& end,
											const math::vector3& mins, const math::vector3& maxs, std::uintptr_t skip,
											std::uint64_t mask, std::uint8_t layer )
	{
		const auto backend = current_backend( );
		trace_ray_wire ray;
		ray.mins = mins;
		ray.maxs = maxs;
		ray.type = 2;
		return backend ? execute_trace( *backend, ray, start, end, skip, mask, layer ) : std::nullopt;
	}
} // namespace velocity::game
