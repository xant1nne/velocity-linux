
// ================================================================================
// Источник: @imguisource_bot | ImGui Source: @ImGui_Source_FIXNEY | shit src 🧨: @il2cpp_src
// ================================================================================

#include <core/features/world/scene.hpp>
#include <core/settings.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/atomic_snapshot.hpp>
#include <utilities/hooking/dispatch.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cstring>

namespace features::world {
	namespace {
		using clock = std::chrono::steady_clock;
		enum class effect { off, wetness, frost };
		struct options {
			effect mode{};
			float density{}, speed{}, coverage{}, grow_time{};
			std::uintptr_t pawn{};
			std::uint32_t handle{};
			bool operator==( const options& ) const = default;
		};
		struct layout {
			std::uint32_t rain{}, frost{};
		};
		using simulate_fn = bool ( * )( std::uintptr_t );
		atomic_snapshot<options> requested;
		std::atomic<simulate_fn> original{};
		std::atomic<layout> binding;

		struct surface_state {
			velocity::game::entity_record entity{};
			effect mode{};
			clock::time_point started{};
			std::array<float, 4> original{}, applied{};
		};

		bool simulate( std::uintptr_t pawn )
		{
			const auto next = original.load( std::memory_order_acquire );
			const auto native = binding.load( std::memory_order_relaxed );
			// Keep the original values on the thread which updates the pawn's
			// environment state. Present only publishes options.
			thread_local surface_state previous;
			const auto want = requested.read();
			const bool apply = want && want->pawn == pawn && want->mode != effect::off &&
							   ( want->mode != effect::frost || native.frost );
			const bool restore = previous.entity.object == pawn;
			if ( !apply && !restore ) return next( pawn );

			const auto entities = velocity::game::runtime_entities();
			const auto live = [&]( std::uint32_t handle ) {
				const auto entity = entities ? entities->by_handle( handle ) : std::nullopt;
				return entity && entity->object == pawn ? entity : std::nullopt;
			};
			if ( restore )
			{
				const auto entity = live( previous.entity.handle );
				if ( entity && entity->identity == previous.entity.identity )
				{
					const bool wetness = previous.mode == effect::wetness;
					const auto address = pawn + ( wetness ? native.rain : native.frost );
					const unsigned count = wetness ? 3 : 4;
					for ( unsigned i = 0; i < count; ++i )
					{
						const auto lane = address + i * sizeof( float );
						if ( memory::read<float>( lane ) == previous.applied[i] )
							memory::write( lane, previous.original[i] );
					}
				}
			}

			const bool result = next( pawn );
			const auto entity = apply && result ? live( want->handle ) : std::nullopt;
			if ( !entity )
			{
				if ( restore ) previous = {};
				return result;
			}

			const auto now = clock::now();
			if ( previous.entity.handle != entity->handle || previous.entity.identity != entity->identity ||
				 previous.mode != want->mode )
				previous.started = now;
			previous.entity = *entity;
			previous.mode = want->mode;
			const float elapsed = std::chrono::duration<float>( now - previous.started ).count();
			const bool wetness = want->mode == effect::wetness;
			const auto address = pawn + ( wetness ? native.rain : native.frost );
			const auto bytes = ( wetness ? 3 : 4 ) * sizeof( float );
			std::memcpy( previous.original.data(), reinterpret_cast<const void*>( address ), bytes );
			if ( wetness )
			{
				previous.applied = { 1.f, want->density, elapsed * want->speed, 0.f };
			}
			else
			{
				const float progress = want->grow_time > 0.f ? std::min( elapsed / want->grow_time, 1.f ) : 1.f;
				const float frost = want->coverage * progress;
				// The first two lanes hold current and peak coverage. The
				// third is the melted frost contribution, which starts at zero.
				previous.applied = { frost, frost, 0.f, previous.original[3] };
			}
			std::memcpy( reinterpret_cast<void*>( address ), previous.applied.data(), bytes );
			return result;
		}

