-- Event bus. Every handler runs in its own pcall, so one broken mod cannot
-- stop the others; errors are logged with the owning mod's id.
local util = require("dctmk.util")

local events = { handlers = {} }

-- Built-in events fired by the ModKit:
--   "mods_loaded"            ()                 all mods are loaded
--   "map_loaded"             (world)            after every map load
--   "game_ready"             (game_state)       a DCTGameState exists (save loaded / new game)
--   "tweaks_applied"         (count)            after tweaks were (re)applied
--   "delivery_ordered"       (delivery)         a supply order is on its way
--   "delivery_arrived"       (delivery)         a supply order has arrived
--   "spawn:<ClassName>"      (object)           an object of that class was created
-- Mods may fire and listen to their own events too (e.g. "mymod:something").

function events.on(owner, name, fn)
  assert(type(name) == "string", "event name must be a string")
  assert(type(fn) == "function", "event handler must be a function")
  local list = events.handlers[name]
  if not list then list = {}; events.handlers[name] = list end
  list[#list + 1] = { owner = owner, fn = fn }
end

function events.off_owner(owner)
  for name, list in pairs(events.handlers) do
    local kept = {}
    for _, h in ipairs(list) do
      if h.owner ~= owner then kept[#kept + 1] = h end
    end
    events.handlers[name] = kept
  end
end

function events.has(name)
  local list = events.handlers[name]
  return list ~= nil and #list > 0
end

function events.emit(name, ...)
  local list = events.handlers[name]
  if not list then return 0 end
  local n = 0
  for _, h in ipairs({ table.unpack(list) }) do
    local ok, e = pcall(h.fn, ...)
    if ok then
      n = n + 1
    else
      util.err("mod '%s' failed in event '%s': %s", tostring(h.owner), name, tostring(e))
    end
  end
  return n
end

return events
