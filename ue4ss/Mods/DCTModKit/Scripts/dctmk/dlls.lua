-- DLLs of mods: dll/*.dll, loaded by native/dctmk_native.dll when main.lua calls DCT.dll().
-- They run without asking the player, like the Lua code of a mod. The helper wants the checksum from
-- dll_hash in dll_load, so the files can't change in between.
local util = require("dctmk.util")

local dlls = { mods = {} }  -- mod id -> { [file] = state }

-- Returns the answer, or nil and the reason.
local function native(...)
  if not util.native then return nil, "dctmk_native.dll is not available" end
  local called, ok, msg = pcall(util.native, table.concat({ ... }, "\t"))
  if not called then return nil, tostring(ok) end
  if not ok then return nil, msg end
  return msg
end

local function to_hex(s) return (s:gsub(".", function(c) return string.format("%02x", c:byte()) end)) end
local function from_hex(s) return (s:gsub("%x%x", function(h) return string.char(tonumber(h, 16)) end)) end

-- Loads <mod>/dll/<file>. Returns an object with call(), or nil and the reason.
function dlls.load(mod, file)
  if type(file) ~= "string" or not file:lower():match("^[%w_%-%.]+%.dll$") then
    error("DCT.dll needs the name of a file in the mod's dll folder, e.g. \"MyMod.dll\"", 3)
  end
  local dir = util.join(mod.dir, "dll")
  local states = dlls.mods[mod.id] or {}
  dlls.mods[mod.id] = states
  local function fail(state, reason)
    states[file] = state
    return nil, reason
  end
  if not util.exists(util.join(dir, file)) then
    util.err("[%s] dll/%s is missing", mod.id, file)
    return fail("missing", "dll/" .. file .. " is missing")
  end

  local sum, e = native("dll_hash", dir)
  if sum then
    sum, e = native("dll_load", dir, file, sum)
  end
  if not sum then
    util.err("[%s] dll/%s not loaded: %s", mod.id, file, e)
    return fail("failed - " .. e, e)
  end
  states[file] = "loaded"
  util.log("[%s] dll/%s loaded", mod.id, file)

  local lib = {}
  -- Calls "const char* name(const char* text)". Returns its text, or nil for NULL.
  -- If the call itself failed, the second result is the reason.
  function lib.call(name, text)
    if type(name) ~= "string" or not name:match("^[%a_][%w_]*$") then error("call() needs the name of a function", 2) end
    text = text == nil and "" or text
    if type(text) == "number" then text = tostring(text) end
    if type(text) ~= "string" then error("call() can only pass text. Use DCT.json.encode for tables", 2) end
    if text:find("\0", 1, true) then error("call() can't pass text with zero bytes", 2) end
    local r, reason = native("dll_call", dir, file, name, to_hex(text))
    if not r then return nil, reason end
    if r:sub(1, 1) == "n" then return nil end
    return from_hex(r:sub(2))
  end
  return lib
end

function dlls.status_lines()
  local out = {}
  for id, states in pairs(dlls.mods) do
    for file, state in pairs(states) do out[#out + 1] = string.format("  %-24s dll/%s: %s", id, file, state) end
  end
  table.sort(out)
  return out
end

return dlls
