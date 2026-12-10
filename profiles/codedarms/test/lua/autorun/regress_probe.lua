-- Regression probe (profiles/codedarms/test/regress.psd1, scenario "training").
-- Loaded through PSPRECOMP_LUA_DIR; prints "[probe] ..." lines that the
-- scenario's Expect patterns check. Exercises Lua -> game.*, the shared
-- console (game.command) and Coded Arms' own commands (god, spawn, ents),
-- and that walking (scripted stick input) moves the player.
local frames, step, start = 0, 0, nil
local function say(fmt, ...) print(string.format("[probe] " .. fmt, ...)) end

hook.add("frame", "regress_probe", function()
  local player = game.player()
  if not player or player == 0 then frames = 0 return end
  frames = frames + 1
  if step == 0 and frames >= 60 then
    local x, y, z = game.pos(player)
    local hp, max = game.health(player)
    start = {x, y, z}
    say("in level pos=%.1f,%.1f,%.1f health=%s/%s time=%s", x, y, z, tostring(hp), tostring(max), tostring(game.time()))
    game.command("god on")
    game.command("spawn 1 80 2")
    step = 1
  elseif step == 1 and frames >= 120 then
    local enemies = #game.ents("enemies")
    say("enemies after spawn=%d", enemies)
    if enemies >= 2 then say("spawn ok") end
    game.command("echo [probe] console ok")
    step = 2
  elseif step == 2 and game.time() >= 78 then
    -- Free control since ~75 s (vblank 4500); the stick is held forward from then on.
    local x, y, z = game.pos(player)
    start = {x, y, z}
    say("walk from=%.1f,%.1f,%.1f time=%.1f", x, y, z, game.time())
    step = 3
  elseif step == 3 and game.time() >= 100 then
    local x, y, z = game.pos(player)
    local d = math.sqrt((x - start[1])^2 + (z - start[3])^2)
    say("walk to=%.1f,%.1f,%.1f moved=%.1f units in %.1f s", x, y, z, d, game.time() - 78)
    if d > 20 and d < 2000 then say("walk ok") end
    step = 4
  end
end)
