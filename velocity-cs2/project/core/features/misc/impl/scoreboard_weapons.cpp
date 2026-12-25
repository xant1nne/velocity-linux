
// ================================================================================
// [Telegram] Bot: @imguisource_bot | Channel: @ImGui_Source_FIXNEY (ImGui Source) | Second: @il2cpp_src (shit src 🧨)
// ================================================================================

#include <core/features/misc/scoreboard_weapons.hpp>
#include <utilities/debug_log.hpp>
#include <core/systems/combat_bindings.hpp>
#include <core/systems/commands.hpp>
#include <core/systems/player_discovery.hpp>
#include <core/systems/schemas.hpp>
#include <utilities/cstypes.hpp>
#include <utilities/memory/memory.hpp>
#include <external/nlohmann/json.hpp>
#include <SDL3/SDL.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <unordered_map>
#include <unordered_set>
#include <unistd.h>
#include <sys/syscall.h>
#include <mutex>

namespace velocity::game {
	namespace {
		using clock = std::chrono::steady_clock;
		struct weapon_icon {
			std::string name;
			std::uint32_t type{};
			bool active{};
		};
		struct equipment_row {
			std::uint64_t steam_id{};
			std::size_t player_slot{};
			std::uint32_t active_weapon{};
			std::vector<weapon_icon> weapons;
		};
		clock::time_point next_update;
		std::uint64_t owner{};
		std::uintptr_t last_panel{};
		std::string last_inventory;
		unsigned refresh{};
		std::atomic<bool> requested{};

