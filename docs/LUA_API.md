# Velocity Linux — LuaJIT API Reference (Neverlose-Compatible)

Velocity embeds **LuaJIT 2.1** (Lua 5.1 semantics + `bit` + native **`ffi`**) with a Neverlose-compatible Lua API.
Place scripts in `~/.config/velocity/scripts/*.lua` and manage them in the top-level **Extensions** tab (**Extensions → Scripts** and **Extensions → Console** with live REPL).

---

## Script Lifecycle, `ffi` & Globals

- Each `.lua` script runs in its own isolated `lua_State`.
- Runtime errors inside callbacks are caught via `pcall`, printed to **Extensions → Console** and `velocity-debug.log`, and do not crash the game.
- **Native LuaJIT `ffi`**: available both as global `ffi` and via `local ffi = require("ffi")`.
  - All pointer-returning helpers (`utils.opcode_scan`, `utils.create_interface`, `utils.get_module_base`, `utils.get_export`, `utils.get_vtable`, `entity[0]`, `material:get_pointer()`) return full 64-bit `ffi.cast("void*", addr)` cdata without 53-bit double truncation.
  - `utils.get_vfunc` automatically strips Windows calling-convention tokens (`__thiscall`, `__stdcall`, `__fastcall`, `__cdecl`) so Windows-style Neverlose FFI prototypes work on Linux x86-64 System V ABI.
- Global helpers:
  - `print(...)` — logs to **Extensions → Console** and `velocity-debug.log`.
  - `print_raw(...)` — logs raw text without script prefix.
  - `print_dev(...)` — logs diagnostic text.

---

## `vector`

3D vector (also used for 2D screen coordinates with `z = 0` and Euler angles `x=pitch, y=yaw, z=roll`).

```lua
local v = vector(x, y, z) -- missing components default to 0
v.x, v.y, v.z             -- readable & writable numbers
```

Operators: `+`, `-`, `*`, `/`, unary `-`, `==`, `tostring`.

Methods:
- `v:clone() -> vector`, `v:init(x, y, z) -> vector`, `v:unpack() -> x, y, z`
- `v:length() -> number`, `v:length2d() -> number`, `v:lengthsqr() -> number`, `v:length2dsqr() -> number`
- `v:dist(other) -> number`, `v:dist2d(other) -> number`, `v:distsqr(other) -> number`, `v:dist2dsqr(other) -> number`
- `v:dot(other) -> number`, `v:cross(other) -> vector`
- `v:normalize() -> number`, `v:normalized() -> vector`
- `v:scale(s) -> vector`, `v:scaled(s) -> vector`, `v:lerp(other, weight) -> vector`, `v:to(other) -> vector`
- `v:angles([pitch, yaw | angle_vec]) -> vector`, `v:vectors() -> right, up`
- `v:floor() -> vector`, `v:ceil() -> vector`, `v:in_range(other, range) -> boolean`
- `v:closest_ray_point(ray_start, ray_end) -> vector`, `v:dist_to_ray(ray_start, ray_direction) -> number`
- `v:to_screen() -> vector?`

---

## `color`

RGBA color with channels in `[0, 255]`.

```lua
color()                    -- 255, 255, 255, 255
color(200)                 -- 200, 200, 200, 255
color(255, 160)            -- 255, 255, 255, 160
color(255, 195, 25)        -- 255, 195, 25, 255
color(255, 195, 25, 200)   -- 255, 195, 25, 200
color("FFC319")            -- hex string (2, 4, 6, or 8 chars; optional '#')
c.r, c.g, c.b, c.a
```

Methods: `clone`, `init`, `unpack`, `as_fraction`, `to_fraction`, `as_int32`, `to_int32`, `as_hsv`, `to_hsv`, `as_hsl`, `to_hsl`, `to_hex`, `lerp`, `grayscale`, `alpha_modulate`.

---

## `math` Extensions

- `math.clamp(value, min, max) -> number`
- `math.map(value, in_from, in_to, out_from, out_to[, should_clamp]) -> number`
- `math.normalize_yaw(x) -> number`
- `math.difference(a, b) -> number`

---

## `render`

Backed by Velocity's Vulkan `xdraw` renderer. Draw calls must run inside `events.render`.

