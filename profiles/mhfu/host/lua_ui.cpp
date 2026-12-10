// The mod menus: F2 lists the mods' scenarios, F3 their option pages (on a
// pad SELECT + L and SELECT + R). Drawn in the look of Coded Arms' own
// screens -- dark teal, mint text, the selected row in orange, notched boxes,
// key hints along the bottom and a big title bottom right -- and in the
// game's own font once the game has loaded it (hud font "game").
//
// Lua, run once the mod prelude exists; see MODDING.md ("Menus").

#include "console_lua_internal.hpp"

#include "console.hpp"

#include "lauxlib.h"
#include "lua.h"

#include <string>

namespace vcs::lua_detail {
namespace {

constexpr const char *kUiPrelude = R"LUA(
ui = {}
local pages, scenarios = {}, {}
local W, H = 480, 272
local B = {select = 0x1, start = 0x8, up = 0x10, right = 0x20, down = 0x40, left = 0x80, l = 0x100, r = 0x200,
           triangle = 0x1000, circle = 0x2000, cross = 0x4000, square = 0x8000}
local U = {open = nil, page = 1, sel = 1, top = 1, scen = 1, stop = 1, prev = 0, held = 0, rep = 0,
           t = 0, hits = {}, msg = nil, msg_t = 0, toasts = {}}

-- Coded Arms' menu colours (measured off its pause, options and stage
-- select screens).
ui.colors = {
  backdrop = "#05191ce8", text = "#74f0b0", dim = "#4aa883", faint = "#2a8a6a20",
  box = "#2b6a58a0", box_selected = "#030d0fb0", orange = "#ffa531",
  amber = "#ebb24a", amber_text = "#18170f", tab = "#3b8a5f", tab_text = "#8cf0bc",
  title = "#7df5b5", key = "#c9d1cd", key_text = "#0d1313", stripe = "#1e5a4c90", warn = "#ffa531",
}
local C = ui.colors
ui.font = "game"   -- the game's font where it is loaded; the default font otherwise

function ui.text(x, y, s, size, colour, align, font)
  hud.text(x, y, s, size, colour, align, font or ui.font)
end
function ui.text_width(s, size, font) return hud.text_width(s, size, font or ui.font) end
local T, TW = ui.text, ui.text_width

-- A right triangle with its right angle at corner ("br", "bl", "tr", "tl"):
-- drawn in thin slices, as the HUD only has rectangles.
function ui.triangle(x, y, size, colour, corner)
  local n = math.max(2, math.floor(size * 2))
  local step = size / n
  for i = 0, n - 1 do
    local len = size * (i + 0.5) / n
    local yy = (corner == "br" or corner == "bl") and (y + i * step) or (y + size - (i + 1) * step)
    local xx = (corner == "br" or corner == "tr") and (x + size - len) or x
    hud.rect(xx, yy, len, step + 0.05, colour)
  end
end

-- A box with its bottom right corner cut off, like the game's.
function ui.box(x, y, w, h, colour, notch)
  notch = notch or math.min(4, h * 0.3)
  hud.rect(x, y, w, h - notch, colour)
  hud.rect(x, y + h - notch, w - notch, notch, colour)
  ui.triangle(x + w - notch, y + h - notch, notch, colour, "tl")
end

-- A key cap ("ENTER", "ESC", ...) as in the game's L / R hints.
function ui.keycap(x, y, label, size)
  size = size or 8
  local w = math.max(size + 3, TW(label, size) + 5)
  hud.rect(x, y, w, size + 4, C.key)
  hud.rect(x, y + size + 3, w, 1, "#7d8682")
  T(x + w / 2, y + 2, label, size, C.key_text, "center")
  return w
end

local function call(fn, ...)
  local ok, err = pcall(fn, ...)
  if not ok then ui.message("error: " .. tostring(err), 6) end
  return ok
end
local function val(x, ...) if type(x) == "function" then return x(...) end return x end

-- Fit text to a width, ending in "..." when cut.
local function fit(s, size, width)
  if TW(s, size) <= width then return s end
  while #s > 1 and TW(s .. "...", size) > width do s = s:sub(1, -2) end
  return s .. "..."
end

local function wrap(s, size, width)
  local lines = {}
  for para in (s .. "\n"):gmatch("(.-)\n") do
    local line = ""
    for word in para:gmatch("%S+") do
      local try = line == "" and word or (line .. " " .. word)
      if TW(try, size) > width and line ~= "" then lines[#lines + 1] = line; line = word else line = try end
    end
    lines[#lines + 1] = line
  end
  return lines
end

---------------------------------------------------------------------------
-- Registration

local function put(list, entry)
  for i, e in ipairs(list) do if e.id == entry.id then list[i] = entry; return entry end end
  list[#list + 1] = entry
  return entry
end

-- ui.page{id, title, items = {...} or function, help}: a tab of the F3 menu.
-- An item: {label, value, help, run, left, right, close, enabled}; value and
-- help may be functions, run/left/right are called on cross / left / right,
-- close = true closes the menu after run.
function ui.page(p)
  assert(type(p) == "table" and p.id and p.items, "ui.page{id = ..., title = ..., items = {...}}")
  p.title = p.title or p.id
  return put(pages, p)
end

-- ui.scenario{id, title, subtitle, text, image, start, available}: an entry
-- of the F2 list. available() returns ok [, reason]; without it a scenario
-- needs a stage to be running (anywhere = true lifts that).
function ui.scenario(s)
  assert(type(s) == "table" and s.id and s.start, "ui.scenario{id = ..., title = ..., start = function() end}")
  s.title = s.title or s.id
  return put(scenarios, s)
end

function ui.remove(id)
  for _, list in ipairs({pages, scenarios}) do
    for i = #list, 1, -1 do if list[i].id == id then table.remove(list, i) end end
  end
end

function ui.is_open() return U.open ~= nil end
function ui.which() return U.open end

-- A line at the foot of an open menu (errors, "not now" reasons).
function ui.message(text, seconds) U.msg = text; U.msg_t = seconds or 3 end

-- A short notice over the game, also with the menus closed.
function ui.toast(text, seconds)
  table.insert(U.toasts, 1, {text = text, t = seconds or 3})
  if #U.toasts > 4 then table.remove(U.toasts) end
end

function ui.open(which, id)
  which = which or "menu"
  if which == "menu" and id then
    for i, p in ipairs(pages) do if p.id == id then if U.page ~= i then U.page, U.sel, U.top = i, 1, 1 end end end
  elseif which == "scenarios" and id then
    for i, s in ipairs(scenarios) do if s.id == id then U.scen = i end end
  end
  U.open = which
  U.msg = nil
  input.capture(true)
  U.prev = input.buttons()
  U.held, U.rep = 0, 0
end

function ui.close()
  U.open = nil
  input.capture(false)
  U.prev = input.buttons()
end

function ui.toggle(which)
  if U.open == which then ui.close() else ui.open(which) end
end

hook.add("key", "__ui", function(key)
  if key == "f2" then ui.toggle("scenarios") elseif key == "f3" then ui.toggle("menu") end
end)

command.add("mods_menu", function(id) ui.toggle("menu") end, "the mod menu (F3)")
command.add("scenarios", function() ui.toggle("scenarios") end, "the mod scenarios (F2)")

---------------------------------------------------------------------------
-- Input

local function take_buttons(dt)
  local b = input.buttons()
  local p = b & ~U.prev
  U.prev = b
  -- Held directions repeat.
  local dirs = b & (B.up | B.down | B.left | B.right)
  if dirs ~= 0 and dirs == U.held then
    U.rep = U.rep + dt
    if U.rep > 0.35 then U.rep = 0.27; p = p | dirs end
  else
    U.rep = 0
  end
  U.held = dirs
  return p, b
end

local function hit(x, y, w, h, hover, click)
  U.hits[#U.hits + 1] = {x = x, y = y, w = w, h = h, hover = hover, click = click}
end

local function mouse()
  local px, py = input.pointer()
  if px and (px ~= U.px or py ~= U.py) then
    U.px, U.py = px, py
    for _, h in ipairs(U.hits) do
      if h.hover and px >= h.x and px < h.x + h.w and py >= h.y and py < h.y + h.h then h.hover(px, py) end
    end
  end
  local cx, cy = input.click()
  if cx then
    for i = #U.hits, 1, -1 do
      local h = U.hits[i]
      if h.click and cx >= h.x and cx < h.x + h.w and cy >= h.y and cy < h.y + h.h then h.click(cx, cy); break end
    end
  end
end

local function items_of(page)
  if not page then return {} end
  local ok, items = pcall(val, page.items)
  if not ok then ui.message("error: " .. tostring(items), 6); return {} end
  return items or {}
end

local function activate(item)
  if item.enabled and not val(item.enabled) then ui.message(val(item.why) or "Not available now."); return end
  if item.run then
    if call(item.run) and item.close then ui.close() end
  elseif item.right then
    call(item.right)
  end
end

local function switch_page(d)
  if #pages < 2 then return end
  U.page = (U.page - 1 + d) % #pages + 1
  U.sel, U.top = 1, 1
end

local function menu_input(p)
  local items = items_of(pages[U.page])
  if U.sel > #items then U.sel = math.max(1, #items) end
  if (p & B.l) ~= 0 then switch_page(-1) end
  if (p & B.r) ~= 0 then switch_page(1) end
  if #items > 0 then
    if (p & B.up) ~= 0 then U.sel = (U.sel - 2) % #items + 1 end
    if (p & B.down) ~= 0 then U.sel = U.sel % #items + 1 end
    local item = items[U.sel]
    if (p & B.left) ~= 0 and item.left then call(item.left) end
    if (p & B.right) ~= 0 and item.right then call(item.right) end
    if (p & B.cross) ~= 0 then activate(item) end
  end
  if (p & (B.circle | B.triangle)) ~= 0 then ui.close() end
end

local function scenario_ready(s)
  if s.available then
    local ok, why = s.available()
    return ok, why
  end
  if not s.anywhere and not game.player() then
    return false, "Start a stage first: a scenario takes over the stage you are in."
  end
  return true
end

local function start_scenario(s)
  local ok, why = scenario_ready(s)
  if not ok then ui.message(why or "Not available now."); return end
  ui.close()
  local done, err = pcall(s.start)
  if not done then ui.toast("error: " .. tostring(err), 6) end
end

local function scen_input(p)
  local n = #scenarios
  if n > 0 then
    if (p & (B.left | B.up | B.l)) ~= 0 then U.scen = (U.scen - 2) % n + 1 end
    if (p & (B.right | B.down | B.r)) ~= 0 then U.scen = U.scen % n + 1 end
    if (p & B.cross) ~= 0 then start_scenario(scenarios[U.scen]) end
  end
  if (p & (B.circle | B.triangle)) ~= 0 then ui.close() end
end

---------------------------------------------------------------------------
-- Drawing

local function backdrop()
  hud.rect(0, 0, W, H, C.backdrop)
  -- Code drifting past, as behind the game's menus.
  for i = 1, 22 do
    local seed = i * 7919
    local speed = 5 + (i % 4) * 3
    local x = (seed % 500 + U.t * speed) % 540 - 30
    local y = (seed * 13 + i * 37) % 250
    T(x, y, tostring(seed % 10), 16 + (i % 3) * 10, C.faint)
  end
  -- Bars across the top and bottom edges.
  for i = 0, 2 do
    hud.rect(24 + i * 22, 3 + i * 4, W - 48 - i * 44, 2, C.stripe)
  end
  hud.rect(0, H - 22, W, 22, "#0a2a2c90")
end

local function prompts(list)
  local x, y = 8, H - 17
  for _, p in ipairs(list) do
    local x0 = x
    for _, k in ipairs(p.keys) do x = x + ui.keycap(x, y, k, 7) + 2 end
    T(x + 1, y + 1, p.text, 10, C.text)
    x = x + TW(p.text, 10) + 10
    if p.click then hit(x0, y - 2, x - x0, 16, nil, p.click) end
  end
end

local function big_title(s, colour)
  T(W - 8, H - 17, s, 11, colour or C.title, "right", ui.font == "game" and "game_title" or nil)
end

local function message_line(y)
  if U.msg then
    T(W / 2, y, U.msg, 9, C.warn, "center")
    return true
  end
end

local function dots(x, y, colour)
  for i = 0, 2 do for j = 0, 2 do
    if not (i == 2 and j == 0) then hud.rect(x + i * 2.6, y + j * 2.6, 2, 2, colour) end
  end end
end

local function draw_menu()
  backdrop()
  local page = pages[U.page]
  if not page then
    T(W / 2, 110, "NO MOD MENUS", 16, C.text, "center")
    T(W / 2, 134, "Mods add theirs with ui.page{...} (see MODDING.md).", 9, C.dim, "center")
    prompts({{keys = {"ESC"}, text = "Back", click = ui.close}})
    big_title("Mod menu")
    return
  end
  -- Page tabs.
  local n = #pages
  local tw = math.min(104, (W - 64 - (n - 1) * 4) / n)
  local tx = (W - (n * tw + (n - 1) * 4)) / 2
  if n > 1 then
    ui.keycap(tx - 16, 13, "Q", 7)
    ui.keycap(tx + n * tw + (n - 1) * 4 + 4, 13, "E", 7)
  end
  for i, p in ipairs(pages) do
    local x = tx + (i - 1) * (tw + 4)
    local sel = i == U.page
    ui.box(x, 10, tw, 17, sel and C.amber or C.tab, 4)
    if sel then ui.triangle(x + tw - 2.5, 10 + 17 - 2.5, 4, C.orange, "br") end
    local name, size = val(p.title):upper(), 11
    while size > 8 and TW(name, size) > tw - 8 do size = size - 1 end
    T(x + tw / 2, 13 + (11 - size) / 2, fit(name, size, tw - 8), size, sel and C.amber_text or C.tab_text, "center")
    hit(x, 10, tw, 17, nil, function() if U.page ~= i then U.page, U.sel, U.top = i, 1, 1 end end)
  end
  -- Rows.
  local items = items_of(page)
  local row_y, row_h, gap = 36, 15, 3
  local visible = math.floor((214 - row_y) / (row_h + gap))
  if U.sel < U.top then U.top = U.sel end
  if U.sel >= U.top + visible then U.top = U.sel - visible + 1 end
  U.top = math.max(1, math.min(U.top, math.max(1, #items - visible + 1)))
  local lx, lw, vx, vw = 30, 150, 184, 266
  local help
  for i = U.top, math.min(#items, U.top + visible - 1) do
    local item = items[i]
    local y = row_y + (i - U.top) * (row_h + gap)
    local sel = i == U.sel
    local enabled = not item.enabled or val(item.enabled)
    local colour = sel and C.orange or (enabled and C.text or C.dim)
    hud.rect(lx, y, lw, row_h, sel and C.box_selected or C.box)
    T(lx + 6, y + 2, fit(tostring(val(item.label)):upper(), 11, lw - 10), 11, colour)
    ui.box(vx, y, vw, row_h, sel and C.box_selected or C.box, 4)
    local value = val(item.value)
    local text = value ~= nil and tostring(value) or val(item.help)
    if item.left or item.right then
      T(vx + 5, y + 2, "<", 11, colour)
      T(vx + vw - 6, y + 2, ">", 11, colour, "right")
      T(vx + vw / 2, y + 2, fit(tostring(text or ""), 11, vw - 30), 11, colour, "center")
    elseif text then
      T(vx + 8, y + 2, fit(tostring(text), value ~= nil and 11 or 10, vw - 16), value ~= nil and 11 or 10,
        value ~= nil and colour or (sel and C.orange or C.dim))
    end
    if sel then help = value ~= nil and val(item.help) or nil end
    hit(lx, y, vx + vw - lx, row_h, function() U.sel = i end, function(cx)
      U.sel = i
      if cx >= vx and cx < vx + 26 and item.left then call(item.left)
      elseif cx >= vx + vw - 26 and item.right then call(item.right)
      else activate(item) end
    end)
  end
  -- Scroll marks.
  if U.top > 1 then ui.triangle(lx + lw / 2 - 4, row_y - 6, 4, C.text, "br"); ui.triangle(lx + lw / 2, row_y - 6, 4, C.text, "bl") end
  if U.top + visible - 1 < #items then
    local y = row_y + visible * (row_h + gap) - 1
    ui.triangle(lx + lw / 2 - 4, y, 4, C.text, "tr"); ui.triangle(lx + lw / 2, y, 4, C.text, "tl")
  end
  -- Help line.
  local y = 222
  if not message_line(y) then
    help = help or val(page.help)
    if help then
      dots(lx, y + 1, C.text)
      T(lx + 12, y, fit(help, 10, W - lx - 40), 10, C.text)
    end
  end
  local item = items[U.sel]
  local list = {}
  if item and (item.left or item.right) then list[#list + 1] = {keys = {"<", ">"}, text = "Change"} end
  list[#list + 1] = {keys = {"ENTER"}, text = "OK", click = function() if item then activate(item) end end}
  list[#list + 1] = {keys = {"ESC"}, text = "Back", click = ui.close}
  if n > 1 then list[#list + 1] = {keys = {"Q", "E"}, text = "Page"} end
  prompts(list)
  big_title("Mod menu")
end

local function draw_scenarios()
  backdrop()
  local n = #scenarios
  if n == 0 then
    T(W / 2, 110, "NO SCENARIOS", 16, C.text, "center")
    T(W / 2, 134, "Mods add theirs with ui.scenario{...} (see MODDING.md).", 9, C.dim, "center")
    prompts({{keys = {"ESC"}, text = "Back", click = ui.close}})
    big_title("Scenarios")
    return
  end
  U.scen = math.max(1, math.min(U.scen, n))
  local s = scenarios[U.scen]
  T(10, 9, ("Scenario %03d/%03d <LEFT:prev RIGHT:next>"):format(U.scen, n), 11, C.text)
  -- Header.
  -- The game's "<- SECTOR -> 01": an arrow drawn, as the big face has none.
  local head = (val(s.subtitle) or "SCENARIO"):upper()
  local hw = TW(head, 14, ui.font == "game" and "game_title" or nil)
  local ax = W / 2 - hw / 2 - 26
  ui.triangle(ax, 23, 7, C.title, "br"); ui.triangle(ax, 30, 7, C.title, "tr")
  hud.rect(ax + 7, 29, 14, 2, C.title)
  T(W / 2, 26, head, 14, C.title, "center", ui.font == "game" and "game_title" or nil)
  T(W / 2, 43, "PLEASE CHOOSE - SCENARIO", 7, C.title, "center")
  -- Picture band.
  local by, bh = 56, 92
  if s.image then
    if not s.tex and not s.tex_failed then
      local ok, id = pcall(render.texture, s.image)
      if ok then s.tex = id else s.tex_failed = true end
    end
  end
  if s.tex then
    hud.image(s.tex, 0, by, W, bh, "#9cffd0")
    hud.rect(0, by, W, bh, "#0b302a50")
  else
    hud.rect(0, by, W, bh, "#0c2f2ec0")
    for i = 0, 5 do hud.rect(0, by + 8 + i * 15, W, 1, "#2b7a6030") end
    T(W / 2, by + bh / 2 - 12, val(s.title):upper(), 22, "#5fd8a040", "center", ui.font == "game" and "game_title" or nil)
  end
  hud.rect(0, by, W, 1, "#3fae8060"); hud.rect(0, by + bh - 1, W, 1, "#3fae8060")
  -- Tabs: up to three at a time.
  local shown = math.min(3, n)
  local first = math.max(1, math.min(U.scen - 1, n - shown + 1))
  local tw, gap = 112, 8
  local tx = (W - (shown * tw + (shown - 1) * gap)) / 2
  local ty = by + bh + 6
  for k = 0, shown - 1 do
    local i = first + k
    local e = scenarios[i]
    local x = tx + k * (tw + gap)
    local sel = i == U.scen
    ui.box(x, ty, tw, 20, sel and C.amber or C.tab, 5)
    if sel then ui.triangle(x + tw - 3, ty + 20 - 3, 5, C.orange, "br") end
    local name, size = val(e.title):upper(), 13
    while size > 9 and TW(name, size) > tw - 10 do size = size - 1 end
    T(x + tw / 2, ty + 4 + (13 - size) / 2, fit(name, size, tw - 10), size, sel and C.amber_text or C.tab_text, "center")
    hit(x, ty, tw, 20, function() U.scen = i end, function()
      if U.scen == i then start_scenario(e) else U.scen = i end
    end)
  end
  if first > 1 then T(tx - 10, ty + 4, "<", 13, C.text, "center") end
  if first + shown - 1 < n then T(tx + shown * tw + (shown - 1) * gap + 10, ty + 4, ">", 13, C.text, "center") end
  -- Description.
  local y = ty + 26
  for i, line in ipairs(wrap(val(s.text) or "", 10, W - 60)) do
    if i > 3 then break end
    T(W / 2, y, line, 10, C.text, "center")
    y = y + 12
  end
  local ready, why = scenario_ready(s)
  if not message_line(H - 34) and not ready and why then T(W / 2, H - 34, why, 9, C.warn, "center") end
  prompts({{keys = {"ENTER"}, text = "OK", click = function() start_scenario(s) end},
           {keys = {"ESC"}, text = "Back", click = ui.close},
           {keys = {"<", ">"}, text = "Select scenario"}})
  local title = "Start scenario"
  local x = W - 8 - TW(title, 11, ui.font == "game" and "game_title" or nil)
  big_title(title, ready and C.title or C.dim)
  hit(x, H - 22, W - x, 22, nil, function() start_scenario(s) end)
end

local function draw_toasts(dt)
  local y = 50  -- under a boss bar and its name
  for i = #U.toasts, 1, -1 do
    local t = U.toasts[i]
    t.t = t.t - dt
    if t.t <= 0 then table.remove(U.toasts, i) end
  end
  for _, t in ipairs(U.toasts) do
    local w = TW(t.text, 10) + 24
    local a = math.min(1, t.t * 2)
    local x = (W - w) / 2
    hud.rect(x, y, w, 15, ("#05191c%02x"):format(math.floor(200 * a)))
    dots(x + 5, y + 4, C.text)
    T(x + 15, y + 2, t.text, 10, C.text)
    y = y + 18
  end
end

function __ui_frame()
  local dt = game.dt()
  U.t = U.t + dt
  if U.msg then U.msg_t = U.msg_t - dt; if U.msg_t <= 0 then U.msg = nil end end
  local p, b = take_buttons(dt)
  if not U.open then
    -- On a pad: SELECT + R for the menu, SELECT + L for the scenarios.
    local sel_held, sel_new = (b & B.select) ~= 0, (p & B.select) ~= 0
    if (sel_held and (p & B.r) ~= 0) or ((b & B.r) ~= 0 and sel_new) then ui.open("menu")
    elseif (sel_held and (p & B.l) ~= 0) or ((b & B.l) ~= 0 and sel_new) then ui.open("scenarios") end
  else
    if U.open == "menu" then menu_input(p) else scen_input(p) end
  end
  if U.open then
    U.hits = {}
    if U.open == "menu" then draw_menu() else draw_scenarios() end
    mouse()
  end
  draw_toasts(dt)
end
)LUA";

} // namespace

void run_ui_prelude(lua_State *L) {
    if (luaL_loadbufferx(L, kUiPrelude, std::char_traits<char>::length(kUiPrelude), "=ui", "t") != LUA_OK) {
        console_print(std::string("lua error: ") + lua_tostring(L, -1));
        lua_pop(L, 1);
        return;
    }
    protected_call(L, 0, 0);
}

} // namespace vcs::lua_detail
