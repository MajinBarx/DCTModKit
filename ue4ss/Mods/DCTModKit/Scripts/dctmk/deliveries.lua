-- Watches the supply orders of the current game and fires "delivery_ordered" and "delivery_arrived".
-- The game has no event for this that also works for the host, so the list of orders is compared
-- once per second. An order that is gone from the list has arrived.
local util = require("dctmk.util")
local ue = require("dctmk.ue")
local events = require("dctmk.events")

local deliveries = {}

local DESTINATIONS = { [0] = "parcel_station", [1] = "freight_dock", [2] = "bot_hub" }  -- EDCTDeliveryTarget
local INTERVAL = 1000

local game = nil    -- full name of the current DCTGameState
local known = nil   -- orders of the last look by id, nil = not looked yet
local running, failed = false, false

-- After a load, objects of the previous world stay in memory for up to a minute, so the component
-- is looked up every time and matched to the world of the current game.
local function find_supply()
  local world
  for _, gs in ipairs(ue.find_all("DCTGameState")) do
    if ue.full_name(gs) == game then world = gs:GetWorld() end
  end
  if not ue.is_valid(world) then return nil end
  for _, supply in ipairs(ue.find_all("DCTSupplyComponent")) do
    local w = supply:GetWorld()
    if ue.is_valid(w) and w:GetAddress() == world:GetAddress() then return supply end
  end
  return nil
end

-- Plain Lua copy: the game's own data is gone by the time a delivery has arrived.
local function copy(order)
  local items = {}
  order.Lines:ForEach(function(_, line)
    line = line:get()
    items[#items + 1] = { item = ue.to_lua(line.Item), count = line.Count }
  end)
  return {
    id = order.Id,
    items = items,
    destination = DESTINATIONS[order.Destination] or "unknown",
    express = order.bExpress,
    auto = order.bAuto,
  }
end

-- Orders on their way, oldest first. nil while no game is running.
function deliveries.list()
  local supply = game and find_supply()
  if not supply then return nil end
  local out = {}
  supply.Orders:ForEach(function(_, order) out[#out + 1] = copy(order:get()) end)
  table.sort(out, function(a, b) return a.id < b.id end)
  return out
end

local function look()
  local list = deliveries.list()
  if not list then return end
  local before, now = known, {}
  for _, d in ipairs(list) do now[d.id] = d end
  known = now
  if not before then return end  -- orders that were already in the save

  local arrived = {}
  for id, d in pairs(before) do
    if not now[id] then arrived[#arrived + 1] = d end
  end
  table.sort(arrived, function(a, b) return a.id < b.id end)
  for _, d in ipairs(arrived) do events.emit("delivery_arrived", d) end
  for _, d in ipairs(list) do
    if not before[d.id] then events.emit("delivery_ordered", d) end
  end
end

-- A new game state or map: forget the old orders, they did not arrive.
function deliveries.reset(game_state)
  game = game_state and ue.full_name(game_state) or nil
  known = nil
end

-- Only called when a mod listens, so the search costs nothing for everyone else.
function deliveries.start()
  if running then return end
  running = true
  ue.loop(INTERVAL, function()
    if not game then return end
    local ok, e = pcall(look)
    if not ok and not failed then util.err("deliveries: %s", tostring(e)) end
    failed = not ok
  end)
end

return deliveries