		bool attach( )
		{
			static auto* hook = new hooking::dispatch;
			if ( hook->active() ) return true;
			static clock::time_point retry;
			const auto now = clock::now();
			if ( now < retry ) return false;
			retry = now + std::chrono::seconds( 1 );

			const auto client = memory::find_module( "libclient.so" );
			if ( !client ) return false;
			const auto pawn = systems::discover_schema_class( *client, "C_CSPlayerPawn" );
			const auto weapon_services = systems::schemas::try_lookup( "C_BasePlayerPawn", fnv1a::runtime_hash( "m_pWeaponServices" ) );
			const auto table = memory::find_vtable_by_rtti( client->base, "C_CSPlayerPawn" );
			if ( !pawn || !weapon_services || !table ) return false;

			// Read the private state offsets from the native shader inputs.
			// The key immediates are Source 2 shader parameter IDs.
			const auto rain = memory::resolve_in_module( *client,
				"4d 8b be ? ? ? ? 4d 85 ff 0f 84 ? ? ? ? 66 41 0f 6f 0f b8 3c 1b 4c 37 f3 41 0f 10 9c 24 ? ? ? ?" );
			const auto wetness = memory::resolve_in_module( *client,
				"4d 8b be ? ? ? ? 4d 85 ff 0f 84 ? ? ? ? 66 41 0f 6f 0f b8 12 28 59 0f f3 41 0f 10 9c 24 ? ? ? ?" );
			const auto timer = memory::resolve_in_module( *client,
				"4d 8b be ? ? ? ? 4d 85 ff 0f 84 ? ? ? ? 66 41 0f 6f 0f b8 93 e3 be 2d f3 41 0f 10 9c 24 ? ? ? ?" );
			if ( !rain || wetness <= rain || timer <= wetness || timer - rain > 0x800 ) return false;
			const auto block = memory::safe_read<std::uint32_t>( rain + 3 );
			const auto exposure = memory::safe_read<std::uint32_t>( rain + 32 ).value_or( 0 );
			if ( !block || memory::safe_read<std::uint32_t>( wetness + 3 ) != block ||
				 memory::safe_read<std::uint32_t>( timer + 3 ) != block ||
				 pawn->size < sizeof( math::vector3 ) || !exposure || exposure % alignof( float ) ||
				 exposure > pawn->size - sizeof( math::vector3 ) ||
				 memory::safe_read<std::uint32_t>( wetness + 32 ) != exposure + sizeof( float ) ||
				 memory::safe_read<std::uint32_t>( timer + 32 ) != exposure + 2 * sizeof( float ) )
				return false;

			// Pre-Frost clients have the same wetness state and a shorter simulation method.
			struct prologue { const char* bytes; unsigned services; };
			constexpr prologue signatures[]{
				{ "55 48 89 e5 41 55 41 54 53 48 89 fb 48 83 ec ? e8 ? ? ? ? 48 8b bb ? ? ? ? e8 ? ? ? ? 48 8d bb ? ? ? ? e8 ? ? ? ?", 24 },
				{ "55 48 89 e5 53 48 89 fb 48 83 ec ? e8 ? ? ? ? 48 8b bb ? ? ? ? e8 ? ? ? ? 48 8d bb ? ? ? ? e8 ? ? ? ?", 20 },
			};
			std::uintptr_t slot{}, method{};
			unsigned index = 0;
			for ( ; index < 1024; ++index )
			{
				const auto address = table + index * sizeof( std::uintptr_t );
				const auto entry = memory::safe_read<std::uintptr_t>( address ).value_or( 0 );
				const auto segment = std::ranges::find_if( client->segments, [&]( const auto& candidate ) {
					return candidate.executable && entry >= candidate.begin && entry < candidate.end;
				} );
				if ( segment == client->segments.end() ) break;
				std::array<std::byte, 256> code;
				if ( code.size() > segment->end - entry || !memory::copy_read( entry, code.data(), code.size() ) )
					continue;
				for ( const auto& signature : signatures )
				{
					if ( memory::resolve_in_bytes( std::span( code ).first( 48 ), signature.bytes, entry ) != entry ||
						 memory::safe_read<std::uint32_t>( entry + signature.services ) != weapon_services )
						continue;
					const auto store = memory::resolve_in_bytes( code, "f3 0f 11 83 ? ? ? ?", entry );
					if ( !store || memory::safe_read<std::uint32_t>( store + 4 ) != exposure + sizeof( float ) )
						continue;
					if ( slot ) return false;
					slot = address;
					method = entry;
				}
			}
			if ( !slot || index == 1024 ) return false;

			const auto frost = memory::find_patterns( *client,
				"4d 8b be ? ? ? ? 4d 85 ff 0f 84 ? ? ? ? 66 41 0f 6f 0f b8 ac 5b f6 c7 41 0f 10 9c 24 ? ? ? ?" );
			std::uint32_t ice{};
			if ( frost.size() == 1 && frost.front() > timer && frost.front() - timer <= 0x800 &&
				 memory::safe_read<std::uint32_t>( frost.front() + 3 ) == block )
			{
				std::array<std::byte, 256> code;
				if ( memory::copy_read( method, code.data(), code.size() ) )
				{
					const auto load = memory::resolve_in_bytes( code, "4c 8d ab ? ? ? ? 48 39 ca 0f 85 ? ? ? ?", method );
					const auto field = memory::safe_read<std::uint32_t>( frost.front() + 31 ).value_or( 0 );
					if ( load && memory::safe_read<std::uint32_t>( load + 3 ) == field &&
						 pawn->size >= sizeof( math::vector4 ) && field >= exposure + sizeof( math::vector3 ) &&
						 field % alignof( float ) == 0 && field <= pawn->size - sizeof( math::vector4 ) )
						ice = field;
				}
			}
			binding.store( { exposure, ice }, std::memory_order_relaxed );
			original.store( reinterpret_cast<simulate_fn>( method ), std::memory_order_release );
			return hook->install_readonly( *client, slot - client->base, method, reinterpret_cast<std::uintptr_t>( &simulate ) );
		}
	}

