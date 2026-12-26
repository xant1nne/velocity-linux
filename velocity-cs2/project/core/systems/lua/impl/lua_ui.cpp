#include <core/systems/lua/lua_internal.hpp>
#include <core/rendering/context.hpp>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

namespace velocity::lua::detail {

	namespace {
		struct ui_group_ud {
			std::weak_ptr<ui_group_state> group;
		};

		struct ui_item_ud {
			std::weak_ptr<ui_item_state> item;
		};

		std::shared_ptr<ui_group_state> lock_group( lua_State* L, int idx )
		{
			auto* ud = static_cast<ui_group_ud*>( luaL_checkudata( L, idx, k_ui_group_mt ) );
			auto g = ud->group.lock( );
			if ( !g ) luaL_error( L, "ui MenuGroup expired" );
			return g;
		}

		std::shared_ptr<ui_item_state> lock_item( lua_State* L, int idx )
		{
			auto* ud = static_cast<ui_item_ud*>( luaL_checkudata( L, idx, k_ui_item_mt ) );
			auto it = ud->item.lock( );
			if ( !it ) luaL_error( L, "ui MenuItem expired" );
			return it;
		}

		int push_group_ud( lua_State* L, const std::shared_ptr<ui_group_state>& g )
		{
			auto* mem = lua_newuserdata( L, sizeof( ui_group_ud ) );
			new ( mem ) ui_group_ud{ g };
			luaL_getmetatable( L, k_ui_group_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		int push_item_ud( lua_State* L, const std::shared_ptr<ui_item_state>& item )
		{
			auto* mem = lua_newuserdata( L, sizeof( ui_item_ud ) );
			new ( mem ) ui_item_ud{ item };
			luaL_getmetatable( L, k_ui_item_mt );
			lua_setmetatable( L, -2 );
			return 1;
		}

		std::vector<std::string> collect_string_items( lua_State* L, int start_idx )
		{
			std::vector<std::string> out;
			const int top = lua_gettop( L );
			for ( int i = start_idx; i <= top; ++i )
			{
				if ( lua_istable( L, i ) )
				{
					const int len = static_cast<int>( lua_objlen( L, i ) );
					for ( int k = 1; k <= len; ++k )
					{
						lua_rawgeti( L, i, k );
						if ( lua_isstring( L, -1 ) ) out.emplace_back( lua_tostring( L, -1 ) );
						lua_pop( L, 1 );
					}
				}
				else if ( lua_isstring( L, i ) )
				{
					out.emplace_back( lua_tostring( L, i ) );
				}
			}
			return out;
		}

		std::shared_ptr<ui_item_state> make_item( lua_State* L, ui_group_state& group, ui_item_kind kind, std::string name )
		{
			auto item = std::make_shared<ui_item_state>( );
			auto* host = get_host( L );
			item->id = host ? host->next_item_id++ : 1;
			item->kind = kind;
			item->name = std::move( name );
			item->parent_group = &group;
			group.items.push_back( item );
			return item;
		}

		const char* item_kind_name( ui_item_kind k )
		{
			switch ( k )
			{
			case ui_item_kind::switch_box: return "switch";
			case ui_item_kind::slider: return "slider";
			case ui_item_kind::combo: return "combo";
			case ui_item_kind::selectable: return "selectable";
			case ui_item_kind::color_picker: return "color_picker";
			case ui_item_kind::button: return "button";
			case ui_item_kind::hotkey: return "hotkey";
			case ui_item_kind::input: return "input";
			case ui_item_kind::list: return "list";
			case ui_item_kind::label: return "label";
			case ui_item_kind::texture: return "texture";
			}
			return "unknown";
		}

		// --- MenuGroup methods ---
		int group_gc( lua_State* L )
		{
			auto* ud = static_cast<ui_group_ud*>( luaL_checkudata( L, 1, k_ui_group_mt ) );
			ud->~ui_group_ud( );
			return 0;
		}

		int group_switch( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			const bool init = lua_toboolean( L, 3 ) != 0;
			auto item = make_item( L, *g, ui_item_kind::switch_box, name );
			item->bool_val = init;
			item->bool_default = init;
			item->xui_bool_setting.emplace( init );
			item->xui_bool_setting->category = "lua widget";
			return push_item_ud( L, item );
		}

		int group_slider( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			const float mn = static_cast<float>( luaL_checknumber( L, 3 ) );
			const float mx = static_cast<float>( luaL_checknumber( L, 4 ) );
			const float init = static_cast<float>( luaL_optnumber( L, 5, mn ) );
			const float scale = static_cast<float>( luaL_optnumber( L, 6, 1.0 ) );
			auto item = make_item( L, *g, ui_item_kind::slider, name );
			item->min_val = mn;
			item->max_val = mx;
			item->float_val = std::clamp( init, std::min( mn, mx ), std::max( mn, mx ) );
			item->float_default = item->float_val;
			item->scale = scale > 0.0f ? scale : 1.0f;
			if ( lua_isstring( L, 7 ) )
			{
				for ( const char ch : std::string_view{ lua_tostring( L, 7 ) } )
				{
					if ( ch == '%' ) item->slider_suffix += '%';
					item->slider_suffix += ch;
				}
			}
			else if ( lua_isfunction( L, 7 ) )
			{
				lua_pushvalue( L, 7 );
				item->tooltip_fn_ref = luaL_ref( L, LUA_REGISTRYINDEX );
			}
			return push_item_ud( L, item );
		}

		int group_combo( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::combo, name );
			item->update_options( collect_string_items( L, 3 ) );
			item->int_val = 0;
			item->int_default = 0;
			return push_item_ud( L, item );
		}

		int group_selectable( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::selectable, name );
			item->update_options( collect_string_items( L, 3 ) );
			item->multi_val.assign( item->items.size( ), false );
			item->multi_default = item->multi_val;
			return push_item_ud( L, item );
		}

