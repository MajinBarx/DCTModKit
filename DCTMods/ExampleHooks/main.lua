-- Hooks the game's native code of DCTServerRack:GetRackTier from dll/ExampleHooks.dll.
-- Every call (from the game, Blueprints or Lua) then posts an event that arrives here. Build it first: src/build.ps1
local lib, reason = DCT.dll("ExampleHooks.dll")
if not lib then
  DCT.log("running without the DLL: %s", reason)
  return
end

local fn = DCT.object("/Script/AITycoon.DCTServerRack:GetRackTier")
if not fn then
  DCT.warn("DCTServerRack:GetRackTier not found (other game version?)")
  return
end
local answer, err = lib.call("hook", string.format("%x", fn:GetAddress()))
if not answer or answer:find("^error") then
  DCT.warn("not hooked: %s", tostring(answer or err))   -- the game runs unchanged
  return
end
DCT.log("%s", answer)

local calls = 0
DCT.on_native("rack_tier", function(text)
  calls = calls + 1
  if calls == 1 or calls % 100 == 0 then DCT.log("GetRackTier returned %s (%d calls seen)", text, calls) end
end)
