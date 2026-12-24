
// ================================================================================
// >> TG BOT: @imguisource_bot
// >> CHANNEL: @ImGui_Source_FIXNEY (ImGui Source)
// >> BACKUP: @il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/systems/schemas.hpp>
#include <pch/platform.hpp>
#include <core/systems/entities.hpp>
#include <core/systems/player_discovery.hpp>
#include <utilities/fnv1a.hpp>
#include <mutex>
#include <core/systems/convars.hpp>
#include <core/systems/input_angles.hpp>
#include <core/systems/tracing.hpp>
#include <core/features/esp/other/bomb_prediction.hpp>
#include <core/settings.hpp>
#include <utilities/addresses/schema_data.hpp>
#include <utilities/addresses/runtime_data.hpp>
#include <utilities/addresses/visual_data.hpp>
#include <utilities/hooking/vtable.hpp>
#include <utilities/memory/memory.hpp>
#include <SDL3/SDL.h>

namespace velocity::game {
	namespace {

		template <class T> T read( std::uintptr_t object, std::uint32_t offset )
		{
			return object && offset ? memory::safe_read<T>( object + offset ).value_or( T{ } ) : T{ };
		}
		std::atomic<std::uint64_t> bomb_request{ };
		bomb_prediction_cache bomb_predictions;
		std::uint64_t prediction_time( )
		{
			return std::chrono::duration_cast<std::chrono::milliseconds>(
					   std::chrono::steady_clock::now( ).time_since_epoch( ) )
				.count( );
		}
	} // namespace
	const bomb_runtime_binding* current_bomb_binding( )
	{
		static std::atomic<const bomb_runtime_binding*> binding{};
		if ( const auto* result = binding.load( std::memory_order_acquire ) ) return result;
		static std::mutex mutex;
		std::lock_guard lock( mutex );
		if ( const auto* result = binding.load( std::memory_order_acquire ) ) return result;
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now(); if ( now < retry ) return nullptr;
		retry = now + std::chrono::seconds(1);
		const auto module = memory::find_module( "libclient.so" ); if ( !module ) return nullptr;
		const auto table = memory::find_vtable_by_rtti( module->base, "C_PlantedC4" );
		const auto candidate = memory::resolve_in_module( *module, "55 48 89 e5 41 57 41 56 41 55 41 54 53 48 81 ec 58 01 00 00 48 89 ? a8 fe ff ff 48 85 f6 0f 84 92 00 00 00 49 89 f5 48 89 d3 49 89 cc e8 ? ? ? ?" );
		// Both observed variants save an argument to the same stack slot. Reject
		// any other instruction encoding even if the surrounding bytes match.
		const auto store = candidate ? memory::safe_read<std::uint8_t>(candidate + 22) : std::nullopt;
		const auto predict = store && (*store == 0xb5 || *store == 0xbd) ? candidate : 0;
		const auto field = [](const char* name) { return systems::schemas::try_lookup("C_PlantedC4",fnv1a::runtime_hash(name)); };
		const auto blow=field("m_flC4Blow"), length=field("m_flTimerLength"), exploded=field("m_bHasExploded"), defused=field("m_bBombDefused"), defusing=field("m_bBeingDefused"), site=field("m_nBombSite");
		// Timer fields are independent of the optional native damage predictor.
		if (!table || !blow || !length || !exploded || !defused || !defusing || !site) return nullptr;
		const auto* result = new bomb_runtime_binding{table,predict,*blow,*length,*exploded,*defused,*defusing,*site};
		binding.store(result,std::memory_order_release);
		return result;
	}
	void update_bomb_prediction( )
	{

		if ( !SDL_IsMainThread( ) )
		{
			return;
		}
		const auto key = bomb_request.load( std::memory_order_acquire );
		if ( !key )
		{
			return;
		}
		const auto now = prediction_time( );
		static std::uint64_t previous{ }, next{ };
		if ( key == previous && now < next )
		{
			return;
		}
		previous = key;
		next = now + 16;
		const auto* binding = current_bomb_binding( );
		const auto* player = current_player_bindings( );
		const auto entities = runtime_entities( );
		int damage = -1;
		if ( binding && binding->predict && player && entities )
		{
			const auto bomb = entities->by_handle( std::uint32_t( key >> 32 ) ),
					   pawn = entities->by_handle( std::uint32_t( key ) );
			if ( bomb && pawn &&
				 memory::safe_read<std::uintptr_t>( bomb->object ).value_or( 0 ) ==
					 binding->table &&
				 memory::safe_read<std::uintptr_t>( pawn->object ).value_or( 0 ) ==
					 player->pawn_vtable &&
				 memory::safe_read<std::uint8_t>( bomb->object + binding->defused ) == 0 )
			{
				std::uint8_t native_damage{ };
				math::vector3 wave{ };
				using Fn = bool ( * )( std::uintptr_t, std::uintptr_t, std::uint8_t*, math::vector3* );
				if ( reinterpret_cast<Fn>( binding->predict )(
						 bomb->object, pawn->object, &native_damage, &wave ) )
				{
					damage = native_damage;
				}
				const auto current_bomb = entities->by_handle( bomb->handle ),
						   current_pawn = entities->by_handle( pawn->handle );
				if ( !current_bomb || !current_pawn || current_bomb->object != bomb->object ||
					 current_pawn->object != pawn->object )
				{
					damage = -1;
				}
			}
		}
		if ( bomb_request.load( std::memory_order_acquire ) != key )
		{
			return;
		}
		bomb_predictions.publish( key, damage, now );
	}

	void request_bomb_prediction( std::uint64_t key )
	{
		bomb_request.store( key, std::memory_order_release );
	}
	std::optional<int> latest_bomb_prediction( std::uint64_t key )
	{
		return bomb_predictions.get( key, prediction_time( ) );
	}
} // namespace velocity::game