		int group_color_picker( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::color_picker, name );
			if ( auto* c = opt_color( L, 3 ) )
				item->col_val = *c;
			else
				item->col_val = { 255, 255, 255, 255 };
			item->col_default = item->col_val;
			return push_item_ud( L, item );
		}

		int group_button( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::button, name );
			if ( lua_isfunction( L, 3 ) )
			{
				lua_pushvalue( L, 3 );
				item->callback_refs.push_back( luaL_ref( L, LUA_REGISTRYINDEX ) );
			}
			return push_item_ud( L, item );
		}

		int group_hotkey( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::hotkey, name );
			item->int_val = static_cast<int>( luaL_optinteger( L, 3, 0 ) );
			item->int_default = item->int_val;
			return push_item_ud( L, item );
		}

		int group_input( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::input, name );
			item->str_val = luaL_optstring( L, 3, "" );
			item->str_default = item->str_val;
			return push_item_ud( L, item );
		}

		int group_list( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* name = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::list, name );
			item->update_options( collect_string_items( L, 3 ) );
			item->int_val = 0;
			item->int_default = 0;
			return push_item_ud( L, item );
		}

		int group_label( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			const char* text = luaL_checkstring( L, 2 );
			auto item = make_item( L, *g, ui_item_kind::label, text );
			item->str_default = item->str_val = text;
			return push_item_ud( L, item );
		}

		int group_texture( lua_State* L )
		{
			auto g = lock_group( L, 1 );
			auto* img = static_cast<lua_img_ud*>( luaL_checkudata( L, 2, k_img_mt ) );
			auto item = make_item( L, *g, ui_item_kind::texture, "##tex" );
			item->img_tex = img->tex;
			item->img_w = static_cast<float>( img->width );
			item->img_h = static_cast<float>( img->height );
			if ( auto* sz = opt_vec3( L, 3 ) )
			{
				item->img_w = static_cast<float>( sz->x );
				item->img_h = static_cast<float>( sz->y );
			}
			if ( auto* c = opt_color( L, 4 ) ) item->col_val = *c;
			item->img_rounding = static_cast<float>( luaL_optnumber( L, 6, 0.0 ) );
			return push_item_ud( L, item );
		}

		// --- MenuItem methods ---
		int item_gc( lua_State* L )
		{
			auto* ud = static_cast<ui_item_ud*>( luaL_checkudata( L, 1, k_ui_item_mt ) );
			ud->~ui_item_ud( );
			return 0;
		}

		int item_get( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( it->override_ref != LUA_NOREF )
			{
				lua_rawgeti( L, LUA_REGISTRYINDEX, it->override_ref );
				return 1;
			}
			push_ui_item_value( L, *it );
			return 1;
		}

		int item_set( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			switch ( it->kind )
			{
			case ui_item_kind::switch_box:
				it->bool_val = lua_toboolean( L, 2 ) != 0;
				it->xui_bool_setting->value = it->bool_val;
				break;
			case ui_item_kind::slider:
				it->float_val = std::clamp( static_cast<float>( luaL_checknumber( L, 2 ) ),
											std::min( it->min_val, it->max_val ),
											std::max( it->min_val, it->max_val ) );
				break;
			case ui_item_kind::combo:
			case ui_item_kind::list:
				if ( lua_type( L, 2 ) == LUA_TSTRING )
				{
					const char* s = lua_tostring( L, 2 );
					for ( std::size_t i = 0; i < it->items.size( ); ++i )
					{
						if ( it->items[ i ] == s ) { it->int_val = static_cast<int>( i ); break; }
					}
				}
				else if ( lua_isnumber( L, 2 ) )
				{
					const int idx = static_cast<int>( lua_tointeger( L, 2 ) ) - 1;
					if ( !it->items.empty( ) )
						it->int_val = std::clamp( idx, 0, static_cast<int>( it->items.size( ) ) - 1 );
				}
				break;
			case ui_item_kind::selectable:
			{
				std::fill( it->multi_val.begin( ), it->multi_val.end( ), false );
				const auto chosen = collect_string_items( L, 2 );
				for ( const auto& s : chosen )
				{
					for ( std::size_t i = 0; i < it->items.size( ); ++i )
						if ( it->items[ i ] == s ) it->multi_val[ i ] = true;
				}
				break;
			}
			case ui_item_kind::color_picker:
				if ( auto* c = opt_color( L, 2 ) ) it->col_val = *c;
				break;
			case ui_item_kind::hotkey:
				it->int_val = static_cast<int>( luaL_checkinteger( L, 2 ) );
				break;
			case ui_item_kind::input:
			case ui_item_kind::label:
				it->str_val = luaL_checkstring( L, 2 );
				if ( it->kind == ui_item_kind::label ) it->name = it->str_val;
				break;
			default:
				break;
			}
			invoke_ui_callbacks( L, get_script( L ), *it );
			return 0;
		}

		int item_override( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( it->override_ref != LUA_NOREF )
			{
				luaL_unref( L, LUA_REGISTRYINDEX, it->override_ref );
				it->override_ref = LUA_NOREF;
			}
			if ( !lua_isnoneornil( L, 2 ) )
			{
				lua_pushvalue( L, 2 );
				it->override_ref = luaL_ref( L, LUA_REGISTRYINDEX );
			}
			return 0;
		}

		int item_get_override( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( it->override_ref == LUA_NOREF )
			{
				lua_pushnil( L );
				return 1;
			}
			lua_rawgeti( L, LUA_REGISTRYINDEX, it->override_ref );
			return 1;
		}

		int item_reset( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			it->bool_val = it->bool_default;
			if ( it->xui_bool_setting ) it->xui_bool_setting->value = it->bool_default;
			it->float_val = it->float_default;
			it->int_val = it->int_default;
			it->multi_val = it->multi_default;
			it->col_val = it->col_default;
			it->str_val = it->str_default;
			if ( it->kind == ui_item_kind::label ) it->name = it->str_val;
			if ( it->override_ref != LUA_NOREF )
			{
				luaL_unref( L, LUA_REGISTRYINDEX, it->override_ref );
				it->override_ref = LUA_NOREF;
			}
			return 0;
		}

		int item_id( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			lua_pushnumber( L, static_cast<double>( it->id ) );
			return 1;
		}

		int item_type( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			lua_pushstring( L, item_kind_name( it->kind ) );
			return 1;
		}

		int item_list( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			lua_newtable( L );
			for ( std::size_t i = 0; i < it->items.size( ); ++i )
			{
				lua_pushstring( L, it->items[ i ].c_str( ) );
				lua_rawseti( L, -2, static_cast<int>( i ) + 1 );
			}
			return 1;
		}

		int item_update( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( it->kind == ui_item_kind::combo || it->kind == ui_item_kind::selectable || it->kind == ui_item_kind::list )
			{
				it->update_options( collect_string_items( L, 2 ) );
				if ( it->kind == ui_item_kind::selectable )
					it->multi_default = it->multi_val = std::vector<bool>( it->items.size( ), false );
				else
					it->int_val = it->items.empty( ) ? 0 : std::clamp( it->int_val, 0, static_cast<int>( it->items.size( ) ) - 1 );
			}
			return 0;
		}

		int item_name( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( !lua_isnoneornil( L, 2 ) ) it->name = luaL_checkstring( L, 2 );
			lua_pushstring( L, it->name.c_str( ) );
			return 1;
		}

		int item_tooltip( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( !lua_isnoneornil( L, 2 ) ) it->tooltip = luaL_checkstring( L, 2 );
			lua_pushstring( L, it->tooltip.c_str( ) );
			return 1;
		}

		int item_visibility( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( !lua_isnoneornil( L, 2 ) ) it->visible = lua_toboolean( L, 2 ) != 0;
			lua_pushboolean( L, it->visible ? 1 : 0 );
			return 1;
		}

		int item_disabled( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( !lua_isnoneornil( L, 2 ) ) it->disabled = lua_toboolean( L, 2 ) != 0;
			lua_pushboolean( L, it->disabled ? 1 : 0 );
			return 1;
		}

		int item_set_callback( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			luaL_checktype( L, 2, LUA_TFUNCTION );
			const bool force_call = lua_toboolean( L, 3 ) != 0;
			lua_pushvalue( L, 2 );
			const int ref = luaL_ref( L, LUA_REGISTRYINDEX );
			it->callback_refs.push_back( ref );
			if ( force_call )
			{
				lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
				lua_pushvalue( L, 1 );
				safe_pcall( L, 1, 0, "ui.callback" );
			}
			return 0;
		}

		int item_unset_callback( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			luaL_checktype( L, 2, LUA_TFUNCTION );
			for ( auto vit = it->callback_refs.begin( ); vit != it->callback_refs.end( ); )
			{
				lua_rawgeti( L, LUA_REGISTRYINDEX, *vit );
				const bool same = lua_rawequal( L, -1, 2 ) != 0;
				lua_pop( L, 1 );
				if ( same )
				{
					luaL_unref( L, LUA_REGISTRYINDEX, *vit );
					vit = it->callback_refs.erase( vit );
				}
				else
				{
					++vit;
				}
			}
			return 0;
		}

		int item_color_picker( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( !it->inline_color )
			{
				auto child = std::make_shared<ui_item_state>( );
				auto* host = get_host( L );
				child->id = host ? host->next_item_id++ : 1;
				child->kind = ui_item_kind::color_picker;
				child->name = it->name + " color";
				child->parent_item = it.get( );
				if ( auto* c = opt_color( L, 2 ) )
					child->col_val = *c;
				else
					child->col_val = { 255, 255, 255, 255 };
				child->col_default = child->col_val;
				it->inline_color = child;
			}
			return push_item_ud( L, it->inline_color );
		}

		int item_create( lua_State* L )
		{
			auto it = lock_item( L, 1 );
			if ( !it->sub_group )
			{
				it->sub_group = std::make_shared<ui_group_state>( );
				it->sub_group->name = it->name;
			}
			return push_group_ud( L, it->sub_group );
		}

		int item_parent( lua_State* L )
		{
			auto item = lock_item( L, 1 );
			if ( item->parent_group ) return push_group_ud( L, item->parent_group->shared_from_this( ) );
			if ( item->parent_item ) return push_item_ud( L, item->parent_item->shared_from_this( ) );
			lua_pushnil( L );
			return 1;
		}

		int group_items( lua_State* L )
		{
			auto group = lock_group( L, 1 );
			lua_createtable( L, static_cast<int>( group->items.size( ) ), 0 );
			int i = 0;
			for ( const auto& item : group->items )
			{
				push_item_ud( L, item );
				lua_rawseti( L, -2, ++i );
			}
			return 1;
		}

		int group_info( lua_State* L )
		{
			auto group = lock_group( L, 1 );
			lua_pushstring( L, group->name.c_str( ) );
			lua_pushstring( L, group->tab.c_str( ) );
			lua_pushinteger( L, group->column + 1 );
			return 3;
		}

		int item_range( lua_State* L )
		{
			auto item = lock_item( L, 1 );
			if ( item->kind != ui_item_kind::slider ) return 0;
			lua_pushnumber( L, item->min_val );
			lua_pushnumber( L, item->max_val );
			lua_pushnumber( L, item->scale );
			return 3;
		}

		int item_selected( lua_State* L )
		{
			const char* name = luaL_checkstring( L, 2 );
			auto item = lock_item( L, 1 );
			const auto found = std::find( item->items.begin( ), item->items.end( ), name );
			const auto index = static_cast<std::size_t>( found - item->items.begin( ) );
			const bool selected = item->kind == ui_item_kind::selectable ?
				index < item->multi_val.size( ) && item->multi_val[ index ] :
				static_cast<int>( index ) == item->int_val;
			lua_pushboolean( L, found != item->items.end( ) && selected );
			return 1;
		}

		int ui_groups( lua_State* L )
		{
			lua_newtable( L );
			int i = 0;
			if ( auto* script = get_script( L ) )
			{
				for ( const auto& group : script->ui_groups )
				{
					push_group_ud( L, group );
					lua_rawseti( L, -2, ++i );
				}
			}
			return 1;
		}

		// --- ui.* namespace ---
		int l_ui_get_alpha( lua_State* L )
		{
			auto* host = get_host( L );
			lua_pushnumber( L, host && velocity::menu_open( ) ? host->menu_alpha : 0.0 );
			return 1;
		}

		int l_ui_get_size( lua_State* L )
		{
			auto* host = get_host( L );
			push_vec3( L, host ? host->menu_w : 860.0, host ? host->menu_h : 640.0, 0.0 );
			return 1;
		}

		int l_ui_get_position( lua_State* L )
		{
			auto* host = get_host( L );
			push_vec3( L, host ? host->menu_x : 100.0, host ? host->menu_y : 100.0, 0.0 );
			return 1;
		}

		int l_ui_get_mouse_position( lua_State* L )
		{
			const auto& inp = xui::ctx( ).input;
			push_vec3( L, inp.mouse_x, inp.mouse_y, 0.0 );
			return 1;
		}

		int l_ui_get_binds( lua_State* L )
		{
			lua_newtable( L );
			int out_idx = 1;
			for ( const auto* st : xui::binds::all( ) )
			{
				if ( !st || st->name.empty( ) ) continue;
				if ( st->bind.key <= 0 && !st->bind.active ) continue;
				lua_newtable( L );
				lua_pushstring( L, st->name.c_str( ) ); lua_setfield( L, -2, "name" );
				lua_pushstring( L, st->category.c_str( ) ); lua_setfield( L, -2, "category" );
				lua_pushboolean( L, st->bind.active ? 1 : 0 ); lua_setfield( L, -2, "active" );
				lua_pushboolean( L, st->value ? 1 : 0 ); lua_setfield( L, -2, "value" );
				lua_pushinteger( L, st->bind.key ); lua_setfield( L, -2, "key" );
				lua_pushstring( L, xui::binds::mode_name( st->bind.mode ) ); lua_setfield( L, -2, "mode" );
				lua_rawseti( L, -2, out_idx++ );
			}
			return 1;
		}

		int l_ui_get_style( lua_State* L )
		{
			const auto& s = xui::ctx( ).style;
			if ( lua_isstring( L, 1 ) )
			{
				const std::string_view k = lua_tostring( L, 1 );
				xdraw::color c = s.accent;
				if ( k == "Link Active" || k == "Accent" ) c = s.accent;
				else if ( k == "Menu Background" || k == "Background" ) c = s.window_bg;
				else if ( k == "Child Background" ) c = s.child_bg;
				else if ( k == "Text" ) c = s.text;
				else if ( k == "Disabled Text" ) c = s.text_dim;
				push_color( L, c.r, c.g, c.b, c.a );
				return 1;
			}
			lua_newtable( L );
			push_color( L, s.accent.r, s.accent.g, s.accent.b, s.accent.a ); lua_setfield( L, -2, "Link Active" );
			push_color( L, s.window_bg.r, s.window_bg.g, s.window_bg.b, s.window_bg.a ); lua_setfield( L, -2, "Menu Background" );
			push_color( L, s.text.r, s.text.g, s.text.b, s.text.a ); lua_setfield( L, -2, "Text" );
			push_color( L, s.text_dim.r, s.text_dim.g, s.text_dim.b, s.text_dim.a ); lua_setfield( L, -2, "Disabled Text" );
			return 1;
		}

		int l_ui_get_icon( lua_State* L )
		{
			( void )luaL_optstring( L, 1, "" );
			lua_pushstring( L, "" );
			return 1;
		}

		int l_ui_sidebar( lua_State* L )
		{
			auto* s = get_script( L );
			if ( s )
			{
				if ( lua_isstring( L, 1 ) ) s->sidebar_name = lua_tostring( L, 1 );
				if ( lua_isstring( L, 2 ) ) s->sidebar_icon = lua_tostring( L, 2 );
				lua_pushstring( L, s->sidebar_name.empty( ) ? s->name.c_str( ) : s->sidebar_name.c_str( ) );
				lua_pushstring( L, s->sidebar_icon.c_str( ) );
				return 2;
			}
			lua_pushstring( L, "" );
			lua_pushstring( L, "" );
			return 2;
		}

		int l_ui_localize( lua_State* L )
		{
			if ( lua_isstring( L, 3 ) )
				lua_pushvalue( L, 3 );
			else
				lua_pushvalue( L, 2 );
			return 1;
		}

		int l_ui_create( lua_State* L )
		{
			auto* s = get_script( L );
			if ( !s ) return luaL_error( L, "ui.create called outside script context" );
			std::string tab;
			std::string group;
			int col = 0;
			if ( lua_gettop( L ) >= 2 && lua_isstring( L, 2 ) )
			{
				tab = luaL_checkstring( L, 1 );
				group = luaL_checkstring( L, 2 );
				col = static_cast<int>( luaL_optinteger( L, 3, 1 ) ) - 1;
			}
			else
			{
				group = luaL_checkstring( L, 1 );
			}
			for ( const auto& existing : s->ui_groups )
			{
				if ( existing->tab == tab && existing->name == group )
					return push_group_ud( L, existing );
			}
			auto g = std::make_shared<ui_group_state>( );
			g->tab = std::move( tab );
			g->name = std::move( group );
			g->column = std::max( 0, col );
			s->ui_groups.push_back( g );
			return push_group_ud( L, g );
		}

		int l_ui_find( lua_State* L )
		{
			auto* s = get_script( L );
			const int n = lua_gettop( L );
			if ( s )
			{
				if ( n == 2 && lua_type( L, 1 ) == LUA_TSTRING && lua_type( L, 2 ) == LUA_TSTRING )
				{
					const std::string_view gname = lua_tostring( L, 1 );
					const std::string_view iname = lua_tostring( L, 2 );
					for ( const auto& g : s->ui_groups )
					{
						if ( g->name != gname ) continue;
						for ( const auto& it : g->items )
						{
							if ( it->name == iname ) return push_item_ud( L, it );
						}
					}
				}
				else if ( n >= 3 && lua_type( L, 1 ) == LUA_TSTRING && lua_type( L, 2 ) == LUA_TSTRING && lua_type( L, 3 ) == LUA_TSTRING )
				{
					const std::string_view tname = lua_tostring( L, 1 );
					const std::string_view gname = lua_tostring( L, 2 );
					const std::string_view iname = lua_tostring( L, 3 );
					for ( const auto& g : s->ui_groups )
					{
						if ( !g->tab.empty( ) && g->tab != tname ) continue;
						if ( g->name != gname ) continue;
						for ( const auto& it : g->items )
						{
							if ( it->name == iname ) return push_item_ud( L, it );
						}
					}
				}
			}
			// Fallback: match built-in Velocity menu toggles by name (case-insensitive substring)
			if ( n >= 1 && lua_type( L, n ) == LUA_TSTRING )
			{
				std::string want = lua_tostring( L, n );
				std::transform( want.begin( ), want.end( ), want.begin( ), []( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );
				for ( auto* st : xui::binds::all( ) )
				{
					if ( !st || st->name.empty( ) || st->category == "lua widget" ) continue;
					std::string cur = st->name;
					std::transform( cur.begin( ), cur.end( ), cur.begin( ), []( unsigned char c ) { return static_cast<char>( std::tolower( c ) ); } );
					if ( cur == want )
					{
						// Return a lightweight live proxy table with :get() / :set(v) / :name()
						lua_newtable( L );
						lua_pushlightuserdata( L, st );
						lua_pushcclosure( L, []( lua_State* Ls ) -> int {
							auto* ptr = static_cast<xui::setting*>( lua_touserdata( Ls, lua_upvalueindex( 1 ) ) );
							lua_pushboolean( Ls, ptr && ptr->value ? 1 : 0 );
							return 1;
						}, 1 );
						lua_setfield( L, -2, "get" );
						lua_pushlightuserdata( L, st );
						lua_pushcclosure( L, []( lua_State* Ls ) -> int {
							auto* ptr = static_cast<xui::setting*>( lua_touserdata( Ls, lua_upvalueindex( 1 ) ) );
							if ( ptr ) ptr->value = lua_toboolean( Ls, 2 ) != 0;
							return 0;
						}, 1 );
						lua_setfield( L, -2, "set" );
						lua_pushlightuserdata( L, st );
						lua_pushcclosure( L, []( lua_State* Ls ) -> int {
							auto* ptr = static_cast<xui::setting*>( lua_touserdata( Ls, lua_upvalueindex( 1 ) ) );
							lua_pushstring( Ls, ptr ? ptr->name.c_str( ) : "" );
							return 1;
						}, 1 );
						lua_setfield( L, -2, "name" );
						return 1;
					}
				}
			}
			lua_pushnil( L );
			return 1;
		}

		void draw_item_widget( script_instance& script, const std::shared_ptr<ui_item_state>& item, const std::string& id_prefix );

		void draw_group_contents( script_instance& script, ui_group_state& group, const std::string& id_prefix )
		{
			const auto count = group.items.size( );
			for ( std::size_t i = 0; i < count; ++i )
			{
				const auto item = group.items[ i ];
				if ( !item || !item->visible ) continue;
				draw_item_widget( script, item, id_prefix );
			}
		}

		void draw_item_widget( script_instance& script, const std::shared_ptr<ui_item_state>& item, const std::string& id_prefix )
		{
			const std::string label = item->name + "##lua_" + id_prefix + "_" + std::to_string( item->id );
			bool changed = false;

			switch ( item->kind )
			{
			case ui_item_kind::switch_box:
			{
				if ( xui::checkbox( label, *item->xui_bool_setting ) || item->bool_val != item->xui_bool_setting->value )
				{
					item->bool_val = item->xui_bool_setting->value;
					changed = true;
				}
				break;
			}
			case ui_item_kind::slider:
			{
				const bool is_int = std::abs( item->scale - 1.0f ) < 1e-4f &&
									std::floor( item->min_val ) == item->min_val &&
									std::floor( item->max_val ) == item->max_val;
				if ( is_int )
				{
					int iv = static_cast<int>( std::lround( item->float_val ) );
					std::string fmt = "%d" + item->slider_suffix;
					if ( xui::slider_int( label, iv, static_cast<int>( item->min_val ), static_cast<int>( item->max_val ), fmt ) )
					{
						item->float_val = static_cast<float>( iv );
						changed = true;
					}
				}
				else
				{
					float disp = item->float_val * item->scale;
					const float dmin = item->min_val * item->scale;
					const float dmax = item->max_val * item->scale;
					std::string fmt = "%.2f" + item->slider_suffix;
					if ( xui::slider_float( label, disp, dmin, dmax, fmt ) )
					{
						item->float_val = item->scale > 0.0f ? ( disp / item->scale ) : disp;
						changed = true;
					}
				}
				break;
			}
			case ui_item_kind::combo:
			case ui_item_kind::list:
			{
				if ( !item->items.empty( ) )
				{
					auto& ptrs = item->labels;
					item->int_val = std::clamp( item->int_val, 0, static_cast<int>( ptrs.size( ) ) - 1 );
					if ( xui::combo( label, item->int_val, ptrs.data( ), static_cast<int>( ptrs.size( ) ) ) )
						changed = true;
				}
				break;
			}
			case ui_item_kind::selectable:
			{
				if ( !item->items.empty( ) )
				{
					auto& ptrs = item->labels;
					auto& tmp = item->selections;
					for ( std::size_t i = 0; i < item->items.size( ); ++i )
						tmp[ i ] = i < item->multi_val.size( ) ? item->multi_val[ i ] : false;
					if ( xui::multicombo( label, tmp.get( ), ptrs.data( ), static_cast<int>( ptrs.size( ) ) ) )
					{
						item->multi_val.resize( item->items.size( ) );
						for ( std::size_t i = 0; i < item->items.size( ); ++i ) item->multi_val[ i ] = tmp[ i ];
						changed = true;
					}
				}
				break;
			}
			case ui_item_kind::color_picker:
			{
				auto c = item->col_val.to_xdraw( );
				if ( xui::color_picker( label, c, 0.0f, true ) )
				{
					item->col_val = { c.r, c.g, c.b, c.a };
					changed = true;
				}
				break;
			}
			case ui_item_kind::button:
			{
				const float w = xui::layout::avail( ).first;
				if ( xui::button( label, w, 24.0f ) ) changed = true;
				break;
			}
			case ui_item_kind::hotkey:
			{
				if ( xui::keybind( label, item->int_val ) ) changed = true;
				break;
			}
			case ui_item_kind::input:
			{
				if ( xui::text_input( label, item->str_val, 256, item->name ) ) changed = true;
				break;
			}
			case ui_item_kind::label:
			{
				xui::text( item->name, xui::ctx( ).style.text_dim );
				break;
			}
			case ui_item_kind::texture:
			{
				if ( item->img_tex && item->img_w > 0.0f && item->img_h > 0.0f )
				{
					const float max_w = xui::layout::avail( ).first;
					const float scale = item->img_w > max_w ? ( max_w / item->img_w ) : 1.0f;
					const auto box = xui::layout::item( item->img_w * scale, item->img_h * scale );
					auto& dl = xui::draw::current( );
					if ( item->img_rounding > 0.0f )
						dl.image( box.x, box.y, box.w, box.h, item->img_tex.get( ),
								  xdraw::corner_radius{ item->img_rounding }, item->col_val.to_xdraw( ) );
					else
						dl.image( box.x, box.y, box.w, box.h, item->img_tex.get( ), item->col_val.to_xdraw( ) );
				}
				break;
			}
			}

			if ( changed && script.L )
			{
				invoke_ui_callbacks( script.L, &script, *item );
			}

			if ( item->inline_color && item->inline_color->visible )
			{
				auto c = item->inline_color->col_val.to_xdraw( );
				const std::string clbl = item->inline_color->name + "##lua_ic_" + std::to_string( item->inline_color->id );
				if ( xui::color_picker( clbl, c, 0.0f, true ) )
				{
					item->inline_color->col_val = { c.r, c.g, c.b, c.a };
					if ( script.L ) invoke_ui_callbacks( script.L, &script, *item->inline_color );
				}
			}

			if ( item->sub_group && !item->sub_group->items.empty( ) )
			{
				const std::string pop_lbl = "##lua_sub_" + std::to_string( item->id );
				if ( xui::begin_popup( pop_lbl, 220.0f ) )
				{
					draw_group_contents( script, *item->sub_group, id_prefix + "_sub" );
					xui::end_popup( );
				}
			}
		}
	} // namespace

	void push_ui_item_value( lua_State* L, const ui_item_state& item )
	{
		switch ( item.kind )
		{
		case ui_item_kind::switch_box:
			lua_pushboolean( L, item.bool_val ? 1 : 0 );
			return;
		case ui_item_kind::slider:
			lua_pushnumber( L, static_cast<double>( item.float_val ) );
			return;
		case ui_item_kind::combo:
		case ui_item_kind::list:
			if ( item.int_val >= 0 && item.int_val < static_cast<int>( item.items.size( ) ) )
				lua_pushstring( L, item.items[ static_cast<std::size_t>( item.int_val ) ].c_str( ) );
			else
				lua_pushstring( L, "" );
			return;
		case ui_item_kind::selectable:
		{
			lua_newtable( L );
			int out_i = 1;
			for ( std::size_t i = 0; i < item.items.size( ) && i < item.multi_val.size( ); ++i )
			{
				if ( item.multi_val[ i ] )
				{
					lua_pushstring( L, item.items[ i ].c_str( ) );
					lua_rawseti( L, -2, out_i++ );
				}
			}
			return;
		}
		case ui_item_kind::color_picker:
			push_color( L, item.col_val.r, item.col_val.g, item.col_val.b, item.col_val.a );
			return;
		case ui_item_kind::hotkey:
			lua_pushinteger( L, item.int_val );
			return;
		case ui_item_kind::input:
			lua_pushstring( L, item.str_val.c_str( ) );
			return;
		case ui_item_kind::label:
			lua_pushstring( L, item.name.c_str( ) );
			return;
		default:
			lua_pushnil( L );
			return;
		}
	}

	void invoke_ui_callbacks( lua_State* L, script_instance* script, ui_item_state& item )
	{
		if ( !L || item.callback_refs.empty( ) ) return;
		const auto holder = item.weak_from_this( ).lock( );
		if ( !holder ) return;
		const auto count = static_cast<int>( item.callback_refs.size( ) );
		if ( !lua_checkstack( L, count + 2 ) ) return;
		const auto base = lua_gettop( L );
		for ( const auto ref : item.callback_refs ) lua_rawgeti( L, LUA_REGISTRYINDEX, ref );
		for ( int i = 1; i <= count; ++i )
		{
			lua_pushvalue( L, base + i );
			push_item_ud( L, holder );
			safe_pcall( L, 1, 0, "ui.callback" );
		}
		lua_settop( L, base );
	}

	int push_ui_group_ud( lua_State* L, std::shared_ptr<ui_group_state> grp )
	{
		return push_group_ud( L, grp );
	}

	void draw_script_ui_groups( script_instance& script )
	{
		const auto& s = xui::ctx( ).style;
		for ( std::size_t gi = 0, count = script.ui_groups.size( ); gi < count; ++gi )
		{
			auto& g = *script.ui_groups[ gi ];
			const std::string header = g.tab.empty( ) ? g.name : ( g.tab + " / " + g.name );
			xui::text( header, s.accent );
			xui::layout::separator( );
			draw_group_contents( script, g, script.name + "_" + std::to_string( gi ) );
			xui::layout::spacing( 6.0f );
		}
		for ( std::size_t ei = 0; ei < script.esp_builders.size( ); ++ei )
		{
			auto& eb = *script.esp_builders[ ei ];
			if ( eb.sub_group && !eb.sub_group->items.empty( ) )
			{
				const char* tgt = eb.target == esp_target_group::enemy ? "ESP Enemy"
								  : ( eb.target == esp_target_group::team ? "ESP Team" : "ESP Self" );
				xui::text( std::string( tgt ) + " / " + eb.name, s.accent );
				xui::layout::separator( );
				draw_group_contents( script, *eb.sub_group, script.name + "_esp_" + std::to_string( ei ) );
				xui::layout::spacing( 6.0f );
			}
		}
	}

	void register_ui_module( lua_State* L )
	{
		// MenuGroup metatable
		static constexpr luaL_Reg group_methods[]{
			{ "items", group_items },
			{ "info", group_info },
			{ "switch", group_switch },
			{ "slider", group_slider },
			{ "combo", group_combo },
			{ "selectable", group_selectable },
			{ "color_picker", group_color_picker },
			{ "button", group_button },
			{ "hotkey", group_hotkey },
			{ "input", group_input },
			{ "list", group_list },
			{ "listable", group_selectable },
			{ "label", group_label },
			{ "texture", group_texture },
			{ nullptr, nullptr }
		};
		luaL_newmetatable( L, k_ui_group_mt );
		lua_pushcfunction( L, group_gc ); lua_setfield( L, -2, "__gc" );
		lua_newtable( L );
		for ( const auto& m : group_methods )
		{
			if ( !m.name ) break;
			lua_pushcfunction( L, m.func );
			lua_setfield( L, -2, m.name );
		}
		lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		// MenuItem metatable
		static constexpr luaL_Reg item_methods[]{
			{ "range", item_range },
			{ "selected", item_selected },
			{ "get", item_get },
			{ "set", item_set },
			{ "override", item_override },
			{ "get_override", item_get_override },
			{ "reset", item_reset },
			{ "id", item_id },
			{ "type", item_type },
			{ "list", item_list },
			{ "update", item_update },
			{ "name", item_name },
			{ "tooltip", item_tooltip },
			{ "visibility", item_visibility },
			{ "disabled", item_disabled },
			{ "set_callback", item_set_callback },
			{ "unset_callback", item_unset_callback },
			{ "color_picker", item_color_picker },
			{ "create", item_create },
			{ "parent", item_parent },
			{ nullptr, nullptr }
		};
		luaL_newmetatable( L, k_ui_item_mt );
		lua_pushcfunction( L, item_gc ); lua_setfield( L, -2, "__gc" );
		lua_newtable( L );
		for ( const auto& m : item_methods )
		{
			if ( !m.name ) break;
			lua_pushcfunction( L, m.func );
			lua_setfield( L, -2, m.name );
		}
		lua_setfield( L, -2, "__index" );
		lua_pop( L, 1 );

		// ui global table
		static constexpr luaL_Reg ui_funcs[]{
			{ "get_alpha", l_ui_get_alpha },
			{ "get_size", l_ui_get_size },
			{ "get_position", l_ui_get_position },
			{ "get_mouse_position", l_ui_get_mouse_position },
			{ "get_binds", l_ui_get_binds },
			{ "get_style", l_ui_get_style },
			{ "get_icon", l_ui_get_icon },
			{ "sidebar", l_ui_sidebar },
			{ "localize", l_ui_localize },
			{ "groups", ui_groups },
			{ "create", l_ui_create },
			{ "find", l_ui_find },
			{ nullptr, nullptr }
		};
		lua_newtable( L );
		for ( const auto& f : ui_funcs )
		{
			if ( !f.name ) break;
			lua_pushcfunction( L, f.func );
			lua_setfield( L, -2, f.name );
		}
		lua_setglobal( L, "ui" );
	}

} // namespace velocity::lua::detail
