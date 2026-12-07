-- Example mod (see MODDING.md). Does nothing until you type a command:
--
--   labels         health labels over enemies, toggled
--   marker         a spinning box where you stand, toggled
--
-- Copy this folder to start your own mod.

local labels = false
local marker = nil

command.add("labels", function()
  labels = not labels
  print("enemy labels " .. (labels and "on" or "off"))
end, "example mod: health labels over enemies")

command.add("marker", function()
  if marker then
    marker = nil
  else
    local x, y, z = game.pos()
    marker = {x = x, y = y, z = z, spin = 0}
  end
  print("marker " .. (marker and "placed" or "removed"))
end, "example mod: a spinning box where you stand")

hook.add("frame", "example", function()
  if not game.player() then return end
  if labels then
    for _, e in ipairs(game.ents("enemies")) do
      local sx, sy = render.to_screen(e.x, e.y + 30, e.z)
      if sx and e.hp then
        local text = tostring(math.floor(e.hp))
        local w = hud.text_width(text, 9) + 6
        hud.rect(sx - w / 2, sy - 1, w, 12, {0, 0, 0, 0.5})
        hud.text(sx, sy, text, 9, "#ff6060", "center")
      end
    end
  end
  if marker then
    marker.spin = marker.spin + game.dt() * 2
    render.box(marker.x, marker.y + 12 + math.sin(marker.spin) * 3, marker.z, 8, 8, 8, "#40ff80", marker.spin)
  end
end)