		std::optional<weapon_icon> read_icon(const entity_record& weapon, const player_esp_layout& layout,
											 std::uint32_t type_offset, std::uint32_t active)
		{
			const auto data = memory::safe_read<std::uintptr_t>(weapon.object + layout.vdata).value_or(0);
			if ( !data ) return {};
			const auto type = memory::safe_read<std::uint32_t>(data + type_offset);
			if ( !type || *type > cstypes::weapon_type::healthshot ) return {};
			const auto address = memory::safe_read<std::uintptr_t>(data + layout.weapon_name).value_or(0);
			auto name = address ? memory::read_string(address, 64) : std::string{};
			if ( !name.starts_with("weapon_") || name.size() <= 7 ) return {};
			name.erase(0, 7);
			if ( name.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789_") != std::string::npos ) return {};
			if ( name == "knife_ct" || name == "knife_t" ) name = "knife";
			return weapon_icon{std::move(name), *type, weapon.handle == active};
		}

		int weapon_order(std::uint32_t type)
		{
			using namespace cstypes::weapon_type;
			if ( type >= smg && type <= lmg ) return 0;
			if ( type == pistol ) return 1;
			if ( type == knife || type == taser ) return 2;
			return 3;
		}

		std::vector<equipment_row> collect(const entity_view& entities, const player_esp_layout& layout,
										   std::uint32_t owner_offset, std::uint32_t type_offset, std::uint32_t steam_offset)
		{
			std::vector<equipment_row> result;
			std::unordered_map<std::uint32_t,std::size_t> owners;
			for ( const auto& controller : entities.player_slots() )
			{
				if ( !controller.object || memory::safe_read<std::uintptr_t>(controller.object) != layout.controller_vtable )
					continue;
				const auto handle = memory::safe_read<std::uint32_t>(controller.object + layout.pawn_handle);
				const auto pawn = handle ? entities.by_handle(*handle) : std::nullopt;
				if ( !pawn || memory::safe_read<std::uintptr_t>(pawn->object) != layout.pawn_vtable ||
					 memory::safe_read<std::uint8_t>(pawn->object + layout.life) != 0 ||
					 memory::safe_read<int>(pawn->object + layout.health).value_or(0) <= 0 )
					continue;
				const auto team = memory::safe_read<std::uint8_t>(pawn->object + layout.team).value_or(0);
				if ( team != 2 && team != 3 ) continue;
				const auto services = memory::safe_read<std::uintptr_t>(pawn->object + layout.weapon_services).value_or(0);
				const auto active = services ? memory::safe_read<std::uint32_t>(services + layout.active_weapon).value_or(0) : 0;
				const auto steam_id = memory::safe_read<std::uint64_t>(controller.object + steam_offset).value_or(0);
				if ( owners.emplace(pawn->handle, result.size()).second )
					result.push_back({steam_id, entities.handle_index(controller.handle) - 1u, active, {}});
			}
			if ( owners.empty() ) return result;

			for ( const auto& entity : entities.records() )
			{
				const auto handle = memory::safe_read<std::uint32_t>(entity.object + owner_offset);
				if ( !handle ) continue;
				const auto it = owners.find(*handle);
				if ( it == owners.end() ) continue;
				auto& row = result[it->second];
				auto icon = read_icon(entity, layout, type_offset, row.active_weapon);
				if ( !icon ) continue;
				auto duplicate = std::ranges::find(row.weapons, icon->name, &weapon_icon::name);
				if ( duplicate == row.weapons.end() ) row.weapons.push_back(std::move(*icon));
				else duplicate->active |= icon->active;
			}
			for ( auto& row : result )
			{
				if ( row.active_weapon && std::ranges::none_of(row.weapons, &weapon_icon::active) )
				{
					const auto active = entities.by_handle(row.active_weapon);
					if ( active )
					{
						if ( auto icon = read_icon(*active, layout, type_offset, row.active_weapon) )
						{
							auto duplicate = std::ranges::find(row.weapons, icon->name, &weapon_icon::name);
							if ( duplicate == row.weapons.end() ) row.weapons.push_back(std::move(*icon));
							else duplicate->active = true;
						}
					}
				}
				std::ranges::sort(row.weapons, [](const auto& a,const auto& b) {
					return std::pair{weapon_order(a.type),std::string_view(a.name)} <
						   std::pair{weapon_order(b.type),std::string_view(b.name)};
				});
			}
			std::erase_if(result, [](const auto& row) { return row.weapons.empty(); });
			return result;
		}

		struct panorama_binding {
			std::uintptr_t hud_storage{}, hud_table{}, panel_table{}, engine_storage{}, engine_table{}, run{};
		};

		bool contains(const memory::module& module, std::uintptr_t address, bool writable = false)
		{
			return std::ranges::any_of(module.segments, [&](const auto& segment) {
				return segment.readable && (!writable || segment.writable) &&
					address >= segment.begin && address < segment.end && segment.end - address >= sizeof(address);
			});
		}

		std::uintptr_t rip(std::uintptr_t instruction)
		{
			const auto displacement = memory::safe_read<std::int32_t>(instruction + 3);
			return displacement ? instruction + 7 + *displacement : 0;
		}

		std::optional<panorama_binding> discover()
		{
			const auto client = memory::find_module("libclient.so");
			const auto panorama = memory::find_module("libpanorama.so");
			if ( !client || !panorama ) return {};
			const auto hud_store = memory::resolve_in_module(*client,
				"48 89 1d ? ? ? ? e8 ? ? ? ? 48 8d 73 48 48 89 c7 e8 ? ? ? ? 4c 8d 25");
			const auto engine_load = memory::resolve_in_module(*panorama,
				"48 8b 3d ? ? ? ? 48 8d 15 ? ? ? ? 48 8b 07 48 8b 80 a0 00 00 00 48 39 d0 75");
			const auto run = memory::resolve_in_module(*panorama,
				"55 48 8d 05 ? ? ? ? 48 89 e5 41 57 49 89 ff 41 56 48 8d 3d ? ? ? ? 4d 89 c6 41 55");
			if ( !hud_store || !engine_load || !run ) return {};
			const auto hud_storage = rip(hud_store), engine_storage = rip(engine_load), scope = rip(run + 18);
			const auto hud_table = memory::find_vtable_by_rtti(client->base, "CCSGO_Hud");
			const auto panel_table = memory::find_vtable_by_rtti(panorama->base, "panorama::CUIPanel");
			const auto engine_table = memory::find_vtable_by_rtti(panorama->base, "panorama::CUIEngineSource2");
			if ( !hud_table || !panel_table || !engine_table || !contains(*client, hud_storage, true) ||
				 !contains(*panorama, engine_storage, true) || !contains(*panorama, scope) ||
				 memory::read_string(scope, 64) != "CUIEngine::RunScript (compile+run)" ||
				 memory::safe_read<std::uintptr_t>(engine_table + 78*sizeof(std::uintptr_t)) != run )
				return {};
			return panorama_binding{hud_storage,hud_table,panel_table,engine_storage,engine_table,run};
		}

		constexpr std::string_view apply_inventory = R"JS(
var root = $.GetContextPanel();
var board = root.id === "Scoreboard" ? root : root.FindChildTraverse("Scoreboard");
if (!board || !board.IsValid()) return;
var used = [];
function nameLabel(row) {
    return row.FindChildTraverse("name") || row.FindChildrenWithClassTraverse("sb-name__name")[0];
}
function findRow(player) {
    // Panorama assigns synthetic XUIDs to bots using the same slots as human players.
    var xuid = GameStateAPI.GetPlayerXuidStringFromPlayerSlot(player.slot);
    var ids = xuid && xuid !== "0" ? [xuid].concat(player.ids) : player.ids;
    for (var id of ids) {
        var row = board.FindChildTraverse("player-" + id);
        if (row && row.IsValid()) return row;
    }
    return null;
}
for (var player of players) {
    var row = findRow(player);
    if (!row) continue;
    var cell = row.FindChildrenWithClassTraverse("sb-row__cell--name")[0];
    if (!cell) continue;
    var host = cell.FindChildTraverse("id-sb-name__nameicons"), label = nameLabel(cell);
    if (!label || !label.IsValid()) continue;
    var container = cell.FindChildTraverse("VelocityInventory");
    if (!container) {
        container = $.CreatePanel("Panel", cell, "VelocityInventory");
        container.AddClass("VelocityScoreboardInventory");
        container.style.flowChildren = "right";
        container.style.height = "20px";
        container.style.verticalAlign = "center";
        container.style.horizontalAlign = "right";
        container.style.marginLeft = "4px";
        cell.MoveChildAfter(container, host || label);
    }
    if (!container.velocityLayout) {
        container.velocityLayout = {
            label: label, labelWidth: label.style.width,
            host: host, hostWidth: host && host.style.width
        };
    }
    var count = 0, total = 0;
    for (var weapon of player.weapons) {
        var id = "velocity_weapon_" + count++;
        var icon = container.FindChildTraverse(id);
        if (!icon) {
            icon = $.CreatePanel("Panel", container, id);
            icon.style.verticalAlign = "center";
            icon.style.margin = "0px 1px";
            icon.style.backgroundSize = "contain";
            icon.style.backgroundRepeat = "no-repeat";
            icon.style.backgroundPosition = "center";
        }
        if (icon.weaponPath !== weapon.name) {
            icon.style.backgroundImage = 'url("file://{images}/icons/equipment/' + weapon.name + '.svg")';
            icon.weaponPath = weapon.name;
        }
        var width = weapon.type >= 2 && weapon.type <= 6 ? 44 :
                    weapon.type === 0 ? 38 :
                    weapon.type === 1 ? (weapon.name.indexOf("usp") === 0 ? 34 : 28) :
                    weapon.name === "taser" ? 18 : weapon.name === "healthshot" ? 14 : 12;
        var height = weapon.type <= 6 ? 16 : 12;
        icon.style.width = width + "px";
        icon.style.minWidth = width + "px";
        icon.style.maxWidth = width + "px";
        icon.style.height = height + "px";
        icon.style.opacity = weapon.active ? "1.0" : "0.42";
        icon.style.visibility = "visible";
        total += width + 2;
    }
    var children = container.Children();
    for (var i = count; i < children.length; ++i) children[i].style.visibility = "collapse";
    container.style.width = total + "px";
    container.style.minWidth = total + "px";
    container.style.maxWidth = total + "px";
    container.style.visibility = "visible";
    label.style.width = "fill-parent-flow(1)";
    if (host) host.style.width = "fit-children";
    used.push(container);
}
for (var panel of board.FindChildrenWithClassTraverse("VelocityScoreboardInventory")) {
    if (used.indexOf(panel) !== -1) continue;
    panel.style.visibility = "collapse";
    var layout = panel.velocityLayout;
    if (!layout) continue;
    // The native badges take the remaining room after the nickname's natural width.
    if (layout.label.IsValid()) layout.label.style.width = layout.labelWidth || "fit-children";
    if (layout.host && layout.host.IsValid()) layout.host.style.width = layout.hostWidth || "100%";
    panel.velocityLayout = null;
}
)JS";

