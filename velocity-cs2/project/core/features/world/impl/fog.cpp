
// ================================================================================
// ==================================================
//  Bot:     t.me/imguisource_bot
//  Channel: t.me/ImGui_Source_FIXNEY (ImGui Source)
//  Channel: t.me/il2cpp_src (shit src 🧨)
// ==================================================
// ================================================================================

#include <core/features/world/scene.hpp>
#include <core/settings.hpp>
#include <utilities/atomic_snapshot.hpp>
#include <utilities/hooking/relative_call.hpp>
#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>

namespace features::world {
	namespace {
		constexpr std::uint32_t fog_enabled = 0x6e0fad7e;
		constexpr std::uint32_t fog_range = 0x4b01ff63;
		constexpr std::uint32_t fog_curve = 0x0aa49c2a;
		constexpr std::uint32_t fog_color = 0xfbf6448d;

		struct fog_options {
			bool active{};
			bool disable{};
			float start{}, distance{}, density{}, falloff{};
			math::vector4 color{};
		};
		using read_bool = bool ( * )( std::uintptr_t, std::uint32_t );
		using read_vector = math::vector4 ( * )( std::uintptr_t, std::uint32_t, math::vector4 );
		atomic_snapshot<fog_options> configured_fog;
		std::atomic<read_bool> native_enabled{};
		std::atomic<read_vector> native_vector{};
		thread_local fog_options view_fog;

		bool enabled( std::uintptr_t parameters, std::uint32_t hash )
		{
			view_fog = configured_fog.read().value_or( fog_options{} );
			if ( hash == fog_enabled )
			{
				if ( view_fog.disable ) return false;
				if ( view_fog.active ) return true;
			}
			return native_enabled.load( std::memory_order_acquire )( parameters, hash );
		}

		math::vector4 vector( std::uintptr_t parameters, std::uint32_t hash, math::vector4 fallback )
		{
			if ( view_fog.disable && hash == fog_curve )
			{
				return { 0.f, 1.f, 0.f, 0.f };
			}
			if ( view_fog.active )
			{
				switch ( hash )
				{
				case fog_range: return { view_fog.start, view_fog.distance, 0.f, 0.f };
				case fog_curve: return { view_fog.density, view_fog.falloff, 0.f, 0.f };
				case fog_color: return view_fog.color;
				}
			}
			return native_vector.load( std::memory_order_acquire )( parameters, hash, fallback );
		}

		std::uintptr_t branch_target( const memory::module& client, std::uintptr_t operand )
		{
			const auto displacement = memory::safe_read<std::int32_t>( operand );
			if ( !displacement ) return 0;
			const auto target = operand + sizeof( *displacement ) + *displacement;
			return std::ranges::any_of( client.segments, [target]( const auto& segment ) {
				return segment.executable && target >= segment.begin && target < segment.end;
			} ) ? target : 0;
		}

		bool attach_fog()
		{
			const auto client = memory::find_module( "libclient.so" );
			if ( !client ) return false;
			const auto lookup_bool = memory::resolve_in_module( *client,
				"66 0f 6e d6 48 89 f9 66 0f 70 c2 00 66 0f 6f c8 66 0f 76 09 0f 50 c1 85 c0" );
			const auto lookup_vector = memory::resolve_in_module( *client,
				"48 89 fa 66 0f 6e d6 66 48 0f 7e cf 66 49 0f 7e c0 66 0f 70 c2 00 66 0f 6f c8 66 0f 76 0a 0f 50 c1 85 c0" );
			const auto gate = memory::resolve_in_module( *client,
				"48 8b bd ? ? ? ? be 7e ad 0f 6e e8 ? ? ? ? 84 c0 0f 85 ? ? ? ? 48 8b 8d ? ? ? ? 48 8b 01 48 89 cf" );
			const auto range = memory::resolve_in_module( *client,
				"4c 89 e7 be 63 ff 01 4b 66 0f ef c0 66 0f ef c9 48 89 85 ? ? ? ? e8 ? ? ? ? be 2a 9c a4 0a" );
			const auto curve = memory::resolve_in_module( *client,
				"e8 ? ? ? ? be 8d 44 f6 fb 4c 89 e7 66 48 0f 7e c0 f3 0f 11 8d ? ? ? ?" );
			const auto color = memory::resolve_in_module( *client,
				"41 89 c5 e8 ? ? ? ? f3 0f 10 a5 ? ? ? ? 66 41 0f 6e f7 66 48 0f 7e c0" );
			if ( !lookup_bool || !lookup_vector || !gate || !range || !curve || !color ) return false;
			const auto gradient = branch_target( *client, gate + 21 );
			if ( !gradient || range < gradient || color < curve || curve < range || color - gradient > 0x180 )
				return false;
			const std::array calls{ gate + 12, range + 23, curve, color + 3 };
			const std::array targets{ lookup_bool, lookup_vector, lookup_vector, lookup_vector };
			static auto* hooks = new std::array<hooking::relative_call, calls.size()>;
			for ( std::size_t i = 0; i < calls.size(); ++i )
			{
				if ( memory::safe_read<std::uint8_t>( calls[i] ) != 0xe8 ||
					 branch_target( *client, calls[i] + 1 ) != targets[i] ) return false;
			}
			native_enabled.store( reinterpret_cast<read_bool>( lookup_bool ), std::memory_order_release );
			native_vector.store( reinterpret_cast<read_vector>( lookup_vector ), std::memory_order_release );
			for ( std::size_t i = 0; i < hooks->size(); ++i )
			{
				const auto replacement = i == 0 ? reinterpret_cast<std::uintptr_t>( &enabled )
												: reinterpret_cast<std::uintptr_t>( &vector );
				auto& hook = (*hooks)[i];
				if ( !hook.bound() && !hook.bind( *client, calls[i] - client->base, targets[i], replacement ) )
					return false;
			}
			// Enable the consumer's branch only after all three parameter reads are installed.
			for ( auto i : { 1u, 2u, 3u, 0u } )
			{
				if ( (*hooks)[i].set_enabled( true ) ) continue;
				for ( auto& hook : *hooks ) (void)hook.restore();
				return false;
			}
			return true;
		}
	}

	void update_fog()
	{
		const auto& cfg = settings::g_world.m_weather;
		const auto& color = cfg.fog_color.value;
		const bool disable = settings::g_misc.m_removals.remove_fog.value;
		const bool active = !disable && cfg.fog_enabled.value && std::isfinite( cfg.fog_draw_distance.value ) &&
			std::isfinite( cfg.fog_density.value ) && std::isfinite( cfg.fog_anisotropy.value );
		fog_options options;
		if ( disable )
		{
			options.disable = true;
		}
		else if ( active )
		{
			const float dist = std::clamp( cfg.fog_draw_distance.value, 500.f, 20000.f );
			const float start = std::clamp( cfg.fog_start.value, 0.f, dist * 0.9f );
			options = { true, false, start, dist,
				std::clamp( cfg.fog_density.value, 0.f, 1.f ),
				0.5f + 8.f * std::clamp( cfg.fog_anisotropy.value, 0.f, 1.f ),
				{ color.r / 255.f, color.g / 255.f, color.b / 255.f, 0.f } };
		}
		configured_fog.publish( options );
		static bool attached{};
		static auto retry = std::chrono::steady_clock::time_point{};
		const auto now = std::chrono::steady_clock::now();
		if ( ( active || disable ) && !attached && now >= retry )
		{
			retry = now + std::chrono::seconds( 1 );
			attached = attach_fog();
		}
	}
}
