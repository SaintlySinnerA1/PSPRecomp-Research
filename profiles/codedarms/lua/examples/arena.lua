-- Arena: waves of enemies in a ring around you, a little bigger each wave,
-- with a heal between waves. In the console: luafile examples/arena
-- Then: arena [waves] [enemy indexes...]   e.g. arena 5 1 72
--       arena_stop
-- Enemy indexes are the ones `enemies` lists. 1 (09:0000) and 72 (21:0000)
-- live in City 1-1; a type from another stage may not have its model loaded
-- in the level you are in.

local running = false

local function alive(ids)
  local count = 0
  for _, id in ipairs(ids) do
    if game.find(id) then
      local e = game.ent(id)
      if (e.hp or 0) > 0 then count = count + 1 end
    end
  end
  return count
end

command.add("arena", function(waves, ...)
  if running then return print("arena: already running (arena_stop ends it)") end
  if not game.player() then return print("arena: start a level first") end
  waves = tonumber(waves) or 5
  local kinds = {}
  for _, word in ipairs({...}) do kinds[#kinds + 1] = math.tointeger(tonumber(word)) end
  if #kinds == 0 then kinds = {1, 72} end
  running = true
  async(function()
    for wave = 1, waves do
      if not running then return end
      local count = 2 + wave
      print(("arena: wave %d of %d -- %d enemies"):format(wave, waves, count))
      local x, y, z = game.pos()
      local ids = {}
      for i = 1, count do
        local angle = i / count * 2 * math.pi
        local kind = kinds[(i - 1) % #kinds + 1]
        ids[#ids + 1] = game.spawn(kind, x + math.sin(angle) * 120, y, z + math.cos(angle) * 120, angle + math.pi)
      end
      wait(1)
      while running and alive(ids) > 0 do wait(0.5) end
      if not running then return end
      print("arena: wave cleared")
      game.command("heal")
      wait(3)
    end
    running = false
    print("arena: every wave cleared!")
  end)
end, "arena [waves] [enemy indexes...]: waves of enemies around you")

command.add("arena_stop", function()
  if not running then return print("arena: not running") end
  running = false
  game.command("remove enemies")
  print("arena: stopped")
end, "ends the arena and removes its enemies")

hook.add("level_end", "arena", function() running = false end)
hook.add("death", "arena", function()
  if running then
    running = false
    print("arena: you died")
  end
end)

print("arena loaded: arena [waves] [enemy indexes...]")