		std::string inventory_json(const std::vector<equipment_row>& rows)
		{
			auto result = nlohmann::json::array();
			for ( const auto& row : rows )
			{
				auto ids = nlohmann::json::array();
				constexpr std::uint64_t steam_id_base = 76561197960265728ull;
				if ( row.steam_id >= steam_id_base )
				{
					ids.push_back(std::to_string(row.steam_id));
					ids.push_back(std::to_string(row.steam_id - steam_id_base));
				}
				auto weapons = nlohmann::json::array();
				for ( const auto& weapon : row.weapons )
					weapons.push_back({{"name", weapon.name}, {"type", weapon.type}, {"active", weapon.active}});
				result.push_back({{"ids", std::move(ids)}, {"slot", row.player_slot},
					{"weapons", std::move(weapons)}});
			}
			return result.dump(-1, ' ', true, nlohmann::json::error_handler_t::replace);
		}
		std::mutex pending_scripts_mutex{};
		std::vector<std::string> pending_scripts{};
	}

	void panorama_scripts::enqueue_main_menu( const std::string_view script )
	{
		if ( script.empty( ) ) return;
		std::lock_guard lock( pending_scripts_mutex );
		if ( pending_scripts.size( ) < 8 )
		{
			pending_scripts.emplace_back( script );
		}
	}

