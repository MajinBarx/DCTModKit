-- New hardware parts: parts/*.json of a mod.
--
--   { "parts": [ { "id": "ram_512", "base": "ram_256", "name": "512 GB DDR5 ECC",
--                  "description": "RAM: 512 GB", "price": 4500, "set": { "RamGB": 512 } } ] }
--
-- A new part is a copy of an existing one in memory: a build definition (what saves point to)
-- and a row in the game's hardware catalog (what the part does).
local util = require("dctmk.util")
local ue = require("dctmk.ue")

local parts = {
  entries = {},   -- { mod, id, base, name, description, price, short_name, set, state, error }
  by_id = {},
  keeper = nil,
}

parts.CATALOG = "/Game/DCT/Data/DA_DCT_HardwareCatalog.DA_DCT_HardwareCatalog"
local LIBRARY = "/Script/Engine.ObjectLibrary"

-- RF_Public | RF_Standalone | RF_MarkAsRootSet: findable by path, never garbage collected.
local FLAGS = 0x1 | 0x2 | 0x80

-- Values of a catalog row that "set" may change. true = whole numbers only.
local FIELDS = {
  CpuMultiplier = false, FailWeight = false, FaultTolerance = true, HashRate = false, MaxGpus = true,
  PowerWatts = false, PsuCapacityWatts = false, PsuEfficiency = false, RamGB = false, RamNeedGB = false,
  RebuildSeconds = false, StorageTokens = true, Tier = true, TokensPerSecond = false,
}

-- Loading -----------------------------------------------------------------------

local function check_number(v, what, whole)
  if type(v) ~= "number" or v ~= v or v < 0 or v == math.huge then error("'" .. what .. "' must be a number >= 0", 0) end
  if whole then
    v = math.tointeger(v) or error("'" .. what .. "' must be a whole number", 0)
  end
  return v
end

local function check_text(v, what)
  if type(v) ~= "string" or util.trim(v) == "" then error("'" .. what .. "' must be a text", 0) end
  return v
end

local function parse(mod, p)
  if type(p) ~= "table" then error("must be an object", 0) end
  for _, key in ipairs({ "id", "base" }) do
    if type(p[key]) ~= "string" or not p[key]:match("^%l+_[%l%d_]+$") then
      error("'" .. key .. "' must look like \"ram_512\" (small letters, digits and _)", 0)
    end
  end
  -- The game tells drives and controllers apart by this prefix.
  if p.id:match("^%l+_") ~= p.base:match("^%l+_") then
    error("'id' must start with '" .. p.base:match("^%l+_") .. "' like its base", 0)
  end
  local e = { mod = mod, id = p.id, base = p.base, set = {}, state = "waiting" }
  e.name = check_text(p.name, "name")
  e.description = p.description ~= nil and check_text(p.description, "description") or e.name
  if p.short_name ~= nil then e.short_name = check_text(p.short_name, "short_name") end
  if p.price ~= nil then e.price = check_number(p.price, "price", true) end
  if p.set ~= nil then
    if type(p.set) ~= "table" then error("'set' must be an object", 0) end
    for k, v in pairs(p.set) do
      if FIELDS[k] == nil then error("'set' has an unknown value: " .. tostring(k), 0) end
      e.set[k] = check_number(v, k, FIELDS[k])
    end
  end
  return e
end

function parts.load_file(mod, path, json)
  local data = json.decode(util.read_file(path) or error("cannot read file", 0))
  if type(data) ~= "table" or type(data.parts) ~= "table" or #data.parts == 0 then
    error("needs a non-empty 'parts' list", 0)
  end
  local n = 0
  for i, p in ipairs(data.parts) do
    local ok, e = pcall(parse, mod, p)
    if not ok then
      util.err("[%s] %s, part #%d: %s", mod, path, i, tostring(e))
    elseif parts.by_id[e.id] then
      util.err("[%s] part '%s' is already added by mod '%s' (ignored)", mod, e.id, parts.by_id[e.id].mod)
    else
      parts.entries[#parts.entries + 1] = e
      parts.by_id[e.id] = e
      n = n + 1
    end
  end
  return n
end

-- Creating ----------------------------------------------------------------------

local function text(v) return tostring(ue.to_lua(v)) end

local function find_row(rows, id)
  for i = 1, #rows do
    if text(rows[i].ID):lower() == id then return i end
  end
  return nil
end

-- Writes a text of a copy. The original must keep its own.
function parts.set_text(copy, original, field, value)
  local before = text(original[field])
  ue.set_path(copy, field, value)
  if text(original[field]) ~= before then
    ue.set_path(original, field, before)
    error("'" .. field .. "' can't be changed without changing the original part", 0)
  end
end

-- Between two maps the game drops its catalog and loads it again without our rows. Parts of a
-- save would then be created before the rows are back. A list that is never collected holds it.
-- New buildables use it for the build catalog and the progression too.
function parts.keep(catalog, outer)
  if not ue.is_valid(parts.keeper) then
    -- It is still there after UE4SS restarted its mods.
    parts.keeper = ue.find_object(ue.short_name(outer) .. ".DCTModKit_Keep")
  end
  if not parts.keeper then
    local class = ue.find_object(LIBRARY) or error("class ObjectLibrary not found", 0)
    parts.keeper = ue.construct(class, outer, "DCTModKit_Keep", FLAGS)
  end
  local held = parts.keeper.Objects
  for i = 1, #held do
    if text(held[i]) == text(catalog) then return end
  end
  held[#held + 1] = catalog
end

local function create_definition(e, base)
  -- Same package as the original: without the mod, the game loads the original part instead.
  local package = base:GetOuter()
  local path = package:GetFName():ToString() .. ".DA_Part_" .. e.id
  local def = ue.find_object(path)
  if def then return def end
  def = ue.construct(base:GetClass(), package, "DA_Part_" .. e.id, FLAGS, base)
  parts.set_text(def, base, "DisplayName", e.name)
  parts.set_text(def, base, "Description", e.description)
  if e.price then def.Cost = e.price end
  if not ue.find_object(path) then error("the new part can't be found as " .. path, 0) end
  return def
end

local function create(e, catalog)
  local rows = catalog.Parts
  local existing = find_row(rows, e.id)
  if existing then
    -- Our own row is still there after UE4SS restarted its mods. The game's own parts are
    -- in a package with their name, ours are in the package of their base.
    local def = rows[existing].BuildDefinition
    local ours = ue.is_valid(def) and ue.short_name(def):lower() == "da_part_" .. e.id
      and ue.short_name(def:GetOuter()):match("[^/]*$"):lower() ~= "da_part_" .. e.id
    if not ours then
      error("the game already has a part with this id", 0)
    end
    return
  end
  local src = find_row(rows, e.base) or error("the game has no part '" .. e.base .. "'", 0)
  local base = rows[src].BuildDefinition
  if not ue.is_valid(base) then error("part '" .. e.base .. "' has no build definition", 0) end
  -- Check everything first: a half-finished row would stay in the list.
  for k in pairs(e.set) do ue.get_path(rows[src], k) end
  if e.short_name then ue.get_path(rows[src], "ShortName") end
  local def = create_definition(e, base)
  parts.keep(catalog, base:GetOuter())

  -- First grow the list, then copy: growing can move it, and a reference taken before would dangle.
  local n = #rows
  local _ = rows[n + 1]
  if #rows ~= n + 1 then error("the part list did not grow", 0) end
  rows[n + 1] = rows[src]
  local row, original = rows[n + 1], rows[src]
  row.ID = FName(e.id)
  row.BuildDefinition = def
  if e.price then row.Price = e.price end
  for k, v in pairs(e.set) do ue.set_path(row, k, v) end
  parts.set_text(row, original, "DisplayName", e.name)
  if e.short_name then parts.set_text(row, original, "ShortName", e.short_name) end
end

-- True while there are parts that still have to be created.
function parts.waiting()
  for _, e in ipairs(parts.entries) do
    if e.state == "waiting" then return true end
  end
  return false
end

-- Loads the catalog if the game has not done so yet. Returns true when it is there.
function parts.load_catalog()
  if ue.find_object(parts.CATALOG) then return true end
  ue.load_asset(parts.CATALOG)
  return ue.find_object(parts.CATALOG) ~= nil
end

-- Creates every missing part. Tweaks must be reverted before, or a copy would inherit them.
function parts.ensure()
  if #parts.entries == 0 then return end
  local catalog = ue.find_object(parts.CATALOG)
  if not catalog then return end
  for _, e in ipairs(parts.entries) do
    if e.state ~= "failed" then
      local ok, err = pcall(create, e, catalog)
      if not ok then
        e.state, e.error = "failed", tostring(err)
        util.err("[%s] part '%s' not added: %s. Don't save a game that uses it.", e.mod, e.id, e.error)
      elseif e.state == "waiting" then
        e.state = "active"
        util.log("[%s] new part %s '%s' (copy of %s)", e.mod, e.id, e.name, e.base)
      end
    end
  end
end

function parts.status_lines()
  local out = {}
  for _, e in ipairs(parts.entries) do
    out[#out + 1] = string.format("  %-24s part %s: %s%s", e.mod, e.id, e.state, e.error and (" - " .. e.error) or "")
  end
  return out
end

return parts
