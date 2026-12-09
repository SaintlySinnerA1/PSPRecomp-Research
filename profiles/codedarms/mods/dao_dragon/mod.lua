-- Coded Arms x Dragon Age: Origins -- one map, one dragon, one player with a gun.
--
-- The Mountain Top (DAO area urn220, layout lak403d) and its High Dragon are
-- read from your own Dragon Age: Origins install at run time; nothing of DAO
-- is shipped. Coded Arms keeps its movement, camera, weapons and controls.
--
-- Start it from the scenarios (F2, or SELECT + L on a pad); its settings are
-- pages of the mod menu (F3, or SELECT + R; the console command `dragon`).

local LEVEL = "lak403d"
local AREA = "urn220ar_mountain_top.are"

-- One world-unit conversion for everything from Dragon Age (map, dragon,
-- people). Coded Arms' standing eye height is 15.0 units (kStanceEyeHeight
-- 0x08A34890); the DAO adult human male's eyes are 1.753 m above his soles
-- (hm_* skeleton, eye_Left/eye_Right, standing idle mh_m.p). So:
local EYE_UNITS, EYE_METRES = 15.0, 1.753
local LSCALE = EYE_UNITS / EYE_METRES     -- 8.557 game units per metre
local M = LSCALE

local ENTRY = {193.4, 258.0, -52.2}       -- DAO: the path in from the Gauntlet
local PERCH = {216.6, 212.05, -23.6}      -- DAO: urn220cr_dragon
local VIEW_DISTANCE = 4500                -- metres drawn in the arena (the game: 141)
local CENTRE = {196.0, 190.0, -53.0}      -- DAO: middle of the fighting ground
local DRAGON_HP = 4000

-- urn220cr_dragon.utc is appearance 66 "Dragon, High" in APR_base: model
-- CN_BDY_HDGa (+ head CN_HED_HDGa), model scale 1, animation sets
-- C_HIGHDRAGa_*.anb -> c_highdrag.*.ani.
local DRAGON_MODEL = "cn_bdy_hdga_0.mmh"
local DRAGON_PARTS = {"cn_hed_hdga_0.mmh"}
local A = "c_highdrag."

-- The Coded Arms player's body in the DAO world (metres): the DAO adult
-- human male (APR_base row 15 "Human" and the hm_* meshes).
local PLAYER = {
  height = 1.83,   -- soles to scalp (hm_boo_meda + hm_uhm_basa, standing)
  radius = 0.35,   -- APR_base PERSPACE
  jump = 0.6,      -- peak of a standing jump (DAO has none; Coded Arms' is 3.5 m here)
}
local CA_JUMP_PEAK = 29.9                 -- units, measured
local CA_JUMP_ENTER = 0x08895880          -- PlayerLeg_JumpEnter: vertical speed -> player +0x37C

-- A standard DAO human for scale checks (APR_base "Human Guard Ambient" look).
local HUMAN = {
  mmh = "hm_arm_meda_0.mmh",
  parts = {"hm_uhm_basa_0.mmh", "hm_boo_meda_0.mmh", "hm_glv_meda_0.mmh", "hm_har_ha1a_0.mmh", "hm_uem_basa_0.mmh", "hm_ulm_basa_0.mmh"},
  animations = {"mh_m.p", "mh_m.mov_wf", "mh_m.mov_rf"},
}

---------------------------------------------------------------------------
-- State

local S = {
  level = nil, area = nil, waypoints = {},
  active = false, hidden = false,
  dscale = LSCALE,      -- the dragon at DAO's own size
  damage = 1.5,         -- dragon damage per point of Coded Arms attack (pistol: 68 -> 102 on the chest)
  sound = true,         -- the dragon's DAO sounds (voice, wings, fire)
  volume = 1.0,
  dao_jump = false,     -- true: jump like a DAO-sized human (0.6 m); false: Coded Arms' own jump
  god = false, ai = true, show_hitboxes = false,
}

-- The dragon's full health: scenarios with a big army make it tougher.
local function dragon_max() return DRAGON_HP * (S.hp_scale or 1) end

local D = nil          -- the dragon (see spawn_dragon)
local soldiers = {}    -- DAO soldiers fighting it (see the Soldiers section)
local soldier_hurt     -- (soldier, hit points, kind): defined with the soldiers
local clear_stage_objects  -- defined with the hitbox proxies
local player_body          -- defined after the arena
local proxies = {}     -- hitbox proxies by guest pointer
local hidden_props = {} -- stage props hidden while the encounter runs
local pending = {}     -- spawned soldiers not created yet: {id, part, tries}

local function now() return os.clock() end
local function toast(text, seconds)
  ui.toast(text, seconds)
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
  -- Already in: the level stays where it is (moving it would leave the
  -- dragon and the soldiers standing in the wrong places).
  if S.active then return true end
  local px, py, pz = game.pos()
  -- Where to put the player back on leaving.
  S.home = {px, py, pz}
  S.level:place(px, py, pz, LSCALE, ENTRY[1], ENTRY[2], ENTRY[3], 0)
  S.room = S.room or math.max(1, game.read8(game.player() + 0xB4))
  S.level:collide(true, true)
  player_body(true)
  hide_game_level(true)
  -- The game draws to 1209 units (141 m at this scale): the mountains around
  -- the arena would be cut off. Everything drawn here is the mod's, so its
  -- far plane can move out.
  render.far(VIEW_DISTANCE * M)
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
  local g = ground(x, z, y + 7 * M) or y
  game.setpos(game.player(), x, g + 1, z)
end

-- The player's collision cylinder (+0x388 height, +0x38C radius) sized as a
-- DAO human while in the arena; Coded Arms' own values come back on leaving.
function player_body(on)
  local p = game.player()
  if not p then return end
  if on then
    if not S.body then S.body = {h = game.readf(p + 0x388), r = game.readf(p + 0x38C)} end
    game.writef(p + 0x388, PLAYER.height * M)
    game.writef(p + 0x38C, PLAYER.radius * M)
  elseif S.body then
    game.writef(p + 0x388, S.body.h)
    game.writef(p + 0x38C, S.body.r)
    S.body = nil
  end
end

-- Coded Arms puts any creature that leaves its stage's cell grid (40-unit
-- cells, Level_GetCellAtPos) back on its nearest waypoint (0x0888A6B0). At
-- DAO's real size the Mountain Top is bigger than the stage, so while it is
-- loaded every position is in the room the player entered from. Not only the
-- "no cell" answer: the table lookup (0x08835734) has no bounds check, so
-- past the stage's grid it reads stray bytes as room numbers -- a room whose
-- collision is not the arena's (the player fell through the map) or not a
-- room at all (a crash in Creature_CollideWalls).
game.hook(0x088E8948, "dao_dragon_cells", function(call)
  if S.active then return S.room or 1 end
end, "after")

-- Jump height: the jump's vertical speed is scaled once it is set; the peak
-- goes with its square.
game.hook(CA_JUMP_ENTER, "dao_dragon_jump", function()
  if not S.active or not S.dao_jump then return end
  local p = game.player()
  if p then game.writef(p + 0x37C, game.readf(p + 0x37C) * math.sqrt(PLAYER.jump * M / CA_JUMP_PEAK)) end
end, "after")

-- The reference human stands beside the player (to their side, a little ahead), facing them.
local function spawn_human()
  if not S.active and not enter_arena() then return end
  if not S.human_model then S.human_model = model.load("dao:" .. HUMAN.mmh, {parts = HUMAN.parts, animations = HUMAN.animations}) end
  local px, py, pz = game.pos()
  local yaw = game.yaw()
  local rx, rz = math.cos(yaw), -math.sin(yaw)   -- sideways
  local x, z = px + rx * 1.2 * M + math.sin(yaw) * 0.6 * M, pz + rz * 1.2 * M + math.cos(yaw) * 0.6 * M
  local g = ground(x, z, py + 3 * M) or py
  S.human = {inst = S.human_model:instance(), x = x, y = g, z = z, yaw = yaw_to(x, z, px, pz)}
  S.human.inst:play("mh_m.p", {loop = true})
  toast("A Dragon Age human (1.83 m) stands beside you.", 3)
end

---------------------------------------------------------------------------
-- Hitbox proxies: invisible, frozen Coded Arms soldiers whose bullet test is
-- a cylinder (re/proposals/enemy_proxy.txt). The game's own bullets, lock-on
-- and damage messages hit them; we turn the damage into dragon damage.

local HUMAN_VTABLE, VTABLE_BYTES = 0x08A87638, 0x5C
local HUMAN_STATE_MAIN, EMPTY_FN = 0x0888BBAC, 0x088417EC
local ALWAYS_TRUE, EMPTY_FN2 = 0x08990440, 0x088417F4
local CYLINDER_TEST, SET_CULLED, KILL = 0x088853A8, 0x08890FA8, 0x088EA96C

