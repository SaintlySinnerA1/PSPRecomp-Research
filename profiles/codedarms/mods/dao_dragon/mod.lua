-- Coded Arms x Dragon Age: Origins -- one map, one dragon, one player with a gun.
--
-- The Mountain Top (DAO area urn220, layout lak403d) and its High Dragon are
-- read from your own Dragon Age: Origins install at run time; nothing of DAO
-- is shipped. Coded Arms keeps its movement, camera, weapons and controls.
--
-- Open the test menu with SELECT + R (or the console command `dragon`).

local LEVEL = "lak403d"
local AREA = "urn220ar_mountain_top.are"
local LSCALE = 3.15                       -- game units per metre (Coded Arms eye height)
local ENTRY = {193.4, 258.0, -52.2}       -- DAO: the path in from the Gauntlet
local PERCH = {216.6, 212.05, -23.6}      -- DAO: urn220cr_dragon
local CENTRE = {196.0, 190.0, -53.0}      -- DAO: middle of the fighting ground
local DRAGON_HP = 4000

local A = "c_dragona."                    -- the High Dragon's animation set

---------------------------------------------------------------------------
-- State

local S = {
  level = nil, area = nil, waypoints = {},
  active = false, hidden = false,
  dscale = LSCALE * 3.0,
  damage = 0.6,         -- dragon damage per point of Coded Arms attack (pistol: 68 -> 41 on the chest)
  god = false, ai = true, show_hitboxes = false,
}

local D = nil          -- the dragon (see spawn_dragon)
local clear_stage_objects  -- defined with the hitbox proxies
local proxies = {}     -- hitbox proxies by guest pointer
local hidden_props = {} -- stage props hidden while the encounter runs
local pending = {}     -- spawned soldiers not created yet: {id, part, tries}
local messages = {}    -- HUD toasts {text, until}

