-- Code patches: patches/*.json of a mod, applied in memory by native/dctmk_native.dll.
--
--   { "patches": [ { "name": "...", "find": "84 C0 74 ?? 48 8B 5C 24", "offset": 2,
--                    "expect": "74", "replace": "EB" } ] }
--
-- A mod's patches stay off until its id is listed in DCTMods/code_patches.txt.
-- All patches of one file belong together: if one fails, the others are undone.
local util = require("dctmk.util")

local patches = {
  groups = {},       -- { mod, file, items = { {id,name,find,offset,expect,replace} }, state, error }
  mods_dir = nil,
  native_dir = nil,
  run = nil,
}

local APPROVAL_FILE = "code_patches.txt"

-- Native helper -----------------------------------------------------------------

local function native()
  if patches.run then return patches.run end
  local dll = util.join(patches.native_dir, "dctmk_native.dll")
  if not util.exists(dll) then error("dctmk_native.dll is missing", 0) end
  if not package or type(package.loadlib) ~= "function" then
    error("this UE4SS build has no package.loadlib", 0)
  end
  local fn, e, where = package.loadlib((dll:gsub("/", "\\")), "dctmk_run")
  if not fn then error("could not load dctmk_native.dll: " .. tostring(e) .. " (" .. tostring(where) .. ")", 0) end
  patches.run = fn
  return fn
end

-- dctmk_keys(true) is true while key presses wait in the DLL (dctmk_keys.cpp). nil and the reason
-- without it, e.g. with an older dctmk_native.dll.
function patches.keys_fn()
  if patches.keys then return patches.keys end
  if not patches.native_dir then return nil, "the native helper is not set up" end
  local ok, e = pcall(native)
  if not ok then return nil, e end
  local dll = util.join(patches.native_dir, "dctmk_native.dll")
  local fn, err = package.loadlib((dll:gsub("/", "\\")), "dctmk_keys")
  if not fn then return nil, tostring(err) end
  patches.keys = fn
  return fn
end

-- Sends command lines, returns { {id, ok, message}, ... } in the same order.
local function call(lines)
  local run = native()
  local req = util.join(patches.native_dir, "request.txt")
  local res = util.join(patches.native_dir, "result.txt")
  os.remove(res)
  local ok, e = util.write_file(req, table.concat(lines, "\n") .. "\n")
  if not ok then error("cannot write " .. req .. ": " .. tostring(e), 0) end
  run()
  local src = util.read_file(res)
  if not src then error("native helper returned no result", 0) end
  local out = {}
  for line in src:gmatch("[^\r\n]+") do
    local id, state, msg = line:match("^([^\t]*)\t([^\t]*)\t(.*)$")
    if id then out[#out + 1] = { id = id, ok = state == "ok", message = msg } end
  end
  if #out ~= #lines then error("native helper returned an incomplete result", 0) end
  return out
end

function patches.init(native_dir, mods_dir)
  patches.native_dir, patches.mods_dir = native_dir, mods_dir
  util.native = function(line)
    local r = call({ line })[1]
    return r.ok, r.message
  end
  -- After UE4SS restarts its Lua mods, patches of the old Lua state are still
  -- active in the DLL. result.txt shows that the helper was used before.
  if util.exists(util.join(native_dir, "result.txt")) then
    local r = call({ "revert_all" })[1]
    if not r.ok then util.err("code patches: %s", r.message) end
    -- Native hooks of DLL mods too: the mods set them again when they load.
    r = call({ "hook_remove_all" })[1]
    if not r.ok then util.err("native hooks: %s", r.message) end
  end
end

function patches.selftest()
  local ok, r = pcall(call, { "selftest" })
  if not ok then return false, tostring(r) end
  return r[1].ok, r[1].message
end

-- Loading -------------------------------------------------------------------------

local function clean_bytes(v, what, wildcards)
  if type(v) ~= "string" then error("'" .. what .. "' must be a string of hex bytes", 0) end
  local out = {}
  for b in v:gmatch("%S+") do
    if not (b:match("^%x%x$") or (wildcards and b == "??")) then
      error("'" .. what .. "': bad byte '" .. b .. "'", 0)
    end
    out[#out + 1] = b:upper()
  end
  if #out == 0 then error("'" .. what .. "' is empty", 0) end
  return table.concat(out, " ")
end

function patches.load_file(mod, path, json)
  local file = path:match("([^/]+)$")
  local data = json.decode(util.read_file(path) or error("cannot read file", 0))
  if type(data) ~= "table" or type(data.patches) ~= "table" or #data.patches == 0 then
    error("needs a non-empty 'patches' list", 0)
  end
  local group = { mod = mod, file = file, items = {}, state = "loaded" }
  for i, p in ipairs(data.patches) do
    if type(p) ~= "table" then error("patch #" .. i .. " must be an object", 0) end
    local offset = math.tointeger(p.offset or 0)
    if not offset or offset < 0 then error("patch #" .. i .. ": 'offset' must be a whole number >= 0", 0) end
    group.items[i] = {
      id = (mod .. "/" .. file .. "#" .. i):gsub("%c", "_"),
      name = tostring(p.name or ("patch " .. i)),
      find = clean_bytes(p.find, "find", true),
      offset = offset,
      expect = clean_bytes(p.expect, "expect"),
      replace = clean_bytes(p.replace, "replace"),
    }
  end
  patches.groups[#patches.groups + 1] = group
  return #group.items
end

-- Mod ids the player allowed to patch code.
local function approved()
  local set = {}
  local src = util.read_file(util.join(patches.mods_dir, APPROVAL_FILE)) or ""
  for line in src:gmatch("[^\r\n]+") do
    line = util.trim((line:gsub("#.*", "")))
    if line ~= "" then set[line] = true end
  end
  return set
end

patches.approved_ids = approved

-- Applying --------------------------------------------------------------------------

local function revert(group)
  local lines = {}
  for i = #group.items, 1, -1 do
    local it = group.items[i]
    if it.active then lines[#lines + 1] = "revert\t" .. it.id end
  end
  if #lines == 0 then return true end
  local all = true
  for _, r in ipairs(call(lines)) do
    if r.ok or r.message == "not active" then
      for _, it in ipairs(group.items) do if it.id == r.id then it.active = false end end
    else
      all = false
      util.err("code patch %s could not be undone: %s", r.id, r.message)
    end
  end
  return all
end

local function apply(group)
  for _, it in ipairs(group.items) do
    -- Counts as active from here on: if the helper gives no answer, the patch may still be in.
    it.active = true
    local called, r = pcall(call, { table.concat({ "apply", it.id, tostring(it.offset), it.find, it.expect, it.replace }, "\t") })
    r = called and r[1] or { ok = false, message = tostring(r) }
    if not r.ok then
      local undone, e
      for _ = 1, 3 do
        undone, e = pcall(revert, group)
        if undone then break end
      end
      if not undone then util.err("code patches of [%s] %s could not be undone: %s", group.mod, group.file, tostring(e)) end
      error(it.name .. ": " .. r.message, 0)
    end
    util.log("code patch [%s] %s: %s", group.mod, it.name, r.message)
  end
end

-- Brings every group to the state it should have. allow(mod_id) is the
-- multiplayer check (host_only mods only with authority).
function patches.sync(allow)
  if #patches.groups == 0 then return end
  local ok_ids = approved()
  for _, g in ipairs(patches.groups) do
    local want = ok_ids[g.mod] and allow(g.mod)
    if g.state == "active" and not want then
      local ok, done = pcall(revert, g)
      if ok and done then g.state = "loaded"; util.log("code patches of [%s] %s undone", g.mod, g.file)
      elseif not ok then util.err("[%s] %s: %s", g.mod, g.file, tostring(done)) end
    elseif want and g.state ~= "active" and g.state ~= "failed" then
      local ok, e = pcall(apply, g)
      g.state = ok and "active" or "failed"
      if not ok then g.error = tostring(e); util.err("code patches of [%s] %s not applied: %s", g.mod, g.file, g.error) end
    elseif not ok_ids[g.mod] and not g.told then
      g.told = true
      util.warn("[%s] wants to change game code (%s). It stays off until you add a line '%s' to DCTMods/%s",
        g.mod, g.file, g.mod, APPROVAL_FILE)
    end
  end
end

function patches.state_of(mod_id)
  local out = { approved = approved()[mod_id] == true, groups = {} }
  for _, g in ipairs(patches.groups) do
    if g.mod == mod_id then out.groups[#out.groups + 1] = { file = g.file, state = g.state, error = g.error } end
  end
  return out
end

-- Undoes everything and forgets the loaded files (hot reload).
function patches.clear()
  for _, g in ipairs(patches.groups) do
    -- Also for failed groups; revert() does nothing when no item is active.
    local ok, e = pcall(revert, g)
    if not ok then util.err("[%s] %s: %s", g.mod, g.file, tostring(e)) end
  end
  patches.groups = {}
end

function patches.status_lines()
  local out = {}
  local ok_ids = approved()
  for _, g in ipairs(patches.groups) do
    local state = g.state == "loaded" and (ok_ids[g.mod] and "off" or "not approved") or g.state
    out[#out + 1] = string.format("  %-24s %s: %d code patches %s%s", g.mod, g.file, #g.items, state,
      g.error and (" - " .. g.error) or "")
  end
  return out
end

return patches
