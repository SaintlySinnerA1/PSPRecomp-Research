-- Coded Arms' own multiplayer soldier playing Dragon Age: Origins soldier
-- animations (model.retarget).
--
-- The soldier comes from the game's files through
--   node tools/ca_model_export.js PH001_A C:/dev/coded-arms/exports/PH001_A.glb
-- (any PH001_x / EHnnn_x works; set CA_GLB below). The animations are read
-- from your own Dragon Age: Origins install. Nothing of either game is
-- shipped. F3 > Puppets, or the console: puppets [animation patterns...].

local CA_GLB = os.getenv("CODEDARMS_CA_GLB") or "C:/dev/coded-arms/exports/PH001_A.glb"
local M = 8.557   -- the glb is in metres; the game counts 8.557 units a metre

-- Coded Arms joint (ca_model_export names) -> Dragon Age joint.
local MAP = {
  Root = "Root", Hips = "Pelvis",
  RightUpLeg = "RightHip", RightLeg = "RightKnee", RightFoot = "RightAnkle", RightToeBase = "RightToe",
  LeftUpLeg = "LeftHip", LeftLeg = "LeftKnee", LeftFoot = "LeftAnkle", LeftToeBase = "LeftToe",
  Spine = "LowerBack", Chest = "Chest2",
  RightShoulder = "RightCollar", RightArm = "RightShoulder", RightForeArm = "RightElbow", RightHand = "RightWrist",
  LeftShoulder = "LeftCollar", LeftArm = "LeftShoulder", LeftForeArm = "LeftElbow", LeftHand = "LeftWrist",
  Neck = "Neck", Head = "Head",
}
local DAO_SOLDIER = "hm_arm_meda_0.mmh"
local DAO_PARTS = {"hm_uhm_basa_0.mmh", "hm_boo_meda_0.mmh", "hm_glv_meda_0.mmh"}
local DAO_ANIMS = {"mh_c.sw_*", "mh_c.bw_*", "mh_c.tal_wcry", "mh_m.cmov_rf"}
local ROW = {"cmov_rf", "sw_rdy", "sw_atk_v2", "bw_fire", "tal_wcry"}
-- DAO's weapon hard points come across as new joints on the Coded Arms hands,
-- so the puppets hold DAO's sword and shield (or longbow) the way DAO does.
local PROPS = {Prop01 = "RightHand", Prop02 = "LeftHand"}
local GEAR = {sword = "w_lsw_ls01a_0.mmh", shield = "w_shd_kita_0.mmh", bow = "w_lbw_lb01a_0.mmh"}

local P = {list = {}, labels = true, weapons = true, gear = {}}

local function load()
  if P.ca then return true end
  local f = io.open(CA_GLB, "rb")
  if not f then
    ui.toast("Export the soldier first: node tools/ca_model_export.js PH001_A " .. CA_GLB, 8)
    return false
  end
  f:close()
  if not dao.root() then ui.toast("Dragon Age: Origins was not found (set it with dao.root).", 6) return false end
  local t0 = game.clock()
  P.src = model.load("dao:" .. DAO_SOLDIER, {parts = DAO_PARTS, animations = DAO_ANIMS})
  local n
  P.ca, n = model.retarget(model.load(CA_GLB), P.src, MAP, {in_place = true, props = PROPS})
  for name, file in pairs(GEAR) do
    local ok, mdl = pcall(model.load, "dao:" .. file)
    if ok then P.gear[name] = mdl:instance() else print("ca_puppets: " .. file .. ": " .. tostring(mdl)) end
    -- DAO draws bowstrings apart from the bow: a line between its tips.
    if ok and name == "bow" then P.bow_tips = {{mdl:support(0, 1, 0)}, {mdl:support(0, -1, 0)}} end
  end
  P.anims = P.ca:animations()
  print(("ca_puppets: %d animations retargeted in %.2fs"):format(n, game.clock() - t0))
  return true
end

local function pick(pattern)
  for _, a in ipairs(P.anims) do if a:find(pattern, 1, true) then return a end end
  return P.anims[1]
end