- `render.screen_size() -> vector`, `render.camera_position() -> vector`, `render.camera_angles() -> vector`
- `render.world_to_screen(pos) -> vector?`
- `render.get_offscreen(pos, radius[, accurate]) -> pos, rotation, is_out_of_fov`
- `render.get_scale(type) -> number`
- `render.load_font(name, size[, flags]) -> FontObject?` (`FontObject:set_size(size)`)
- `render.measure_text(font, [flags,] text) -> vector` (`font`: `FontObject` or `1` Default, `2` Small, `3` Console/Mono, `4` Bold)
- `render.load_image(contents[, size]) -> ImgObject?`, `render.load_image_rgba(rgba, size) -> ImgObject?`, `render.load_image_from_file(path[, size]) -> ImgObject?`
- `render.line(a, b, col[, thickness])`
- `render.rect(a, b, col[, rounding[, no_clamp]])`
- `render.rect_outline(a, b, col[, thickness[, rounding[, no_clamp]]])`
- `render.gradient(a, b, tl, tr, bl, br[, rounding])`
- `render.blur(a, b, strength, alpha[, rounding])`
- `render.shadow(a, b, col[, thickness[, offset[, rounding]]])`
- `render.poly(col, ...)`, `render.poly_line(col, ...)`, `render.poly_blur(opacity, strength, ...)`
- `render.circle(pos, col, radius, start_deg, pct)`, `render.circle_outline(pos, col, radius, start_deg, pct[, thickness])`, `render.circle_gradient(pos, col_outer, col_inner, radius, start_deg, pct)`
- `render.circle_3d(world_pos, col, radius, start_deg, pct[, outline])`, `render.circle_3d_outline(world_pos, col, radius, start_deg, pct[, thickness])`
- `render.text(font, pos, col, flags, text, ...)` (`flags`: `c` center, `r` right-align, `o` outline, `d` drop shadow)
- `render.texture(img, pos[, size[, col[, mode[, rounding]]]])`
- `render.push_clip_rect(a, b[, intersect])`, `render.pop_clip_rect()`
- `render.push_rotation(degrees[, center])`, `render.pop_rotation()`

---

## `entity`

Live Source 2 entity & player inspection backed by Velocity's runtime entity list, player snapshot, and dynamic Linux schema resolver.

- `entity.get_local_player() -> Entity?`
- `entity.get_players([enemies_only[, include_dormant[, callback]]]) -> Entity[]`
- `entity.get(index_or_handle) -> Entity?`
- `entity.get_entities([class_filter[, include_dormant[, callback]]]) -> Entity[]`

### `Entity` properties & methods
- `ent[0] -> cdata (void*)` — raw FFI pointer to the live C++ entity object (re-validated by handle).
- `ent.<SchemaField>` (e.g. `ent.m_iHealth`, `ent.m_iTeamNum`, `ent.m_bIsScoped`, `ent.m_flFlashDuration`, `ent.m_vecVelocity`, `ent.m_hActiveWeapon`) — dynamically resolved via runtime Source 2 schemas (`systems::schemas::try_lookup`) and read with `memory::safe_read`.
- `:is_valid()`, `:is_player()`, `:is_weapon()`, `:is_dormant()`, `:is_alive()`, `:is_enemy()`, `:is_visible()`
- `:get_index()`, `:get_handle()`, `:get_name()`, `:get_classname()`
- `:get_origin()`, `:get_angles()`, `:get_velocity()`, `:get_eye_position()`
- `:get_bbox() -> { pos1 = vector, pos2 = vector, alpha = number }`
- `:get_bone_position(bone_idx) -> vector?`, `:get_hitbox_position(hitbox_idx) -> vector?`
- `:get_player_weapon() -> Entity?`, `:get_weapon_name() -> string`, `:get_weapon_info() -> { name, ammo, max_ammo }?`
- `:get_player_info() -> { name, team, health, armor, money, ping, scoped, defusing, helmet, defuser, flashed, visible }?`
- `:get_network_state() -> number`

---

## `esp`

Custom player ESP elements rendered over projected player bounds each frame:
- Categories: `esp.enemy`, `esp.team`, `esp.self`.
- `esp.enemy:new_text(name, [preview,] callback) -> ESPGroup`
  - `callback(player_entity)` returns `text[, color]` (return `nil` to hide).
- `esp.enemy:new_bar(name, callback) -> ESPGroup`
  - `callback(player_entity)` returns `{ value = 0..1, text = "...", color = color(...) }` or `value[, text[, color]]`.
- `esp.enemy:new_item(name) -> ESPGroup`
- `ESPGroup` methods: `:get() -> bool`, `:set(bool)`, `:name([new_name]) -> string`, `:create() -> MenuGroup` (sub-settings rendered in **Extensions → Scripts**).

---

## `materials`

Source 2 material lookup and runtime KV3 material creation (`systems::materials`):
- `materials.get(name) -> Material?`
- `materials.get_materials([partial_name[, force_load[, callback]]]) -> Material[]`
- `materials.create(name, kv3_source) -> Material`
- `Material` methods: `:get_name()`, `:is_valid()`, `:get_pointer() -> cdata (void*)`, `:color_modulate(...)`, `:alpha_modulate(a)`, `:var_flag(flag[, v])`, `:shader_param(name[, v])`, `:reset()`.

---

## `network`

