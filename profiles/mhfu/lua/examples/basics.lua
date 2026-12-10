-- A short tour of the scripting API. In the console: luafile examples/basics
-- Adds two commands: regen [off] and nearest.

command.add("regen", function(state)
  if state == "off" then
    hook.remove("frame", "regen")
    print("regen off")
    return
  end
  local last = game.time()
  hook.add("frame", "regen", function()
    if not game.player() then return end
    local now = game.time()
    if now - last < 1 then return end
    last = now
    local hp, max = game.health()
    if hp > 0 and hp < max then game.sethealth(math.min(max, hp + 2)) end
  end)
  print("regen on: +2 health a second")
end, "regen [off]: heals you slowly")

command.add("nearest", function()
  if not game.player() then return print("not in a level") end
  local px, _, pz = game.pos()
  local best, best_distance
  for _, e in ipairs(game.ents("enemies")) do
    local distance = math.sqrt((e.x - px) ^ 2 + (e.z - pz) ^ 2)
    if (e.hp or 0) > 0 and (not best_distance or distance < best_distance) then
      best, best_distance = e, distance
    end
  end
  if best then
    print(("nearest enemy: id %d, type %02X:%04X, %.0f away, hp %.0f"):format(
      best.id, best.type, best.variant, best_distance, best.hp))
  else
    print("no enemies left")
  end
end, "names the closest enemy")

print("basics loaded: try regen and nearest")
