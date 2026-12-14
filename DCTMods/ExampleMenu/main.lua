-- Example for DCT.ui (docs/ui.md): a menu in the look of the game. Changes nothing in the game.
local cfg = DCT.config({ key = "HOME", lights = true, count = 3 })
DCT.ui.font_scale = tonumber(cfg.font_scale) or 1

local menu
menu = DCT.ui.menu({
  title = "Example menu", subtitle = "Built with DCT.ui", width = 640, height = 420,
  build = function(m)
    m:section("Settings")
    m:toggle("Lights", function() return cfg.lights end, function(v) cfg.lights = v end)
    m:stepper("Number", function() return cfg.count end,
      function(d) cfg.count = math.max(0, math.min(10, cfg.count + d)) end)
    m:button("Reset", "Secondary", function() cfg.lights, cfg.count = true, 3 end)
    m:button("Save", "Primary", function() DCT.save_config(cfg); DCT.log("saved"); menu:close() end)
  end,
})

-- For the log: what the game uses itself
local function report()
  local s, panels, buttons = DCT.ui.style(), 0, 0
  for _ in pairs(s.panels) do panels = panels + 1 end
  for _ in pairs(s.buttons) do buttons = buttons + 1 end
  DCT.log("style: %d panel kinds, %d button kinds, font %s", panels, buttons, tostring(s.font ~= nil))
  local prompt = DCT.find("DCTInteractionPromptWidget")
  if prompt and prompt.ActionText:IsValid() then
    local f = prompt.ActionText.Font
    DCT.log("prompt of the game: size %s, typeface %s", tostring(f.Size), DCT.value(f.TypefaceFontName))
  end
end

DCT.key(cfg.key, function()
  if menu:is_open() then menu:close(); return end
  if menu:open() then DCT.log("menu opened"); pcall(report)
  else DCT.log("menu not opened: no player, or another menu is open") end
end)
