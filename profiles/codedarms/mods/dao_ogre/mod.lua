-- Dragon Age: Origins ogre, read from your own DAO install (nothing copied).
-- Console (` or F1):
--   ogre              put the ogre in front of you
--   ogre_anim <name>  play an animation (tal_roar, wkf, atk_v1, die_v1, ...)
--   ogre_anims        list the animations
--   ogre_chase        toggle: it walks after you and swings when close
--   ogre_size <n>     scale (default 6)
--   ogre_hide         remove it

if not dao.root() then
  print("dao_ogre: Dragon Age: Origins not found (set PSPRECOMP_DAO_DIR)")
  return
end

local ogre = model.load("dao:cn_bdy_ogra_0.mmh", {
  parts = {"cn_hed_ogra_0", "cn_eye_ogra_0"},
  animations = "c_dsogre.*",
})
local inst = ogre:instance()
inst:play("c_dsogre.p")

local spot            -- {x, y, z, yaw}; nil = hidden
local size = 6
local chase = false
local current = "c_dsogre.p"

local function full_name(name)
  if not name:find("^c_dsogre%.") then name = "c_dsogre." .. name end
  return name
end

local function play(name, loop)
  name = full_name(name)
  if name == current then return end
  current = name
  inst:play(name, {fade = 0.25, loop = loop ~= false})
end

local function place_in_front(distance)
  local px, py, pz = game.pos()
  local fx, fz = game.forward(game.yaw())
  spot = {x = px + fx * distance, y = py, z = pz + fz * distance, yaw = game.yaw() + math.pi}
  local g = game.ground(spot.x, spot.y + 30, spot.z)
  if g then spot.y = g end
end

hook.add("level_start", "dao_ogre", function()
  spot = nil
  chase = false
end)

hook.add("frame", "dao_ogre", function()
  if not spot or not game.player() then return end
  local px, py, pz = game.pos()
  local dx, dz = px - spot.x, pz - spot.z
  local distance = math.sqrt(dx * dx + dz * dz)
  if distance > 0.01 then spot.yaw = math.atan(dx, dz) end  -- always face you
  if chase then
    if distance > 22 then
      local step = math.min(14 * game.dt(), distance - 22)
      spot.x = spot.x + dx / distance * step
      spot.z = spot.z + dz / distance * step
      local g = game.ground(spot.x, spot.y + 30, spot.z)
      if g then spot.y = g end
      play("wkf")
    else
      play("atk_v1")
    end
  end
  inst:update()
  inst:draw(spot.x, spot.y, spot.z, spot.yaw, size)
end)

command.add("ogre", function()
  if not game.player() then print("ogre: start a level first"); return end
  place_in_front(45)
  print("ogre: here it is")
end, "put the DAO ogre in front of you")

command.add("ogre_anim", function(name)
  if not name then print("ogre_anim <name>, see ogre_anims"); return end
  chase = false
  local ok, err = pcall(play, name)
  if not ok then print("ogre: " .. tostring(err)) end
end, "play an ogre animation")

command.add("ogre_anims", function()
  local names = {}
  for _, n in ipairs(ogre:animations()) do names[#names + 1] = n:gsub("^c_dsogre%.", "") end
  print(table.concat(names, " "))
end, "list ogre animations")

command.add("ogre_chase", function()
  if not spot then place_in_front(120) end
  chase = not chase
  if not chase then play("p") end
  print("ogre: chase " .. (chase and "on" or "off"))
end, "ogre walks after you")

command.add("ogre_size", function(n)
  size = tonumber(n) or size
  print("ogre: size " .. size)
end, "ogre scale")

command.add("ogre_hide", function()
  spot = nil
  chase = false
end, "remove the ogre")
