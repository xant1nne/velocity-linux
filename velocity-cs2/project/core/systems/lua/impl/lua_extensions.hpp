#pragma once

namespace velocity::lua::detail {
	inline constexpr char extensions[] = R"lua(
local V, C = vector, color
local v, c = getmetatable(V()).__methods, getmetatable(C()).__methods
local clamp, sqrt, abs, floor = math.clamp, math.sqrt, math.abs, math.floor
local function finite(n)
    return type(n) == "number" and n > -math.huge and n < math.huge
end
local function steps(n, default)
    n = n or default
    assert(finite(n), "expected a finite segment count")
    return clamp(floor(n), 1, 256)
end

math.isfinite = finite
function math.saturate(x) return clamp(x, 0, 1) end
function math.lerp(a, b, t) return a + (b - a) * t end
function math.inverse_lerp(a, b, x) return a == b and 0 or (x - a) / (b - a) end
function math.smoothstep(a, b, x)
    local t = math.saturate(math.inverse_lerp(a, b, x))
    return t * t * (3 - 2 * t)
end
function math.approach(a, b, step)
    step = abs(step)
    return a + clamp(b - a, -step, step)
end
function math.round(x, places)
    local k = 10 ^ clamp(floor(places or 0), -12, 12)
    return (x < 0 and -1 or 1) * floor(abs(x) * k + 0.5) / k
end
function math.wrap(x, lo, hi)
    assert(hi > lo, "empty interval")
    return lo + (x - lo) % (hi - lo)
end

function v:is_finite() return finite(self.x) and finite(self.y) and finite(self.z) end
function v:is_zero(epsilon)
    local e = epsilon or 0
    return abs(self.x) <= e and abs(self.y) <= e and abs(self.z) <= e
end
function v:rotated_2d(degrees, pivot)
    local r = math.rad(degrees)
    local cos, sin = math.cos(r), math.sin(r)
    local x, y = pivot and pivot.x or 0, pivot and pivot.y or 0
    local dx, dy = self.x - x, self.y - y
    return V(x + dx * cos - dy * sin, y + dx * sin + dy * cos, self.z)
end
function v:rounded(n) return V(math.round(self.x,n), math.round(self.y,n), math.round(self.z,n)) end
function v:project_onto(axis)
    local d = axis:lengthsqr()
    return d == 0 and V() or axis:scaled(self:dot(axis) / d)
end
function v:reflect(normal) return self - self:project_onto(normal) * 2 end
function v:angle_between(other)
    local d = self:length() * other:length()
    if d == 0 then return nil end
    return math.deg(math.acos(clamp(self:dot(other) / d, -1, 1)))
end
function v:inside_rect(a,b)
    return self.x >= a.x and self.x < b.x and self.y >= a.y and self.y < b.y
end
function V.from_polar(radius, degrees)
    local r = math.rad(degrees)
    return V(radius * math.cos(r), radius * math.sin(r))
end
function C.from_hsv(...) return C():as_hsv(...) end
function C.from_hsl(...) return C():as_hsl(...) end
function C.from_fraction(...) return C():as_fraction(...) end
function C.from_int32(n) return C():as_int32(n) end
function c:with_alpha(a) return C(self.r, self.g, self.b, a) end
function c:fade(t) return self:with_alpha(self.a * math.saturate(t)) end
function c:inverted() return C(255-self.r, 255-self.g, 255-self.b, self.a) end
local function linear(channel)
    local x = channel / 255
    if x <= 0.04045 then return x / 12.92 end
    return ((x + 0.055) / 1.055) ^ 2.4
end
function c:luminance()
    return 0.2126 * linear(self.r) + 0.7152 * linear(self.g) + 0.0722 * linear(self.b)
end
function c:contrast(other)
    local a, b = self:luminance(), other:luminance()
    return (math.max(a,b) + 0.05) / (math.min(a,b) + 0.05)
end
function C.gradient(stops, t)
    local n = #stops
    assert(n > 0 and finite(t), "expected color stops and a finite position")
    local x = math.saturate(t) * (n - 1)
    local i = floor(x) + 1
    return stops[i]:lerp(stops[math.min(n,i+1)], x - floor(x))
end

time = {}
function time.now() return globals.realtime end
function time.delta() return globals.frametime end
function time.frame() return globals.framecount end
time.after, time.cancel = utils.execute_after, utils.cancel_timer
function time.every(seconds, fn)
    assert(finite(seconds) and seconds > 0 and type(fn) == "function", "invalid interval")
    local id, stopped, count = nil, false, 0
    local function cancel()
        if stopped then return false end
        stopped = true
        if id then time.cancel(id) end
        return true
    end
    local function tick()
        id, count = nil, count + 1
        if fn(count) == false then stopped = true end
        if not stopped then id = time.after(seconds, tick) end
    end
    id = time.after(seconds, tick)
    return cancel
end
function time.debounce(seconds, fn)
    assert(type(fn) == "function", "expected callback")
    local id
    local function cancel()
        if not id then return false end
        local old = id
        id = nil
        return time.cancel(old)
    end
    local function invoke(...) id = nil return fn(...) end
    return function(...) cancel() id = time.after(seconds, invoke, ...) end, cancel
end

local event = getmetatable(events.render).__index
function event:once(fn)
    assert(type(fn) == "function", "expected callback")
    local called = false
    local function handler(...)
        if called then return end
        called = true
        self:unset(handler)
        return fn(...)
    end
    self:set(handler)
    return handler
end
function event:subscribe(fn)
    self:set(fn)
    return function() self:unset(fn) end
end

animation = {}
function animation.linear(t) return t end
function animation.out_cubic(t) return 1 - (1 - t)^3 end
function animation.in_out_sine(t) return (1 - math.cos(math.pi*t)) / 2 end
function animation.damp(a, b, half_life, dt)
    dt = math.max(0, dt or time.delta())
    if half_life <= 0 then return b end
    return math.lerp(a, b, 1 - 2^(-dt/half_life))
end
function animation.tween(a, b, seconds, ease)
    assert(finite(seconds) and seconds >= 0, "invalid duration")
    local start = time.now()
    ease = ease or animation.out_cubic
    return function()
        local t = seconds == 0 and 1 or math.saturate((time.now() - start) / seconds)
        if type(a) == "number" then return math.lerp(a, b, ease(t)), t >= 1 end
        return a:lerp(b, ease(t)), t >= 1
    end
end

function ui.is_open() return ui.get_alpha() > 0.01 end
function ui.is_hovered(a,b) return ui.get_mouse_position():inside_rect(a,b) end
function ui.bounds()
    local a = ui.get_position()
    return a, a + ui.get_size()
end
function ui.bind_visibility(source, target, predicate)
    local function update()
        local value = source:get()
        if predicate then value = predicate(value) end
        target:visibility(not not value)
    end
    source:set_callback(update, true)
    return function() source:unset_callback(update) end
end
function render.screen_center() return render.screen_size() * 0.5 end
function render.triangle(a,b,c,col) render.poly(col,a,b,c) end
function render.triangle_outline(a,b,c,col) render.poly_line(col,a,b,c,a) end
function render.bezier(a,b,c,d,col,n)
    n = steps(n,24)
    local points = {a}
    for i = 1,n do
        local t = i/n
        local u = 1-t
        local x,y,z,w = u*u*u,3*u*u*t,3*u*t*t,t*t*t
        points[i+1] = V(a.x*x+b.x*y+c.x*z+d.x*w, a.y*x+b.y*y+c.y*z+d.y*w)
    end
    render.poly_line(col,points)
end
function render.arc(center, radius, first, last, col, n)
    n = steps(n,32)
    local points = {}
    for i=0,n do
        local r = math.rad(math.lerp(first,last,i/n))
        points[i+1] = V(center.x + radius*math.cos(r), center.y + radius*math.sin(r))
    end
    render.poly_line(col,points)
end
function render.dashed_line(a,b,col,dash,gap,width)
    dash, gap = dash or 5, gap or 3
    assert(finite(dash) and finite(gap) and dash > 0 and gap >= 0, "invalid dash")
    local len = a:dist2d(b)
    if len == 0 then return end
    for i=0,math.min(1023,math.ceil(len/(dash+gap))-1) do
        local x = i*(dash+gap)
        render.line(a:lerp(b,x/len), a:lerp(b,math.min(1,(x+dash)/len)),col,width or 1)
    end
end
function render.progress(a,b,fraction,background,fill,rounding)
    render.rect(a,b,background,rounding)
    local w = (b.x-a.x) * math.saturate(fraction)
    if w > 0 then render.rect(a,V(a.x+w,b.y),fill,math.min(rounding or 0,w/2)) end
end
local function finish(pop, ok, ...)
    pop()
    if not ok then error((...), 0) end
    return ...
end
function render.with_clip(a,b,fn,...)
    render.push_clip_rect(a,b)
    return finish(render.pop_clip_rect,pcall(fn,...))
end
function render.with_rotation(deg,center,fn,...)
    render.push_rotation(deg,center)
    return finish(render.pop_rotation,pcall(fn,...))
end
)lua";
}
