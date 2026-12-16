-- Which parts fit in which racks: "only_in" / "not_in" of new parts (parts/*.json) and "only_parts" of new
-- buildables (buildables/*.json). Names of racks are buildable names: the game's (after DA_Build_, e.g.
-- "StorageRackS1") or the id of a new buildable. A name or part id may end in * for "starts with".
--
-- Two places:
-- 1. The game asks BaquBuildRules:CanPlace when a part goes into a rack's place (request.SnapPoint belongs to the
--    rack). A part that does not fit is refused there, with a text, like the game's own "only fits ..." (veto).
-- 2. The rack menu lists every part of the place's kind. Rows of parts that would be refused are collapsed while
--    the menu of that rack is open. Rows only show a title, so they are matched by the parts' names.
-- Wished for by Shinobi (Fiber Cabinet, MIT), whose mod did both by hand.
local util = require("dctmk.util")
local ue = require("dctmk.ue")
local parts = require("dctmk.parts")
local buildables = require("dctmk.buildables")
local play = require("dctmk.play")

local fits = { started = false }

-- The server tells the player's controller which rack's menu to open. The HUD's OpenRackService is called from
-- C++ and never reaches a hook (measured 17.12.2026).
local OPEN_HOOK = "/Script/AITycoon.DCTPlayerController:ClientOpenRackService"
local REASON = { en = "This part does not fit in this rack", de = "Dieses Teil passt nicht in dieses Rack" }
local COLLAPSED = 1   -- ESlateVisibility

-- Patterns ----------------------------------------------------------------------

local function matches(list, name)
  name = name:lower()
  for _, p in ipairs(list) do
    if p:sub(-1) == "*" then
      if name:sub(1, #p - 1) == p:sub(1, -2) then return true end
    elseif name == p then
      return true
    end
  end
  return false
end

-- Whether the part with this id may go into a rack of this buildable name.
function fits.allowed(part_id, rack_name)
  if not part_id or not rack_name then return true end
  local p = parts.by_id[part_id:lower()]
  if p and p.state ~= "failed" then
    if p.only_in and not matches(p.only_in, rack_name) then return false end
    if p.not_in and matches(p.not_in, rack_name) then return false end
  end
  local b = buildables.by_id[rack_name:lower()]
  if b and b.state ~= "failed" and b.only_parts and not matches(b.only_parts, part_id) then return false end
  return true
end

function fits.has_rules()
  for _, e in ipairs(parts.entries) do
    if e.only_in or e.not_in then return true end
  end
  for _, e in ipairs(buildables.entries) do
    if e.only_parts then return true end
  end
  return false
end

-- Racks -------------------------------------------------------------------------

local function address(o)
  if not ue.is_valid(o) then return nil end
  local ok, a = pcall(function() return o:GetAddress() end)
  return ok and a or nil
end

local names = { world = nil }   -- rack actor address -> buildable name, for the current world

-- The buildable name of a placed rack ("ServerRackT5", "FiberCabinet"), from the game's list of built things.
function fits.rack_name(actor)
  local a = address(actor)
  if not a then return nil end
  local w = address(ue.world())
  if names.world ~= w then names = { world = w } end
  if names[a] ~= nil then return names[a] or nil end
  local found = false
  for _, manager in ipairs(ue.find_all_current("BaquBuildManager")) do
    local n = 0
    pcall(function() n = #manager.Placed end)
    for i = 1, n do
      local ok, name = pcall(function()
        local r = manager.Placed[i]
        if address(r.Actor) ~= a then return nil end
        return ue.short_name(r.Definition)
      end)
      if ok and type(name) == "string" then
        found = name:match("^DA_Build_(.+)$") or name
        break
      end
    end
    if found then break end
  end
  names[a] = found
  return found or nil
end

-- The part id of a part's build definition ("DA_Part_ram_256" -> "ram_256"), nil for anything else.
local function part_id(def)
  if not ue.is_valid(def) then return nil end
  local name = ue.short_name(def)
  return type(name) == "string" and name:match("^DA_Part_(.+)$") or nil
end

-- The veto ----------------------------------------------------------------------

local function veto(request)
  local id = part_id(request.Definition)
  if not id then return nil end
  local snap = request.SnapPoint
  if not ue.is_valid(snap) then return nil end
  local ok, rack = pcall(function() return snap:GetOwner() end)
  if not ok or not ue.is_valid(rack) then return nil end
  local rack_name = fits.rack_name(rack)
  if fits.allowed(id, rack_name) then return nil end
  return parts.pick(REASON)
end

-- The rack menu -----------------------------------------------------------------

local menu = { rack = nil, hidden = {}, titles = nil, running = false }

-- Part ids by the titles the rack menu shows (name and short name), from the game's hardware catalog.
local function titles()
  if menu.titles then return menu.titles end
  local catalog = ue.find_object(parts.CATALOG)
  if not catalog then return nil end
  local out = {}
  local rows = catalog.Parts
  for i = 1, #rows do
    pcall(function()
      local r = rows[i]
      local id = tostring(ue.to_lua(r.ID)):lower()
      for _, field in ipairs({ "DisplayName", "ShortName" }) do
        local t = tostring(ue.to_lua(r[field]))
        if t ~= "" then
          out[t] = out[t] or {}
          out[t][#out[t] + 1] = id
        end
      end
    end)
  end
  menu.titles = out
  return out
end

-- A row is collapsed only when every part with its title would be refused.
local function refused(ids, rack_name)
  if not ids then return false end
  for _, id in ipairs(ids) do
    if fits.allowed(id, rack_name) then return false end
  end
  return true
end

local function service_widget()
  local w = ue.find_first("DCTRackServiceWidget")
  return ue.is_valid(w) and w or nil
end

local function each_row(w, fn)
  local list = w.PartList
  if not ue.is_valid(list) then return end
  local n = list:GetChildrenCount()
  for i = 0, n - 1 do
    local row = list:GetChildAt(i)
    if ue.is_valid(row) then fn(row) end
  end
end

local function row_title(row)
  local t = row.TitleText
  if not ue.is_valid(t) then return nil end
  local ok, s = pcall(function() return t:GetText():ToString() end)
  return ok and s or nil
end

-- Shows the rows this filter collapsed (when the menu closes or shows another rack).
local function restore(w)
  if next(menu.hidden) == nil then return end
  if w then
    each_row(w, function(row)
      local before = menu.hidden[address(row) or false]
      if before ~= nil then pcall(function() row:SetVisibility(before) end) end
    end)
  end
  menu.hidden = {}
end

local function filter()
  local w = service_widget()
  local ok, visible = pcall(function() return w and w:IsVisible() end)
  if not (ok and visible) then
    restore(w)
    menu.running, menu.rack = false, nil
    return true
  end
  local t = titles()
  if not t or not menu.rack then return end
  each_row(w, function(row)
    local a = address(row)
    local title = row_title(row)
    if not a or not title then return end
    if refused(t[title], menu.rack) then
      if menu.hidden[a] == nil then
        local vok, v = pcall(function() return row:GetVisibility() end)
        if vok and v ~= COLLAPSED then
          menu.hidden[a] = v
          pcall(function() row:SetVisibility(COLLAPSED) end)
        end
      end
    elseif menu.hidden[a] ~= nil then
      local before = menu.hidden[a]
      menu.hidden[a] = nil
      pcall(function() row:SetVisibility(before) end)
    end
  end)
end

local function on_open(_, rack_param)
  local ok, rack = pcall(function() return rack_param:get() end)
  if not ok then rack = rack_param end
  restore(service_widget())
  menu.rack = ue.is_valid(rack) and fits.rack_name(rack) or nil
  if menu.running then return end
  menu.running = true
  -- The menu fills its list a moment after it opens, and again for every place picked in it.
  ue.loop(100, function()
    local fok, stop = pcall(filter)
    if not fok then
      util.err("part rules: rack menu filter stopped: %s", tostring(stop))
      menu.running = false
      return true
    end
    return stop
  end)
end

-- Starts both when any mod has a rule.
function fits.start()
  if fits.started or not fits.has_rules() then return end
  fits.started = true
  play.on_can_place("DCTModKit", veto)
  local ok, e = pcall(ue.register_hook, OPEN_HOOK, on_open, function() end)
  if not ok then util.err("part rules: the rack menu shows every part (could not hook ClientOpenRackService: %s)", tostring(e)) end
  util.log("part rules: on (veto and rack menu filter)")
end

fits.veto = veto
return fits