	void update_surface_settings( )
	{
		const auto& cfg = settings::g_world.m_weather;
		const bool auto_rain_puddles = cfg.enabled.value && static_cast<int>( cfg.type.value ) == 1;
		options wanted;
		if ( ( cfg.surface_effects.value && cfg.surface_mode.value == decltype( cfg.surface_mode.value )::wetness ) ||
			 ( !cfg.surface_effects.value && auto_rain_puddles ) )
		{
			wanted.mode = effect::wetness;
			wanted.density = std::isfinite( cfg.wetness_density.value ) ? std::clamp( cfg.wetness_density.value, 0.f, 5.f ) : 3.2f;
			wanted.speed = std::isfinite( cfg.wetness_speed.value ) ? std::clamp( cfg.wetness_speed.value, 0.f, 3.f ) : 1.5f;
			if ( !cfg.surface_effects.value && auto_rain_puddles )
			{
				wanted.density = std::max( wanted.density, 3.2f );
				wanted.speed = std::max( wanted.speed, 1.5f );
			}
		}
		else if ( cfg.surface_effects.value && cfg.surface_mode.value == decltype( cfg.surface_mode.value )::frost &&
				  std::isfinite( cfg.frost_coverage.value ) && std::isfinite( cfg.frost_grow_time.value ) )
		{
			wanted.mode = effect::frost;
			wanted.coverage = std::clamp( cfg.frost_coverage.value, 0.f, 1.f );
			wanted.grow_time = std::clamp( cfg.frost_grow_time.value, 0.f, 15.f );
		}

		if ( wanted.mode != effect::off && attach() )
		{
			const auto local = velocity::game::latest_local_player();
			const auto entities = local && local->alive() ? velocity::game::runtime_entities() : std::nullopt;
			const auto pawn = entities ? entities->by_handle( local->pawn_handle ) : std::nullopt;
			if ( pawn )
			{
				wanted.pawn = pawn->object;
				wanted.handle = pawn->handle;
			}
		}
		static options last;
		if ( wanted == last ) return;
		requested.publish( wanted );
		last = wanted;
	}
}