	bool panorama_scripts::run_main_menu( const std::string_view script )
	{
		if ( syscall( SYS_gettid ) != getpid( ) || script.empty( ) ) return false;

		struct menu_binding {
			panorama_binding panorama{};
			std::uintptr_t contains_panel{};
			std::uint32_t root{}, array{};
			std::uint8_t name{};
		};
		static std::optional<menu_binding> binding{};
		static clock::time_point retry{};
		const clock::time_point now = clock::now( );
		if ( !binding && now >= retry )
		{
			retry = now + std::chrono::seconds( 2 );
			const std::optional<panorama_binding> ui = discover( );
			const std::optional<memory::module> module = memory::find_module( "libpanorama.so" );
			if ( !ui || !module ) return false;
			const std::uintptr_t tree = memory::resolve_in_module( *module, "48 63 87 ? ? ? ? 83 f8 ff 74 ? f7 87 ? ? ? ? ff ff ff 7f 74 ? 48 8b 8f ? ? ? ? 48 c1 e0 05 48 01 c8 48 8b 50 10 48 39 d6" );
			std::uintptr_t name{};
			const std::vector<std::uintptr_t> getters = memory::find_patterns( *module, "48 8b 47 ? 48 8d 15 ? ? ? ? 48 85 c0 48 0f 44 c2 c3" );
			for ( const std::uintptr_t candidate : getters )
			{
				for ( std::size_t slot = 0; slot < 32; ++slot )
				{
					if ( memory::safe_read<std::uintptr_t>( ui->panel_table + slot * sizeof( std::uintptr_t ) ) != candidate ) continue;
					if ( name ) return false;
					name = candidate;
				}
			}
			const std::optional<std::uint32_t> root = tree ? memory::safe_read<std::uint32_t>( tree + 3 ) : std::nullopt;
			const std::optional<std::uint32_t> array = tree ? memory::safe_read<std::uint32_t>( tree + 27 ) : std::nullopt;
			const std::optional<std::uint8_t> id = name ? memory::safe_read<std::uint8_t>( name + 3 ) : std::nullopt;
			if ( !root || !array || !id || *root > 4096 || *array > 4096 || *id > 128 ) return false;
			bool registered{};
			for ( std::size_t slot = 0; slot < 128; ++slot )
				registered = registered || memory::safe_read<std::uintptr_t>( ui->engine_table + slot * sizeof( std::uintptr_t ) ) == tree;
			if ( !registered ) return false;
			binding = menu_binding{ *ui, tree, *root, *array, *id };
		}
		if ( !binding ) return false;

		const menu_binding& b = *binding;
		const std::uintptr_t engine = memory::safe_read<std::uintptr_t>( b.panorama.engine_storage ).value_or( 0 );
		if ( !engine || memory::safe_read<std::uintptr_t>( engine ) != b.panorama.engine_table ) return false;
		const auto lp = latest_local_player( );
		const bool in_game = lp.has_value( ) && lp->team >= 1;
		const auto matches_context = [ in_game ]( const std::string& pid ) {
			if ( in_game ) return pid == "CSGOHud";
			return pid == "CSGOMainMenu";
		};
		static std::uintptr_t cached_engine{}, cached_panel{};
		if ( cached_engine == engine && cached_panel && memory::call<bool>( b.contains_panel, engine, cached_panel ) &&
			memory::safe_read<std::uintptr_t>( cached_panel ) == b.panorama.panel_table )
		{
			const std::uintptr_t id = memory::safe_read<std::uintptr_t>( cached_panel + b.name ).value_or( 0 );
			if ( id && matches_context( memory::read_string( id, 64 ) ) )
			{
				const std::string source{ script };
				memory::call<void>( b.panorama.run, engine, cached_panel, source.c_str( ), "velocity_lobby.js", std::uint64_t{ 1 } );
				return true;
			}
		}
		cached_engine = engine;
		cached_panel = 0;
		const std::uintptr_t array = memory::safe_read<std::uintptr_t>( engine + b.array ).value_or( 0 );
		const std::optional<int> root = memory::safe_read<int>( engine + b.root );
		if ( !array || !root || *root < 0 ) return false;

		std::vector<int> pending{ *root };
		std::unordered_set<int> visited{};
		while ( !pending.empty( ) && visited.size( ) < 65536 )
		{
			const int index = pending.back( );
			pending.pop_back( );
			if ( index < 0 ) continue;
			if ( index >= 65536 || !visited.insert( index ).second ) return false;
			struct node { int left{}, right{}, parent{}, tag{}; std::uintptr_t panel{}, value{}; };
			const std::optional<node> current = memory::safe_read<node>( array + std::size_t( index ) * sizeof( node ) );
			if ( !current ) return false;
			pending.push_back( current->right );
			pending.push_back( current->left );
			if ( !current->panel || memory::safe_read<std::uintptr_t>( current->panel ) != b.panorama.panel_table ) continue;
			const std::uintptr_t id = memory::safe_read<std::uintptr_t>( current->panel + b.name ).value_or( 0 );
			if ( !id ) continue;
			const auto panel_id = memory::read_string( id, 64 );
			if ( !matches_context( panel_id ) ) continue;
			cached_panel = current->panel;
			velocity::debug::log( "[panorama_scripts] bound context=%s in_game=%d", panel_id.c_str( ), in_game ? 1 : 0 );
			const std::string source{ script };
			memory::call<void>( b.panorama.run, engine, current->panel, source.c_str( ), "velocity_lobby.js", std::uint64_t{ 1 } );
			return true;
		}

		velocity::debug::log( "[panorama_scripts] no matching context found (in_game=%d)", in_game ? 1 : 0 );
		return false;
	}

