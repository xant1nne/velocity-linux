-- Velocity Route Lab. Load from Extensions -> Scripts.
-- Speed and distance use Source 2 world units. Time is monotonic wall time.
-- Keep a built-in HUD or visual active if this host skips drawing with the menu closed.
local title = "Route Lab"
local interval, graph_window, trail_window, run_limit = 0.05, 6, 5, 120
local capacity = math.ceil(graph_window / interval) + 2
local prefs = db.route_lab_preferences
local best = db.route_lab_peaks
if type(prefs) ~= "table" then prefs = {} end
if type(best) ~= "table" then best = {} end

local function flag(key, fallback)
    if type(prefs[key]) == "boolean" then return prefs[key] end
    return fallback
end

local function bounded(value, low, high, fallback)
    return math.isfinite(value) and math.clamp(value, low, high) or fallback
end

ui.sidebar(title)
local display = ui.create(title, "Display", 1)
local capture = ui.create(title, "Recording", 2)
local hud = display:switch("Show HUD", flag("hud", true))
local trail = display:switch("World trail while recording", flag("trail", true))
local blur = display:switch("Frosted background", flag("blur", false))
local corners = {"Top left", "Top right", "Bottom left", "Bottom right"}
local corner = display:combo("HUD position", corners)
corner:set("Bottom right")
for _, option in ipairs(corners) do
    if prefs.corner == option then corner:set(option) end
end
local width = display:slider("HUD width", 265, 460, bounded(prefs.width, 265, 460, 320), 1, " px")
local accent = display:color_picker("Accent", color.from_int32(bounded(prefs.accent, 0, 4294967295, 0xFFEDDA69)))
ui.bind_visibility(hud, blur)
ui.bind_visibility(hud, corner)
ui.bind_visibility(hud, width)

local auto = capture:switch("Arm on round start", flag("auto", false))
local hotkey = capture:hotkey("Start / stop key", math.floor(bounded(prefs.hotkey, 0, 511, 0)))
local status = capture:label("Ready to record")
status:tooltip("Start arms the recorder. Timing starts when the local player moves.")

local function save_preferences()
    db.route_lab_preferences = {
        hud = hud:get(), trail = trail:get(), blur = blur:get(), corner = corner:get(),
        width = width:get(), accent = accent:get():to_int32(), auto = auto:get(), hotkey = hotkey:get()
    }
end

local save_later, cancel_save = time.debounce(0.35, save_preferences)
for _, widget in ipairs({hud, trail, blur, corner, width, accent, auto, hotkey}) do
    widget:set_callback(save_later)
end

local graph, next_sample, graph_count = {}, 1, 0
local live = {speed = 0, fps = 0, map = "", connected = false}
local arm, run, last
local displayed_speed = 0

local function set_status(text)
    if status:get() ~= text then status:set(text) end
end

local function clear_graph()
    graph, next_sample, graph_count = {}, 1, 0
    live.speed, displayed_speed = 0, 0
end

local function finish(reason, quiet)
    arm = nil
    if not run then
        set_status("Ready to record")
        return
    end

    local done = run
    run = nil
    if #done.points < 2 then
        set_status("No movement recorded")
        return
    end

    done.reason = reason
    last = done
    local map_best = best[done.map]
    if done.map ~= "" and (not math.isfinite(map_best) or done.peak > map_best) then
        best[done.map] = math.round(done.peak)
        db.route_lab_peaks = best
    end
    set_status(string.format("Saved run  |  %.1fs  |  peak %.0f u/s", done.elapsed, done.peak))
    if not quiet then
        common.add_notify(title, string.format("%s · %.1fs · peak %.0f u/s", reason, done.elapsed, done.peak), 3)
    end
end

local function toggle_recording()
    if run or arm then
        finish("Stopped")
    else
        arm = true
        set_status("Armed  |  start moving")
    end
end

capture:button("Start / stop", toggle_recording)
capture:button("Copy last route JSON", function()
    if not last then
        common.add_notify(title, "Record a route first.", 2)
        return
    end
    local route = {}
    for i, point in ipairs(last.points) do
        route[i] = {
            t = math.round(point.t - last.started, 3), x = math.round(point.origin.x, 2),
            y = math.round(point.origin.y, 2), z = math.round(point.origin.z, 2),
            speed = math.round(point.speed, 1), segment = point.segment
        }
    end
    local report = json.stringify({
        version = 1, map = last.map, duration = math.round(last.elapsed, 3),
        distance = math.round(last.distance, 1), peak = math.round(last.peak, 1),
        sample_interval = interval, reason = last.reason, route = route
    })
    local copied = common.set_clipboard(report)
    common.add_notify(title, copied and "Route JSON copied." or "Clipboard unavailable.", 2)
end)