local function now() return os.clock() end
local function toast(text, seconds)
  messages[#messages + 1] = {text = text, t = now() + (seconds or 3)}
  print("[dragon] " .. text)
end

local function dist2(ax, az, bx, bz) local dx, dz = ax - bx, az - bz; return math.sqrt(dx * dx + dz * dz) end
local function wrap(a) while a > math.pi do a = a - 2 * math.pi end while a < -math.pi do a = a + 2 * math.pi end return a end
local function yaw_to(fx, fz, tx, tz) return math.atan(tx - fx, tz - fz) end

---------------------------------------------------------------------------
-- The arena

local function hide_game_level(on)
  S.hidden = on
  game.write8(0x08A5F6B0, on and 0 or 1)  -- kFogSheetEnabled
end

game.hook("JointPspmComponent_Draw", "dao_dragon_hide", function()
  if S.hidden then return true end
end)

local function to_game(p) return S.level:to_game(p[1], p[2], p[3]) end

local function ground(x, z, from_y)
  return S.level and S.level:ground(x, z, from_y or 100000)
end

local function load_area()
  if S.level then return true end
  if not dao.root() then
    toast("Dragon Age: Origins not found (set it with dao.root)", 6)
    return false
  end
  local t0 = now()
  S.level = dao.level(LEVEL)
  local ok, kind, area = pcall(dao.gff3, AREA)
  if ok and area then
    S.area = area
    local function pos(o) return o.XPosition and {o.XPosition, o.YPosition, o.ZPosition} or o.Position end
    for _, w in ipairs(area.WaypointList or {}) do
      if tostring(w.Tag):match("^ai_move") and pos(w) then S.waypoints[#S.waypoints + 1] = pos(w) end
    end
    for _, c in ipairs(area.CreatureList or {}) do
      if tostring(c.Tag):match("^urn220cr_dragon") and pos(c) then PERCH = pos(c) end
    end
  end
  local i = S.level:info()
  toast(("Mountain Top loaded in %.1fs: %d triangles, %d waypoints"):format(now() - t0, i.triangles, #S.waypoints))
  return true
end

-- Places the area so ENTRY lands on the player, turns collision on and
-- puts the player at the entry facing the arena.
local function enter_arena()
  if not load_area() then return false end
  local px, py, pz = game.pos()
  S.level:place(px, py, pz, LSCALE, ENTRY[1], ENTRY[2], ENTRY[3], 0)
  S.level:collide(true, true)
  hide_game_level(true)
  local g = ground(px, pz, py + 100)
  if g then game.setpos(game.player(), px, g + 1, pz) end
  local cx, _, cz = to_game(CENTRE)
  game.setyaw(game.player(), yaw_to(px, pz, cx, cz))
  S.active = true
  hidden_props = {}
  clear_stage_objects()
  return true
end

local function teleport(p)
  local x, y, z = to_game(p)
  local g = ground(x, z, y + 60) or y
  game.setpos(game.player(), x, g + 1, z)
end

---------------------------------------------------------------------------
-- Hitbox proxies: invisible, frozen Coded Arms soldiers whose bullet test is
-- a cylinder (re/proposals/enemy_proxy.txt). The game's own bullets, lock-on
-- and damage messages hit them; we turn the damage into dragon damage.

local HUMAN_VTABLE, VTABLE_BYTES = 0x08A87638, 0x5C
local HUMAN_STATE_MAIN, EMPTY_FN = 0x0888BBAC, 0x088417EC
local ALWAYS_TRUE, EMPTY_FN2 = 0x08990440, 0x088417F4
local CYLINDER_TEST, SET_CULLED, KILL = 0x088853A8, 0x08890FA8, 0x088EA96C

local PARTS = {  -- bone, radius and height (metres, before the dragon scale), damage multiplier, lockable
  {name = "head", bone = "Head", r = 0.32, h = 0.7, mult = 2.0, lock = true},
  {name = "neck", bone = "Neck04", r = 0.25, h = 0.6, mult = 1.2, lock = false},
  {name = "chest", bone = "Chest1", r = 0.6, h = 1.3, mult = 1.0, lock = true},
  {name = "hips", bone = "Pelvis", r = 0.55, h = 1.2, mult = 1.0, lock = false},
  {name = "tail", bone = "Tail03", r = 0.3, h = 0.6, mult = 0.6, lock = false},
}

local function setvec(ptr, x, y, z) game.writef(ptr, x); game.writef(ptr + 4, y); game.writef(ptr + 8, z) end

local function proxy_move(p, x, y, z)
  local o = p.ptr
  setvec(o + 0x0, x, y, z)
  setvec(o + 0x1C0, x, y, z)
  setvec(o + 0x1E0, x, y, z)
  local m = game.read32(o + 0x60)
  if m ~= 0 then setvec(m + 0x30, x, y, z) end
end

local function proxy_setup(p)
  local o = p.ptr
  game.call(SET_CULLED, o, 1)                 -- hide the soldier, drop its shadow
  game.write32(o + 0x70, EMPTY_FN)            -- no AI
  local vt = game.alloc(VTABLE_BYTES)
  for i = 0, VTABLE_BYTES - 4, 4 do game.write32(vt + i, game.read32(HUMAN_VTABLE + i)) end
  game.write32(vt + 0x14, ALWAYS_TRUE)        -- never paused by room culling
  game.write32(vt + 0x1C, EMPTY_FN2)          -- never shown again
  game.write32(o + 0xC0, vt)
  p.vtable = vt
  game.write8(o + 0x402, 0)                   -- does not push creatures
  game.write32(o + 0x124, CYLINDER_TEST)      -- bullets test a cylinder
  if not p.part.lock then game.write8(o + 0x1A1, 1) end
  p.ready = true
end

local function proxy_size(p, scale)
  game.writef(p.ptr + 0x38C, p.part.r * scale)
  game.writef(p.ptr + 0x388, p.part.h * scale)
end

local function proxies_spawn()
  local px, py, pz = game.pos()
  for _, part in ipairs(PARTS) do
    local id = game.spawn(1, px, py, pz)
    if id then pending[#pending + 1] = {id = id, part = part, tries = 0} end
  end
end

local function proxies_remove()
  for ptr, p in pairs(proxies) do
    if game.find(p.id) == ptr then
      game.write32(ptr + 0xC0, HUMAN_VTABLE)
      game.write8(ptr + 0xBC, 1)               -- not counted as a kill
      pcall(game.call, KILL, ptr, 0)
    end
    if p.vtable then game.free(p.vtable) end
  end
  proxies = {}
  for _, q in ipairs(pending) do
    local ptr = game.find(q.id)
    if ptr then game.write8(ptr + 0xBC, 1); pcall(game.call, KILL, ptr, 0) end
  end
  pending = {}
end

local function proxies_update()
  for i = #pending, 1, -1 do
    local q = pending[i]
    local ptr = game.find(q.id)
    q.tries = q.tries + 1
    if ptr then
      proxies[ptr] = {ptr = ptr, id = q.id, part = q.part, frames = 0}
      table.remove(pending, i)
    elseif q.tries > 300 then
      table.remove(pending, i)
    end
  end
  for ptr, p in pairs(proxies) do
    if game.find(p.id) ~= ptr then
      proxies[ptr] = nil
    elseif not p.ready then
      -- Wait for the soldier's main state, then one more frame.
      if game.read32(ptr + 0x70) == HUMAN_STATE_MAIN and game.read8(ptr + 0xB5) == 1 then
        p.frames = p.frames + 1
        if p.frames >= 2 then proxy_setup(p) end
      end
    else
      game.writef(ptr + 0x188, 1000000.0)     -- never dies
      game.write8(ptr + 0x1A0, 0); game.write8(ptr + 0x1A2, 0)
      local comp = game.read32(ptr + 0x4D8)
      if comp ~= 0 then game.write8(comp + 0x42, 0) end
      if D and not D.dead then
        local x, y, z = D.inst:node(p.part.bone)
        if x then
          proxy_size(p, S.dscale)
          proxy_move(p, x, y - p.part.h * S.dscale * 0.5, z)
        end
      else
        proxy_move(p, 0, -10000, 0)
      end
    end
  end
end

-- The stage's own enemies are removed and its props (doors, lifts,
-- pickups) hidden while the encounter runs; they are not part of the map.
function clear_stage_objects()
  local player = game.player()
  local ours = {}
  for _, q in ipairs(pending) do ours[q.id] = true end
  for _, e in ipairs(game.ents()) do
    if e.kind == "creature" and e.ptr ~= player and not proxies[e.ptr] and not ours[e.id] then
      game.write8(e.ptr + 0xBC, 1)            -- not counted as a kill
      pcall(game.remove, e.ptr)
    elseif (e.kind == "gimmick" or e.kind == "item") and not hidden_props[e.ptr] then
      local vt = game.read32(e.ptr + 0xC0)
      if vt ~= 0 then
        local set_culled = game.read32(vt + 8 + 5 * 4)
        if pcall(game.call, set_culled, e.ptr, 1) then hidden_props[e.ptr] = true end
      end
    end
  end
end

---------------------------------------------------------------------------
-- The dragon

local function play(name, opts)
  D.anim = name
  D.anim_t = 0
  D.inst:play(A .. name, opts or {loop = false, fade = 0.2})
end

local function spawn_dragon(where)
  if not S.active and not enter_arena() then return end
  if not S.model then
    local t0 = now()
    S.model = model.load("dao:c_dragona_0.mmh", {animations = "c_dragona.*"})
    toast(("High Dragon loaded in %.2fs (%d animations)"):format(now() - t0, S.model:info().animations))
  end
  proxies_remove()
  local p = where == "perch" and PERCH or CENTRE
  local x, y, z = to_game(p)
  y = ground(x, z, y + 30) or y
  D = {
    inst = S.model:instance(), x = x, y = y, z = z, alt = 0, yaw = 0,
    hp = DRAGON_HP, state = "idle", t = 0, cd = {breath = 4, slam = 8, roar = 0, melee = 0},
    perched = where == "perch", hits = 0, dead = false,
  }
  local px, _, pz = game.pos()
  D.yaw = yaw_to(x, z, px, pz)
  play(D.perched and "p" or "rdy", {loop = true})
  proxies_spawn()
  toast(D.perched and "The High Dragon watches from its perch." or "The High Dragon lands.")
end

local function remove_dragon()
  proxies_remove()
  D = nil
end

-- Damage the player takes from the dragon.
local function hurt_player(attack)
  if S.god then return end
  pcall(game.damage, game.player(), attack, nil, 0)
end

-- Distance from the dragon's snout (its body is long) and the angle of the
-- player from where it faces, measured at its hips.
local function player_rel()
  local px, py, pz = game.pos()
  local hx, _, hz = D.inst:node("Head")
  local d = hx and dist2(hx, hz, px, pz) or dist2(D.x, D.z, px, pz)
  local ang = wrap(yaw_to(D.x, D.z, px, pz) - D.yaw)
  return d, ang, px, py, pz
end

-- The dragon's reach scales with its size.
local function reach() return 1.6 * S.dscale end
-- How far the snout is ahead of the hips.
local function snout() return 2.4 * S.dscale end

local ACT = {}

-- Melee: front attacks, the back kick and the tail.
function ACT.melee(front)
  local choice
  if front then
    local pool = {"atk_v1", "atk_v2", "atk_v3", "tal_rake", "tal_shred"}
    choice = pool[math.random(#pool)]
  else
    choice = "tal_kckbk"
  end
  D.state, D.t, D.hit_done = "melee", 0, false
  D.hit_at = ({atk_v1 = 0.7, atk_v2 = 0.7, atk_v3 = 0.8, tal_rake = 0.9, tal_shred = 1.0, tal_kckbk = 0.6})[choice] or 0.7
  D.front = front
  play(choice)
end

function ACT.breath()
  D.state, D.t = "breath", 0
  D.cd.breath = 9 + math.random() * 4
  play(S.anim_breath or "tal_spt")
  toast("The dragon breathes fire!", 2)
end

function ACT.roar()
  D.state, D.t = "roar", 0
  D.cd.roar = 25
  play(S.anim_roar or "tal_cst_s")
end

-- Flight: the dragon takes off, flies over the arena (through the area's
-- original ai_move waypoints) and slams down on the player.
function ACT.fly()
  local px, py, pz = game.pos()
  D.state, D.t = "fly", 0
  D.from = {D.x, D.y, D.z}
  -- Via a waypoint on the way, as the original fly-and-slam movement does.
  local via = nil
  if #S.waypoints > 0 then
    local w = S.waypoints[math.random(#S.waypoints)]
    local wx, wy, wz = to_game(w)
    via = {wx, wy, wz}
  end
  D.via = via
  local back = yaw_to(px, pz, D.x, D.z)
  local lx, lz = px + math.sin(back) * (snout() + reach() * 0.6), pz + math.cos(back) * (snout() + reach() * 0.6)
  D.to = {lx, ground(lx, lz, py + 60) or py, lz}
  D.fly_time = 3.2
  D.cd.slam = 14 + math.random() * 6
  play(S.anim_fly or "dppr", {loop = true, fade = 0.3})
  toast("The dragon takes to the air!", 2)
end

local function update_dragon(dt)
  if not D then return end
  local inst = D.inst
  inst:update(dt)
  D.t = D.t + dt
  for k, v in pairs(D.cd) do D.cd[k] = math.max(0, v - dt) end

  if D.dead then
    if D.state == "dying" and inst:finished() then
      D.state = "dead_loop"
      play("die_lp_v1", {loop = true})
    end
    return
  end

  if D.hp <= 0 then
    D.dead, D.state = true, "dying"
    play("die_v1", {loop = false, fade = 0.15})
    proxies_remove()
    toast("THE HIGH DRAGON IS SLAIN", 8)
    return
  end

  local d, ang, px, py, pz = player_rel()

  if D.perched then
    D.yaw = D.yaw + wrap(yaw_to(D.x, D.z, px, pz) - D.yaw) * math.min(1, dt * 2)
    if S.ai and (d < 160 or D.hits > 0) then
      D.perched = false
      ACT.fly()
    end
    return
  end

  if D.state == "fly" then
    local f = math.min(1, D.t / D.fly_time)
    local a, b = D.from, D.to
    local mid = D.via or {(a[1] + b[1]) / 2, (a[2] + b[2]) / 2, (a[3] + b[3]) / 2}
    -- Quadratic curve through the waypoint, lifted into the sky.
    local u = 1 - f
    D.x = u * u * a[1] + 2 * u * f * mid[1] + f * f * b[1]
    D.z = u * u * a[3] + 2 * u * f * mid[3] + f * f * b[3]
    local base = u * a[2] + f * b[2]
    D.alt = math.sin(f * math.pi) * 18 * S.dscale / LSCALE
    D.y = base
    local tx = (f < 0.98) and (2 * u * (mid[1] - a[1]) + 2 * f * (b[1] - mid[1])) or 0
    local tz = (f < 0.98) and (2 * u * (mid[3] - a[3]) + 2 * f * (b[3] - mid[3])) or 0
    if tx ~= 0 or tz ~= 0 then D.yaw = D.yaw + wrap(math.atan(tx, tz) - D.yaw) * math.min(1, dt * 4) end
    if f >= 1 then
      D.alt = 0
      D.y = ground(D.x, D.z, D.y + 40) or D.y
      D.state, D.t, D.hit_done = "slam", 0, false
      play("tal_slam")
    end
    return
  end

  if D.state == "slam" then
    if not D.hit_done and D.t > 0.35 then
      D.hit_done = true
      if d < reach() * 2.0 then hurt_player(60); toast("Slammed!", 1.5) end
    end
    if inst:finished() or D.t > 3 then D.state, D.t = "idle", 0; play("rdy", {loop = true}) end
    return
  end

  if D.state == "melee" then
    if not D.hit_done and D.t >= D.hit_at then
      D.hit_done = true
      local hips = dist2(D.x, D.z, px, pz)
      local hit = D.front and d < reach() * 1.3 and math.abs(ang) < 1.1 or
        (not D.front and hips < snout() * 1.3 and math.abs(ang) > 2.0)
      if hit then hurt_player(D.front and 35 or 25) end
    end
    if inst:finished() or D.t > 4 then D.state, D.t = "idle", 0; play("rdy", {loop = true}) end
    return
  end

  if D.state == "breath" then
    D.yaw = D.yaw + wrap(yaw_to(D.x, D.z, px, pz) - D.yaw) * math.min(1, dt * 1.2)
    if D.t > 0.5 and D.t < 2.6 then
      D.flame = true
      if d < 30 * S.dscale / LSCALE and math.abs(ang) < 0.45 then
        D.burn = (D.burn or 0) + dt
        if D.burn > 0.25 then D.burn = 0; hurt_player(8) end
      end
    else
      D.flame = false
    end
    if inst:finished() or D.t > 3.2 then D.flame = false; D.state, D.t = "idle", 0; play("rdy", {loop = true}) end
    return
  end

  if D.state == "roar" or D.state == "flinch" then
    if inst:finished() or D.t > 3 then D.state, D.t = "idle", 0; play("rdy", {loop = true}) end
    return
  end

  if not S.ai then return end

  -- Choose: melee in reach, breath at mid range, fly when far, else walk.
  local turn = wrap(yaw_to(D.x, D.z, px, pz) - D.yaw)
  local hips = dist2(D.x, D.z, px, pz)
  if hips < snout() * 1.1 and math.abs(ang) > 2.2 then ACT.melee(false) return end
  if d < reach() and math.abs(turn) < 0.6 then ACT.melee(true) return end
  if D.cd.roar == 0 and D.hp < DRAGON_HP * 0.5 and not D.roared_half then D.roared_half = true; ACT.roar() return end
  if D.cd.breath == 0 and d > reach() * 0.8 and d < 30 * S.dscale / LSCALE and math.abs(turn) < 0.5 then ACT.breath() return end
  if D.cd.slam == 0 and d > 45 * S.dscale / LSCALE then ACT.fly() return end

  -- Turn and walk.
  local rate = 1.3
  D.yaw = D.yaw + math.max(-rate * dt, math.min(rate * dt, turn))
  if d > reach() * 0.85 then
    if D.state ~= "walk" then D.state = "walk"; play("wkf", {loop = true, fade = 0.3}) end
    local speed = 1.9 * S.dscale
    local nx, nz = D.x + math.sin(D.yaw) * speed * dt, D.z + math.cos(D.yaw) * speed * dt
    local g = ground(nx, nz, D.y + 30)
    if g and math.abs(g - D.y) < 6 * S.dscale / LSCALE then D.x, D.z, D.y = nx, nz, g end
  elseif D.state ~= "idle" then
    D.state = "idle"; play("rdy", {loop = true})
  end
end

-- Damage from the game's own weapons, through the hitbox proxies.
game.hook(0x0888C5B4, "dao_dragon_damage", function(call)
  local p = proxies[call.a0]
  if not p then return nil end
  if D and not D.dead then
    local msg = call.a2
    local atk = game.read16(msg + 0x16)
    if atk >= 0x8000 then atk = atk - 0x10000 end
    local mult = game.read8(msg + 0x1A)
    local dmg = math.max(1, atk) * math.max(1, mult) * S.damage * p.part.mult
    D.hp = D.hp - dmg
    D.hits = D.hits + 1
    D.last_hit = {part = p.part.name, dmg = dmg, t = now()}
    if S.log_hits then print(("dragon hit %s atk %d mult %d dmg %.1f hp %.0f"):format(p.part.name, atk, mult, dmg, D.hp)) end
    if p.part.name == "head" and math.random() < 0.08 and D.state == "idle" then
      D.state, D.t = "flinch", 0; play("dmg_v1")
    end
  end
  return 0
end)

---------------------------------------------------------------------------
-- Drawing

local FIRE = {"#ffd040", "#ff8020", "#ff4010", "#ffe080"}

local function draw_dragon()
  if not D then return end
  D.inst:draw(D.x, D.y + D.alt, D.z, D.yaw, S.dscale)
  if D.flame then
    local hx, hy, hz = D.inst:node("Head")
    if hx then
      local fx, fz = math.sin(D.yaw), math.cos(D.yaw)
      for i = 1, 26 do
        local k = math.random()
        local len = k * 30 * S.dscale / LSCALE
        local spread = k * 0.45
        local a = D.yaw + (math.random() - 0.5) * spread * 2
        local x, z = hx + math.sin(a) * len, hz + math.cos(a) * len
        local y = hy - k * 4 + (math.random() - 0.5) * 4 * k
        local s = 1 + k * 5
        render.box(x, y, z, s, s, s, FIRE[math.random(#FIRE)])
      end
    end
  end
  if S.show_hitboxes then
    for _, p in pairs(proxies) do
      if p.ready then
        local x, y, z = game.readf(p.ptr), game.readf(p.ptr + 4), game.readf(p.ptr + 8)
        local r, h = p.part.r * S.dscale, p.part.h * S.dscale
        render.box(x, y + h / 2, z, r * 2, h, r * 2, "#30ff3060")
      end
    end
  end
end

local function draw_hud()
  local t = now()
  if D then
    local w = 360
    local x, y = (480 - w) / 2, 8
    hud.rect(x - 2, y - 2, w + 4, 14, "#000000a0")
    hud.rect(x, y, w * math.max(0, D.hp) / DRAGON_HP, 10, D.dead and "#606060" or "#c02020")
    hud.text(240, y + 13, D.dead and "HIGH DRAGON - SLAIN" or "HIGH DRAGON", 10, "#ffd080", "center")
    if D.last_hit and t - D.last_hit.t < 0.6 then
      hud.text(240, y + 25, ("%s  -%d"):format(D.last_hit.part, math.floor(D.last_hit.dmg + 0.5)), 9, "#ffffff", "center")
    end
  end
  local y = 230
  for i = #messages, 1, -1 do
    local m = messages[i]
    if t > m.t then table.remove(messages, i) else
      hud.text(240, y, m.text, 11, "#ffe0a0", "center"); y = y - 14
    end
  end
end

---------------------------------------------------------------------------
-- The test menu

local menu = {open = false, sel = 1, prev = 0, held = 0, repeat_t = 0}
local anim_list, anim_i = nil, 1

local function anims()
  if not anim_list and S.model then
    anim_list = {}
    for _, n in ipairs(S.model:animations()) do anim_list[#anim_list + 1] = n:gsub("^c_dragona%.", "") end
  end
  return anim_list or {}
end

local ITEMS
ITEMS = {
  {label = function() return S.active and "Restart encounter" or "Start encounter (enter the Mountain Top)" end,
   run = function() if enter_arena() then teleport(ENTRY); spawn_dragon("perch") end end},
  {label = function() return "Dragon: land in the arena" end, run = function() spawn_dragon("centre") end},
  {label = function() return "Dragon: on its perch" end, run = function() spawn_dragon("perch") end},
  {label = function() return "Dragon AI: " .. (S.ai and "ON" or "OFF") end, run = function() S.ai = not S.ai end},
  {label = function() return "Action: fire breath" end, run = function() if D and not D.dead then D.perched = false; ACT.breath() end end},
  {label = function() return "Action: melee" end, run = function() if D and not D.dead then D.perched = false; ACT.melee(true) end end},
  {label = function() return "Action: fly and slam" end, run = function() if D and not D.dead then D.perched = false; ACT.fly() end end},
  {label = function() return "Action: roar" end, run = function() if D and not D.dead then D.perched = false; ACT.roar() end end},
  {label = function() local a = anims(); return "Animation < " .. (a[anim_i] or "-") .. " >  (cross plays)" end,
   left = function() local a = anims(); anim_i = (anim_i - 2) % math.max(1, #a) + 1 end,
   right = function() local a = anims(); anim_i = anim_i % math.max(1, #a) + 1 end,
   run = function() local a = anims(); if D and a[anim_i] then D.state = "roar"; D.t = 0; play(a[anim_i]) end end},
  {label = function() return ("Dragon size < %.1f >"):format(S.dscale / LSCALE) end,
   left = function() S.dscale = math.max(LSCALE * 0.5, S.dscale - LSCALE * 0.25) end,
   right = function() S.dscale = math.min(LSCALE * 6, S.dscale + LSCALE * 0.25) end},
  {label = function() return "Dragon: heal" end, run = function() if D then D.hp = DRAGON_HP end end},
  {label = function() return "Dragon: kill" end, run = function() if D then D.hp = 0 end end},
  {label = function() return "Show hitboxes: " .. (S.show_hitboxes and "ON" or "OFF") end, run = function() S.show_hitboxes = not S.show_hitboxes end},
  {label = function() return "God mode: " .. (S.god and "ON" or "OFF") end, run = function() S.god = not S.god end},
  {label = function() return "Teleport: entry" end, run = function() if S.active then teleport(ENTRY) end end},
  {label = function() return "Teleport: arena centre" end, run = function() if S.active then teleport(CENTRE) end end},
  {label = function() return "Teleport: next to the dragon" end,
   run = function() if D then local k = snout() + reach() * 2.5
     local x, z = D.x + math.sin(D.yaw) * k, D.z + math.cos(D.yaw) * k
     local g = ground(x, z, D.y + 40) or D.y
     print(("teleport %.1f %.1f %.1f (dragon %.1f %.1f)"):format(x, g + 1, z, D.x, D.z))
     game.setpos(game.player(), x, g + 1, z)
     game.setyaw(game.player(), yaw_to(x, z, D.x, D.z)) end end},
  {label = function() return "Leave (back to Coded Arms)" end,
   run = function() remove_dragon(); if S.level then S.level:collide(false) end; hide_game_level(false); S.active = false
     for ptr in pairs(hidden_props) do local vt = game.read32(ptr + 0xC0)
       if vt ~= 0 then pcall(game.call, game.read32(vt + 8 + 5 * 4), ptr, 0) end end
     hidden_props = {} end},
  {label = function() return "Close menu" end, run = function() menu.open = false end},
}

local function menu_set(open)
  menu.open = open
  input.capture(open)
  menu.prev = input.buttons()
end

command.add("dragon", function() menu_set(not menu.open) end, "Coded Arms x Dragon Age test menu")
command.add("dragon_start", function() ITEMS[1].run() end, "start the dragon encounter")
command.add("dragon_dbg", function()
  local px, py, pz = game.pos()
  print(("DBG player %.1f %.1f %.1f"):format(px, py, pz))
  if S.area then local w = (S.area.WaypointList or {})[1]; print("DBG wp1 tag", w and ("[" .. tostring(w.Tag) .. "]"), w and w.Position and #w.Position) end
  if D then
    print(("DBG dragon %s %.1f %.1f %.1f alt %.1f yaw %.2f hp %.0f anim %s"):format(D.state, D.x, D.y, D.z, D.alt, D.yaw, D.hp, tostring(D.anim)))
    local hx, hy, hz = D.inst:node("Head")
    print("DBG head", hx, hy, hz)
  end
  for ptr, p in pairs(proxies) do
    print(("DBG proxy %s %x ready=%s state=%x active=%d at %.1f %.1f %.1f"):format(p.part.name, ptr, tostring(p.ready),
      game.read32(ptr + 0x70), game.read8(ptr + 0xB5), game.readf(ptr), game.readf(ptr + 4), game.readf(ptr + 8)))
  end
end, "dragon debug")
command.add("dragon_do", function(what)
  local f = ACT[what or ""]
  if f and D then D.perched = false; f(true) else print("dragon_do melee|breath|fly|roar") end
end, "make the dragon act")

local BIT = {select = 0x1, r = 0x200, up = 0x10, down = 0x40, left = 0x80, right = 0x20, cross = 0x4000, circle = 0x2000}

local function menu_input(dt)
  local b = input.buttons()
  local pressed = b & ~menu.prev
  menu.prev = b
  if not menu.open then
    if (b & BIT.select) ~= 0 and (pressed & BIT.r) ~= 0 or (b & BIT.r) ~= 0 and (pressed & BIT.select) ~= 0 then menu_set(true) end
    return
  end
  -- Held up/down repeats.
  local dirs = b & (BIT.up | BIT.down)
  if dirs ~= 0 and dirs == menu.held then
    menu.repeat_t = menu.repeat_t + dt
    if menu.repeat_t > 0.35 then menu.repeat_t = 0.27; pressed = pressed | dirs end
  else
    menu.repeat_t = 0
  end
  menu.held = dirs
  local item = ITEMS[menu.sel]
  if (pressed & BIT.up) ~= 0 then menu.sel = (menu.sel - 2) % #ITEMS + 1 end
  if (pressed & BIT.down) ~= 0 then menu.sel = menu.sel % #ITEMS + 1 end
  if (pressed & BIT.left) ~= 0 and item.left then item.left() end
  if (pressed & BIT.right) ~= 0 and item.right then item.right() end
  if (pressed & BIT.cross) ~= 0 and item.run then
    local ok, err = pcall(item.run)
    if not ok then toast("error: " .. tostring(err), 5) end
  end
  if (pressed & (BIT.circle | BIT.select)) ~= 0 then menu_set(false) end
  if not menu.open then input.capture(false) end
end

local function draw_menu()
  if not menu.open then return end
  local x, y, w, lh = 96, 30, 288, 12
  hud.rect(x - 6, y - 18, w + 12, #ITEMS * lh + 30, "#000000c8")
  hud.text(x + w / 2, y - 15, "CODED ARMS x DRAGON AGE - TEST MENU", 10, "#ffd080", "center")
  for i, item in ipairs(ITEMS) do
    local sel = i == menu.sel
    if sel then hud.rect(x - 2, y + (i - 1) * lh - 1, w + 4, lh, "#c0402060") end
    hud.text(x, y + (i - 1) * lh, item.label(), 9, sel and "#ffffff" or "#c0c0c0")
  end
  hud.text(x + w / 2, y + #ITEMS * lh + 2, "up/down select   left/right adjust   cross ok   circle close", 8, "#a0a0a0", "center")
  if D then
    hud.text(x, y + #ITEMS * lh + 14, ("dragon %s  hp %d  hits %d  proxies %d"):format(D.state, math.floor(D.hp), D.hits,
      (function() local n = 0 for _ in pairs(proxies) do n = n + 1 end return n end)()), 8, "#80ff80")
  end
end

---------------------------------------------------------------------------

hook.add("frame", "dao_dragon", function()
  local dt = game.dt()
  menu_input(dt)
  if not game.player() then return end
  if S.active and S.level then
    S.clear_t = (S.clear_t or 0) + dt
    if S.clear_t > 1.0 then S.clear_t = 0; clear_stage_objects() end
    S.level:draw()
    if S.god then pcall(game.sethealth, game.player(), 100) end
    if D then
      update_dragon(dt)
      proxies_update()
      draw_dragon()
    end
  end
  draw_hud()
  draw_menu()
end)

command.add("dragon_land", function() spawn_dragon("centre") end, "the dragon lands in the arena")
command.add("dragon_near", function() ITEMS[17].run() end, "teleport next to the dragon")
command.add("dragon_hp", function(v) if D then D.hp = tonumber(v) or DRAGON_HP end end, "set the dragon's health")
command.add("dragon_hits", function(v) S.log_hits = v ~= "off" end, "log every hit on the dragon")
command.add("dragon_hitboxes", function() S.show_hitboxes = not S.show_hitboxes end, "show the dragon's hitboxes")
command.add("dragon_ai", function(v) S.ai = v ~= "off"; print("dragon ai", S.ai) end, "dragon AI on/off")
command.add("dragon_god", function(v) S.god = v ~= "off"; print("dragon god", S.god) end, "player invulnerable to the dragon")

command.add("dragon_testhit", function(n)
  for ptr, p in pairs(proxies) do
    if p.ready and (not n or p.part.name == n) then
      local before = D and D.hp
      game.damage(ptr, 60)
      print("dragon_testhit", p.part.name, "hp before", before)
      return
    end
  end
end, "send one game damage message to a hitbox")
command.add("dragon_ents", function()
  local px, _, pz = game.pos()
  for _, e in ipairs(game.ents()) do
    local d = math.sqrt((e.x - px) ^ 2 + (e.z - pz) ^ 2)
    if d < 400 then print(("ENT %x %s type %x d %.0f"):format(e.ptr, e.kind, e.typeword, d)) end
  end
end, "list nearby game objects")
