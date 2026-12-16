-- Messages in the game's own notification corner (toasts), and the game's language.
-- Found by Shinobi (shinobiofgloom/datacenter-tycoon-mods, MIT): the game merges toasts that come in the same
-- moment (of 4 only the last 2 showed, 12.12.2026), so all mods share one queue with a gap.
local util = require("dctmk.util")
local ue = require("dctmk.ue")

local toast = {
  GAP_MS = 700,
  MAX_WAITING = 12,
  KINDS = { info = 0, success = 1, warning = 2, error = 3 },
}

local queue, pumping, pumped_at, run = {}, false, 0, 0  -- run: number of the pump that may go on
local subsystem = nil

local function push(text, kind)
  if not ue.is_valid(subsystem) then subsystem = ue.find_first("BaquSteamMPSubsystem") end
  if not subsystem then error("the game's notification system was not found", 0) end
  subsystem:PushNotification(FText(text), kind)
end

local function pump(mine)
  if mine ~= run then return end  -- a timer that was given up for lost came after all
  local item = table.remove(queue, 1)
  if not item then pumping = false; return end
  pumped_at = os.clock()
  util.try("toast", push, item.text, item.kind)
  ue.delay(toast.GAP_MS, function() pump(mine) end)
end

-- toast.show("Saved", "success"): shown on this PC only. kind: info (default), success, warning, error.
function toast.show(text, kind)
  if type(text) ~= "string" or text == "" then error("toast: the text must be a string", 0) end
  local k = toast.KINDS[kind or "info"]
  if not k then error("toast: kind must be info, success, warning or error", 0) end
  if #queue >= toast.MAX_WAITING then table.remove(queue, 1) end
  queue[#queue + 1] = { text = text, kind = k }
  -- Start again if the pump is idle, or got lost (a timer that never came, e.g. around a load).
  if not pumping or os.clock() - pumped_at > 5 then
    pumping, pumped_at, run = true, os.clock(), run + 1
    local mine = run
    ue.delay(0, function() pump(mine) end)
  end
end

-- Two letters, e.g. "en" or "de": the language the game shows. "en" if it can't be read.
function toast.language()
  local lib = ue.find_object("/Script/Engine.Default__KismetInternationalizationLibrary")
  if not lib then return "en" end
  local ok, s = pcall(function() return lib:GetCurrentLanguage():ToString() end)
  local code = ok and type(s) == "string" and s:lower():match("^(%a%a)")
  return code or "en"
end

return toast