local function spawn(wanted)
  if not game.player() or not load() then return end
  wanted = wanted or ROW
  P.list = {}
  local px, py, pz = game.pos()
  local yaw = game.readf(game.player() + 0x51C)
  local fx, fz = math.sin(yaw), math.cos(yaw)
  local rx, rz = fz, -fx
  local n = #wanted + 1
  for i = 1, n do
    local off = (i - (n + 1) / 2) * 14
    local e = {x = px + fx * 45 + rx * off, y = py, z = pz + fz * 45 + rz * off, yaw = yaw + math.pi}
    if i <= #wanted then
      e.inst, e.anim = P.ca:instance(), pick(wanted[i])
    else
      e.inst, e.anim, e.dao = P.src:instance(), "mh_c.sw_rdy", true  -- the original, for comparison
    end
    e.inst:play(e.anim, {loop = true})
    P.list[#P.list + 1] = e
  end
end

local function cycle(d)
  if not P.anims or #P.list == 0 then return end
  for _, e in ipairs(P.list) do
    if not e.dao then
      local i = 1
      for k, a in ipairs(P.anims) do if a == e.anim then i = k end end
      e.anim = P.anims[(i - 1 + d) % #P.anims + 1]
      e.inst:play(e.anim, {loop = true})
    end
  end
end

ui.page{id = "ca_puppets", title = "Puppets", help = "Coded Arms' soldier playing Dragon Age soldier animations.", items = {
  {label = "Spawn a row", help = "Five soldiers ahead of you (run, ready, sword, bow, war cry) and a DAO soldier.",
   close = true, run = function() spawn() end},
  {label = "Animation", help = "Step every puppet through all the retargeted animations.",
   value = function() local e = P.list[1]; return e and e.anim:gsub("^mh_.%.", "") or "-" end,
   left = function() cycle(-1) end, right = function() cycle(1) end},
  {label = "Weapons", help = "DAO's sword and shield, or a longbow for the bow animations.",
   value = function() return P.weapons and "ON" or "OFF" end,
   run = function() P.weapons = not P.weapons end, left = function() P.weapons = not P.weapons end,
   right = function() P.weapons = not P.weapons end},
  {label = "Labels", value = function() return P.labels and "ON" or "OFF" end,
   run = function() P.labels = not P.labels end, left = function() P.labels = not P.labels end,
   right = function() P.labels = not P.labels end},
  {label = "Clear", help = "Remove the puppets.", run = function() P.list = {} end},
}}

command.add("puppets", function(...) local w = {...}; spawn(#w > 0 and w or nil) end,
  "puppets [animation patterns...]: Coded Arms soldiers playing Dragon Age animations")
command.add("puppets_clear", function() P.list = {} end, "remove the puppets")

hook.add("frame", "ca_puppets", function()
  if not game.player() or #P.list == 0 then return end
  local dt = ui.is_open() and 0 or game.dt()
  for _, e in ipairs(P.list) do
    e.inst:update(dt)
    e.inst:draw(e.x, e.y, e.z, e.yaw, M)
    if P.weapons then
      local g = P.gear
      if e.anim:find("bw_", 1, true) then
        if g.bow then
          g.bow:draw_on(e.inst, "Prop02")
          local a, b = P.bow_tips and P.bow_tips[1], P.bow_tips and P.bow_tips[2]
          if a and a[1] and b[1] then
            local ax, ay, az = g.bow:to_world(a[1], a[2], a[3])
            local bx, by, bz = g.bow:to_world(b[1], b[2], b[3])
            render.line(ax, ay, az, bx, by, bz, "#cfc6a8", 0.007 * M)
          end
        end
      else
        if g.sword then g.sword:draw_on(e.inst, "Prop01") end
        if g.shield then g.shield:draw_on(e.inst, "Prop02") end
      end
    end
    if P.labels then
      local sx, sy = render.to_screen(e.x, e.y + 20, e.z)
      if sx then ui.text(sx, sy, (e.dao and "DAO " or "") .. e.anim:gsub("^mh_.%.", ""), 7, ui.colors.text, "center") end
    end
  end
end)