	void set_scoreboard_weapons_enabled(bool enabled)
	{
		requested.store(enabled, std::memory_order_release);
	}

	void update_scoreboard_weapons()
	{
		{
			std::vector<std::string> batch{};
			{
				std::lock_guard lock( pending_scripts_mutex );
				batch.swap( pending_scripts );
			}
			for ( const auto& s : batch )
			{
				( void )panorama_scripts::run_main_menu( s );
			}
		}
		if ( gettid() != getpid() ) return;
		const bool show_weapons = requested.load(std::memory_order_acquire);
		if ( !show_weapons && last_inventory.empty() ) return;
		const auto local = latest_local_player();
		const auto* keys = SDL_GetKeyboardState(nullptr);
		const bool enabled = show_weapons && local &&
			!local->in_cinematic && SDL_GetKeyboardFocus() && (scoreboard_input_held() || (keys && keys[SDL_SCANCODE_TAB]));
		if ( !enabled && last_inventory.empty() ) return;
		const auto now = clock::now();
		if ( enabled && owner == local->identity() && now < next_update ) return;
		next_update = now + std::chrono::milliseconds(160);
		owner = enabled ? local->identity() : 0;

		static std::optional<panorama_binding> bindings;
		static clock::time_point retry;
		if ( !bindings && now >= retry )
		{
			retry = now + std::chrono::seconds(2);
			bindings = discover();
		}
		if ( !bindings ) return;
		const auto& b = *bindings;
		const auto hud = memory::safe_read<std::uintptr_t>(b.hud_storage).value_or(0);
		const auto engine = memory::safe_read<std::uintptr_t>(b.engine_storage).value_or(0);
		const auto panel = hud && memory::safe_read<std::uintptr_t>(hud) == b.hud_table
			? memory::safe_read<std::uintptr_t>(hud + sizeof(std::uintptr_t)).value_or(0) : 0;
		if ( !panel || memory::safe_read<std::uintptr_t>(panel) != b.panel_table ||
			 !engine || memory::safe_read<std::uintptr_t>(engine) != b.engine_table )
		{
			last_inventory.clear();
			last_panel = 0;
			return;
		}
		std::string inventory = "[]";
		if ( enabled )
		{
			const auto entities = runtime_entities();
			const auto* layout = current_player_bindings();
			const auto owner_offset = combat_offset({"C_BaseEntity","m_hOwnerEntity"});
			const auto type_offset = combat_offset({"CCSWeaponBaseVData","m_WeaponType"});
			const auto steam_offset = systems::schemas::try_lookup("CBasePlayerController",fnv1a::runtime_hash("m_steamID"));
			if ( entities && layout && owner_offset && type_offset && steam_offset )
				inventory = inventory_json(collect(*entities,*layout,owner_offset,type_offset,*steam_offset));
			if ( panel == last_panel && inventory == last_inventory && ++refresh % 5 ) return;
		}
		const auto script = "(function(players){" + std::string(apply_inventory) + "})(" + inventory + ");";
		memory::call<void>(b.run,engine,panel,script.c_str(),"velocity_scoreboard.js",std::uint64_t{1});
		last_panel = panel;
		last_inventory = enabled ? std::move(inventory) : std::string{};
	}
}
