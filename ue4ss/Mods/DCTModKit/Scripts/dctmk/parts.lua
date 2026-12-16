-- New hardware parts: parts/*.json of a mod.
--
--   { "parts": [ { "id": "ram_512", "base": "ram_256", "name": "512 GB DDR5 ECC",
--                  "description": "RAM: 512 GB", "price": 4500, "unlock_level": 6, "set": { "RamGB": 512 } } ] }
--
-- Texts (name, description, short_name) may also be one per language: { "en": "...", "de": "..." }.
--
-- A new part is a copy of an existing one in memory: a build definition (what saves point to)
-- and a row in the game's hardware catalog (what the part does).
local util = require("dctmk.util")
local ue = require("dctmk.ue")
local toast = require("dctmk.toast")

local parts = {
  entries = {},   -- { mod, id, base, raw, name, description, price, short_name, unlock_level, set, state, error }
  by_id = {},
  keeper = nil,
}

parts.CATALOG = "/Game/DCT/Data/DA_DCT_HardwareCatalog.DA_DCT_HardwareCatalog"
parts.PROGRESSION = "/Game/DCT/Data/DA_DCT_Progression.DA_DCT_Progression"
local LIBRARY = "/Script/Engine.ObjectLibrary"
local KSL = "/Script/Engine.Default__KismetSystemLibrary"
local MAX_LEVEL = 99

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

-- A text of a mod's JSON: a string, or one per language: { "en": "Fiber Cabinet", "de": "Glasfaser-Schrank" }.
function parts.check_text(v, what)
  if type(v) == "table" then
    local n = 0
    for k, t in pairs(v) do
      if type(k) ~= "string" or not k:match("^%l%l$") then
        error("'" .. what .. "' has a language that is not a code like \"en\" or \"de\": " .. tostring(k), 0)
      end
      if type(t) ~= "string" or util.trim(t) == "" then error("'" .. what .. "." .. k .. "' must be a text", 0) end
      n = n + 1
    end
    if n == 0 then error("'" .. what .. "' must be a text or { \"en\": \"...\", \"de\": \"...\" }", 0) end
    return v
  end
  if type(v) ~= "string" or util.trim(v) == "" then error("'" .. what .. "' must be a text", 0) end
  return v
end
local check_text = parts.check_text

-- A list of names in a mod's JSON: ["StorageRackS1", "Fiber*"], or part ids with part_ids. Returns them in small letters.
function parts.check_names(v, what, part_ids)
  if type(v) ~= "table" or #v == 0 then error("'" .. what .. "' must be a non-empty list of names", 0) end
  local out = {}
  for i = 1, #v do
    local s = v[i]
    local ok = type(s) == "string" and (part_ids and s:match("^%l[%l%d_]*%*?$") or not part_ids and s:match("^%a[%w_]*%*?$"))
    if not ok then
      error("'" .. what .. "' #" .. i .. " must be " .. (part_ids and "a part id like \"drive_hdd\" or \"drive_*\""
        or "a buildable name like \"StorageRackS1\" or \"Storage*\""), 0)
    end
    out[#out + 1] = s:lower()
  end
  return out
end

-- The text for the game's language: that language, else English, else the first language in a-z order.
function parts.pick(v, lang)
  if type(v) ~= "table" then return v end
  lang = lang or toast.language()
  if v[lang] then return v[lang] end
  if v.en then return v.en end
  local keys = {}
  for k in pairs(v) do keys[#keys + 1] = k end
  table.sort(keys)
  return v[keys[1]]
end

local function pick_texts(e)
  e.name = parts.pick(e.raw.name)
  e.description = e.raw.description ~= nil and parts.pick(e.raw.description) or e.name
  e.short_name = e.raw.short_name ~= nil and parts.pick(e.raw.short_name) or nil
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
  local e = { mod = mod, id = p.id, base = p.base, set = {}, state = "waiting", raw = {} }
  e.raw.name = check_text(p.name, "name")
  if p.description ~= nil then e.raw.description = check_text(p.description, "description") end
  if p.short_name ~= nil then e.raw.short_name = check_text(p.short_name, "short_name") end
  pick_texts(e)
  if p.price ~= nil then e.price = check_number(p.price, "price", true) end
  if p.unlock_level ~= nil then
    e.unlock_level = check_number(p.unlock_level, "unlock_level", true)
    if e.unlock_level < 1 or e.unlock_level > MAX_LEVEL then error("'unlock_level' must be 1 to " .. MAX_LEVEL, 0) end
  end
  -- Racks it may go into (dctmk/fits.lua): buildable names such as "StorageRackS1", "*" at the end for "starts with".
  if p.only_in ~= nil then e.only_in = parts.check_names(p.only_in, "only_in") end
  if p.not_in ~= nil then e.not_in = parts.check_names(p.not_in, "not_in") end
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

-- Unlock levels -----------------------------------------------------------------

local function same(a, b) return ue.is_valid(a) and ue.is_valid(b) and ue.full_name(a) == ue.full_name(b) end

-- The object a soft reference points at, if it is loaded.
local function soft_target(soft)
  local ksl = ue.find_object(KSL)
  if not ksl then return nil end
  local ok, o = pcall(function() return ksl:Conv_SoftObjectReferenceToObject(soft) end)
  if ok and ue.is_valid(o) then return o end
  return nil
end

local function unlock_row(rows, def)
  for i = 1, #rows do
    if same(soft_target(rows[i].Definition), def) then return i end
  end
  return nil
end

-- The level from which a build definition (of a buildable or a part) can be bought: a row in the game's
-- DA_DCT_Progression.BuildableUnlocks. Without a row it can be bought from the start.
function parts.set_unlock(def, level)
  local progression = ue.find_object(parts.PROGRESSION) or error("the game's progression is not loaded", 0)
  local rows = progression.BuildableUnlocks
  local i = unlock_row(rows, def)
  if not i then
    local ksl = ue.find_object(KSL) or error("KismetSystemLibrary not found", 0)
    local soft = ksl:Conv_ObjectToSoftObjectReference(def)
    -- Check before writing: a wrong value in a soft reference would crash the game.
    if ue.utype(soft) ~= "TSoftObjectPtrUserdata" or not same(soft_target(soft), def) then
      error("can't make a reference to the new definition (" .. ue.utype(soft) .. ")", 0)
    end
    if #rows == 0 or ue.utype(rows[1].Definition) ~= "TSoftObjectPtrUserdata" then
      error("the game's unlock list looks different than expected", 0)
    end
    local n = #rows
    local _ = rows[n + 1]
    if #rows ~= n + 1 then error("the unlock list did not grow", 0) end
    rows[n + 1] = rows[1]
    rows[n + 1].Definition = soft
    i = n + 1
    if not same(soft_target(rows[i].Definition), def) then
      rows[i].Level = rows[1].Level
      error("the unlock row does not point to the new definition", 0)
    end
    parts.keep(progression, def:GetOuter())
  end
  rows[i].Level = level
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
    return def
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
  return def
end

-- True while there are parts that still have to be created.
function parts.waiting()
  for _, e in ipairs(parts.entries) do
    if e.state == "waiting" then return true end
  end
  return false
end

-- Loads the catalog (and the progression, for unlock levels) if the game has not done so yet.
-- Returns true when the catalog is there.
function parts.load_catalog()
  for _, e in ipairs(parts.entries) do
    if e.unlock_level then
      if not ue.find_object(parts.PROGRESSION) then ue.load_asset(parts.PROGRESSION) end
      break
    end
  end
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
      if e.state == "waiting" then pick_texts(e) end   -- the game's language is known by now
      local ok, def = pcall(create, e, catalog)
      if not ok then
        e.state, e.error = "failed", tostring(def)
        util.err("[%s] part '%s' not added: %s. Don't save a game that uses it.", e.mod, e.id, e.error)
      else
        if e.unlock_level and not e.unlock_done and ue.is_valid(def) then
          local uok, uerr = pcall(parts.set_unlock, def, e.unlock_level)
          e.unlock_done = true
          if not uok then
            e.unlock_error = tostring(uerr)
            util.err("[%s] part '%s': unlock level not set, it can be bought from the start: %s", e.mod, e.id, e.unlock_error)
          end
        end
        if e.state == "waiting" then
          e.state = "active"
          util.log("[%s] new part %s '%s' (copy of %s)%s", e.mod, e.id, e.name, e.base,
            e.unlock_level and not e.unlock_error and (", unlocked at level " .. e.unlock_level) or "")
        end
      end
    end
  end
end

function parts.status_lines()
  local out = {}
  for _, e in ipairs(parts.entries) do
    local err = e.error or e.unlock_error
    out[#out + 1] = string.format("  %-24s part %s: %s%s", e.mod, e.id, e.state, err and (" - " .. err) or "")
  end
  return out
end

return parts