HTTP client backed by runtime-loaded `libcurl.so.4`:
- `network.get(url[, headers[, callback]])`
- `network.post(url, data[, headers[, callback]])` (`data` can be a string or Lua table auto-serialized as JSON)
- When `callback(body, status_code, headers)` is passed, the request runs asynchronously on a worker thread (max 8 concurrent, 10s timeout, 4 MiB body limit) and dispatches safely on the render thread (stale callbacks are dropped if the script reloads/unloads).
- When `callback` is omitted, executes synchronously (5s timeout) and returns `body, status_code`.

---

## `ui`

Creates interactive widgets rendered in **Extensions → Scripts** using Velocity's `xui` engine.

- `ui.get_alpha()`, `ui.get_size()`, `ui.get_position()`, `ui.get_mouse_position()`
- `ui.get_binds() -> { { name, category, active, value, key, mode }, ... }`
- `ui.get_style([name]) -> color|table`
- `ui.sidebar([name[, icon]])`, `ui.localize(tab, key[, fallback])`
- `ui.create(group)` / `ui.create(tab, group[, column]) -> MenuGroup`
- `ui.find([tab,] group, item)` (searches script items, with fallback to live built-in `xui::binds` toggles by name)
- `MenuGroup`: `:switch`, `:slider`, `:combo`, `:selectable`, `:color_picker`, `:button`, `:hotkey`, `:input`, `:list`, `:listable`, `:label`, `:texture`.
- `MenuItem`: `:get`, `:set`, `:override`, `:get_override`, `:reset`, `:id`, `:type`, `:list`, `:update`, `:name`, `:tooltip`, `:visibility`, `:disabled`, `:set_callback`, `:unset_callback`, `:color_picker`, `:create`, `:parent`.

---

## `events`

Index `events.<name>` to get an `EventHandle` (`:set(fn)`, `:unset(fn)`, `:call(...)`, or `events.<name>(fn[, state])`).
Built-in & game events: `render`, `shutdown`, `config_state`, `level_init`, `round_start`, `round_end`, `player_hurt`, `player_death`, `weapon_fire`, `bullet_impact`, plus custom events.

---

## `utils`, `common`, `files`, `json`, `db`, `cvar`, `globals`, `panorama`

- **`utils`** (Windows `.dll` module names like `"client.dll"` auto-map to Linux `"libclient.so"`):
  - `utils.opcode_scan(module, signature[, offset]) -> cdata (void*)?`
  - `utils.create_interface(module, interface_name) -> cdata (void*)?`
  - `utils.get_module_base(module) -> cdata (void*)?`
  - `utils.get_export(module, symbol) -> cdata (void*)?`
  - `utils.get_vtable(module, class_name) -> cdata (void*)?`
  - `utils.get_netvar_offset(class_name, prop_name) -> number?`
  - `utils.get_vfunc(index, ctype) -> fn(this_ptr, ...)`
  - `utils.get_vfunc(module, interface_name, index, ctype) -> fn(...)`
  - `utils.trace_line(from, to[, skip[, mask[, layer]]]) -> Trace`
  - `utils.trace_hull(from, to, mins, maxs[, skip[, mask[, layer]]]) -> Trace` (`start_pos`, `end_pos`, `fraction`, `all_solid`, `start_solid`, `hit`, `plane.normal`, `entity`, `:did_hit()`, `:did_hit_world()`, `:did_hit_non_world()`, `:is_visible()`)
  - `utils.net_channel() -> table`
  - `utils.console_exec(cmd, ...)`, `utils.execute_after(delay, fn, ...)`, `utils.random_int(min, max)`, `utils.random_float(min, max)`, `utils.random_seed(seed)`
- **`common`**: `get_date`, `get_unixtime`, `get_timestamp`, `get_system_time`, `get_product_version`, `get_game_directory`, `get_map_data`, `get_username`, `get_config_name`, `get_active_scripts`, `get_mouse_wheel_delta`, `reload_script`, `unload_script`, `add_event`, `add_notify`, `is_button_down`, `is_button_released`, `get_clipboard`, `set_clipboard`, `is_in_thirdperson`, `play_sound`, `get_camera_position`, `get_camera_angles`, `get_fps`.
- **`files`**: `create_folder`, `read`, `write`, `get_crc32`.
- **`json`**: `parse`, `stringify`.
- **`db`**: persistent per-script JSON key-value store (`db.my_key = { a = 1 }`).
- **`cvar`**: `cvar.<name>:int([v])`, `:float([v])`, `:string([v])`, `:call(...)`.
- **`globals`**: `curtime`, `realtime`, `frametime`, `absoluteframetime`, `framecount`, `tickinterval`, `tickcount`, `max_players`, `is_connected`, `is_in_game`.
- **`panorama`**: `panorama.loadstring(js_code[, panel])`.
