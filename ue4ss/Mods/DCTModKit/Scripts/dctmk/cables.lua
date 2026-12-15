-- Longer cables at marked devices.
--
-- The game has one maximum cable length. dctmk_native.dll hooks the four places that read it (route planner,
-- the check when a cable is laid, the cable tool's display): there the larger of the game's value and the
-- device's own value is used. A device is marked with the tag DCTMK_MaxCable_<metres> on its input route
-- (the cable that feeds it). Cables can only get longer, never shorter.
--
-- The hooks change game code, so they are only switched on for mods the player approved in
-- DCTMods/code_patches.txt, like code patches.
local util = require("dctmk.util")
local ue = require("dctmk.ue")

local cables = {
  state = "off",      -- off | on | failed
  error = nil,
  users = {},         -- mod id -> true: mods that mark devices
  approved = nil,     -- set by the kit: function(mod_id) -> true if the mod may change game code
  told = {},
}

local BASE = "DCTMK_MaxCable"
local MAX_METRES = 1000

local function name_index()
  local ok, idx = pcall(function() return FName(BASE):GetComparisonIndex() end)
  if not ok or type(idx) ~= "number" or idx <= 0 then
    error("this UE4SS gives no name index (" .. tostring(idx) .. ")", 0)
  end
  return idx
end

-- Switches the hooks on or off to match the mods that use them.
function cables.sync()
  local want = false
  for id in pairs(cables.users) do
    if cables.approved and cables.approved(id) then want = true end
  end
  if want and cables.state == "off" then
    local ok, e = pcall(function()
      if not util.native then error("the native helper is not loaded", 0) end
      local done, msg = util.native("cables_on\t" .. name_index())
      if not done then error(msg, 0) end
      return msg
    end)
    if ok then
      cables.state, cables.error = "on", nil
      util.log("longer cables: %s", e)
    else
      cables.state, cables.error = "failed", tostring(e)
      util.err("longer cables are not possible: %s", cables.error)
    end
  elseif not want and cables.state == "on" then
    local ok, done, msg = pcall(util.native, "cables_off")
    if ok and done then cables.state = "off"; util.log("longer cables: %s", msg)
    else util.err("longer cables could not be switched off: %s", tostring(ok and msg or done)) end
  end
end

-- The route that carries the cable into a device: its InputRoute, or a route component itself.
local function route_of(target)
  if not ue.is_valid(target) then return nil end
  local ok, r = pcall(function() return target.InputRoute end)
  if ok and ue.is_valid(r) then return r end
  if ue.full_name(target):match("^DCTCableRouteComponent ") then return target end
  return nil
end

local function tag_names(tags)
  local out = {}
  for i = 1, #tags do out[i] = tags[i]:ToString() end
  return out
end

-- Gives a device a longer maximum for the cable that feeds it. metres = nil removes it.
-- Returns true, or false and the reason.
function cables.max_length(mod_id, target, metres)
  if metres ~= nil then
    metres = math.tointeger(metres)
    if not metres or metres < 1 or metres > MAX_METRES then
      return false, "metres must be a whole number from 1 to " .. MAX_METRES
    end
  end
  local route = route_of(target)
  if not route then return false, "this object has no cable input (InputRoute)" end
  local tags = route.ComponentTags
  local names, kept, found = tag_names(tags), {}, nil
  for _, n in ipairs(names) do
    if n:match("^" .. BASE .. "_%d+$") then found = n else kept[#kept + 1] = n end
  end
  local want = metres and (BASE .. "_" .. metres) or nil
  if found ~= want then
    if metres then kept[#kept + 1] = want end
    tags:Empty()
    for i, n in ipairs(kept) do
      local _ = tags[i]
      tags[i] = FName(n)
    end
    if #tags ~= #kept then return false, "the tags of the route could not be changed" end
  end
  if not metres then return true end
  cables.users[mod_id] = true
  -- The hook compares name indexes: the number of the tag has to be split off by the engine.
  local ok, same = pcall(function()
    local idx = name_index()
    for i = 1, #tags do
      if tags[i]:ToString() == want then return tags[i]:GetComparisonIndex() == idx end
    end
    return false
  end)
  if not ok or not same then return false, "the tag " .. want .. " was not stored as expected" end
  if not (cables.approved and cables.approved(mod_id)) then
    if not cables.told[mod_id] then
      cables.told[mod_id] = true
      util.warn("[%s] wants longer cables (this changes game code). They stay at the game's length until you add a line '%s' to DCTMods/code_patches.txt",
        mod_id, mod_id)
    end
    return false, "not approved in DCTMods/code_patches.txt"
  end
  cables.sync()
  if cables.state ~= "on" then return false, cables.error or "off" end
  return true
end

-- The device's own maximum in metres, or nil.
function cables.max_length_of(target)
  local route = route_of(target)
  if not route then return nil end
  for _, n in ipairs(tag_names(route.ComponentTags)) do
    local m = n:match("^" .. BASE .. "_(%d+)$")
    if m then return tonumber(m) end
  end
  return nil
end

-- Development only: count the game's calls of the cable length getter and name the object of the last call.
local function name_route(addr)
  for _, r in ipairs(FindAllOf("DCTCableRouteComponent") or {}) do
    if r:GetAddress() == addr then
      local who = ue.full_name(r):match("([^%.:]+%.[^%.:]+)$") or ue.full_name(r)
      pcall(function() who = who .. " of '" .. r:GetOwner().DeviceName:ToString() .. "'" end)
      return who
    end
  end
  return "not a cable route"
end

function cables.trace(mod_id, what)
  if not (cables.approved and cables.approved(mod_id)) then return false, "needs code patch approval" end
  local ok, done, msg = pcall(util.native, "cables_trace\t" .. what)
  if not ok then return false, tostring(done) end
  msg = tostring(msg)
  if what == "report" then
    msg = msg:gsub("last (%x+)", function(hex)
      local n = tonumber(hex, 16)
      return "last " .. hex .. ((n and n ~= 0) and (" (" .. name_route(n) .. ")") or "")
    end)
    -- The aim snapshot: name every address, also one that points a little into an object (an interface).
    local head, aim = msg:match("^(.-)( | aim:.*)$")
    if aim then
      local objs = {}
      for _, cls in ipairs({ "Actor", "DCTCableRouteComponent", "DCTCablePortComponent" }) do
        for _, o in ipairs(FindAllOf(cls) or {}) do objs[#objs + 1] = { o:GetAddress(), o } end
      end
      aim = aim:gsub("(%w+) (%x%x%x%x%x+)", function(label, hex)
        local n = tonumber(hex, 16)
        if not n or n == 0 then return label .. " 0" end
        local best, off
        for _, e in ipairs(objs) do
          local d = n - e[1]
          if d >= 0 and d < 0x1000 and (not off or d < off) then best, off = e[2], d end
        end
        if not best then return label .. " " .. hex .. " (?)" end
        local who = ue.full_name(best):match("([^%.:]+)$") or "?"
        pcall(function() who = who .. " '" .. best.DeviceName:ToString() .. "'" end)
        pcall(function() who = who .. " of '" .. best:GetOwner().DeviceName:ToString() .. "'" end)
        return string.format("%s %s (%s%s)", label, hex, who, off > 0 and string.format(" +0x%x", off) or "")
      end)
      msg = head .. aim
    end
  end
  return done ~= false, msg
end

-- A line for logs: the tags Lua sees and what the native hook sees at the same route.
function cables.describe(target)
  local route = route_of(target)
  if not route then return "no cable input" end
  local parts = {}
  for i = 1, #route.ComponentTags do
    local t = route.ComponentTags[i]
    local ok, ix = pcall(function() return t:GetComparisonIndex() end)
    parts[#parts + 1] = t:ToString() .. "=" .. tostring(ok and ix or "?")
  end
  local base = pcall(name_index) and name_index() or "?"
  local native = "no native helper"
  if util.native then
    local ok, done, msg = pcall(util.native, string.format("cables_peek\t%x", route:GetAddress()))
    native = ok and tostring(msg) or tostring(done)
  end
  -- Name the routes the hook saw last.
  local head, seen = native:match("^(.-)( | last seen:.*)$")
  if not seen then head, seen = native, "" end
  for hex in seen:gmatch("%x%x%x%x%x+") do
    local want = tonumber(hex, 16)
    if want and want ~= 0 then
      local who = "not a cable route"
      for _, r in ipairs(FindAllOf("DCTCableRouteComponent") or {}) do
        if r:GetAddress() == want then
          local ok, owner = pcall(function() return r:GetOwner() end)
          who = ue.full_name(r):match("([^%.:]+%.[^%.:]+)$") or ue.full_name(r)
          if ok and ue.is_valid(owner) then pcall(function() who = who .. " of '" .. owner.DeviceName:ToString() .. "'" end) end
          break
        end
      end
      seen = seen:gsub(hex, hex .. " (" .. who .. ")", 1)
    end
  end
  native = head .. seen
  return string.format("state %s, lua: base index %s, tags %s, route %x | native: %s", cables.state, tostring(base),
    table.concat(parts, ", "), route:GetAddress(), native)
end

function cables.status_lines()
  local users = {}
  for id in pairs(cables.users) do users[#users + 1] = id end
  if #users == 0 then return {} end
  table.sort(users)
  return { string.format("longer cables: %s (used by %s)%s", cables.state, table.concat(users, ", "),
    cables.error and (" - " .. cables.error) or "") }
end

return cables