local function set_map(name)
    if type(name) ~= "string" or name == "" or name == live.map then return end
    -- Keep an armed recorder when the map name first resolves.
    if live.map ~= "" then
        finish("Map changed", true)
        clear_graph()
    end
    live.map = name
    if run and run.map == "" then run.map = name end
end

local function sample()
    local now = time.now()
    live.connected = globals.is_in_game
    local player = live.connected and entity.get_local_player() or nil
    if not player or not player:is_valid() or not player:is_alive() then
        if run then finish(live.connected and "Player unavailable" or "Left game") end
        if graph_count > 0 then clear_graph() end
        live.handle = nil
        return
    end

    local handle = player:get_handle()
    if live.handle and live.handle ~= handle then
        finish("Player changed", true)
        clear_graph()
    end
    live.handle = handle

    local origin, velocity = player:get_origin(), player:get_velocity()
    if not origin or not velocity or not origin:is_finite() or not velocity:is_finite() then return end
    local speed = velocity:length2d()
    if not math.isfinite(speed) then return end
    live.speed = speed

    graph[next_sample] = {t = now, speed = speed}
    next_sample, graph_count = next_sample % capacity + 1, math.min(graph_count + 1, capacity)

    if arm and speed >= 12 then
        run = {
            map = live.map, started = now, elapsed = 0, distance = 0,
            peak = speed, points = {}, segment = 1
        }
        arm = nil
        set_status("Recording route")
    end
    if not run then return end

    local previous = run.points[#run.points]
    if previous then
        local dt = now - previous.t
        local step = origin:dist2d(previous.origin)
        -- Skip long gaps and jumps inconsistent with the sampled motion.
        local possible_step = math.max(32, (math.max(speed, previous.speed) + 160) * dt * 2)
        if dt > 0 and dt < 0.25 and step <= possible_step and math.abs(origin.z - previous.origin.z) < 96 then
            run.distance = run.distance + step
        else
            run.segment = run.segment + 1
        end
    end

    run.elapsed, run.peak = now - run.started, math.max(speed, run.peak)
    run.points[#run.points + 1] = {t = now, speed = speed, origin = origin, segment = run.segment}
    if run.elapsed >= run_limit or #run.points >= math.ceil(run_limit / interval) + 1 then
        finish("Time limit")
    end
end

local stop_sampling = time.every(interval, sample)
local stop_status = time.every(0.5, function()
    local fps = common.get_fps()
    if math.isfinite(fps) then live.fps = animation.damp(live.fps, fps, 0.45, 0.5) end
    live.ping = nil
    if not globals.is_in_game then
        if live.map ~= "" then
            finish("Left game", true)
            live.map = ""
        end
        return
    end
    local map = common.get_map_data()
    if map then set_map(map.name) end
    local link = utils.net_channel()
    -- The native adapter returns zero for an unavailable ping.
    if link and math.isfinite(link.latency) and link.latency > 0 then
        live.ping = math.round(link.latency * 1000)
    end
end)

local text, dim = color("EDF2FA"), color("96A8C0")
local surface, edge = color("0D1623F0"), color("33445ADA")
local grid, chart_background = color("52667A45"), color("090F19BB")
local hot, cold = color("FFB061"), color("5A8CFF")

local function draw_trail(now, ink)
    if not run or not trail:get() then return end
    local points = run.points
    for i = math.max(2, #points - math.ceil(trail_window / interval)), #points do
        local first, second = points[i - 1], points[i]
        local age = now - second.t
        if age < trail_window and first.segment == second.segment then
            local a = render.world_to_screen(first.origin + vector(0, 0, 2))
            local b = render.world_to_screen(second.origin + vector(0, 0, 2))
            if a and b and a:dist2d(b) < 550 then
                local tint = ink:lerp(hot, math.saturate(second.speed / 450))
                render.line(a, b, tint:fade((1 - age / trail_window) ^ 1.35), 2)
            end
        end
    end
end

local function draw_graph(origin, size, now, ink)
    local bounds = origin + size
    render.rect(origin, bounds, chart_background, 5)
    local ceiling = 320
    for i = 1, graph_count do
        local point = graph[(next_sample - graph_count + i - 2) % capacity + 1]
        if now - point.t <= graph_window then ceiling = math.max(ceiling, point.speed) end
    end
    ceiling = math.ceil(ceiling / 100) * 100
    for i = 1, 3 do
        local y = origin.y + size.y * i / 4
        render.line(vector(origin.x, y), vector(bounds.x, y), grid)
    end
    render.with_clip(origin, bounds, function()
        local previous, previous_time
        for i = 1, graph_count do
            local point = graph[(next_sample - graph_count + i - 2) % capacity + 1]
            local age = now - point.t
            if age <= graph_window then
                local v = math.saturate(point.speed / ceiling)
                local xy = origin + vector(size.x * (1 - age / graph_window), size.y * (1 - v))
                if previous and point.t - previous_time < 0.25 then
                    render.line(previous, xy, cold:lerp(ink, math.saturate(v * 1.4)), 2)
                end
                previous, previous_time = xy, point.t
            end
        end
    end)
    render.text(2, origin + vector(6, 3), dim, "", string.format("%d u/s", ceiling))
    render.text(2, bounds + vector(-6, -16), dim, "r", "6s")
end

local function draw_panel(now, ink)
    local screen = render.screen_size()
    local w, h, margin = math.min(width:get(), screen.x - 28), 168, 14
    if w < 250 or screen.y < h + margin * 2 then return end
    local side = corner:get()
    local x = (side == "Top right" or side == "Bottom right") and screen.x - w - margin or margin
    local y = (side == "Bottom left" or side == "Bottom right") and screen.y - h - margin or margin
    local a, b = vector(x, y), vector(x + w, y + h)
    if blur:get() then render.blur(a, b, 1, 0.8, 9) end
    render.rect(a, b, surface, 9)
    render.rect_outline(a, b, edge, 1, 9)
    render.gradient(a + vector(10, 2), vector(b.x - 10, a.y + 4), ink, cold, ink, cold, 1)

    local function line(font, dx, dy, col, str, align)
        render.text(font, a + vector(dx, dy), col, align or "", str)
    end

    line(4, 12, 10, text, title)
    local state, state_color
    if run then
        state, state_color = "REC", hot:fade(0.68 + 0.32 * math.sin(now * 5) ^ 2)
    elseif arm then
        state, state_color = "ARMED", ink
    else
        state, state_color = live.connected and "LIVE" or "OFFLINE", dim
    end
    line(2, w - 12, 12, state_color, state, "r")

    displayed_speed = animation.damp(displayed_speed, live.speed, 0.075, time.delta())
    line(4, 12, 31, ink, string.format("%.0f u/s", displayed_speed))
    local past = run or (last and last.map == live.map and last)
    local peak = run and run.peak or best[live.map]
    local peak_text = math.isfinite(peak) and string.format("%s  %.0f", run and "peak" or "map best", peak) or "peak  —"
    line(2, w - 12, 35, dim, peak_text, "r")

    draw_graph(a + vector(12, 59), vector(w - 24, 62), now, ink)
    local clock = past and string.format("%.1fs  ·  %.0f u", past.elapsed, past.distance) or "Ready"
    line(2, 12, 128, text, clock)
    line(2, w - 12, 128, dim, live.map ~= "" and live.map:sub(1, 24) or "—", "r")
    local stats = string.format("%.0f FPS  ·  %s", live.fps, live.ping and (live.ping .. " ms") or "ping —")
    line(2, 12, 146, dim, stats)
end

events.level_init:set(function(event) set_map(event.mapname) end)
events.round_start:set(function()
    if run then finish("New round", true) end
    clear_graph()
    if auto:get() and not arm then
        arm = true
        set_status("Armed  |  start moving")
    end
end)
events.round_end:set(function() finish("Round ended", true) end)

local previous_key, was_down = hotkey:get(), false
events.render:set(function()
    local key = hotkey:get()
    local down = key > 0 and common.is_button_down(key)
    if key == previous_key and down and not was_down and not ui.is_open() then toggle_recording() end
    previous_key, was_down = key, down
    if not hud:get() and not trail:get() then return end
    local now, ink = time.now(), accent:get()
    draw_trail(now, ink)
    if hud:get() then draw_panel(now, ink) end
end)

events.shutdown:set(function()
    stop_sampling()
    stop_status()
    cancel_save()
    save_preferences()
    finish("Script unloaded", true)
end)

print("Route Lab loaded. Start a run in Extensions > Scripts.")
