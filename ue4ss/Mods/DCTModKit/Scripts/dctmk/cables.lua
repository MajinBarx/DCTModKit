-- Longer cables at marked devices.
--
-- The game has one maximum cable length. dctmk_native.dll hooks the seven places that read it (route planner,
-- the check when a cable is laid, the cable tool's display and info window, the cable in the player's hand
-- while it is aimed at a socket, and pressing E to plug it in): there the larger of the game's value and the
-- device's own value is used. A device is
-- marked with the tag DCTMK_MaxCable_<metres> twice: on its input route (the cable that feeds it) and on the
-- device itself (AActor Tags, read while a cable in hand is aimed at it). Cables only get longer, never shorter.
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

local function tags_of(obj, field)
  local ok, t = pcall(function() return obj[field] end)
  if ok and t ~= nil and pcall(function() return #t end) then return t end
  return nil
end

local function tag_names(tags)
  local out = {}
  for i = 1, #tags do out[i] = tags[i]:ToString() end
  return out
end

local function device_of(target, route)
  if ue.is_valid(target) and not ue.full_name(target):match("^DCTCableRouteComponent ") then return target end
  local ok, owner = pcall(function() return route:GetOwner() end)
  if ok and ue.is_valid(owner) then return owner end
  return nil
end

-- Puts want (or nothing) as the only DCTMK_MaxCable_* tag into an array of names, keeps the other tags.
local function set_tag(tags, want, what)
  local kept, found = {}, nil
  for _, n in ipairs(tag_names(tags)) do
    if n:match("^" .. BASE .. "_%d+$") then found = n else kept[#kept + 1] = n end
  end
  if found ~= want then
    if want then kept[#kept + 1] = want end
    tags:Empty()
    for i, n in ipairs(kept) do
      local _ = tags[i]
      tags[i] = FName(n)
    end
    if #tags ~= #kept then return false, "the tags of the " .. what .. " could not be changed" end
  end
  if not want then return true end
  -- The hook compares name indexes: the number of the tag has to be split off by the engine.
  local ok, same = pcall(function()
    local idx = name_index()
    for i = 1, #tags do
      if tags[i]:ToString() == want then return tags[i]:GetComparisonIndex() == idx end
    end
    return false
  end)
  if not ok or not same then return false, "the tag " .. want .. " was not stored as expected" end
  return true
end

local function tag_metres(tags)
  for _, n in ipairs(tag_names(tags)) do
    local m = n:match("^" .. BASE .. "_(%d+)$")
    if m then return tonumber(m) end
  end
  return nil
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
  local device = device_of(target, route)
  if not device then return false, "the cable input belongs to no device" end
  local want = metres and (BASE .. "_" .. metres) or nil
  local rtags, dtags = tags_of(route, "ComponentTags"), tags_of(device, "Tags")
  if not rtags or not dtags then return false, "the device or its cable input has no tags" end
  local ok, e = set_tag(rtags, want, "route")
  if ok then ok, e = set_tag(dtags, want, "device") end
  if not ok then return false, e end
  if not metres then return true end
  cables.users[mod_id] = true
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

-- The device's own maximum in metres, or nil (also nil when only one of the two tags is there).
function cables.max_length_of(target)
  local route = route_of(target)
  if not route then return nil end
  local device = device_of(target, route)
  local rtags, dtags = tags_of(route, "ComponentTags"), device and tags_of(device, "Tags")
  if not rtags or not dtags then return nil end
  local m = tag_metres(rtags)
  if tag_metres(dtags) ~= m then return nil end
  return m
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
      for _, d in ipairs(FindAllOf("Actor") or {}) do
        if d:GetAddress() == want then
          who = ue.full_name(d):match("([^%.:]+)$") or "?"
          pcall(function() who = who .. " '" .. d.DeviceName:ToString() .. "'" end)
          break
        end
      end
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
  -- The device: its tags as Lua sees them, and as the aim hook reads them (AActor Tags in memory).
  local dev = device_of(target, route)
  local dpart = "no device"
  if dev then
    local dn = {}
    local dt = tags_of(dev, "Tags")
    for _, n in ipairs(dt and tag_names(dt) or {}) do dn[#dn + 1] = n end
    local dnative = "?"
    if util.native then
      local ok, done, msg = pcall(util.native, string.format("cables_peek_device\t%x", dev:GetAddress()))
      dnative = ok and tostring(msg) or tostring(done)
      dnative = dnative:match("^(.-) | last seen") or dnative
    end
    dpart = string.format("device %x lua tags %s | native: %s", dev:GetAddress(), table.concat(dn, ", "), dnative)
  end
  return string.format("state %s, lua: base index %s, tags %s, route %x | native: %s || %s", cables.state, tostring(base),
    table.concat(parts, ", "), route:GetAddress(), native, dpart)
end

-- The look of the cable that ends at a device (its InputRoute): colour of the tube and the plugs, thickness.
-- DCT.cables.look(device, { color = {1, 0.28, 0}, plug = {1, 0.6, 0.02}, radius = 0.4 }); nil puts the game's look back.
-- The game draws the cable anew when it is plugged, so the ModKit paints it again once a second. Loading a save makes new
-- objects: the looks are dropped then, and a mod calls look again (e.g. in game_ready).
-- radius (cm, the game's cables 0.9) takes effect when the game draws the cable anew. Idea from GlasfaserSchrank by
-- shinobiofgloom (MIT).
cables.looks = {}   -- full name of the device -> { device, opts, old = { tube, plug, radius } }
local looks_running = false

local function rgb(v, what)
  if v == nil then return nil end
  if type(v) ~= "table" then error(what .. " must be {r, g, b}", 0) end
  local r, g, b = v[1] or v.r or v.R, v[2] or v.g or v.G, v[3] or v.b or v.B
  for _, x in ipairs({ r, g, b }) do
    if type(x) ~= "number" or x < 0 or x > 10 then error(what .. " must be {r, g, b} with numbers from 0 to 1", 0) end
  end
  return { R = r, G = g, B = b, A = 1 }
end

-- The meshes the game made for the cable into the device: { tube = {...}, plug = {...} } with their materials.
local function cable_parts(device)
  local out = { tube = {}, plug = {} }
  local cls = ue.find_object("/Script/Engine.PrimitiveComponent")
  if not cls then return out end
  local ok, list = pcall(function() return device:K2_GetComponentsByClass(cls) end)
  if not ok or not list then return out end
  for i = 1, #list do
    local c = list[i]
    if type(c) == "userdata" and c.get then c = c:get() end
    if ue.is_valid(c) then
      -- Never call a method on an empty material: UE4SS gives a non-nil object for it, and the game crashes.
      local mok, mid = pcall(function() return c:GetMaterial(0) end)
      if mok and ue.is_valid(mid) and tostring(ue.full_name(mid)):find("InputRoute", 1, true) then
        local cl = ue.short_name(c:GetClass())
        local mesh = ""
        pcall(function() local sm = c.StaticMesh; if ue.is_valid(sm) then mesh = ue.short_name(sm) end end)
        if cl == "DynamicMeshComponent" then table.insert(out.tube, mid)
        elseif mesh == "SM_DCT_CablePlug" then table.insert(out.plug, mid) end
      end
    end
  end
  return out
end

local function color_of(mid)
  local ok, c = pcall(function() return mid:K2_GetVectorParameterValue(FName("Color")) end)
  if ok and c then return { R = c.R, G = c.G, B = c.B, A = c.A } end
  return nil
end

local function same_color(a, b)
  return a and b and math.abs(a.R - b.R) < 0.002 and math.abs(a.G - b.G) < 0.002 and math.abs(a.B - b.B) < 0.002
end

-- Paints one device; returns how many parts were changed.
local function paint(l)
  local d, n = l.device, 0
  local route
  pcall(function() route = d.InputRoute end)
  if l.radius and ue.is_valid(route) then
    local ok, cur = pcall(function() return route.DataRadius end)
    if ok and type(cur) == "number" then
      l.old.radius = l.old.radius or cur
      if math.abs(cur - l.radius) > 0.001 then route.DataRadius = l.radius; n = n + 1 end
    end
  end
  local parts = cable_parts(d)
  for kind, want in pairs({ tube = l.color, plug = l.plug }) do
    for _, mid in ipairs(parts[kind]) do
      local now = color_of(mid)
      l.old[kind] = l.old[kind] or now
      if not same_color(now, want) then
        mid:SetVectorParameterValue(FName("Color"), want)
        n = n + 1
      end
    end
  end
  return n
end

function cables.keep_looks()
  local n = 0
  for key, l in pairs(cables.looks) do
    -- ue.valid: a destroyed object stays "valid" for UE4SS for up to a minute
    if not ue.valid(l.device) then
      cables.looks[key] = nil
    else
      local ok, c = pcall(paint, l)
      if ok then n = n + c else util.err("cable look of %s: %s", key, tostring(c)); cables.looks[key] = nil end
    end
  end
  return n
end

-- A new world (a save loaded): the objects of the looks are gone.
function cables.reset_looks() cables.looks = {} end

function cables.look(device, opts)
  if not ue.is_valid(device) then error("DCT.cables.look: the device is not valid", 2) end
  local key = ue.full_name(device)
  local old = cables.looks[key]
  if opts == nil then
    cables.looks[key] = nil
    if old then
      local back = { device = device, old = {}, radius = old.old.radius, color = old.old.tube, plug = old.old.plug }
      pcall(paint, back)
    end
    return 0
  end
  if type(opts) ~= "table" then error("DCT.cables.look: options expected, or nil", 2) end
  local radius = opts.radius
  if radius ~= nil and (type(radius) ~= "number" or radius < 0.05 or radius > 5) then
    error("DCT.cables.look: radius must be 0.05 to 5 cm", 2)
  end
  local ok, color = pcall(rgb, opts.color, "color"); if not ok then error("DCT.cables.look: " .. color, 2) end
  local pok, plug = pcall(rgb, opts.plug, "plug"); if not pok then error("DCT.cables.look: " .. plug, 2) end
  local l = { device = device, color = color, plug = plug, radius = radius, old = old and old.old or {} }
  cables.looks[key] = l
  local n = paint(l)
  if not looks_running then
    looks_running = true
    ue.loop(1000, function()
      util.try("cable looks", cables.keep_looks)
      if next(cables.looks) == nil then looks_running = false; return true end
    end)
  end
  return n
end

-- Cable ends at moved sockets. The game lays a cable to where a socket was when it built the cable (after a load: the
-- socket's place in the game's own model). When a mod moves a socket, the cable end stays behind until the game builds
-- the cable again. DCT.cables.refresh(device) makes it do that for every cable into and out of the device whose end is
-- more than 15 cm from its socket, with the game's own functions (OnRep_Input, OnRep_Sources). Returns how many.
-- Learned from GlasfaserSchrank by shinobiofgloom (MIT).
-- class, source field, outlet field (0-based), route field, function that builds the cable again, socket field
local LINKS = {
  { "DCTDistributor", "InputSource", "InputOutlet", "InputRoute", "OnRep_Input", "InputPort" },
  { "DCTDistributor12", "InputSource", "InputOutlet", "InputRoute", "OnRep_Input", "InputPort" },
  { "DCTServerRack", "DataSource", "DataOutlet", "DataRoute", "OnRep_Sources", "DataPort" },
  { "DCTServerRack", "PowerSource", "PowerOutlet", "PowerRoute", "OnRep_Sources", "PowerPort" },
  { "DCTServerRack", "CoolingSource", "CoolingOutlet", "CoolingRoute", "OnRep_Sources", "CoolingPort" },
}
local FAR = 15 * 15

local function where(c)
  local ok, l = pcall(function() return c:K2_GetComponentLocation() end)
  return ok and l or nil
end

-- true when no plug of the route is within 15 cm of the socket
local function end_far(route, socket)
  local at = where(socket)
  if not at then return false end
  local ok, n = pcall(function() return route.Plugs:GetArrayNum() end)
  if not ok or not n or n < 1 then return false end   -- never read past the end of a game array: it crashed the game
  for i = 1, n do
    local l
    pcall(function() l = route.Plugs[i]:K2_GetComponentLocation() end)
    if l then
      local dx, dy, dz = l.X - at.X, l.Y - at.Y, l.Z - at.Z
      if dx * dx + dy * dy + dz * dz <= FAR then return false end
    end
  end
  return true
end

local function same(a, b)
  if a == b then return true end
  -- never call a method on an empty object reference: it crashes the game, pcall does not help
  if not (ue.is_valid(a) and ue.is_valid(b)) then return false end
  local ok, x, y = pcall(function() return a:GetAddress(), b:GetAddress() end)
  return ok and x ~= nil and x == y
end

function cables.refresh(device)
  if not ue.is_valid(device) then error("DCT.cables.refresh: the device is not valid", 2) end
  local n, seen, done = 0, {}, {}
  -- once per object and function: OnRep_Sources lays all three cables of a rack
  local function rebuild(t, fn)
    local ok, a = pcall(function() return t:GetAddress() end)
    local key = (ok and a or tostring(t)) .. fn
    if done[key] then return end
    done[key] = true
    if pcall(function() t[fn](t) end) then n = n + 1 end
  end
  -- the cables into the device: their ends at its input sockets (a rack: data, power and cooling)
  for _, link in ipairs(LINKS) do
    local ok, yes = pcall(function() return device:IsA("/Script/AITycoon." .. link[1]) end)
    if ok and yes then
      local route, socket, src
      pcall(function() route, socket, src = device[link[4]], device[link[6]], device[link[2]] end)
      if ue.is_valid(route) and ue.is_valid(src) and ue.is_valid(socket) and end_far(route, socket) then
        rebuild(device, link[5])
      end
    end
  end
  -- cables out of the device: their start at the device's output sockets (OutletPorts; a transformer has only its
  -- CablePort, measured 16.12.2026)
  local outs, single = 0, nil
  pcall(function() outs = device.OutletPorts:GetArrayNum() end)
  if outs == 0 then
    pcall(function() single = device.CablePort end)
    if ue.is_valid(single) then outs = 1 else single = nil end
  end
  if outs > 0 then
    for _, link in ipairs(LINKS) do
      for _, t in ipairs(ue.find_all_current(link[1])) do
        local aok, key = pcall(function() return t:GetAddress() end)
        key = aok and key and (key .. link[2])   -- a rack: once for each of its three cables
        if key and not seen[key] then
          seen[key] = true
          local src, o, route
          pcall(function() src, o, route = t[link[2]], t[link[3]], t[link[4]] end)
          if ue.is_valid(src) and same(src, device) and type(o) == "number" and o >= 0 and o < outs and ue.is_valid(route) then
            local socket
            if single then socket = single else pcall(function() socket = device.OutletPorts[o + 1] end) end
            if ue.is_valid(socket) and end_far(route, socket) then rebuild(t, link[5]) end
          end
        end
      end
    end
  end
  return n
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
