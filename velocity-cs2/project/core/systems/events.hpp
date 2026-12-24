
// ================================================================================
// Все обновления тут:
// Бот: https://t.me/imguisource_bot
// Канал: https://t.me/ImGui_Source_FIXNEY (ImGui Source)
// Второй: https://t.me/il2cpp_src (shit src 🧨)
// ================================================================================

#pragma once
#include <utilities/memory/memory.hpp>
#include <memory>
#include <string>
#include <vector>

namespace systems {
	struct event_key {
		std::uint32_t token{ }, padding{ };
		const char* name{ };
		[[nodiscard]] static std::optional<event_key> make( const char* name );
	};
	class game_event {
	public:
		game_event( void* event, std::uintptr_t expected_vtable )
			: m_event( reinterpret_cast<std::uintptr_t>( event ) ), m_vtable( expected_vtable )
		{
		}
		[[nodiscard]] bool ready( ) const;
		[[nodiscard]] bool get_bool( const event_key& key, bool fallback = false ) const;
		[[nodiscard]] int get_int( const event_key& key, int fallback = 0 ) const;
		[[nodiscard]] float get_float( const event_key& key, float fallback = 0.f ) const;
		[[nodiscard]] const char* get_string( const event_key& key, const char* fallback = "" ) const;
		[[nodiscard]] std::uintptr_t get_controller( const event_key& key ) const;

	private:
		template <typename T> [[nodiscard]] T function( std::size_t slot, const event_key& key ) const
		{
			return ready( ) && key.name ? reinterpret_cast<T>( memory::safe_read<std::uintptr_t>(
																   m_vtable + slot * sizeof( std::uintptr_t ) )
																   .value_or( 0 ) )
										: nullptr;
		}
		std::uintptr_t m_event{ }, m_vtable{ };
	};
	struct event_listener {
		virtual ~event_listener( ) = default;
		virtual void fire_event( void* event ) = 0;
		virtual int get_debug_id( )
		{
			return 42;
		}
	};
	class events {
	public:
		using handler_fn = void ( * )( void* event );
		[[nodiscard]] bool initialize( std::uintptr_t manager, std::uintptr_t vtable, std::uintptr_t add,
									   std::uintptr_t remove );
		[[nodiscard]] bool register_listener( const char* name, handler_fn handler );
		[[nodiscard]] bool unregister_listener( const char* name );
		[[nodiscard]] bool shutdown( );
		[[nodiscard]] bool ready( ) const;

	private:
		struct entry final : event_listener {
			std::string name;
			handler_fn handler{ };
			void fire_event( void* event ) override
			{
				if ( event && handler )
				{
					handler( event );
				}
			}
		};
		std::uintptr_t m_manager{ }, m_vtable{ }, m_add{ }, m_remove{ };
		std::vector<std::unique_ptr<entry>> m_listeners;
	};
} // namespace systems
namespace velocity::game {
	void update_events( );
	[[nodiscard]] std::uintptr_t current_event_vtable( );
	[[nodiscard]] std::string current_map_name( );
	struct convar_ref;
	[[nodiscard]] bool set_player_name( const convar_ref& variable, const std::string& name );
	void poll_events( );
	[[nodiscard]] bool execute_server_command( const std::string& command );
} // namespace velocity::game
