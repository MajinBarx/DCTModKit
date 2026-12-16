-- Key binds without Lua on a second thread.
--
-- UE4SS 4.0.0 runs RegisterKeyBind callbacks on its own thread, in the Lua state that hooks use on the
-- game thread (UE4SS issue #1445). A key and a hook at the same moment can break the Lua stack and crash
-- the game. Here a thread of dctmk_native.dll watches the keys (no Lua there), and a timer on the game
-- thread asks once a frame whether presses wait. That works in menus and in the main menu too.
-- Without the DLL, the binds go to RegisterKeyBind as before.
local util = require("dctmk.util")
local ue = require("dctmk.ue")
local patches = require("dctmk.patches")

local keys = {
  binds = {},       -- { key, vk, mods, bits, fn }
  state = nil,      -- nil: no bind yet, true: the DLL watches, false: RegisterKeyBind
  stats = { polls = 0, presses = 0, fired = 0 },
}

local BITS = { CONTROL = 1, SHIFT = 2, ALT = 4 }
local pending = nil  -- dctmk_keys from the DLL
local dirty = false  -- the DLL needs the new list of keys

local function register(b)
  if b.registered then return end
  b.registered = true
  util.try("key " .. b.key, ue.bind_key, b.key, b.mods, function() ue.in_game_thread(b.fn) end)
end

local function use_unreal_keys(fmt, ...)
  keys.state = false
  util.log("key binds: " .. fmt .. "; using UE4SS key binds", ...)
  for _, b in ipairs(keys.binds) do register(b) end
end

local function watch_list()
  local seen, list = {}, {}
  for _, b in ipairs(keys.binds) do
    if not b.registered and not seen[b.vk] then seen[b.vk] = true; list[#list + 1] = tostring(b.vk) end
  end
  return table.concat(list, ",")
end

local function poll()
  if keys.state ~= true then return true end
  keys.stats.polls = keys.stats.polls + 1
  if not pending then
    local fn, e = patches.keys_fn()
    if not fn then use_unreal_keys("%s", tostring(e)); return true end
    pending = fn
  end
  if dirty then
    dirty = false
    local called, ok, msg = pcall(util.native, "keys_watch\t" .. watch_list())
    if not called or not ok then use_unreal_keys("%s", tostring(called and msg or ok)); return true end
  end
  if not pending(true) then return end
  local called, ok, msg = pcall(util.native, "keys")
  if not called or not ok then use_unreal_keys("%s", tostring(called and msg or ok)); return true end
  local list = {}
  for _, b in ipairs(keys.binds) do list[#list + 1] = b end  -- a key may add binds
  for vk, bits in msg:gmatch("(%d+):(%d+)") do
    vk, bits = tonumber(vk), tonumber(bits)
    keys.stats.presses = keys.stats.presses + 1
    for _, b in ipairs(list) do
      if b.vk == vk and b.bits == bits then
        keys.stats.fired = keys.stats.fired + 1
        util.try("key " .. b.key, b.fn)
      end
    end
  end
end

-- keys.bind("F8", {"CONTROL"}, fn): fn runs on the game thread, when exactly these modifiers are held.
function keys.bind(key, mods, fn)
  if type(_G.Key) ~= "table" or Key[key] == nil then error("unknown key: " .. tostring(key), 0) end
  local bits = 0
  for _, name in ipairs(mods or {}) do
    if not BITS[name] or type(_G.ModifierKey) ~= "table" or ModifierKey[name] == nil then
      error("unknown modifier: " .. tostring(name), 0)
    end
    bits = bits | BITS[name]
  end
  local b = { key = key, vk = Key[key], mods = mods, bits = bits, fn = fn }
  keys.binds[#keys.binds + 1] = b
  if keys.state == false or type(b.vk) ~= "number" or b.vk < 1 or b.vk > 255 then return register(b) end
  dirty = true
  if keys.state == nil then
    keys.state = true
    ue.loop(1, poll)
  end
end

return keys
