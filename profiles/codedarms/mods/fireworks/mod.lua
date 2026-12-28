-- FIREWORKS, a first mod. Press F8 in a level and look ahead of you.
-- Change a number, save this file, and the running game picks it up.
local DISTANCE = 30   -- how far in front of you (the game's own units)
local SPARKS   = 60   -- sparks in one burst
local SECONDS  = 2    -- how long a burst burns
local COLOURS  = {"#ff5040", "#ffd040", "#50ff70", "#40b0ff", "#ff60ff"}
local bursts   = {}   -- every burst we have lit

-- Light one burst: ahead of the camera, a little to one side, a little up.
local function light_one()
  local eye = render.camera()
  if not eye then return end   -- no 3D picture yet (the title, a movie)
  local side, up = (math.random() - 0.5) * DISTANCE, math.random() * DISTANCE * 0.3
  table.insert(bursts, {lit = game.time(), look = {colour = COLOURS[math.random(#COLOURS)]},
    x = eye.x + eye.fx * DISTANCE + eye.rx * side,
    y = eye.y + eye.fy * DISTANCE + up,
    z = eye.z + eye.fz * DISTANCE + eye.rz * side})
end

-- Eight bursts, one every 0.3 seconds.
local function show()
  for i = 0, 7 do timer.simple(i * 0.3, light_one) end
end

-- The game runs this every frame. A mod draws its things again each time.
hook.add("frame", MOD.name, function()
  for _, b in ipairs(bursts) do
    local age = (game.time() - b.lit) / SECONDS             -- 0 = just lit, 1 = burnt out
    if age < 1 then
      local reach = DISTANCE * 0.35 * (1 - (1 - age) ^ 3)   -- grows fast, then slower
      local fall = DISTANCE * 0.15 * age * age              -- and sinks a little
      for s = 1, SPARKS do                                  -- a ball of sparks
        local up = 1 - 2 * s / SPARKS
        local out, turn = math.sqrt(1 - up * up) * reach, s * 2.4
        render.sprite(nil, b.x + math.cos(turn) * out, b.y + up * reach - fall,
          b.z + math.sin(turn) * out, DISTANCE * 0.025 * (1 - age), b.look)
      end
    end
  end
end)

-- Two ways to start it: the F8 key, or this folder's name in the console (F1).
hook.add("key", MOD.name, function(key) if key == "f8" then show() end end)
command.add(MOD.name, show, "lights fireworks in front of you")
