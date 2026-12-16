-- Native hooks of DLL mods (dctmk_hooks.h): Lua side.
-- A DLL hook posts events with dctmk.event(name, text) on any thread. This module fetches them from dctmk_native.dll
-- on the game thread every POLL_MS and calls the handlers of DCT.on_native(name, fn).
local util = require("dctmk.util")
local ue = require("dctmk.ue")

local M = { POLL_MS = 100 }
local handlers = {}  -- name -> { { id, fn }, ... }
local polling = false
local dropped_warned = false

local function unhex(h)
  return (h:gsub("..", function(b) return string.char(tonumber(b, 16)) end))
end

-- Parses the answer of "events": "<dropped> <name hex>:<text hex> ...". Returns dropped, { {name, text}, ... }.
function M.parse(msg)
  local list = {}
  local dropped = tonumber(msg:match("^(%d+)")) or 0
  for n, t in msg:gmatch(" (%x*):(%x*)") do list[#list + 1] = { unhex(n), unhex(t) } end
  return dropped, list
end

function M.dispatch(dropped, list)
  if dropped > 0 and not dropped_warned then
    dropped_warned = true
    util.warn("native events: %d dropped, a hook posts more than Lua takes (1000 at most per %d ms)", dropped, M.POLL_MS)
  end
  for _, ev in ipairs(list) do
    for _, h in ipairs(handlers[ev[1]] or {}) do
      local ok, e = pcall(h.fn, ev[2])
      if not ok then util.err("[%s] native event %s: %s", h.id, ev[1], tostring(e)) end
    end
  end
end

function M.poll()
  if not util.native then return end
  local called, ok, msg = pcall(util.native, "events")
  if called and ok and msg then M.dispatch(M.parse(msg)) end
end

function M.on(id, name, fn)
  handlers[name] = handlers[name] or {}
  table.insert(handlers[name], { id = id, fn = fn })
  if not polling then
    polling = true
    ue.loop(M.POLL_MS, function() M.poll() end)
  end
end

-- { { owner =, name =, kind = "inline"|"vtable", at = "exe+0x..." }, ... } or nil, reason.
function M.list()
  if not util.native then return nil, "dctmk_native.dll is not available" end
  local called, ok, msg = pcall(util.native, "hooks")
  if not called or not ok then return nil, tostring(called and msg or ok) end
  local out = {}
  for owner, name, kind, at in msg:gmatch(" ([^/ ]+)/([^= ]+)=(%a+)@(%S+)") do
    out[#out + 1] = { owner = owner, name = name, kind = kind, at = at }
  end
  return out
end

return M