local PARTS = {  -- cn_bdy_hdga bone, radius and height (metres at DAO size), damage multiplier, lockable
  {name = "head", bone = "Head", r = 1.1, h = 1.8, mult = 2.0, lock = true},
  {name = "neck", bone = "Neck03", r = 0.9, h = 1.6, mult = 1.2, lock = false},
  {name = "chest", bone = "Spine04", r = 2.2, h = 3.4, mult = 1.0, lock = true},
  {name = "hips", bone = "Pelvis", r = 2.0, h = 3.0, mult = 1.0, lock = false},
  {name = "tail", bone = "Tail03", r = 0.9, h = 1.4, mult = 0.6, lock = false},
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

-- Darkspawn get a few proxies between them: each frame they stand on the
-- darkspawn nearest the player's aim (see assign_unit_proxies).
local UNIT_PART = {name = "darkspawn", unit = true, r = 0.45, h = 1.9, mult = 1.0, lock = true}
local UNIT_PROXIES = 6

local function proxies_spawn(parts)
  local px, py, pz = game.pos()
  for _, part in ipairs(parts or PARTS) do
    local id = game.spawn(1, px, py, pz)
    if id then pending[#pending + 1] = {id = id, part = part, tries = 0} end
  end
end

-- which: "dragon" or "units" (the darkspawn's), or nil for all.
local function proxies_remove(which)
  local function ours(part) return which == nil or (which == "units") == (part.unit == true) end
  for ptr, p in pairs(proxies) do
    if ours(p.part) then
      if game.find(p.id) == ptr then
        game.write32(ptr + 0xC0, HUMAN_VTABLE)
        game.write8(ptr + 0xBC, 1)               -- not counted as a kill
        pcall(game.call, KILL, ptr, 0)
      end
      if p.vtable then game.free(p.vtable) end
      proxies[ptr] = nil
    end
  end
  for i = #pending, 1, -1 do
    local q = pending[i]
    if ours(q.part) then
      local ptr = game.find(q.id)
      if ptr then game.write8(ptr + 0xBC, 1); pcall(game.call, KILL, ptr, 0) end
      table.remove(pending, i)
    end
  end
end

local function unit_proxy_count()
  local n = 0
  for _, p in pairs(proxies) do if p.part.unit then n = n + 1 end end
  for _, q in ipairs(pending) do if q.part.unit then n = n + 1 end end
  return n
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
      if p.part.unit then
        local u = p.unit
        if u and not u.dead and not u.gone then
          proxy_size(p, M)
          proxy_move(p, u.x, u.y, u.z)
        else
          proxy_move(p, 0, -10000, 0)
        end
      elseif D and not D.dead then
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
  if S.log_hits then print(("dragon anim %s (%s)"):format(name, D.state)) end
  local _, _, dur = D.inst:animation()
  D.dur = dur or 1
end

-- Metres on the dragon's own scale (1.0 = DAO's original size).
local function m(x) return x * S.dscale end

-- Sound, all from DAO's own banks in the user's install: the dragon's voice
-- set (ss_dragon: roars, attack grunts, pain, death), its creature bank
-- (c_dragona: snorts, breathing, wing beats) and the spell bank's fire.
local SND = {
  roar = {"ss_dragon.fsb", "ss_dragon_taunt_", 4},
  atk = {"ss_dragon.fsb", "ss_dragon_atk_", 5},
  pain = {"ss_dragon.fsb", "ss_dragon_pain_", 4},
  death = {"ss_dragon.fsb", "ss_dragon_death_", 5},
  snort = {"c_dragona_bank02.fsb", "dragona_snort_", 6},
  inhale = {"c_dragona_bank02.fsb", "dragona_breath_", 4},
  wings = {"c_dragona_bank02.fsb", "dragona_wing_buff_", 6},
  fire_start = {"vfx_spells.fsb", {"fire_start2"}},
  fire_loop = {"vfx_spells.fsb", {"fire_loop"}},
  ball = {"vfx_spells.fsb", {"fire_start3"}},
  boom = {"vfx_spells.fsb", {"explosion"}},
  thud = {"vfx_spells.fsb", {"impact16", "rock_fall_1"}},
}
local sounds = {}

local function sound_list(kind)
  local list = sounds[kind]
  if list then return list end
  list = {}
  local set = SND[kind]
  local names = set[2]
  if type(names) == "string" then
    local prefix = names
    names = {}
    for i = 1, set[3] do names[i] = prefix .. i end
  end
  for _, name in ipairs(names) do
    local ok, snd = pcall(sound.load, "dao:" .. set[1] .. "/" .. name)
    if ok then list[#list + 1] = snd
    elseif not S.sound_warned then S.sound_warned = true; print("dao_dragon: no sound " .. name .. ": " .. tostring(snd)) end
  end
  sounds[kind] = list
  return list
end

local function preload_sounds()
  if not S.sound then return end
  local t0 = now()
  for kind in pairs(SND) do sound_list(kind) end
  print(("dao_dragon: sounds loaded in %.2fs"):format(now() - t0))
end

-- Plays one of a kind's sounds at a point (nil: everywhere at once).
local function sfx(kind, x, y, z, opts)
  if not S.sound or not SND[kind] then return nil end
  local list = sound_list(kind)
  if #list == 0 then return nil end
  opts = opts or {}
  local o = {volume = (opts.volume or 1) * S.volume, pitch = opts.pitch or (0.94 + math.random() * 0.12),
             loop = opts.loop or false, near = 14 * M, far = 260 * M}
  if x then o.x, o.y, o.z = x, y, z end
  return sound.play(list[math.random(#list)], o)
end

-- The armies' sounds. Blows, impacts and bows come from DAO's weapon bank;
-- grunts, pain and death cries from each side's voice sets: ss_hurlock and
-- ss_genlock for the darkspawn, and for Ferelden the guard's and the
-- Redcliffe knights' sets, whose wordless lines (talk-table entries with no
-- text: the grunts and screams) are listed here by number.
local FER_VOICES, UNIT_SND = {"guard", "knight1", "knight2", "knight3"}, {}
do
  local function names(fmt, list) local t = {} for i, v in ipairs(list) do t[i] = fmt:format(v) end return t end
  local function range(a, b) local t = {} for i = a, b do t[#t + 1] = i end return t end
  local WEP = "glo_fly_wep.fsb"
  UNIT_SND = {
    swing_sword = {WEP, names("fly_wep_swsh_swrd_s%02d", range(1, 6))},
    swing_axe = {WEP, names("fly_wep_swsh_axe_s%02d", range(1, 6))},
    swing_blunt = {WEP, names("fly_wep_swsh_blnt_s%02d", range(1, 4))},
    hit_sword = {WEP, names("fly_swrd_imp_%02d", range(1, 13))},
    hit_axe = {WEP, names("fly_axe_imp_%02d", range(1, 11))},
    hit_blunt = {WEP, names("fly_blnt_imp_%02d", range(1, 7))},
    armour = {WEP, {"met_armor_imp01", "met_armor_imp02", "met_armor_imp03", "met_armor_imp05"}},
    longbow = {WEP, {"cbt_longbow_fire1", "cbt_longbow_fire2", "cbt_longbow_fire5", "cbt_longbow_fire6"}},
    shortbow = {WEP, names("fly_wep_proj_bow_fire%d", {1, 2, 4, 5, 6})},
    draw = {WEP, names("cbt_longbow_aimreload%d", {1, 2, 6, 7, 9})},
  }
  local GUARD_DEATH = names("%d_m", range(276820, 276829))
  local VOICES = {
    hurlock = {"ss_hurlock.fsb", names("ss_hurlock_attack_grunt_%d", range(1, 9)),
               names("ss_hurlock_pain_grunt_%d", range(1, 10)), names("ss_hurlock_death_%d", range(1, 5))},
    genlock = {"ss_genlock.fsb", names("ss_genlock_attack_grunt_%d", range(1, 9)),
               names("ss_genlock_pain_grunt_%d", range(1, 10)), names("ss_genlock_death_%d", range(1, 5))},
    guard = {"ss_guard.fsb", names("%d_m", range(276796, 276805)), names("%d_m", range(276807, 276816)), GUARD_DEATH},
    knight1 = {"ss_arl_knight_1.fsb", names("%d_m", range(332842, 332851)), names("%d_m", range(332853, 332862)),
               names("%d_m", range(332866, 332869))},
    knight2 = {"ss_arl_knight_2.fsb", names("%d_m", range(332954, 332963)), names("%d_m", range(332965, 332974))},
    knight3 = {"ss_arl_knight_3.fsb", names("%d_m", range(333137, 333145)), names("%d_m", range(333147, 333156)),
               {"333160_m", "333163_m"}},
  }
  for name, v in pairs(VOICES) do
    UNIT_SND["v_" .. name .. "_attack"] = {v[1], v[2]}
    UNIT_SND["v_" .. name .. "_pain"] = {v[1], v[3]}
    UNIT_SND["v_" .. name .. "_death"] = v[4] and {v[1], v[4]} or {"ss_guard.fsb", GUARD_DEATH}
  end
  for kind, set in pairs(UNIT_SND) do SND[kind] = set end
end

local function preload_unit_sounds()
  if not S.sound or S.unit_sounds_loaded then return end
  S.unit_sounds_loaded = true
  local t0, n = now(), 0
  for kind in pairs(UNIT_SND) do n = n + #sound_list(kind) end
  print(("dao_dragon: %d battle sounds loaded in %.2fs"):format(n, now() - t0))
end

-- A sound from a fighter. Only those within earshot of the player are heard,
-- and only so many a second: a battle of hundreds stays a din, not a roar of
-- noise (the budget refills in update_soldiers).
local usnd = {tokens = 8, near = 3, far = 45}   -- near, far: m
local function unit_sfx(s, kind, vol)
  if not S.sound or not kind or not SND[kind] or usnd.tokens < 1 then return end
  local px, _, pz = game.pos()
  if (s.x - px) ^ 2 + (s.z - pz) ^ 2 > (usnd.far * M) ^ 2 then return end
  local list = sound_list(kind)
  if #list == 0 then return end
  usnd.tokens = usnd.tokens - 1
  sound.play(list[math.random(#list)], {volume = (vol or 1) * S.volume, pitch = 0.92 + math.random() * 0.16,
    x = s.x, y = s.y + 1.4 * M, z = s.z, near = usnd.near * M, far = usnd.far * M})
end

-- what: "attack", "pain" or "death"; chance: how often (default always).
-- Nobody grunts more than once every 1.5 s; a death cry always gets out.
local function unit_voice(s, what, chance)
  if not s.voice or (chance and math.random() > chance) then return end
  local t = now()
  if what ~= "death" and t - (s.vo_t or -9) < 1.5 then return end
  s.vo_t = t
  unit_sfx(s, "v_" .. s.voice .. "_" .. what, 0.9)
end

local function spawn_dragon(where)
  if not S.active and not enter_arena() then return end
  if not S.model then
    local t0 = now()
    S.model = model.load("dao:" .. DRAGON_MODEL, {parts = DRAGON_PARTS, animations = A .. "*"})
    toast(("High Dragon loaded in %.2fs (%d animations)"):format(now() - t0, S.model:info().animations))
  end
  preload_sounds()
  if D and D.fire_voice then sound.stop(D.fire_voice, 0.1) end
  proxies_remove("dragon")
  local p = where == "perch" and PERCH or CENTRE
  local x, y, z = to_game(p)
  y = ground(x, z, y + 4 * M) or y
  D = {
    inst = S.model:instance(), x = x, y = y, z = z, alt = 0, yaw = 0,
    hp = dragon_max(), state = "idle", t = 0,
    cd = {breath = 6, spit = 3, fly = 10, roar = 0, buffet = 8, melee = 0, sweep = 4, target = 0},
    perched = where == "perch", hits = 0, dead = false, shots = {},
  }
  local px, _, pz = game.pos()
  D.yaw = yaw_to(x, z, px, pz)
  if D.perched then
    play("rst", {loop = true})
    toast("The High Dragon rests on its perch.")
  else
    -- talent_stomp: the landing, from 25 m up and behind, built into the animation.
    D.state, D.hit_done = "landing", false
    play("tal_appr", {loop = false, fade = 0})
    D.wing_t = 0
    toast("The High Dragon lands!")
  end
  proxies_spawn()
end

local function remove_dragon()
  -- (fire_off is defined further down)
  if D and D.fire_voice then sound.stop(D.fire_voice, 0.1); D.fire_voice = nil end
  proxies_remove("dragon")
  D = nil
end

-- Damage the player takes from the dragon, in hit points (of 100).
local function hurt_player(hp)
  if S.log_hits then print(("player hurt %d%s"):format(hp, S.god and " (god mode)" or "")) end
  if S.god or S.player_dead then return end
  -- Coded Arms takes attack - 20 off the player (at least 1), measured.
  pcall(game.damage, game.player(), hp + 20, nil, 0)
end

-- Who the dragon is after: the player (D.target nil) or a soldier.
local function target_pos()
  local t = D and D.target
  if t and not t.dead and not t.gone then return t.x, t.y, t.z end
  if D then D.target = nil end
  return game.pos()
end

-- Distance of (x, z) from the dragon's head (its body is long) and its angle
-- from where the dragon faces, measured at its origin. ang > 0 is the
-- dragon's left (DAO's "l" animations turn that way).
local function rel_of(x, z)
  local hx, _, hz = D.inst:node("Head")
  local d = hx and dist2(hx, hz, x, z) or dist2(D.x, D.z, x, z)
  return d, wrap(yaw_to(D.x, D.z, x, z) - D.yaw)
end

local function target_rel()
  local tx, ty, tz = target_pos()
  local d, ang = rel_of(tx, tz)
  return d, ang, tx, ty, tz
end

-- The dragon picks the nearest foe, the player a little favoured, with some
-- whim so it does not stare at one soldier while others hack at it.
local function choose_target()
  local px, _, pz = game.pos()
  local best, best_score = nil, dist2(D.x, D.z, px, pz) * 0.85 + math.random() * m(6)
  if S.player_dead then best_score = math.huge end
  for _, s in ipairs(soldiers) do
    if not s.dead then
      local score = dist2(D.x, D.z, s.x, s.z) + math.random() * m(6) - (s.dealt or 0) * 0.02
      if score < best_score then best, best_score = s, score end
    end
  end
  if S.log_hits and best ~= D.target then print("dragon targets " .. (best and ("a soldier (" .. best.role .. ")") or "the player")) end
  D.target = best
end

-- Measured on cn_bdy_hdga in its ready pose: head 5 m ahead of the origin.
local function snout() return m(5.0) end
local function reach() return m(6.0) end

-- Nothing of the level between two points (the dragon itself is not in the
-- level's collision, so a line from its jaw starts clear).
local function clear_line(ax, ay, az, bx, by, bz)
  return not S.level or not S.level:raycast(ax, ay, az, bx, by, bz)
end

-- Fire and blows reach the player if either the chest or the eyes can be
-- seen from (x, y, z): a ledge that hides the body but not the head is no cover.
local function exposed(x, y, z, px, py, pz)
  if not px then px, py, pz = game.pos() end
  return clear_line(x, y, z, px, py + 1.0 * M, pz) or clear_line(x, y, z, px, py + 1.6 * M, pz)
end

-- A blow that lands on every body the test passes (feet position given):
-- the player and the soldiers. Returns true if the player was hit.
-- A blow on everyone it reaches. With most, only that many soldiers are
-- hit (the nearest to the dragon): one claw does not fell a whole rank.
local function strike(hp, kind, test, most)
  local px, py, pz = game.pos()
  local hit = test(px, py, pz)
  if hit then hurt_player(hp) end
  local struck = {}
  for _, s in ipairs(soldiers) do
    if not s.dead and test(s.x, s.y, s.z) then struck[#struck + 1] = s end
  end
  if most and #struck > most then
    for _, s in ipairs(struck) do s.sort_d = dist2(D.x, D.z, s.x, s.z) end
    table.sort(struck, function(a, b) return a.sort_d < b.sort_d end)
    for i = #struck, most + 1, -1 do struck[i] = nil end
  end
  for _, s in ipairs(struck) do soldier_hurt(s, hp, kind) end
  return hit
end

local function voice(kind, opts)
  local hx, hy, hz = D.inst:node("Head")
  if not hx then hx, hy, hz = D.x, D.y + D.alt + m(4), D.z end
  return sfx(kind, hx, hy, hz, opts)
end
local function body_sfx(kind, opts) return sfx(kind, D.x, D.y + D.alt + m(2), D.z, opts) end

local function fire_off(fade)
  if D and D.fire_voice then sound.stop(D.fire_voice, fade or 0.4); D.fire_voice = nil end
end

local ACT = {}
local function to_idle() D.state, D.t = "idle", 0; D.next_snort = 3 + math.random() * 5; play("rdy", {loop = true}) end

-- Melee from c_highdraga_cbt.anb: talent_attk_FL/FR (front, by side),
-- talent_attk_BL/BR (behind), talent_kickback (tail sweep).
function ACT.melee(front)
  local _, ang = target_rel()
  local left = ang > 0
  local pool
  if front ~= false then
    pool = left and {"fl_atk_v2", "fl_atk_v3", "tal_l_ram"} or {"fr_atk_v2", "fr_atk_v3", "tal_r_ram"}
  else
    pool = left and {"bl_atk_v1", "bl_atk_v2", "bl_atk_v3", "tal_swp_tl"} or {"br_atk_v1", "br_atk_v2", "br_atk_v3", "tal_swp_tl"}
  end
  local choice = pool[math.random(#pool)]
  D.state, D.t, D.hit_done, D.front = "melee", 0, false, front ~= false
  play(choice)
  if math.random() < 0.6 then voice("atk") end
  D.hit_at = D.dur * 0.45
end

-- talent_sweep: a wide swipe to the side.
function ACT.sweep()
  D.state, D.t, D.hit_done = "sweep", 0, false
  D.cd.sweep = 8
  play("tal_swp")
  voice("atk")
  D.hit_at = D.dur * 0.45
end

-- talent_ranged_v1: the fire breath.
function ACT.breath()
  D.state, D.t = "breath", 0
  voice("inhale", {volume = 1.2})
  D.cd.breath = 12 + math.random() * 4
  play("tal_flm")
  toast("The dragon breathes fire!", 2)
end

-- talent_ranged_v2: a spat fireball.
function ACT.spit()
  D.state, D.t, D.hit_done = "spit", 0, false
  D.cd.spit = 7 + math.random() * 3
  play("tal_spt")
  voice("atk", {volume = 0.8})
  D.hit_at = D.dur * 0.45
end

-- talent_slam: the wing buffet.
function ACT.buffet()
  D.state, D.t, D.hit_done = "buffet", 0, false
  D.cd.buffet = 14
  play("tal_bfft")
  body_sfx("wings", {volume = 1.3, pitch = 0.8})
  voice("atk")
  D.hit_at = D.dur * 0.5
end

function ACT.roar()
  D.state, D.t = "roar", 0
  D.cd.roar = 25
  play("tal_threaten")
  voice("roar", {volume = 1.3})
end

-- Turning on the spot: DAO extracts the rotation from tn30/tn90/tn180, so
-- the yaw is turned here over the animation.
function ACT.turn(by)
  local a = math.abs(by)
  local name, angle
  if a > 2.4 then name, angle = "tn180", math.pi
  elseif a > 1.1 then name, angle = "tn90", math.pi / 2
  else name, angle = "tn30", math.pi / 6 end
  D.state, D.t = "turn", 0
  D.turn_from, D.turn_by = D.yaw, (by > 0 and 1 or -1) * math.min(a, angle)
  play(name .. (by > 0 and "l" or "r"), {loop = false, fade = 0.15})
end

-- The highest ground under the dragon's body: centre, head, tail and wing
-- roots (its body is ~14 m long; the wings reach further but bend).
local FOOT = {{0, 0}, {0, 6}, {0, -6}, {4, 0}, {-4, 0}, {3, 4}, {-3, 4}, {3, -4}, {-3, -4}}
local function body_ground(x, z, yaw, from_y)
  local s, c = math.sin(yaw), math.cos(yaw)
  local top, low = nil, nil
  for _, p in ipairs(FOOT) do
    local side, fwd = m(p[1]), m(p[2])
    local gx, gz = x + s * fwd + c * side, z + c * fwd - s * side
    local g = ground(gx, gz, from_y)
    if g then top = top and math.max(top, g) or g; low = low and math.min(low, g) or g end
  end
  return top, low
end

-- An open place for the dragon to land: firm ground under its whole body, not
-- too steep, nothing solid in the way of its wings, and a clear line to (tx,
-- ty, tz). Tries around (x, z) first, then further out.
local function landing_spot(x, z, y, yaw, tx, ty, tz)
  for ring = 0, 4 do
    for a = 0, (ring == 0 and 0 or 11) do
      local ang = yaw + a * math.pi / 6
      local cx, cz = x + math.sin(ang) * m(ring * 4), z + math.cos(ang) * m(ring * 4)
      local top, low = body_ground(cx, cz, yaw, y + 25 * M)
      local g = ground(cx, cz, y + 25 * M)
      if top and g and top - low < m(3) and math.abs(g - y) < 15 * M then
        local h = top + m(3)
        local open = true
        for k = 0, 3 do
          local da = k * math.pi / 2
          if not clear_line(cx, h, cz, cx + math.sin(da) * m(7), h, cz + math.cos(da) * m(7)) then open = false break end
        end
        if open and (not tx or clear_line(cx, top + m(4), cz, tx, ty, tz)) then return cx, g, cz end
      end
    end
  end
  return nil
end

-- The flight's curve: from D.from to D.to through D.via (or the middle),
-- eased in and out, with a hump of D.fly_peak. Returns x, z, the ground
-- level the flight is drawn from, the hump, and the direction of travel.
local function fly_path(f)
  local a, b = D.from, D.to
  local mid = D.via or {(a[1] + b[1]) / 2, (a[2] + b[2]) / 2, (a[3] + b[3]) / 2}
  local e = f * f * (3 - 2 * f)
  local u = 1 - e
  local x = u * u * a[1] + 2 * u * e * mid[1] + e * e * b[1]
  local z = u * u * a[3] + 2 * u * e * mid[3] + e * e * b[3]
  local y = u * a[2] + e * b[2]
  local tx = 2 * u * (mid[1] - a[1]) + 2 * e * (b[1] - mid[1])
  local tz = 2 * u * (mid[3] - a[3]) + 2 * e * (b[3] - mid[3])
  return x, z, y, math.sin(f * math.pi) * D.fly_peak, tx, tz
end

-- Room under the body: none at take-off and touch-down, 2.5 m in the air.
local function fly_clearance(f) return m(2.5) * math.min(1, math.sin(f * math.pi) * 3) end

-- Plans the extra height the whole flight needs to pass over the terrain
-- under its path (sampled once at take-off, widened so it climbs before a
-- ridge rather than at it).
local FLY_STEPS = 48
local function plan_flight()
  local need = {}
  for i = 0, FLY_STEPS do
    local f = i / FLY_STEPS
    local x, z, y, alt, tx, tz = fly_path(f)
    local yaw = (tx ~= 0 or tz ~= 0) and math.atan(tx, tz) or D.yaw
    local top = body_ground(x, z, yaw, y + alt + m(150))
    need[i] = top and math.max(0, top + fly_clearance(f) - (y + alt)) or 0
  end
  local lift = {}
  for i = 0, FLY_STEPS do
    local v = 0
    for j = math.max(0, i - 4), math.min(FLY_STEPS, i + 4) do v = math.max(v, need[j]) end
    lift[i] = v
  end
  D.plan = lift
end

local function fly_lift(f)
  if not D.plan then return 0 end
  local p = f * FLY_STEPS
  local i = math.min(FLY_STEPS - 1, math.floor(p))
  local k = p - i
  return D.plan[i] * (1 - k) + D.plan[i + 1] * k
end

-- Flight: fly_short / fly_long rise and settle in place (the travel is
-- extracted), so the dragon is moved here: a hop towards the player, or a
-- long flight over the arena through one of the area's ai_move waypoints.
function ACT.fly(long)
  local px, py, pz = target_pos()
  D.state, D.t = "fly", 0
  D.from = {D.x, D.y + D.alt, D.z}
  D.alt = 0
  local via = nil
  if long ~= false and #S.waypoints > 0 then
    local w = S.waypoints[math.random(#S.waypoints)]
    local wx, wy, wz = to_game(w)
    via = {wx, wy, wz}
  end
  D.via = via
  local back = yaw_to(px, pz, D.x, D.z)
  local k = snout() + reach() * 0.8
  local lx, lz = px + math.sin(back) * k, pz + math.cos(back) * k
  if long == false then
    -- A hop: at most 14 m of the way.
    local dx, dz = lx - D.x, lz - D.z
    local len = math.sqrt(dx * dx + dz * dz)
    local maxd = m(14)
    if len > maxd then lx, lz = D.x + dx / len * maxd, D.z + dz / len * maxd end
  end
  local sx, sy, sz = landing_spot(lx, lz, py, back, px, py + 1.6 * M, pz)
  if sx then lx, lz = sx, sz end
  D.to = {lx, sy or ground(lx, lz, py + 8 * M) or py, lz}
  D.cd.fly = 16 + math.random() * 6
  play(long == false and "fly_short" or "fly_long", {loop = false, fade = 0.2})
  D.fly_time = D.dur
  D.fly_peak = long == false and m(3) or m(10)
  D.wing_t = 0
  D.lift = 0
  plan_flight()
  if long ~= false then toast("The dragon takes to the air!", 2); voice("roar") end
end

local function face_player(dt, rate)
  local _, _, px, _, pz = target_rel()
  D.yaw = D.yaw + wrap(yaw_to(D.x, D.z, px, pz) - D.yaw) * math.min(1, dt * rate)
end

local puff  -- fire puffs (defined with the drawing)

local function update_shots(dt)
  for i = #D.shots, 1, -1 do
    local s = D.shots[i]
    s.t = s.t + dt
    local f = math.min(1, s.t / s.time)
    s.x, s.y, s.z = s.a[1] + (s.b[1] - s.a[1]) * f, s.a[2] + (s.b[2] - s.a[2]) * f, s.a[3] + (s.b[3] - s.a[3]) * f
    if f >= 1 then
      sfx("boom", s.x, s.y, s.z, {volume = 1.3})
      for _ = 1, 14 do
        puff(s.x, s.y, s.z, (math.random() - 0.5) * m(9), math.random() * m(5), (math.random() - 0.5) * m(9), m(1.2), m(4), 0.7, 1.2)
      end
      local ax, ay, az = s.a[1] - s.x, s.a[2] - s.y, s.a[3] - s.z
      local al = math.max(1e-3, math.sqrt(ax * ax + ay * ay + az * az))
      local bx, by, bz = s.x + ax / al * 0.5 * M, s.y + ay / al * 0.5 * M, s.z + az / al * 0.5 * M
      if strike(28, "fire", function(x, y, z)
        return dist2(s.x, s.z, x, z) < 3.0 * M and math.abs(y - s.y) < 4 * M and exposed(bx, by, bz, x, y, z)
      end) then toast("Burned!", 1) end
      table.remove(D.shots, i)
    end
  end
end

local function update_dragon(dt)
  if not D then return end
  local inst = D.inst
  inst:update(dt)
  D.t = D.t + dt
  for k, v in pairs(D.cd) do D.cd[k] = math.max(0, v - dt) end
  update_shots(dt)

  if D.dead then
    if D.state == "dying" and inst:finished() then
      D.state = "dead_loop"
      play("die_lp", {loop = true})
    end
    return
  end

  if D.hp <= 0 then
    D.dead, D.state, D.flame, D.alt = true, "dying", false, 0
    D.y = ground(D.x, D.z, D.y + 8 * M) or D.y
    play("die_v1", {loop = false, fade = 0.15})
    fire_off(0.2)
    voice("death", {volume = 1.4, pitch = 1})
    proxies_remove("dragon")
    toast("THE HIGH DRAGON IS SLAIN", 8)
    return
  end

  local d, ang, px, py, pz = target_rel()

  if D.perched then
    face_player(dt, 1)
    local near_soldier = false
    for _, s in ipairs(soldiers) do if not s.dead and dist2(D.x, D.z, s.x, s.z) < m(45) then near_soldier = true break end end
    if S.ai and (d < m(45) or D.hits > 0 or near_soldier) then
      D.perched = false
      ACT.fly(true)
    end
    return
  end

  if D.state == "landing" then
    if D.t < D.dur * 0.75 then
      D.wing_t = (D.wing_t or 0) - dt
      if D.wing_t <= 0 then D.wing_t = 0.85; body_sfx("wings", {volume = 0.9}) end
    end
    if not D.hit_done and D.t > D.dur * 0.8 then
      D.hit_done = true
      body_sfx("thud", {volume = 1.5, pitch = 0.7})
      D.roar_at = D.t + 0.5
      if strike(40, "crush", function(x, y, z) return dist2(D.x, D.z, x, z) < m(9) and math.abs(y - D.y) < m(5) end) then toast("Crushed!", 1.5) end
    end
    if D.roar_at and D.t > D.roar_at then D.roar_at = nil; voice("roar", {volume = 1.3}) end
    if inst:finished() then D.roar_at = nil; to_idle() end
    return
  end

  if D.state == "fly" then
    D.wing_t = (D.wing_t or 0) - dt
    if D.wing_t <= 0 and D.t < D.fly_time * 0.85 then D.wing_t = 0.8 + math.random() * 0.2; body_sfx("wings", {volume = 0.9}) end
    local f = math.min(1, D.t / D.fly_time)
    local x, z, y, alt, tx, tz = fly_path(f)
    D.x, D.z, D.y = x, z, y
    D.alt = alt + fly_lift(f)
    -- A last check against the ground under the body as it is turned now.
    local top = body_ground(D.x, D.z, D.yaw, D.y + D.alt + m(150))
    if top then
      local need = math.max(0, top + fly_clearance(f) - (D.y + D.alt))
      local lift = D.lift or 0
      D.lift = lift + (need - lift) * math.min(1, dt * (need > lift and 12 or 3))
      D.alt = D.alt + D.lift
      if f > 0.1 and f < 0.9 and top - (D.y + D.alt) > (D.sink or 0) then
        D.sink = top - (D.y + D.alt)
        D.sink_at = ("f %.2f planned %.1f m, late lift %.1f m"):format(f, fly_lift(f) / S.dscale, D.lift / S.dscale)
      end
    end
    if f < 0.8 and (tx ~= 0 or tz ~= 0) then
      D.yaw = D.yaw + wrap(math.atan(tx, tz) - D.yaw) * math.min(1, dt * 3)
    else
      face_player(dt, 2)
    end
    if f >= 1 then
      D.alt = 0
      D.y = ground(D.x, D.z, D.y + 8 * M) or D.y
      body_sfx("thud", {volume = D.fly_peak > m(5) and 1.2 or 0.7, pitch = 0.75})
      if S.log_hits then print(("dragon flight: deepest into the ground %.1f m %s"):format((D.sink or 0) / S.dscale, D.sink_at or "")) end
      D.sink, D.sink_at = 0, nil
      to_idle()
    end
    return
  end

  if D.state == "turn" then
    local f = math.min(1, D.t / math.max(0.1, D.dur * 0.85))
    D.yaw = wrap(D.turn_from + D.turn_by * f * f * (3 - 2 * f))
    if inst:finished() or D.t > D.dur then to_idle() end
    return
  end

  if D.state == "melee" or D.state == "sweep" then
    if not D.hit_done and D.t >= D.hit_at then
      D.hit_done = true
      local sweep, front = D.state == "sweep", D.front
      strike(sweep and 25 or (front and 30 or 22), sweep and "knock" or "claw", function(x, y, z)
        local hd, a = rel_of(x, z)
        local hips = dist2(D.x, D.z, x, z)
        local hit
        if sweep then hit = hips < m(11) and math.abs(a) > 0.5 and math.abs(a) < 2.4
        elseif front then hit = hd < reach() * 1.2 and math.abs(a) < 1.0
        else hit = hips < m(12) and math.abs(a) > 1.8 end
        return hit and math.abs(y - D.y) < m(6) and exposed(D.x, D.y + m(3), D.z, x, y, z)
      end, sweep and 5 or 3)
    end
    if inst:finished() or D.t > D.dur + 0.5 then to_idle() end
    return
  end

  if D.state == "buffet" then
    if not D.hit_done and D.t >= D.hit_at then
      D.hit_done = true
      if strike(18, "knock", function(x, y, z)
        return rel_of(x, z) < m(14) and exposed(D.x, D.y + m(4), D.z, x, y, z)
      end) then toast("Blown back by the wings!", 1.5) end
    end
    if inst:finished() then to_idle() end
    return
  end

  if D.state == "spit" then
    face_player(dt, 1.5)
    if not D.hit_done and D.t >= D.hit_at then
      D.hit_done = true
      local hx, hy, hz = D.inst:node("Head")
      if hx then
        local dd = dist2(hx, hz, px, pz)
        local bx, by, bz = px, py + 1 * M, pz
        local wx, wy, wz = S.level:raycast(hx, hy, hz, bx, by, bz)
        if wx then bx, by, bz = wx, wy, wz; dd = dist2(hx, hz, bx, bz) end
        D.shots[#D.shots + 1] = {a = {hx, hy, hz}, b = {bx, by, bz}, x = hx, y = hy, z = hz, t = 0, time = math.max(0.3, dd / (25 * M))}
        sfx("ball", hx, hy, hz, {volume = 1.2})
      end
    end
    if inst:finished() then to_idle() end
    return
  end

  if D.state == "breath" then
    face_player(dt, 0.8)
    -- The flame comes out between 1.4 s and 4.0 s of tal_flm.
    local was = D.flame
    D.flame = D.t > 1.4 and D.t < 4.0
    local hx, hy, hz = D.inst:node("Jaw")
    if not hx then hx, hy, hz = D.x, D.y + m(4), D.z end
    if D.flame and not was then
      sfx("fire_start", hx, hy, hz, {volume = 1.6})
      fire_off(0)
      D.fire_voice = sfx("fire_loop", hx, hy, hz, {volume = 1.3, loop = true, pitch = 0.9})
    elseif was and not D.flame then
      fire_off(0.5)
    end
    if D.fire_voice then sound.move(D.fire_voice, hx, hy, hz) end
    if D.flame then
      D.burn = (D.burn or 0) + dt
      if D.burn > 0.25 then
        D.burn = 0
        local ax, ay, az = px - hx, py + 1.0 * M - hy, pz - hz
        local al = math.max(1e-3, math.sqrt(ax * ax + ay * ay + az * az))
        ax, ay, az = ax / al, ay / al, az / al
        strike(6, "fire", function(x, y, z)
          local vx, vy, vz = x - hx, y + 1.0 * M - hy, z - hz
          local vl = math.sqrt(vx * vx + vy * vy + vz * vz)
          if vl > m(22) then return false end
          local along = (vx * ax + vy * ay + vz * az)
          -- Inside the jet: within ~17 degrees, widening near the mouth.
          return (vl < m(3) or along > vl * 0.955) and exposed(hx, hy, hz, x, y, z)
        end)
      end
    end
    if inst:finished() then D.flame = false; fire_off(0.5); to_idle() end
    return
  end

  if D.state == "roar" or D.state == "flinch" or D.state == "anim" then
    if inst:finished() or D.t > D.dur + 0.5 then to_idle() end
    return
  end

  if D.state == "idle" then
    D.next_snort = (D.next_snort or 4) - dt
    if D.next_snort <= 0 then D.next_snort = 4 + math.random() * 6; voice("snort", {volume = 0.8}) end
  end

  if not S.ai then return end

  if D.cd.target == 0 then
    D.cd.target = 4 + math.random() * 4
    choose_target()
    d, ang, px, py, pz = target_rel()
  end

  -- Choose, as the original combat set does: claws and rams in front, the
  -- tail behind, sweeps to the side, fire at range, flight when far.
  local hips = dist2(D.x, D.z, px, pz)
  if hips < m(12) and math.abs(ang) > 2.0 then ACT.melee(false) return end
  if D.cd.sweep == 0 and hips < m(10) and math.abs(ang) > 0.7 and math.abs(ang) <= 2.0 then ACT.sweep() return end
  if d < reach() and math.abs(ang) < 0.7 then ACT.melee(true) return end
  if D.cd.roar == 0 and D.hp < dragon_max() * 0.5 and not D.roared_half then D.roared_half = true; ACT.roar() return end
  if D.cd.buffet == 0 and d < m(12) then ACT.buffet() return end
  if math.abs(ang) > 0.45 then ACT.turn(ang) return end
  if D.cd.breath == 0 and d < m(20) then ACT.breath() return end
  if D.cd.spit == 0 and d > m(12) then ACT.spit() return end
  if D.cd.fly == 0 and d > m(30) then ACT.fly(true) return end
  if d > reach() * 1.1 and D.t > 1.0 then ACT.fly(false) return end
end

---------------------------------------------------------------------------
-- Soldiers: Ferelden soldiers -- DAO humans in their own armour, sword and
-- shield or longbow, with DAO's combat animations -- who fight the dragon
-- beside the player. dragon_soldiers [n|clear] or the menu. The darkspawn
-- (dragon_darkspawn [n|clear]) use the same bodies-and-brains as a second
-- side: each fighter picks the nearest foe, and the two sides fight it out.

local SOLDIER_KITS = {
  {body = "hm_arm_hvya_0.mmh", extra = {"hm_boo_hvya_0.mmh", "hm_glv_hvya_0.mmh", "hm_hlh_h01a_0.mmh"}},
  {body = "hm_arm_hvyb_0.mmh", extra = {"hm_boo_hvyb_0.mmh", "hm_glv_hvyb_0.mmh", "hm_hlh_h02a_0.mmh"}},
  {body = "hm_arm_medb_0.mmh", extra = {"hm_boo_medb_0.mmh", "hm_glv_medb_0.mmh", "hm_hlh_m01a_0.mmh"}},
}
local SOLDIER_HEAD = {"hm_uhm_basa_0.mmh", "hm_uem_basa_0.mmh", "hm_ulm_basa_0.mmh"}
local SOLDIER_ANIMS = {"mh_c.sw_*", "mh_c.bw_*", "mh_c.rct_*", "mh_m.cmov_rf", "mh_c.tal_wcry"}
local GEAR = {sword = "w_lsw_ls01a_0.mmh", shield = "w_shd_kita_0.mmh", bow = "w_lbw_lb01a_0.mmh",
              quiver = "w_qui_qu01a_0.mmh"}
local HAND_R, HAND_L = "Prop01", "Prop02"   -- DAO's weapon hard points (right hand, left hand)
-- A quiver across the back from Prop09 (the upper back), solved from that
-- joint's axes: the quiver's -Y end (the arrows) up over the right shoulder.
local BACK, QUIVER_AT = "Prop09", {at = {-0.02, 0.01, 0.34}, rot = {24.4, -0.5, -4.0}}
local MAX_SOLDIERS = 300  -- skinned on the GPU: 100 hold 60 fps, 300 about 50
local SOLDIER_HP = 100
local SOLDIER_HIT = 16          -- dragon hit points per sword blow
local ARROW_HIT = 10
local RUN_SPEED = 5.0           -- m/s

-- The darkspawn: hurlocks (DAO's human skeleton) and the shorter genlocks
-- (the same joints), which play the same human combat animations, with
-- darkspawn swords, axes, maces, shields and short bows.
local DS_KITS = {
  {body = "cn_bdy_hlka_0.mmh", parts = {"cn_hed_hlk1a_0.mmh", "cn_eye_hlka_0.mmh"}, archers = 0},
  {body = "cn_bdy_hlkb_0.mmh", parts = {"cn_hed_hlk2a_0.mmh", "cn_eye_hlk2a_0.mmh"}, archers = 0},
  {body = "cn_bdy_hlkc_0.mmh", parts = {"cn_hed_hlk3a_0.mmh", "cn_eye_hlka_0.mmh"}, archers = 0},
  {body = "cn_bdy_glka_0.mmh", parts = {"cn_hed_glk1a_0.mmh", "cn_eye_glka_0.mmh"}, archers = 0.6},
  {body = "cn_bdy_glkb_0.mmh", parts = {"cn_hed_glk2a_0.mmh", "cn_eye_glk2a_0.mmh"}, archers = 0.6},
  {body = "cn_bdy_glkc_0.mmh", parts = {"cn_hed_glk3a_0.mmh", "cn_eye_glka_0.mmh"}, archers = 0.6},
}
local DS_GEAR = {sword = "w_lsw_dssa_0.mmh", axe = "w_axe_dsaxa_0.mmh", mace = "w_mce_dsmca_0.mmh",
                 shield = "w_shd_dssa_0.mmh", bow = "w_sbw_dssba_0.mmh", quiver = "w_qui_qu03a_0.mmh"}
local DS_HP = 75                -- the horde outnumbers Ferelden; each one is frailer
local UNIT_HIT = 20             -- a blow between soldiers and darkspawn
local UNIT_ARROW = 12
local PLAYER_HIT, PLAYER_ARROW = 6, 4   -- darkspawn blows and arrows on the player
local GUN_DAMAGE = 0.5          -- darkspawn hit points per point of Coded Arms attack (pistol: 3 shots)
local ENGAGE = 35               -- m: soldiers leave the dragon for darkspawn this close
local MELEE = 1.5               -- m between a fighter and its foe

local kit = nil   -- loaded models: {bodies = {model...}, sword, shield, bow (instances)}
local arrows, stuck = {}, {}  -- in flight; stuck in someone or the ground (see Arrows)
local dskit = nil -- the darkspawn's: {bodies = {{model, archers}...}, gear = {name = instance}}
local sides = {fer = {}, ds = {}}  -- the living on each side, rebuilt every frame

local function load_soldier_models()
  if kit then return kit end
  local t0 = game.clock()
  kit = {bodies = {}}
  for _, k in ipairs(SOLDIER_KITS) do
    local parts = {}
    for _, p in ipairs(SOLDIER_HEAD) do parts[#parts + 1] = p end
    for _, p in ipairs(k.extra) do parts[#parts + 1] = p end
    local ok, mdl = pcall(model.load, "dao:" .. k.body, {parts = parts, animations = SOLDIER_ANIMS})
    if not ok then
      print("dao_dragon: soldier kit " .. k.body .. ": " .. tostring(mdl) .. " (without armour pieces)")
      ok, mdl = pcall(model.load, "dao:" .. k.body, {parts = SOLDIER_HEAD, animations = SOLDIER_ANIMS})
    end
    if ok then kit.bodies[#kit.bodies + 1] = mdl end
  end
  for name, file in pairs(GEAR) do
    local ok, mdl = pcall(model.load, "dao:" .. file)
    if ok then kit[name] = mdl:instance() else print("dao_dragon: " .. file .. ": " .. tostring(mdl)) end
    if ok and name == "bow" then kit.bow_tips = {{mdl:support(0, 1, 0)}, {mdl:support(0, -1, 0)}} end
  end
  print(("dao_dragon: soldiers loaded in %.2fs (%d kits)"):format(game.clock() - t0, #kit.bodies))
  preload_unit_sounds()
  return kit
end

local function load_darkspawn_models()
  if dskit then return dskit end
  local t0 = game.clock()
  dskit = {bodies = {}, gear = {}}
  for _, k in ipairs(DS_KITS) do
    local ok, mdl = pcall(model.load, "dao:" .. k.body, {parts = k.parts, animations = SOLDIER_ANIMS})
    if ok then dskit.bodies[#dskit.bodies + 1] = {model = mdl, archers = k.archers,
                                                  voice = k.body:find("glk") and "genlock" or "hurlock"}
    else print("dao_dragon: darkspawn " .. k.body .. ": " .. tostring(mdl)) end
  end
  for name, file in pairs(DS_GEAR) do
    local ok, mdl = pcall(model.load, "dao:" .. file)
    if ok then dskit.gear[name] = mdl:instance() else print("dao_dragon: " .. file .. ": " .. tostring(mdl)) end
    if ok and name == "bow" then dskit.bow_tips = {{mdl:support(0, 1, 0)}, {mdl:support(0, -1, 0)}} end
  end
  print(("dao_dragon: darkspawn loaded in %.2fs (%d kinds)"):format(game.clock() - t0, #dskit.bodies))
  preload_unit_sounds()
  return dskit
end

local function splay(s, name, loop, fade)
  s.anim = name
  s.inst:play("mh_c." .. name, {loop = loop or false, fade = fade or 0.2})
  local _, _, dur = s.inst:animation()
  s.dur = dur or 1
  s.t = 0
end
local function srun(s)
  if s.anim ~= "cmov_rf" then
    s.anim = "cmov_rf"
    s.inst:play("mh_m.cmov_rf", {loop = true, fade = 0.2})
  end
end
local function sready(s)
  local name = s.role == "archer" and "bw_rdy" or "sw_rdy"
  if s.anim ~= name then splay(s, name, true) end
end

-- Where a soldier wants to stand: a slot around the dragon's body (archers
-- further out).
local function soldier_goal(s)
  if not D or D.dead then return nil end
  local cx, cz = D.x + math.sin(D.yaw) * m(2), D.z + math.cos(D.yaw) * m(2)
  local r = s.role == "archer" and m(s.range) or m(s.reach)
  return cx + math.sin(s.slot) * r, cz + math.cos(s.slot) * r, cx, cz
end

-- How high a unit may stand: a few metres over the fighting ground. The
-- slopes around it are gentle enough to walk, and a chase used to end on the
-- mountainside or a rock top 20-30 m up. Above it a unit may only go down.
local function unit_ceiling()
  if not S.floor then
    local cx, cy, cz = to_game(CENTRE)
    S.floor = ground(cx, cz, cy + 8 * M) or cy
  end
  return S.floor + 4 * M
end

-- One step towards (gx, gz) over the ground, turning aside from walls and
-- drops. Returns true when there.
local function soldier_step(s, gx, gz, dt)
  local dx, dz = gx - s.x, gz - s.z
  local dist = math.sqrt(dx * dx + dz * dz)
  if dist < 0.4 * M then return true end
  local want = math.atan(dx, dz)
  local step = math.min(dist, RUN_SPEED * M * dt)
  local ceiling = unit_ceiling()
  for _, off in ipairs({0, 0.45, -0.45, 0.9, -0.9, 1.5, -1.5}) do
    local a = want + off
    local sx, sz = math.sin(a), math.cos(a)
    local nx, nz = s.x + sx * step, s.z + sz * step
    local g = ground(nx, nz, s.y + 1.0 * M)
    -- Up no steeper than about 40 degrees, down a little more: units keep
    -- to the walkable ground instead of climbing rock faces.
    if g and g - s.y < step * 0.85 + 0.01 * M and s.y - g < step * 1.5 + 0.1 * M and (g <= ceiling or g <= s.y)
       and clear_line(s.x, s.y + 0.7 * M, s.z, nx + sx * 0.5 * M, g + 0.7 * M, nz + sz * 0.5 * M) then
      s.x, s.y, s.z = nx, g, nz
      s.yaw = s.yaw + wrap(a - s.yaw) * math.min(1, dt * 10)
      s.stuck = 0
      return false
    end
  end
  s.stuck = (s.stuck or 0) + dt
  if s.stuck > 1.5 then s.stuck = 0; s.slot = s.slot + (math.random() - 0.5) * 2 end
  return false
end

local function dragon_take(hp, from)
  if not D or D.dead then return end
  D.hp = D.hp - hp
  D.hits = D.hits + 1
  if from then from.dealt = (from.dealt or 0) + hp end
  if S.log_hits then print(("dragon hit by a soldier: %d, hp %.0f"):format(hp, D.hp)) end
end

-- The dragon's blows on a soldier. Soldiers are tougher than they look in
-- hit points but the dragon is the dragon: fire and claws kill in seconds.
function soldier_hurt(s, hp, kind)
  if s.dead then return end
  local unit_kind = kind == "blow" or kind == "arrow" or kind == "shot"
  s.hp = s.hp - (unit_kind and hp or hp * 1.2)
  if kind == "fire" then s.scorch = math.min(1, (s.scorch or 0) + 0.25) end
  if s.hp <= 0 then
    s.dead, s.state = true, "dead"
    s.burnt = kind == "fire"
    s.dead_t = 0
    unit_voice(s, "death")
    splay(s, "sw_die_v" .. math.random(3), false, 0.1)
    if D and D.target == s then D.target = nil end
    if s.side == "ds" then S.ds_slain = (S.ds_slain or 0) + 1 else S.fallen = (S.fallen or 0) + 1 end
    if S.log_hits then print(("%s (%s) killed by %s"):format(s.side, s.role, kind)) end
    return
  end
  unit_voice(s, "pain", 0.5)
  if kind == "knock" or kind == "crush" then
    s.state = "down"
    s.down_t = 0
    local away = yaw_to(D.x, D.z, s.x, s.z)
    s.kx, s.kz = math.sin(away) * m(9), math.cos(away) * m(9)
    splay(s, "rct_kdwn_lp_v1", true, 0.1)
  elseif s.state ~= "down" and math.random() < 0.35 then
    s.state = "flinch"
    splay(s, "rct_kbck", false, 0.1)
  end
end

-- Level ground with head room, near the height of the fight; on the first
-- tries also in view of it and joined to it by walkable ground (so the
-- soldiers can run straight in, and none start on a ledge or a hilltop).
local function soldier_spot(cx, cz, cy, r0, r1)
  r0, r1 = r0 or 16, r1 or 36
  local function walkable(x, y, z)
    local dx, dz = cx - x, cz - z
    local n = math.ceil(math.sqrt(dx * dx + dz * dz) / M)
    for i = 1, n do
      local g = ground(x + dx * i / n, z + dz * i / n, y + 1.2 * M)
      if not g or math.abs(g - y) > 0.8 * M then return false end
      y = g
    end
    return true
  end
  for try = 1, 160 do
    local a, r = math.random() * 2 * math.pi, m(r0 + math.random() * (r1 - r0))
    local x, z = cx + math.sin(a) * r, cz + math.cos(a) * r
    local g = ground(x, z, cy + 15 * M)
    if g and math.abs(g - cy) < (try > 120 and 6 or 3) * M and clear_line(x, g + 0.8 * M, z, x, g + 2.2 * M, z) then
      local level = true
      for k = 0, 3 do
        local gx, gz = x + math.sin(k * math.pi / 2) * 1.0 * M, z + math.cos(k * math.pi / 2) * 1.0 * M
        local gg = ground(gx, gz, g + 2 * M)
        if not gg or math.abs(gg - g) > 0.5 * M then level = false break end
      end
      if level and (try > 120 or (clear_line(x, g + 1.5 * M, z, cx, cy + 2 * M, cz) and walkable(x, g, z))) then
        return x, g, z
      end
    end
  end
  local px, py, pz = game.pos()
  return px, py, pz
end

-- n soldiers around the dragon (or the arena's middle), or with at = {x, y,
-- z} in a band 2-14 m around that point.
local function spawn_soldiers(n, at)
  if not S.active and not enter_arena() then return end
  local k = load_soldier_models()
  if #k.bodies == 0 then toast("No soldier models could be loaded.", 4) return end
  local cx, cy, cz
  if at then cx, cy, cz = at[1], at[2], at[3]
  elseif D and not D.perched and D.state ~= "fly" then cx, cy, cz = D.x, D.y, D.z
  else cx, cy, cz = to_game(CENTRE); cy = ground(cx, cz, cy + 8 * M) or cy end
  local made = 0
  for i = 1, n do
    if #soldiers >= MAX_SOLDIERS then break end
    local x, y, z = soldier_spot(cx, cz, cy, at and 2 or nil, at and 14 or nil)
    local archer = (#soldiers % 4) == 3
    local s = {
      inst = k.bodies[math.random(#k.bodies)]:instance(), role = archer and "archer" or "warrior",
      x = x, y = y, z = z, yaw = yaw_to(x, z, cx, cz), hp = SOLDIER_HP, state = "run",
      slot = math.random() * 2 * math.pi, range = 18 + math.random() * 8, reach = 6.5 + math.random() * 3.5, cd = math.random() * 1.5, t = 0,
      side = "fer",
    }
    if archer then s.gl, s.gq, s.tips = k.bow, k.quiver, k.bow_tips else s.gr, s.gl = k.sword, k.shield end
    s.voice, s.wkind, s.bowkind = FER_VOICES[math.random(#FER_VOICES)], "sword", "longbow"
    s.inst:time(math.random() * 0.5)
    soldiers[#soldiers + 1] = s
    srun(s)
    made = made + 1
  end
  toast(("%d soldiers of Ferelden join the fight! (%d on the field)"):format(made, #soldiers), 3)
end

-- n darkspawn in a band 2-16 m around at = {x, y, z} (default: the arena's
-- middle). Hurlocks fight with blades and shields; many genlocks shoot.
local function spawn_darkspawn(n, at)
  if not S.active and not enter_arena() then return end
  local k = load_darkspawn_models()
  if #k.bodies == 0 then toast("No darkspawn models could be loaded.", 4) return end
  local cx, cy, cz
  if at then cx, cy, cz = at[1], at[2], at[3]
  else cx, cy, cz = to_game(CENTRE); cy = ground(cx, cz, cy + 8 * M) or cy end
  local px, _, pz = game.pos()
  local made = 0
  for i = 1, n do
    if #soldiers >= MAX_SOLDIERS then break end
    local x, y, z = soldier_spot(cx, cz, cy, 2, 16)
    local body = k.bodies[math.random(#k.bodies)]
    local archer = math.random() < body.archers
    local s = {
      inst = body.model:instance(), role = archer and "archer" or "warrior", side = "ds",
      x = x, y = y, z = z, yaw = yaw_to(x, z, px, pz), hp = DS_HP, state = "run",
      slot = math.random() * 2 * math.pi, range = 18 + math.random() * 8, reach = 6.5 + math.random() * 3.5,
      cd = math.random() * 1.5, t = 0,
    }
    s.voice, s.bowkind = body.voice, "shortbow"
    if archer then s.gl, s.gq, s.tips = k.gear.bow, k.gear.quiver, k.bow_tips
    else
      local blades, kinds = {k.gear.sword, k.gear.axe, k.gear.mace}, {"sword", "axe", "blunt"}
      local b = math.random(3)
      s.gr, s.wkind = blades[b], kinds[b]
      if math.random() < 0.6 then s.gl = k.gear.shield end
    end
    s.inst:time(math.random() * 0.5)
    soldiers[#soldiers + 1] = s
    srun(s)
    made = made + 1
  end
  S.ds_seen = true
  if unit_proxy_count() < UNIT_PROXIES then
    local parts = {}
    for i = 1, UNIT_PROXIES - unit_proxy_count() do parts[i] = UNIT_PART end
    proxies_spawn(parts)
  end
  toast(("%d darkspawn pour onto the Mountain Top! (%d on the field)"):format(made, #soldiers), 3)
end

local function clear_soldiers()
  for _, s in ipairs(soldiers) do s.gone = true end
  arrows, stuck = {}, {}
  soldiers = {}
  sides = {fer = {}, ds = {}}
  if D then D.target = nil end
  proxies_remove("units")
  S.ds_seen = false
end

local function clear_darkspawn()
  for i = #soldiers, 1, -1 do
    if soldiers[i].side == "ds" then soldiers[i].gone = true; table.remove(soldiers, i) end
  end
  if D and D.target and D.target.gone then D.target = nil end
  proxies_remove("units")
  S.ds_seen = false
end

-- Arrows: DAO's own arrow (plc_arrow_01: nock at the origin, 0.91 m along
-- +Z to the head) on a shallow arc from the bow hand. Those that find a
-- soldier or a darkspawn stay in them; misses end in the ground.
local ARROW_MODEL, ARROW_LEN = "plc_arrow_01.mmh", 0.91
local MAX_STUCK = 400
local arrow_inst = nil

local function arrow_model()
  if arrow_inst == nil then
    local ok, mdl = pcall(model.load, "dao:" .. ARROW_MODEL)
    arrow_inst = ok and mdl:instance() or false
    if not ok then print("dao_dragon: " .. ARROW_MODEL .. ": " .. tostring(mdl)) end
  end
  return arrow_inst
end

local function bow_hand(s)
  local x, y, z = s.inst:node(HAND_L)
  if x then return x, y, z end
  return s.x, s.y + 1.5 * M, s.z
end

local function loose(s, tx, ty, tz, extra)
  local sx, sy, sz = bow_hand(s)
  local d = math.sqrt((tx - sx) ^ 2 + (ty - sy) ^ 2 + (tz - sz) ^ 2)
  local a = {a = {sx, sy, sz}, b = {tx, ty, tz}, t = 0, time = math.max(0.05, d / (30 * M)), from = s, arc = d * 0.04}
  for k, v in pairs(extra or {}) do a[k] = v end
  arrows[#arrows + 1] = a
end

local function soldier_shoot(s)
  if not D then return end
  local tx, ty, tz = D.inst:node("Spine04")
  if not tx then tx, ty, tz = D.x, D.y + m(3), D.z end
  local spread = m(1.5)
  loose(s, tx + (math.random() - 0.5) * spread, ty + (math.random() - 0.5) * spread, tz + (math.random() - 0.5) * spread)
end

-- An arrow at a soldier, a darkspawn or (foe nil) the player. It follows its
-- mark in flight and most of them find it.
local function unit_shoot(s, foe)
  local tx, ty, tz
  if foe then tx, ty, tz = foe.x, foe.y + 1.2 * M, foe.z else tx, ty, tz = game.pos(); ty = ty + 1.2 * M end
  loose(s, tx, ty, tz, {foe = foe, player = foe == nil, hits = math.random() < 0.75,
    miss = {(math.random() - 0.5) * 2.5 * M, (math.random() - 0.5) * 1.5 * M, (math.random() - 0.5) * 2.5 * M}})
end

-- Where an arrow is and which way it points, f of the way along.
local function arrow_at(a, f)
  local dx, dy, dz = a.b[1] - a.a[1], a.b[2] - a.a[2], a.b[3] - a.a[3]
  local x, y, z = a.a[1] + dx * f, a.a[2] + dy * f + a.arc * 4 * f * (1 - f), a.a[3] + dz * f
  local vy = dy + a.arc * 4 * (1 - 2 * f)
  return x, y, z, math.atan(dx, dz), math.atan(vy, math.sqrt(dx * dx + dz * dz))
end

local function stick(a, foe)
  local x, y, z, yaw, pitch = arrow_at(a, 1)
  if #stuck >= MAX_STUCK then table.remove(stuck, 1) end
  if foe then
    -- Kept in the foe's own frame: it turns and walks with them.
    local c, sn = math.cos(-foe.yaw), math.sin(-foe.yaw)
    local ox, oz = x - foe.x, z - foe.z
    stuck[#stuck + 1] = {foe = foe, ox = ox * c + oz * sn, oy = y - foe.y, oz = -ox * sn + oz * c,
                         yaw = yaw - foe.yaw, pitch = pitch, t = 0}
  else
    local g = ground(x, z, y + 1 * M)
    if not g or y - g > 3 * M then return end
    stuck[#stuck + 1] = {x = x, y = g + 0.15 * M, z = z, yaw = yaw, pitch = -0.7 - math.random() * 0.4, t = 0}
  end
end

local function update_arrows(dt)
  for i = #arrows, 1, -1 do
    local a = arrows[i]
    a.t = a.t + dt
    if a.foe or a.player then
      -- Homing on the mark's chest (or beside it, for a miss).
      local tx, ty, tz
      if a.foe then tx, ty, tz = a.foe.x, a.foe.y + 1.2 * M, a.foe.z else tx, ty, tz = game.pos(); ty = ty + 1.2 * M end
      if not a.hits then tx, ty, tz = tx + a.miss[1], ty + a.miss[2], tz + a.miss[3] end
      a.b[1], a.b[2], a.b[3] = tx, ty, tz
    end
    if a.t >= a.time then
      if a.foe and a.foe.gone then
        -- (sent home in flight)
      elseif a.foe then
        if a.hits and not a.foe.dead then
          unit_sfx(a.foe, a.foe.side == "fer" and "armour" or "hit_sword", 0.6)
          soldier_hurt(a.foe, UNIT_ARROW, "arrow"); stick(a, a.foe)
        elseif not a.hits then stick(a, nil) end
      elseif a.player then
        if a.hits then hurt_player(PLAYER_ARROW) else stick(a, nil) end
      else
        dragon_take(ARROW_HIT, a.from)
      end
      table.remove(arrows, i)
    end
  end
  for i = #stuck, 1, -1 do
    local k = stuck[i]
    k.t = k.t + dt
    if (k.foe and k.foe.gone) or k.t > 40 then table.remove(stuck, i) end
  end
end

-- Bowstrings: DAO draws them apart from the bow model, so a line from tip to
-- tip (model:support() found the tips), pulled back to the right hand with
-- an arrow on it while the archer aims.
local function draw_bowstring(s)
  local top, bot = s.tips[1], s.tips[2]
  if not top[1] or not bot[1] then return end
  local ax, ay, az = s.gl:to_world(top[1], top[2], top[3])
  local bx, by, bz = s.gl:to_world(bot[1], bot[2], bot[3])
  local col, w = s.burnt and "#2a2420" or "#cfc6a8", 0.007 * M
  if s.anim == "bw_aim" and s.t > s.dur * 0.3 then
    local hx, hy, hz = s.inst:node(HAND_R)
    local gx, gy, gz = s.inst:node(HAND_L)
    if hx and gx then
      render.line(ax, ay, az, hx, hy, hz, col, w)
      render.line(hx, hy, hz, bx, by, bz, col, w)
      local inst = arrow_model()
      if inst then
        local dx, dy, dz = gx - hx, gy - hy, gz - hz
        inst:draw(hx, hy, hz, math.atan(dx, dz), M, {pitch = math.atan(dy, math.sqrt(dx * dx + dz * dz))})
      end
      return
    end
  end
  render.line(ax, ay, az, bx, by, bz, col, w)
end

local function draw_arrows()
  local inst = arrow_model()
  if not inst then return end
  local len = ARROW_LEN * M
  for _, a in ipairs(arrows) do
    local x, y, z, yaw, pitch = arrow_at(a, a.t / a.time)
    -- (x, y, z) is the head: the model starts at the nock.
    local c = math.cos(pitch)
    local dx, dy, dz = math.sin(yaw) * c, math.sin(pitch), math.cos(yaw) * c
    local nx, ny, nz = x - dx * len, y - dy * len, z - dz * len
    inst:draw(nx, ny, nz, yaw, M, {pitch = pitch})
    -- A faint streak behind it: an arrow alone is a few pixels thin.
    local streak = math.min(0.6, a.t / a.time * 4) * M
    render.line(nx, ny, nz, nx - dx * streak, ny - dy * streak, nz - dz * streak, "#d8d2c0", 0.012 * M)
  end
  for _, k in ipairs(stuck) do
    local x, y, z, yaw = k.x, k.y, k.z, k.yaw
    if k.foe then
      local f = k.foe
      local cy, sy = math.cos(f.yaw), math.sin(f.yaw)
      x, y, z, yaw = f.x + k.ox * cy + k.oz * sy, f.y + k.oy, f.z - k.ox * sy + k.oz * cy, k.yaw + f.yaw
    end
    -- A third of it in the body (or the ground).
    local c, back = math.cos(k.pitch), len * 0.65
    inst:draw(x - math.sin(yaw) * c * back, y - math.sin(k.pitch) * back, z - math.cos(yaw) * c * back, yaw, M, {pitch = k.pitch})
  end
end

-- Soldiers keep 0.8 m apart. A grid of 0.8 m cells built once a frame
-- means each one only looks at its neighbours (hundreds of soldiers would
-- otherwise test every pair), and the pushes add up to one ground check.
local SPACING = 0.8
local crowd = {}
local function cell_key(ix, iz) return (ix + 32768) * 65536 + (iz + 32768) end
local function build_crowd()
  crowd = {}
  sides = {fer = {}, ds = {}}
  local size = SPACING * M
  for _, s in ipairs(soldiers) do s.foes = 0 end
  for _, s in ipairs(soldiers) do
    if not s.dead then
      local f = s.foe
      if f and not f.dead then f.foes = f.foes + 1 end
      local list = sides[s.side or "fer"]
      list[#list + 1] = s
      local key = cell_key(math.floor(s.x / size), math.floor(s.z / size))
      local list = crowd[key]
      if list then list[#list + 1] = s else crowd[key] = {s} end
    end
  end
end
local function keep_apart(s)
  local r = SPACING * M
  local ix, iz = math.floor(s.x / r), math.floor(s.z / r)
  local px, pz = 0, 0
  for cx = ix - 1, ix + 1 do
    for cz = iz - 1, iz + 1 do
      local list = crowd[cell_key(cx, cz)]
      if list then
        for _, o in ipairs(list) do
          if o ~= s then
            local dx, dz = s.x - o.x, s.z - o.z
            local d2 = dx * dx + dz * dz
            if d2 > 0 and d2 < r * r then
              local d = math.sqrt(d2)
              local push = (r - d) * 0.5
              px, pz = px + dx / d * push, pz + dz / d * push
            end
          end
        end
      end
    end
  end
  if px == 0 and pz == 0 then return end
  local nx, nz = s.x + px, s.z + pz
  local g = ground(nx, nz, s.y + 1.0 * M)
  -- A push never lifts more than the slope of a walk: a crowd pressing on
  -- one unit used to lift it up any cliff, half a metre a push.
  if g and g - s.y <= math.sqrt(px * px + pz * pz) * 0.8 and s.y - g < 0.5 * M and (g <= unit_ceiling() or g <= s.y) then
    s.x, s.z, s.y = nx, nz, g
  end
end

-- The nearest foe, spread out a little (a foe already fought by many counts
-- as further away). Soldiers only turn to darkspawn within ENGAGE metres
-- (else they fight the dragon); darkspawn go for soldiers or the player.
local function pick_foe(s)
  local ds = s.side == "ds"
  local list = ds and sides.fer or sides.ds
  local best, best_d = nil, ds and math.huge or ENGAGE * M
  for _, o in ipairs(list) do
    local d = dist2(s.x, s.z, o.x, o.z) + (o.foes or 0) * 1.2 * M
    if d < best_d then best, best_d = o, d end
  end
  s.foe, s.foe_player = best, false
  if ds and not S.player_dead and not S.spectate then
    local px, _, pz = game.pos()
    if dist2(s.x, s.z, px, pz) + 2 * M < best_d then s.foe, s.foe_player = nil, true end
  end
end

-- Soldiers against darkspawn. Returns false when there is no foe to fight.
local function unit_fight(s, dt)
  local f = s.foe
  if f and (f.dead or f.gone) then s.foe, f = nil, nil; s.retarget = 0 end
  if s.foe_player and (S.player_dead or S.spectate) then s.foe_player = false; s.retarget = 0 end
  s.retarget = (s.retarget or 0) - dt
  if s.retarget <= 0 and s.state ~= "swing" and s.state ~= "aim" then
    s.retarget = 0.5 + math.random() * 0.6
    pick_foe(s)
    f = s.foe
  end
  if not f and not s.foe_player then return false end
  s.fought = true
  local tx, ty, tz
  if f then tx, ty, tz = f.x, f.y, f.z else tx, ty, tz = game.pos() end
  local d = dist2(s.x, s.z, tx, tz)
  local face = yaw_to(s.x, s.z, tx, tz)
  local function turn(rate) s.yaw = s.yaw + wrap(face - s.yaw) * math.min(1, dt * rate) end
  if s.role == "archer" then
    if s.state == "aim" then
      turn(6)
      if s.anim == "bw_aim" and s.inst:finished() then splay(s, "bw_fire", false, 0.05); unit_shoot(s, f); unit_sfx(s, s.bowkind)
      elseif s.anim == "bw_fire" and s.inst:finished() then splay(s, "bw_rld", false, 0.1)
      elseif s.anim == "bw_rld" and s.inst:finished() then s.state, s.cd = "run", 0.5 + math.random() * 1.2 end
      return true
    end
    if d < 4 * M then
      -- Too close for a bow: back off.
      srun(s)
      soldier_step(s, s.x - math.sin(face) * 3 * M, s.z - math.cos(face) * 3 * M, dt)
      return true
    end
    -- Line of sight is a ray through the whole level: checked twice a second.
    s.los_t = (s.los_t or 0) - dt
    if s.los_t <= 0 or s.los_foe ~= (f or "player") then
      s.los_t, s.los_foe = 0.4 + math.random() * 0.2, f or "player"
      s.los = clear_line(s.x, s.y + 1.5 * M, s.z, tx, ty + 1.2 * M, tz)
    end
    if d < 28 * M and s.los then
      turn(6)
      s.cd = s.cd - dt
      if s.cd <= 0 then s.state = "aim"; splay(s, "bw_aim", false, 0.15); unit_sfx(s, "draw", 0.5) else sready(s) end
      return true
    end
    srun(s)
    soldier_step(s, tx, tz, dt)
    return true
  end
  if s.state == "swing" then
    turn(5)
    if not s.hit_done and s.t >= s.dur * 0.45 then
      s.hit_done = true
      if d < (MELEE + 0.8) * M then
        unit_sfx(f or s, "hit_" .. (s.wkind or "sword"))
        if f then soldier_hurt(f, UNIT_HIT * (0.7 + math.random() * 0.6), "blow")
        else hurt_player(PLAYER_HIT) end
      end
    end
    if s.inst:finished() or s.t > s.dur + 0.2 then s.state, s.cd = "run", 0.5 + math.random() * 1.3 end
    return true
  end
  if d < MELEE * M then
    turn(6)
    s.cd = s.cd - dt
    if s.cd <= 0 then
      s.state, s.hit_done = "swing", false
      splay(s, "sw_atk_v" .. math.random(7), false, 0.1)
      unit_sfx(s, "swing_" .. (s.wkind or "sword"), 0.7); unit_voice(s, "attack", 0.35)
    else
      sready(s)
    end
    return true
  end
  srun(s)
  soldier_step(s, tx - math.sin(face) * MELEE * 0.8 * M, tz - math.cos(face) * MELEE * 0.8 * M, dt)
  return true
end

local function update_soldier(s, dt)
  s.t = (s.t or 0) + dt
  if s.dead then
    s.dead_t = s.dead_t + dt
    if s.anim and s.anim:find("_die_v") and s.inst:finished() then splay(s, s.anim:gsub("_die_v", "_die_lp_v"), true) end
    return
  end
  -- Keep apart from each other.
  keep_apart(s)
  if s.state == "down" then
    s.down_t = s.down_t + dt
    local decay = math.exp(-4 * dt)
    s.kx, s.kz = s.kx * decay, s.kz * decay
    local nx, nz = s.x + s.kx * dt, s.z + s.kz * dt
    local g = ground(nx, nz, s.y + 1.5 * M)
    if g and g > s.y - 3 * M and g < s.y + 0.3 * M then s.x, s.z, s.y = nx, nz, g end
    if s.down_t > 1.4 and s.anim == "rct_kdwn_lp_v1" then splay(s, "rct_kdwn_up_v1", false, 0.15) end
    if s.anim == "rct_kdwn_up_v1" and s.inst:finished() then s.state = "run" end
    return
  end
  if s.state == "flinch" then
    if s.inst:finished() or s.t > s.dur then s.state = "run" end
    return
  end
  if S.soldier_hold then sready(s) return end
  if s.state == "flinch" then return end
  if unit_fight(s, dt) then return end
  -- No foe: the swing or shot under way plays out.
  if (s.state == "swing" or s.state == "aim") and not s.inst:finished() and s.t < (s.dur or 1) + 0.2 then return end
  if s.state == "swing" or s.state == "aim" then s.state = "run" end
  if s.side == "ds" then
    if s.fought and not s.cheered then s.cheered = true; splay(s, "tal_wcry", false, 0.2)
    elseif not (s.anim == "tal_wcry" and not s.inst:finished()) then sready(s) end
    return
  end
  if s.fought and #sides.ds == 0 and not s.cheered then
    s.cheered, s.fought = true, false
    splay(s, "tal_wcry", false, 0.2)
    return
  end
  if D and not D.dead and not (s.anim == "tal_wcry" and not s.inst:finished()) then s.cheered = nil end  -- a new dragon: cheer again when it falls
  local gx, gz, cx, cz = soldier_goal(s)
  if not gx then
    if D and D.dead and not s.cheered then
      s.cheered = true
      splay(s, "tal_wcry", false, 0.2)
    elseif not (s.anim == "tal_wcry" and not s.inst:finished()) then
      sready(s)
    end
    return
  end
  local face = yaw_to(s.x, s.z, cx, cz)
  if s.role == "archer" then
    local dd = dist2(s.x, s.z, cx, cz)
    local in_range = dd > m(12) and dd < m(32)
    local sees = in_range and clear_line(s.x, s.y + 1.5 * M, s.z, cx, D.y + D.alt + m(3), cz)
    if s.state == "aim" then
      s.yaw = s.yaw + wrap(face - s.yaw) * math.min(1, dt * 6)
      if s.anim == "bw_aim" and s.inst:finished() then splay(s, "bw_fire", false, 0.05); soldier_shoot(s); unit_sfx(s, s.bowkind)
      elseif s.anim == "bw_fire" and s.inst:finished() then splay(s, "bw_rld", false, 0.1)
      elseif s.anim == "bw_rld" and s.inst:finished() then s.state, s.cd = "run", 0.6 + math.random() * 1.5 end
      return
    end
    if sees and (dd > m(s.range - 4) or soldier_step(s, gx, gz, dt)) then
      s.cd = s.cd - dt
      s.yaw = s.yaw + wrap(face - s.yaw) * math.min(1, dt * 6)
      if s.cd <= 0 then s.state = "aim"; splay(s, "bw_aim", false, 0.15); unit_sfx(s, "draw", 0.5) else sready(s) end
      return
    end
    srun(s)
    soldier_step(s, gx, gz, dt)
    return
  end
  -- Warriors: close in, then hack at the dragon (only when it is on the
  -- ground and in reach: not while it flies overhead or sits on a ledge).
  local grounded = D.state ~= "fly" and (D.alt or 0) < m(2) and math.abs(D.y - s.y) < m(4)
  local close = grounded and dist2(s.x, s.z, cx, cz) < m(9.5)
  if not grounded and s.state ~= "swing" then
    -- Hold ground, shields up, and watch it.
    s.yaw = s.yaw + wrap(face - s.yaw) * math.min(1, dt * 4)
    if dist2(s.x, s.z, cx, cz) < m(12) and D.state == "fly" then
      -- Out from under it: it will land somewhere about here.
      local away = yaw_to(cx, cz, s.x, s.z)
      srun(s)
      soldier_step(s, s.x + math.sin(away) * m(4), s.z + math.cos(away) * m(4), dt)
    else
      sready(s)
    end
    return
  end
  if s.state == "swing" then
    s.yaw = s.yaw + wrap(face - s.yaw) * math.min(1, dt * 5)
    if not s.hit_done and s.t >= s.dur * 0.45 then
      s.hit_done = true
      if close then dragon_take(SOLDIER_HIT, s); unit_sfx(s, "hit_" .. (s.wkind or "sword"), 0.8) end
    end
    if s.inst:finished() or s.t > s.dur + 0.2 then s.state, s.cd = "run", 0.8 + math.random() * 1.6 end
    return
  end
  if close or soldier_step(s, gx, gz, dt) then
    s.yaw = s.yaw + wrap(face - s.yaw) * math.min(1, dt * 6)
    if not close then sready(s) return end
    s.cd = s.cd - dt
    if s.cd <= 0 then
      s.state, s.hit_done = "swing", false
      splay(s, "sw_atk_v" .. math.random(7), false, 0.1)
      unit_sfx(s, "swing_" .. (s.wkind or "sword"), 0.7); unit_voice(s, "attack", 0.35)
    else
      sready(s)
    end
    return
  end
  srun(s)
end

local function update_soldiers(dt)
  if #soldiers == 0 and #arrows == 0 then return end
  usnd.tokens = math.min(10, usnd.tokens + dt * 25)
  update_arrows(dt)
  build_crowd()
  for i = #soldiers, 1, -1 do
    local s = soldiers[i]
    update_soldier(s, dt)
    if s.dead and s.dead_t > 45 then s.gone = true; table.remove(soldiers, i) end
  end
end

-- Posing a crowd (141 joints each) is CPU work, while the GPU skins them:
-- the far ones are posed less often (every 2nd frame past 25 m, every 4th
-- past 60 m), each on its own beat, and drawn in their last pose meanwhile.
local soldier_frame = 0
local function draw_soldiers(dt)
  if #soldiers == 0 then return end
  local k = kit
  soldier_frame = soldier_frame + 1
  local cam = render.camera()
  for i, s in ipairs(soldiers) do
    local every = 1
    if cam then
      local d = dist2(cam.x, cam.z, s.x, s.z)
      if d > m(60) then every = 4 elseif d > m(25) then every = 2 end
    end
    s.anim_dt = (s.anim_dt or 0) + dt
    local t0 = game.clock()
    if every == 1 or (soldier_frame + i) % every == 0 then
      s.inst:update(s.anim_dt)
      s.anim_dt = 0
    end
    local opts = nil
    if s.burnt then opts = {tint = {0.28, 0.24, 0.22, 1}}
    elseif s.scorch then local v = 1 - 0.5 * s.scorch; opts = {tint = {v, v * 0.95, v * 0.9, 1}} end
    local t1 = game.clock()
    s.inst:draw(s.x, s.y, s.z, s.yaw, M, opts)
    local t2 = game.clock()
    if s.gr then s.gr:draw_on(s.inst, HAND_R, opts) end
    if s.gl then s.gl:draw_on(s.inst, HAND_L, opts) end
    if s.tips then draw_bowstring(s) end
    if s.gq then
      local q = QUIVER_AT
      if opts then q = {at = QUIVER_AT.at, rot = QUIVER_AT.rot, tint = opts.tint} end
      s.gq:draw_on(s.inst, BACK, q)
    end
    local pf = S.perf
    if pf then
      pf.d_upd = (pf.d_upd or 0) + (t1 - t0); pf.d_body = (pf.d_body or 0) + (t2 - t1)
      pf.d_gear = (pf.d_gear or 0) + (game.clock() - t2)
    end
    if s.burnt and s.dead_t < 2.5 and math.random() < dt * 14 then
      puff(s.x + (math.random() - 0.5) * 0.8 * M, s.y + math.random() * 1.2 * M, s.z + (math.random() - 0.5) * 0.8 * M,
           0, m(1.5), 0, m(0.6), m(1.6), 0.6, 1)
    end
  end
  draw_arrows()
end

-- The darkspawn proxies stand on the darkspawn nearest the line of the
-- player's aim (within 60 m and in sight), so the game's bullets and
-- lock-on find the one the player is shooting at. Every third frame, with
-- at most a dozen sight lines (each a ray through the whole level).
local proxy_beat = 0
local function assign_unit_proxies()
  proxy_beat = proxy_beat + 1
  if proxy_beat % 3 ~= 0 then return end
  local list = {}
  for _, p in pairs(proxies) do if p.part.unit and p.ready then list[#list + 1] = p end end
  if #list == 0 then return end
  local px, py, pz = game.pos()
  local yaw = game.yaw()
  local best = {}
  for _, s in ipairs(sides.ds) do
    local d = dist2(px, pz, s.x, s.z)
    if d < 60 * M then
      local off = math.abs(wrap(yaw_to(px, pz, s.x, s.z) - yaw))
      if off < 0.8 then best[#best + 1] = {s = s, score = d * (0.15 + off)} end
    end
  end
  table.sort(best, function(a, b) return a.score < b.score end)
  local n = 0
  local rays = math.min(#best, 12)
  for i = 1, #list do
    local p = list[i]
    p.unit = nil
    while n < rays do
      n = n + 1
      local s = best[n].s
      if clear_line(px, py + 1.4 * M, pz, s.x, s.y + 1.2 * M, s.z) then p.unit = s break end
    end
  end
end

-- The stage's hidden props are still in the bullets' way: a shot would break
-- an invisible crate or set off an invisible barrel (debris, blast, camera
-- shake). Hidden ones ignore hits and the break messages they pass along
-- (DestructibleProp_OnHit, DestructibleProp_OnMsg6Break).
game.hook(0x0884AA6C, "dao_dragon_hidden_props", function(call)
  if hidden_props[call.a0] then return 0 end
end)
game.hook(0x0884B8C0, "dao_dragon_hidden_props", function(call)
  if hidden_props[call.a0] then return 0 end
end)

-- Damage from the game's own weapons, through the hitbox proxies.
game.hook(0x0888C5B4, "dao_dragon_damage", function(call)
  local p = proxies[call.a0]
  if not p then return nil end
  local msg = call.a2
  local atk = game.read16(msg + 0x16)
  if atk >= 0x8000 then atk = atk - 0x10000 end
  local mult = game.read8(msg + 0x1A)
  if p.part.unit then
    local u = p.unit
    if u and not u.dead then
      local dmg = math.max(1, atk) * math.max(1, mult) * GUN_DAMAGE
      soldier_hurt(u, dmg, "shot")
      S.last_unit_hit = {dmg = dmg, t = now(), dead = u.dead}
      if S.log_hits then print(("darkspawn shot: %.1f, hp %.0f"):format(dmg, u.hp)) end
    end
    return 0
  end
  if D and not D.dead then
    local dmg = math.max(1, atk) * math.max(1, mult) * S.damage * p.part.mult
    D.hp = D.hp - dmg
    D.hits = D.hits + 1
    D.last_hit = {part = p.part.name, dmg = dmg, t = now()}
    if D.hp > 0 and now() - (D.pain_t or 0) > 1.6 and math.random() < 0.45 then D.pain_t = now(); voice("pain") end
    if S.log_hits then print(("dragon hit %s atk %d mult %d dmg %.1f hp %.0f"):format(p.part.name, atk, mult, dmg, D.hp)) end
    if p.part.name == "head" and math.random() < 0.08 and D.state == "idle" then
      D.state, D.t = "flinch", 0; play("dmg_v1")
    end
  end
  return 0
end)

---------------------------------------------------------------------------
-- Drawing

-- Fire: DAO's own flame flipbook (fx_flamefb01, 4x4 frames of billowing
-- fire on black), drawn as camera-facing additive sprites. Each puff lives
-- about a second: it leaves the mouth small and white-hot, swells, slows,
-- turns orange-red and fades.
local fx = {tex = nil, tried = false, list = {}}

local function fire_texture()
  if not fx.tried then
    fx.tried = true
    local ok, id = pcall(render.texture, "dao:fx_flamefb01.dds")
    if ok then fx.tex = id else print("dao_dragon: no flame texture (" .. tostring(id) .. "), plain sprites") end
  end
  return fx.tex
end

-- With collide, the puff's path is cast once at birth (with the drag below
-- a puff travels at most speed / 1.6): where it meets the level it stops and
-- spreads along the surface instead of going through.
function puff(x, y, z, vx, vy, vz, size0, size1, life, hot, collide)
  local p = {x = x, y = y, z = z, vx = vx, vy = vy, vz = vz, s0 = size0, s1 = size1, life = life, age = 0,
             rot = math.random() * 6.283, spin = (math.random() - 0.5) * 2.5, f0 = math.random(0, 15), hot = hot}
  if collide and S.level then
    local speed = math.sqrt(vx * vx + vy * vy + vz * vz)
    if speed > 0 then
      local reach = speed / 1.6
      local hx, hy, hz, nx, ny, nz = S.level:raycast(x, y, z, x + vx / speed * reach, y + vy / speed * reach, z + vz / speed * reach)
      if hx then
        p.wall = {nx, ny, nz}
        p.budget = math.sqrt((hx - x) ^ 2 + (hy - y) ^ 2 + (hz - z) ^ 2) - 0.4 * M
        p.travel = 0
      end
    end
  end
  fx.list[#fx.list + 1] = p
  if #fx.list > 900 then table.remove(fx.list, 1) end
end

-- Colour over a puff's life: white-yellow core, orange, deep red, gone.
local function fire_colour(k, hot)
  local a = 0.75 * (k < 0.12 and k / 0.12 or 1) * (1 - k) ^ 1.3
  local r, g, b
  if k < 0.35 then local t = k / 0.35; r, g, b = 1, 0.95 - 0.35 * t, 0.7 - 0.55 * t
  else local t = (k - 0.35) / 0.65; r, g, b = 1 - 0.35 * t, 0.6 - 0.45 * t, 0.15 - 0.12 * t end
  local boost = hot or 1
  return {r * boost, g * boost, b * boost, a}
end

local function update_fire(dt)
  local cam = render.camera()
  local tex = fire_texture()
  local i = 1
  while i <= #fx.list do
    local p = fx.list[i]
    p.age = p.age + dt
    if p.age >= p.life then table.remove(fx.list, i) else
      local drag = math.exp(-1.6 * dt)
      p.vx, p.vy, p.vz = p.vx * drag, p.vy * drag + m(1.5) * dt, p.vz * drag
      if p.wall then
        p.travel = p.travel + math.sqrt(p.vx * p.vx + p.vy * p.vy + p.vz * p.vz) * dt
        if p.travel >= p.budget then
          -- Splash: keep the motion along the surface, lose the part into it.
          local n = p.wall
          local into = p.vx * n[1] + p.vy * n[2] + p.vz * n[3]
          if into < 0 then p.vx, p.vy, p.vz = (p.vx - into * n[1]) * 0.6, (p.vy - into * n[2]) * 0.6, (p.vz - into * n[3]) * 0.6 end
          p.wall = nil
        end
      end
      p.x, p.y, p.z = p.x + p.vx * dt, p.y + p.vy * dt, p.z + p.vz * dt
      p.rot = p.rot + p.spin * dt
      local k = p.age / p.life
      local size = p.s0 + (p.s1 - p.s0) * math.sqrt(k)
      local near = cam and ((p.x - cam.x) ^ 2 + (p.y - cam.y) ^ 2 + (p.z - cam.z) ^ 2) < (size * 0.6 + 0.8 * M) ^ 2
      if not near then
        render.sprite(tex, p.x, p.y, p.z, size, {colour = fire_colour(k, p.hot), rotation = p.rot,
          frame = p.f0 + math.floor(k * 16), grid = {4, 4}})
      end
      i = i + 1
    end
  end
end

local function draw_dragon(dt)
  if not D then return end
  D.inst:draw(D.x, D.y + D.alt, D.z, D.yaw, S.dscale)
  dt = math.min(0.1, math.max(0, dt or 0))
  fx.t = (fx.t or 0) + dt
  local t = fx.t
  if D.flame and dt > 0 then
    -- From the mouth towards the dragon's target, spreading as it goes. The
    -- breath is aimed (DAO's talent targets a creature), so it follows the
    -- player within the head's turn.
    local hx, hy, hz = D.inst:node("Jaw")
    if not hx then hx, hy, hz = D.inst:node("Head") end
    local px, py, pz = target_pos()
    if hx then
      local tx, ty, tz = px - hx, py + 1.2 * M - hy, pz - hz
      local l = math.sqrt(tx * tx + ty * ty + tz * tz)
      if l > 0 then tx, ty, tz = tx / l, ty / l, tz / l end
      for _ = 1, math.max(1, math.floor(75 * dt + math.random())) do
        local speed = m(22 + math.random() * 8)
        local cone = 0.16
        local vx = tx + (math.random() - 0.5) * 2 * cone
        local vy = ty + (math.random() - 0.5) * 1.2 * cone
        local vz = tz + (math.random() - 0.5) * 2 * cone
        local o = math.random() * m(0.5)
        puff(hx + tx * o, hy + ty * o, hz + tz * o, vx * speed, vy * speed, vz * speed,
             m(0.7), m(4 + math.random() * 2.5), 0.85 + math.random() * 0.35, 1, true)
      end
      -- The white-hot throat of the jet.
      for _ = 1, math.max(1, math.floor(25 * dt + math.random())) do
        local speed = m(16)
        puff(hx, hy, hz, tx * speed, ty * speed, tz * speed, m(0.5), m(1.6), 0.3, 1.6, true)
      end
    end
  end
  for _, s in ipairs(D.shots) do
    local tex = fire_texture()
    render.sprite(tex, s.x, s.y, s.z, m(2.6), {colour = {1.4, 1.1, 0.7, 1}, rotation = t * 3, frame = math.floor(t * 20), grid = {4, 4}})
    render.sprite(tex, s.x, s.y, s.z, m(1.4), {colour = {1.6, 1.5, 1.2, 1}, rotation = -t * 4, frame = math.floor(t * 20) + 7, grid = {4, 4}})
    if dt > 0 then
      for _ = 1, math.max(1, math.floor(50 * dt + math.random())) do
        local j = m(0.5)
        puff(s.x + (math.random() - 0.5) * j, s.y + (math.random() - 0.5) * j, s.z + (math.random() - 0.5) * j,
             (math.random() - 0.5) * m(2), m(0.5), (math.random() - 0.5) * m(2), m(1.2), m(2.6), 0.55, 1)
      end
    end
  end
  update_fire(dt)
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
  if S.active and S.ds_seen and not S.player_dead then
    local y = D and 50 or 10
    hud.rect(240 - 120, y - 2, 240, 15, "#000000a0")
    ui.text(234, y, ("FERELDEN %d"):format(#sides.fer), 10, "#8fb8ff", "right")
    ui.text(246, y, ("%d DARKSPAWN"):format(#sides.ds), 10, "#ff7a5a", "left")
    local h = S.last_unit_hit
    if h and t - h.t < 0.5 then
      ui.text(240, y + 16, h.dead and "DARKSPAWN DOWN" or ("-%d"):format(math.floor(h.dmg + 0.5)), 9, "#ffffff", "center")
    end
  end
  if D and not S.player_dead then
    local w = 360
    local x, y = (480 - w) / 2, 8
    hud.rect(x - 2, y - 2, w + 4, 14, "#000000a0")
    hud.rect(x, y, w * math.max(0, D.hp) / dragon_max(), 10, D.dead and "#606060" or "#c02020")
    ui.text(240, y + 14, D.dead and "HIGH DRAGON - SLAIN" or "HIGH DRAGON", 10, ui.colors.orange, "center")
    if D.last_hit and t - D.last_hit.t < 0.6 then
      ui.text(240, y + 27, ("%s  -%d"):format(D.last_hit.part, math.floor(D.last_hit.dmg + 0.5)), 9, "#ffffff", "center")
    end
  end
end

---------------------------------------------------------------------------
-- The test menu

local anim_list, anim_i = nil, 1

local function anims()
  if not anim_list and S.model then
    anim_list = {}
    for _, n in ipairs(S.model:animations()) do anim_list[#anim_list + 1] = (n:gsub("^c_highdrag%.", "")) end
  end
  return anim_list or {}
end

local ACTIONS = {
  {"front claws", function() ACT.melee(true) end}, {"back claws / tail", function() ACT.melee(false) end},
  {"sweep", function() ACT.sweep() end}, {"fire breath", function() ACT.breath() end},
  {"fireball", function() ACT.spit() end}, {"wing buffet", function() ACT.buffet() end},
  {"fly over the arena", function() ACT.fly(true) end}, {"hop towards you", function() ACT.fly(false) end},
  {"roar", function() ACT.roar() end}, {"turn 90 left", function() ACT.turn(math.pi / 2) end},
}
local action_i = 1

local function teleport_near()
  if not D then return end
  local k = snout() + m(12)
  for a = 0, 17 do
    local yaw = D.yaw + (a % 2 == 0 and 1 or -1) * math.floor((a + 1) / 2) * math.pi / 9
    local x, z = D.x + math.sin(yaw) * k, D.z + math.cos(yaw) * k
    local g = ground(x, z, D.y + 8 * M)
    if g and math.abs(g - D.y) < 4 * M and clear_line(D.x, D.y + m(3), D.z, x, g + 1.6 * M, z) then
      game.setpos(game.player(), x, g + 1, z)
      game.setyaw(game.player(), yaw_to(x, z, D.x, D.z))
      D.yaw = yaw_to(D.x, D.z, x, z)
      return
    end
  end
  print("dragon_near: no open ground around the dragon")
end

-- Somewhere 8..20 m from the dragon with the level between the player and
-- its head (a test of cover).
local function teleport_hidden()
  if not D then return false end
  local hx, hy, hz = D.inst:node("Head")
  if not hx then return false end
  for r = 8, 20, 2 do
    for a = 0, 35 do
      local yaw = D.yaw + a * math.pi / 18
      local x, z = D.x + math.sin(yaw) * m(r), D.z + math.cos(yaw) * m(r)
      local g = ground(x, z, hy + 6 * M)
      if g and math.abs(g - D.y) < 6 * M and not clear_line(hx, hy, hz, x, g + 1.0 * M, z)
         and not clear_line(hx, hy, hz, x, g + 1.6 * M, z)
         and clear_line(x, g + 1.0 * M, z, x, g + 2.2 * M, z) then
        game.setpos(game.player(), x, g + 1, z)
        game.setyaw(game.player(), yaw_to(x, z, D.x, D.z))
        print(("dragon_hide: %.0f m from the dragon, behind cover"):format(r))
        return true
      end
    end
  end
  print("dragon_hide: no cover found near the dragon")
  return false
end

local function leave()
  remove_dragon(); S.human = nil
  clear_soldiers()
  if S.level then S.level:collide(false) end
  hide_game_level(false); S.active = false
  render.far(0)
  player_body(false)
  for ptr in pairs(hidden_props) do local vt = game.read32(ptr + 0xC0)
    if vt ~= 0 then pcall(game.call, game.read32(vt + 8 + 5 * 4), ptr, 0) end end
  hidden_props = {}
  -- Back where the player came from: their arena position means nothing in
  -- the stage (inside a wall, off its cell grid).
  if S.home then
    game.setpos(game.player(), S.home[1], S.home[2], S.home[3])
    S.home = nil
  end
end

local function start_encounter()
  if enter_arena() then teleport(ENTRY); spawn_dragon("perch") end
end

local function onoff(get, set)
  return {value = function() return get() and "ON" or "OFF" end, run = function() set(not get()) end,
          left = function() set(not get()) end, right = function() set(not get()) end}
end
local function item(t, extra) for k, v in pairs(extra or {}) do t[k] = v end return t end
local function in_arena() return S.active end
local NOT_IN_ARENA = "Start the encounter first (F2)."

ui.scenario{
  id = "dao_dragon", title = "High Dragon", subtitle = "Mountain Top",
  text = "Dragon Age: Origins' High Dragon on the Mountain Top, read from your own DAO install. "
      .. "You, your arms, and thirty metres of wings and fire.",
  available = function()
    if not game.player() then return false, "Start a stage first: the arena takes over the stage you are in." end
    if not dao.root() then return false, "Dragon Age: Origins was not found (set it with dao.root)." end
    return true
  end,
  start = function() S.hp_scale = 1; start_encounter() end,
}
ui.scenario{
  id = "dao_dragon_siege", title = "Dragon Siege", subtitle = "Mountain Top",
  text = "The High Dragon against you and 20 soldiers of Ferelden: swordsmen with kite shields "
      .. "and longbow archers. Fight alongside them.",
  available = function()
    if not game.player() then return false, "Start a stage first: the arena takes over the stage you are in." end
    if not dao.root() then return false, "Dragon Age: Origins was not found (set it with dao.root)." end
    return true
  end,
  start = function()
    S.hp_scale = 1
    start_encounter()
    timer.simple(0.3, function() if S.active then spawn_soldiers(20) end end)
  end,
}
ui.scenario{
  id = "dao_dragon_war", title = "Dragon War", subtitle = "Mountain Top",
  text = "A hundred and fifty soldiers of Ferelden against a High Dragon fifteen times as tough. "
      .. "Swords, shields and a wall of longbows: hold the line with them.",
  available = function()
    if not game.player() then return false, "Start a stage first: the arena takes over the stage you are in." end
    if not dao.root() then return false, "Dragon Age: Origins was not found (set it with dao.root)." end
    return true
  end,
  start = function()
    S.hp_scale = 15
    start_encounter()
    timer.simple(0.3, function() if S.active then spawn_soldiers(150) end end)
  end,
}

-- Two armies on the fighting ground, no dragon: Ferelden's between the
-- entry and the middle, the darkspawn's in the middle.
local function army_point(f)
  local p = {ENTRY[1] + (CENTRE[1] - ENTRY[1]) * f, ENTRY[2] + (CENTRE[2] - ENTRY[2]) * f, ENTRY[3] + (CENTRE[3] - ENTRY[3]) * f}
  local x, y, z = to_game(p)
  return {x, ground(x, z, y + 10 * M) or y, z}
end

local function start_horde(soldiers_n, darkspawn_n)
  if not enter_arena() then return end
  remove_dragon()
  clear_soldiers()
  S.fallen, S.ds_slain = 0, 0
  teleport(ENTRY)
  timer.simple(0.3, function()
    if not S.active then return end
    spawn_soldiers(soldiers_n, army_point(0.4))
    spawn_darkspawn(darkspawn_n, army_point(1.0))
  end)
end

ui.scenario{
  id = "dao_dragon_horde", title = "Darkspawn Horde", subtitle = "Mountain Top",
  text = "Sixty soldiers of Ferelden hold the Mountain Top against seventy-five darkspawn: "
      .. "hurlocks with blades and shields, genlock archers. They come for you too.",
  available = function()
    if not game.player() then return false, "Start a stage first: the arena takes over the stage you are in." end
    if not dao.root() then return false, "Dragon Age: Origins was not found (set it with dao.root)." end
    return true
  end,
  start = function() S.hp_scale = 1; start_horde(60, 75) end,
}

ui.page{id = "dao_dragon", title = "Encounter", help = "Coded Arms x Dragon Age: the High Dragon on the Mountain Top.", items = {
  {label = function() return S.active and "Restart" or "Start" end, close = true,
   help = function() return S.active and "Put the dragon back on its perch and you at the entry." or "Enter the Mountain Top and face the dragon." end,
   run = start_encounter},
  {label = "Leave", help = "Back to Coded Arms, where you came from.", close = true, run = leave,
   enabled = in_arena, why = NOT_IN_ARENA},
  {label = "To the entry", help = "Teleport to the arena entry.", close = true, enabled = in_arena, why = NOT_IN_ARENA,
   run = function() teleport(ENTRY) end},
  {label = "To the centre", help = "Teleport to the middle of the arena.", close = true, enabled = in_arena, why = NOT_IN_ARENA,
   run = function() teleport(CENTRE) end},
  {label = "To the dragon", help = "Teleport in front of the dragon.", close = true,
   enabled = function() return D ~= nil end, why = "There is no dragon.", run = teleport_near},
  item({label = "Jump", help = "Coded Arms' jump, or a Dragon Age human's 0.6 m hop."}, {
   value = function() return S.dao_jump and "DRAGON AGE" or "CODED ARMS" end,
   run = function() S.dao_jump = not S.dao_jump end,
   left = function() S.dao_jump = not S.dao_jump end, right = function() S.dao_jump = not S.dao_jump end}),
  item({label = "God mode", help = "Your health stays full."}, onoff(function() return S.god end, function(v) S.god = v end)),
  item({label = "Sound", help = "Dragon Age sounds: the dragon, and the armies' blows, bows and cries."}, onoff(function() return S.sound end,
    function(v) S.sound = v; if not v and D then fire_off(0.1) end end)),
}}

ui.page{id = "dao_dragon_beast", title = "Dragon", help = "The High Dragon.", items = {
  {label = "Land in the arena", help = "The dragon lands in the middle of the arena.", close = true,
   enabled = in_arena, why = NOT_IN_ARENA, run = function() spawn_dragon("centre") end},
  {label = "On its perch", help = "The dragon on the rocks above the entry, as at the start.", close = true,
   enabled = in_arena, why = NOT_IN_ARENA, run = function() spawn_dragon("perch") end},
  item({label = "AI", help = "Off: the dragon only does what this menu tells it."}, onoff(function() return S.ai end, function(v) S.ai = v end)),
  {label = "Action", help = "Enter makes the dragon do it.", close = true,
   value = function() return ACTIONS[action_i][1] end,
   left = function() action_i = (action_i - 2) % #ACTIONS + 1 end,
   right = function() action_i = action_i % #ACTIONS + 1 end,
   enabled = function() return D ~= nil and not D.dead end, why = "There is no living dragon.",
   run = function() D.perched = false; ACTIONS[action_i][2]() end},
  {label = "Animation", help = "Enter plays it (one of the dragon's own Dragon Age animations).", close = true,
   value = function() local a = anims(); return a[anim_i] or "-" end,
   left = function() local a = anims(); anim_i = (anim_i - 2) % math.max(1, #a) + 1 end,
   right = function() local a = anims(); anim_i = anim_i % math.max(1, #a) + 1 end,
   enabled = function() return D ~= nil end, why = "There is no dragon.",
   run = function() local a = anims(); if a[anim_i] then D.perched = false; D.state = "anim"; D.t = 0; play(a[anim_i]) end end},
  {label = "Size", help = "x1.00 is its size in Dragon Age, at the same scale as you.",
   value = function() return ("x%.2f"):format(S.dscale / LSCALE) end,
   left = function() S.dscale = math.max(LSCALE * 0.25, S.dscale - LSCALE * 0.25) end,
   right = function() S.dscale = math.min(LSCALE * 3, S.dscale + LSCALE * 0.25) end},
  {label = "Health", help = "Enter heals it.", value = function() return D and ("%d / %d"):format(math.floor(math.max(0, D.hp)), dragon_max()) or "-" end,
   enabled = function() return D ~= nil end, why = "There is no dragon.", run = function() D.hp = dragon_max() end},
  {label = "Kill", help = "Slay the dragon.", close = true, enabled = function() return D ~= nil and not D.dead end,
   why = "There is no living dragon.", run = function() D.hp = 0 end},
}}

ui.page{id = "dao_dragon_army", title = "Armies", help = "Ferelden's soldiers, who fight with you, and the darkspawn.", items = {
  {label = "On the field", help = "Soldiers and darkspawn, alive and fallen.", value = function() return tostring(#soldiers) end},
  {label = "Add 5", help = "Five more soldiers beside the dragon (every fourth is an archer).", run = function() spawn_soldiers(5) end},
  {label = "Add 20", help = "Twenty more soldiers beside the dragon.", run = function() spawn_soldiers(20) end},
  {label = "Add 50", help = "Fifty more. The field holds 300; past about 150 the frame rate starts to drop.", run = function() spawn_soldiers(50) end},
  {label = "Darkspawn", help = "Darkspawn alive on the field.", value = function() return tostring(#sides.ds) end},
  {label = "Add 20 darkspawn", help = "Twenty darkspawn in the middle of the arena. They fight the soldiers and you, not the dragon.",
   run = function() spawn_darkspawn(20) end},
  {label = "Add 50 darkspawn", help = "Fifty darkspawn in the middle of the arena.", run = function() spawn_darkspawn(50) end},
  {label = "Clear darkspawn", help = "Send the darkspawn back underground.", run = function() clear_darkspawn() end},
  {label = "Clear", help = "Send everyone home.", run = function() clear_soldiers() end},
}}

ui.page{id = "dao_dragon_debug", title = "Debug", help = "Tools for testing the crossover.", items = {
  item({label = "Hitboxes", help = "Show the dragon's hit spheres."}, onoff(function() return S.show_hitboxes end, function(v) S.show_hitboxes = v end)),
  item({label = "Spectate", help = "The darkspawn leave you alone: watch the armies fight."}, onoff(function() return S.spectate end, function(v) S.spectate = v end)),
  {label = function() return S.human and "Move the human" or "Scale human" end, close = true,
   help = "A Dragon Age human (1.83 m) beside you, to compare sizes.", run = function() spawn_human() end},
}}

-- Dying in the arena: Coded Arms shows GAME OVER (no dragon bar over it).
-- RETRY reloads the stage, which puts the player back at its start: the
-- arena is torn down with the old stage and set up again around the new
-- one, so the fight restarts from the entry. Quitting just tears it down.
hook.add("death", "dao_dragon", function()
  if not S.active then return end
  S.player_dead = true
  if D then fire_off(0.3) end
end)
hook.add("level_end", "dao_dragon", function()
  if not S.active then return end
  S.retry = S.player_dead
  S.home = nil  -- the stage places the player itself
  leave()
  S.player_dead = false
end)
hook.add("level_start", "dao_dragon", function()
  if not S.retry then return end
  S.retry = false
  timer.simple(0.5, function()
    if game.player() and not S.active then start_encounter() end
  end)
end)

command.add("dragon", function() if ui.is_open() then ui.close() else ui.open("menu", "dao_dragon") end end,
  "the dragon's pages of the mod menu (F3)")
command.add("dragon_start", function() start_encounter() end, "start the dragon encounter")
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
command.add("dragon_look", function(yaw, pitch)
  local p = game.player()
  if not p then return end
  if yaw and yaw:sub(1, 1) == "r" then game.writef(p + 0x51C, game.readf(p + 0x51C) + tonumber(yaw:sub(2)))
  elseif yaw and yaw ~= "-" then game.writef(p + 0x51C, tonumber(yaw)) end
  if pitch then game.writef(p + 0x524, tonumber(pitch)) end
  print(("look yaw %.2f pitch %.2f"):format(game.readf(p + 0x51C), game.readf(p + 0x524)))
end, "dragon_look <yaw|rDELTA|-> [pitch]: aim the player (radians; r turns by DELTA)")
command.add("dragon_sky", function()
  if S.level then print("sky", S.level:sky(not S.level:sky())) end
end, "toggle the Dragon Age sky")
command.add("dragon_do", function(what)
  local f = ACT[what or ""]
  if f and D then D.perched = false; f() else print("dragon_do melee|sweep|breath|spit|buffet|fly|roar") end
end, "make the dragon act")

---------------------------------------------------------------------------

-- Safety net: DAO keeps characters on its walk mesh, not on physics, so the
-- collision has gaps and open edges. Whenever there is floor under the
-- player, remember the spot; after a second with none (falling into the
-- void), put them back there.
-- dragon_falltest: drops the player on a grid of points over the arena and
-- reports the ones where the player ends up below the ground.
local function falltest_step(dt)
  local ft = S.falltest
  ft.t = ft.t + dt
  local p = ft.points[ft.i]
  if not p then
    print(("falltest: %d points, %d fell through, %d left the spot"):format(#ft.points, #ft.fell, ft.moved))
    for k = 1, math.min(#ft.fell, 30) do local f = ft.fell[k]; print(("  fell at %.0f %.0f %.0f -> y %.0f"):format(f[1], f[2], f[3], f[4])) end
    S.falltest = nil
    return
  end
  if not ft.placed then
    game.setpos(game.player(), p[1], p[2] + 1, p[3])
    ft.placed, ft.t = true, 0
  elseif ft.t > 0.5 then
    local px, py, pz = game.pos()
    if py < p[2] - 1.0 * M then ft.fell[#ft.fell + 1] = {p[1], p[2], p[3], py}
    elseif dist2(px, pz, p[1], p[3]) > 2 * M then ft.moved = ft.moved + 1 end
    ft.i, ft.placed = ft.i + 1, false
  end
end

command.add("dragon_falltest", function(r, step)
  if not S.level then print("start the arena first") return end
  local cx, cy, cz = to_game(CENTRE)
  local radius, st = (tonumber(r) or 60) * M, (tonumber(step) or 5) * M
  local pts = {}
  for x = cx - radius, cx + radius, st do
    for z = cz - radius, cz + radius, st do
      if (x - cx) ^ 2 + (z - cz) ^ 2 <= radius * radius then
        local g = ground(x, z, cy + 200 * M)
        if g then pts[#pts + 1] = {x, g, z} end
      end
    end
  end
  S.falltest = {points = pts, i = 1, t = 0, fell = {}, moved = 0}
  print(("falltest: %d points, about %d s"):format(#pts, math.ceil(#pts * 0.55)))
end, "dragon_falltest [radius m] [step m]: find spots the player falls through")

local function catch_falls(dt)
  if S.falltest then falltest_step(dt) return end
  local px, py, pz = game.pos()
  local g = ground(px, pz, py + 0.5 * M)
  if g and py - g < 2.5 * M then
    S.safe = {px, g, pz}; S.void_t = 0
  elseif not g then
    S.void_t = (S.void_t or 0) + dt
    if S.void_t > 1.0 and S.safe then
      S.void_t = 0
      game.setpos(game.player(), S.safe[1], S.safe[2] + 1, S.safe[3])
      toast("Caught you: back on solid ground.")
    end
  end
end

hook.add("frame", "dao_dragon", function()
  -- The fight holds still while a mod menu is open.
  local paused = ui.is_open()
  local dt = paused and 0 or game.dt()
  if not game.player() then return end
  if S.active and S.level then
    S.clear_t = (S.clear_t or 0) + dt
    if S.clear_t > 1.0 then S.clear_t = 0; clear_stage_objects() end
    S.level:draw()
    if S.god then pcall(game.sethealth, game.player(), 100) end
    player_body(true)
    if not paused then catch_falls(dt) end
    if S.human then S.human.inst:update(dt); S.human.inst:draw(S.human.x, S.human.y, S.human.z, S.human.yaw, M) end
    local c0 = game.clock()
    if S.ds_seen then assign_unit_proxies() end
    if D or next(proxies) or #pending > 0 then proxies_update() end
    if D then
      local ok, err = true, nil
      if not paused then ok, err = pcall(update_dragon, dt) end
      if not ok and S.last_err ~= err then S.last_err = err; toast("dragon error: " .. tostring(err), 6) end
      local ok2, err2 = pcall(draw_dragon, dt)
      if not ok2 and S.last_err ~= err2 then S.last_err = err2; toast("dragon error: " .. tostring(err2), 6) end
    end
    local c1 = game.clock()
    if #soldiers > 0 then
      local ok3, err3 = pcall(function()
        local u0 = game.clock()
        if not paused then update_soldiers(dt) end
        local u1 = game.clock()
        draw_soldiers(dt)
        local pf = S.perf
        if pf then pf.s_update = (pf.s_update or 0) + (u1 - u0); pf.s_draw = (pf.s_draw or 0) + (game.clock() - u1) end
      end)
      if not ok3 and S.last_err ~= err3 then S.last_err = err3; toast("soldier error: " .. tostring(err3), 6) end
    end
    local c2 = game.clock()
    local pf = S.perf or {n = 0, dragon = 0, soldiers = 0, frame = 0, last = c2}
    S.perf = pf
    pf.n, pf.dragon, pf.soldiers = pf.n + 1, pf.dragon + (c1 - c0), pf.soldiers + (c2 - c1)
    pf.frame, pf.last = pf.frame + (c2 - pf.last), c2
  end
  draw_hud()
end)

command.add("dragon_snd", function(kind)
  if not kind then
    for k in pairs(SND) do print(("sound %s: %d loaded"):format(k, #sound_list(k))) end
    return
  end
  print("dragon_snd", kind, sfx(kind))
end, "dragon_snd [kind]: list the dragon's sounds, or play one")
command.add("dragon_holes", function(r)
  if not S.level then print("start the arena first") return end
  local cx, cy, cz = to_game(CENTRE)
  local radius, step = (tonumber(r) or 60) * M, 2 * M
  local holes, total = 0, 0
  for x = cx - radius, cx + radius, step do
    for z = cz - radius, cz + radius, step do
      if (x - cx) ^ 2 + (z - cz) ^ 2 <= radius * radius then
        total = total + 1
        if not ground(x, z, cy + 200 * M) then holes = holes + 1 end
      end
    end
  end
  print(("dragon_holes: %d of %d points within %.0f m have no ground"):format(holes, total, radius / M))
end, "dragon_holes [radius m]: count spots in the arena with nothing to stand on")
command.add("dragon_hide", function() teleport_hidden() end, "move behind cover near the dragon (test)")
command.add("dragon_tp", function(where, deg)
  if not S.level then print("start the arena first") return end
  if where == "soldier" or where == "archer" then
    for _, sd in ipairs(soldiers) do
      if not sd.dead and (where == "soldier" or sd.role == "archer") then
        local a = sd.yaw + math.rad(tonumber(deg) or 0)
        local x, z = sd.x + math.sin(a) * 2.2 * M, sd.z + math.cos(a) * 2.2 * M
        local g = ground(x, z, sd.y + 2 * M) or sd.y
        game.setpos(game.player(), x, g + 1, z)
        game.setyaw(game.player(), yaw_to(x, z, sd.x, sd.z))
        return
      end
    end
    print("no soldier") return
  end
  local p = ({perch = PERCH, centre = CENTRE, entry = ENTRY})[where or "centre"]
  if not p then print("dragon_tp perch|centre|entry") return end
  teleport(p)
end, "dragon_tp perch|centre|entry: move the player (test)")
command.add("dragon_soldiers", function(v)
  if v == "clear" then clear_soldiers() return end
  if v == "hold" then S.soldier_hold = not S.soldier_hold; print("soldiers hold", S.soldier_hold) return end
  spawn_soldiers(tonumber(v) or 5)
end, "dragon_soldiers [n|clear]: DAO soldiers who fight the dragon")
command.add("dragon_darkspawn", function(v)
  if v == "clear" then clear_darkspawn() return end
  spawn_darkspawn(tonumber(v) or 20)
end, "dragon_darkspawn [n|clear]: DAO darkspawn who fight the soldiers and you")
command.add("dragon_spectate", function() S.spectate = not S.spectate; print("spectate", S.spectate) end,
  "the darkspawn leave you alone (toggle)")
command.add("dragon_horde", function(a, b) start_horde(tonumber(a) or 60, tonumber(b) or 75) end,
  "dragon_horde [soldiers darkspawn]: the Darkspawn Horde scenario")
command.add("dragon_perf", function()
  local pf = S.perf
  if not pf or pf.n == 0 then print("no frames timed yet") return end
  local alive = 0
  for _, s in ipairs(soldiers) do if not s.dead then alive = alive + 1 end end
  if S.ds_seen then print(("dragon_perf: Ferelden %d alive (%d fallen), darkspawn %d alive (%d slain)"):format(
    #sides.fer, S.fallen or 0, #sides.ds, S.ds_slain or 0)) end
  print(("dragon_perf: %d frames, %.1f ms a frame (%.0f fps), dragon %.2f ms, soldiers %.2f ms (%d, %d alive): %s"):format(
    pf.n, pf.frame / pf.n * 1000, pf.n / math.max(1e-6, pf.frame), pf.dragon / pf.n * 1000, pf.soldiers / pf.n * 1000,
    #soldiers, alive, ("logic %.2f ms, drawing %.2f ms"):format((pf.s_update or 0) / pf.n * 1000, (pf.s_draw or 0) / pf.n * 1000)))
  if render.model_stats then print("dragon_perf: models over these frames: " .. render.model_stats()) end
  print(("dragon_perf: soldier anim %.2f ms, bodies %.2f ms, gear %.2f ms"):format((pf.d_upd or 0) / pf.n * 1000,
    (pf.d_body or 0) / pf.n * 1000, (pf.d_gear or 0) / pf.n * 1000))
  if kit and kit.bodies[1] then
    local i = kit.bodies[1]:info()
    print(("dragon_perf: a soldier is %d vertices, %d triangles, %d nodes"):format(i.vertices, i.triangles, i.nodes))
  end
  if dskit and dskit.bodies[1] then
    for _, b in ipairs(dskit.bodies) do
      local i = b.model:info()
      print(("dragon_perf: a darkspawn is %d vertices, %d triangles, %d nodes"):format(i.vertices, i.triangles, i.nodes))
    end
  end
  if D and D.inst then
    local i = S.model and S.model:info()
    if i then print(("dragon_perf: the dragon is %d vertices, %d triangles"):format(i.vertices, i.triangles)) end
  end
  S.perf = nil
end, "dragon_perf: frame time and what the dragon and soldiers cost (resets)")
command.add("dragon_land", function() spawn_dragon("centre") end, "the dragon lands in the arena")
command.add("dragon_near", function() teleport_near() end, "teleport in front of the dragon")
command.add("dragon_leave", function() leave() end, "leave the Mountain Top, back to Coded Arms")
command.add("dragon_human", function() spawn_human() end, "spawn a DAO human beside you for scale")
command.add("dragon_hp", function(v) if D then D.hp = tonumber(v) or dragon_max() end end, "set the dragon's health")
command.add("dragon_hits", function(v) S.log_hits = v ~= "off" end, "log every hit on the dragon and every animation it plays")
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
