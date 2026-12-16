-- Extra cable outputs on placed devices (switches, distributors: everything with OutletPorts).
--
-- A new output is a copy of the device's last own output: same kind, socket meshes, look and colour,
-- by default 8 cm above the one before. The game does not save added outputs. When a save loads it
-- moves a cable on an output above the device's own outputs down to the last own output, unless the
-- outputs are there again right after the device's BeginPlay. A new buildable with "outputs" gets them
-- back in time (see buildables.lua); a mod that adds outputs itself does it in DCT.on_begin_play.
local util = require("dctmk.util")
local ue = require("dctmk.ue")

local ports = {}

local function count(device)
  local ok, n = pcall(function() return device.OutletPorts:GetArrayNum() end)
  return ok and n or nil
end

-- Number of outputs of a device, or nil when it has none.
function ports.count(device) return ue.is_valid(device) and count(device) or nil end

local function port(device, n)
  if not ue.is_valid(device) then error("the device is not valid", 0) end
  n = math.tointeger(n)
  local total = count(device)
  if not total then error("the device has no outputs", 0) end
  if not n or n < 1 or n > total then error("there is no output " .. tostring(n) .. " (1 to " .. total .. ")", 0) end
  local p = device.OutletPorts[n]
  if not ue.is_valid(p) then error("output " .. n .. " is not valid", 0) end
  return p
end

-- Switches output n (1 = first) off or on: an output that is off can't be seen and takes no cable, e.g. until the
-- player bought it. The game does not save it: switch outputs off again after a load. Idea from GlasfaserSchrank by
-- shinobiofgloom (MIT).
function ports.set_active(device, n, on)
  local p = port(device, n)
  on = on ~= false
  p:SetVisibility(on, true)
  local ok, sphere = pcall(function() return p.CatchSphere end)
  if ok and ue.is_valid(sphere) then sphere:SetCollisionEnabled(on and 1 or 0) end
end

function ports.is_active(device, n)
  local p = port(device, n)
  local ok, vis = pcall(function() return p:IsVisible() end)
  return not ok or vis == true
end

local function copy_port(device, last, at)
  local xf = { Rotation = { X = 0, Y = 0, Z = 0, W = 1 }, Translation = { X = at.x, Y = at.y, Z = at.z },
    Scale3D = { X = 1, Y = 1, Z = 1 } }
  local p = device:AddComponentByClass(last:GetClass(), false, xf, false)
  if not ue.is_valid(p) then error("the game made no output", 0) end
  p.Kind = last.Kind
  p.bCatchSphere = last.bCatchSphere
  for _, f in ipairs({ "PowerSocketMesh", "CoolingSocketMesh", "DataSocketMesh", "MvSocketMesh" }) do
    pcall(function() p[f] = last[f] end)
  end
  pcall(function() p:SetStaticMesh(last.StaticMesh) end)
  pcall(function()
    local col = last:GetMaterial(0):K2_GetVectorParameterValue(FName("Color"))
    p:GetMaterial(0):SetVectorParameterValue(FName("Color"), col)
  end)
  pcall(function() p:K2_SetRelativeRotation(last.RelativeRotation, false, {}, false) end)
  return p
end

-- Gives a device `total` outputs in all (never fewer than it has). opts.at: places of the new outputs
-- relative to the device, { {x=,y=,z=}, ... } in cm, for output n+1, n+2, ...; opts.step: cm between
-- stacked outputs when there is no place (default 8). Returns how many outputs were added.
function ports.add(device, total, opts)
  opts = opts or {}
  if not ue.is_valid(device) then error("the device is not valid", 0) end
  total = math.tointeger(total) or error("the number of outputs must be a whole number", 0)
  if total < 1 or total > 128 then error("the number of outputs must be from 1 to 128", 0) end
  local n = count(device)
  if not n then error("the device has no cable outputs", 0) end
  if n == 0 then error("the device has no output to copy", 0) end
  local step = tonumber(opts.step) or 8
  local first = n
  local made = 0
  while n < total do
    local last = device.OutletPorts[n]
    local at = opts.at and opts.at[n - first + 1]
    if not at then
      local l = last.RelativeLocation
      at = { x = l.X, y = l.Y, z = l.Z + step }
    end
    device.OutletPorts[n + 1] = copy_port(device, last, at)
    n = n + 1
    made = made + 1
  end
  pcall(function() if device.MaxConnections < n then device.MaxConnections = n end end)
  return made
end

return ports
