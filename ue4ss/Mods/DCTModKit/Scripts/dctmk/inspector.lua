-- Dumps the editable values of the game's settings classes and build data
-- assets to JSON, so modders can see which property paths they can tweak.
local util = require("dctmk.util")
local ue = require("dctmk.ue")

local inspector = {}

-- Settings classes found in the game binary (UDCT*Settings).
inspector.SETTINGS_CLASSES = {
  "DCTAgiSettings", "DCTArcadeSettings", "DCTAudioSettings", "DCTBladeSettings",
  "DCTBotSettings", "DCTBreakdownSettings", "DCTBuildActionSettings", "DCTBuildStatsSettings",
  "DCTCableSettings", "DCTCinematicSettings", "DCTCloudSettings", "DCTCodexSettings",
  "DCTComputeSettings", "DCTDataAISettings", "DCTDecorSettings", "DCTEffectsSettings",
  "DCTGuideSettings", "DCTLoadingScreenSettings", "DCTLoanSettings", "DCTMainframeSettings",
  "DCTMarketSettings", "DCTMiningSettings", "DCTOutfitSettings", "DCTOverdriveSettings",
  "DCTPlatformSettings", "DCTRadiationSettings", "DCTStaffSettings", "DCTSupplySettings",
  "DCTUISettings", "DCTUpgradeSettings", "DCTWhiteboardSettings", "DCTWorkbenchSettings",
}

local MAX_DEPTH = 4
local MAX_ARRAY = 64

local function prop_name(p)
  local ok, n = pcall(function() return p:GetFName():ToString() end)
  return ok and n or nil
end

local function prop_type(p)
  local ok, n = pcall(function() return p:GetClass():GetFName():ToString() end)
  return ok and n or "?"
end

local dump_value

local function each_property(struct, fn)
  -- Walk the class/struct and its parents, stopping at engine base classes.
  local cur = struct
  local guard = 0
  while cur and ue.is_valid(cur) and guard < 16 do
    local name = ue.short_name(cur)
    if name == "Object" or name == "DeveloperSettings" or name == "PrimaryDataAsset"
      or name == "DataAsset" or name == "Actor" then break end
    pcall(function() cur:ForEachProperty(fn) end)
    local ok, super = pcall(function() return cur:GetSuperStruct() end)
    cur = ok and super or nil
    guard = guard + 1
  end
end

local function dump_struct(value, struct, depth)
  local out = {}
  each_property(struct, function(p)
    local n = prop_name(p)
    if n then
      local ok, v = pcall(function() return value[n] end)
      if ok then out[n] = dump_value(v, p, depth + 1) end
    end
  end)
  return out
end

dump_value = function(v, prop, depth)
  if depth > MAX_DEPTH then return "<max depth>" end
  local ptype = prop and prop_type(prop) or "?"
  if ptype == "StructProperty" then
    local ok, s = pcall(function() return prop:GetStruct() end)
    if ok and s then return dump_struct(v, s, depth) end
  elseif ptype == "ArrayProperty" then
    local out = setmetatable({}, { __jsontype = "array" }) -- same marker as json.array()
    local inner_ok, inner = pcall(function() return prop:GetInner() end)
    pcall(function()
      v:ForEach(function(i, elem)
        if i > MAX_ARRAY then return true end
        out[#out + 1] = dump_value(elem:get(), inner_ok and inner or nil, depth + 1)
      end)
    end)
    return out
  elseif ptype == "SoftObjectProperty" or ptype == "SoftClassProperty" then
    -- Soft references only print a memory address; it changes every run.
    return "<soft reference, not tweakable>"
  elseif ptype == "ObjectProperty" or ptype == "ClassProperty" then
    return ue.to_lua(v)
  end
  local plain = ue.to_lua(v)
  if type(plain) == "userdata" then return "<" .. ue.utype(v) .. ">" end
  return plain
end

-- Returns { path -> { type, value } } for one object.
function inspector.describe(obj)
  local cls = obj:GetClass()
  local out = {}
  each_property(cls, function(p)
    local n = prop_name(p)
    if n then
      local ok, v = pcall(function() return obj[n] end)
      out[n] = { type = prop_type(p), value = ok and dump_value(v, p, 0) or "<unreadable>" }
    end
  end)
  return out
end

function inspector.dump_all(out_dir, json)
  util.mkdir(out_dir)
  local summary = { settings = json.array(), assets = json.array(), missing = json.array() }

  local settings = {}
  for _, cls in ipairs(inspector.SETTINGS_CLASSES) do
    local cdo = ue.cdo(cls)
    if cdo then
      settings["settings:" .. cls] = inspector.describe(cdo)
      summary.settings[#summary.settings + 1] = cls
    else
      summary.missing[#summary.missing + 1] = cls
    end
  end
  util.write_file(util.join(out_dir, "settings.json"), json.encode(settings, true))

  -- Every loaded data asset of the game (DA_Build_*, DA_Part_*, ...).
  local assets = {}
  for _, o in ipairs(ue.find_all("/Script/Engine.DataAsset")) do
    local full = ue.full_name(o)
    local path = full:match("^%S+%s+(/Game/DCT/.+)$")
    if path and not path:find("Default__", 1, true) then
      assets["asset:" .. path] = inspector.describe(o)
      summary.assets[#summary.assets + 1] = path
    end
  end
  util.write_file(util.join(out_dir, "assets.json"), json.encode(assets, true))

  util.write_file(util.join(out_dir, "summary.json"), json.encode(summary, true))
  return summary
end

return inspector
