-- Find a value (Ctrl+F6): searches the tweakable values of the running game, the same as the Ctrl+F8 dump,
-- and copies one as a line for tweaks/*.json.
local util = require("dctmk.util")
local json = require("dctmk.json")
local inspector = require("dctmk.inspector")

local values = {}

values.LIMIT = 50                                         -- rows shown at most

-- Properties that hold references: their value is a name, not something a tweak can set.
local NOT_TWEAKABLE = {
  ObjectProperty = true, ClassProperty = true, SoftObjectProperty = true, SoftClassProperty = true,
  WeakObjectProperty = true, InterfaceProperty = true, DelegateProperty = true, MulticastDelegateProperty = true,
}

local function is_array(t)
  local mt = getmetatable(t)
  return mt and mt.__jsontype == "array"
end

local function flatten(rows, target, path, v)
  if type(v) == "table" then
    if is_array(v) then
      for i, x in ipairs(v) do flatten(rows, target, path .. "[" .. i .. "]", x) end
    else
      local keys = {}
      for k in pairs(v) do keys[#keys + 1] = k end
      table.sort(keys)
      for _, k in ipairs(keys) do flatten(rows, target, path .. "." .. k, v[k]) end
    end
  elseif type(v) == "number" or type(v) == "boolean" or (type(v) == "string" and v:sub(1, 1) ~= "<") then
    rows[#rows + 1] = { target = target, path = path, value = v, key = (path .. " " .. target):lower() }
  end
end

-- Rows of one object, from inspector.describe: { path -> { type, value } }.
function values.rows_of(target, described, rows)
  rows = rows or {}
  local names = {}
  for n, d in pairs(described) do if not NOT_TWEAKABLE[d.type] then names[#names + 1] = n end end
  table.sort(names)
  for _, n in ipairs(names) do flatten(rows, target, n, described[n].value) end
  return rows
end

-- Every tweakable value of the running game, with the values it has now (tweaks of mods included).
function values.collect()
  local rows = {}
  inspector.each_target(function(kind, target, obj)
    if kind ~= "missing" then values.rows_of(target, inspector.describe(obj), rows) end
  end)
  return rows
end

-- Rows that contain every word of the query, the best first: words in the property name before words only
-- in the target. Returns the rows (at most limit) and how many matched.
function values.search(rows, query, limit)
  local words = {}
  for w in tostring(query or ""):lower():gmatch("%S+") do words[#words + 1] = w end
  if #words == 0 then return {}, 0 end
  local found = {}
  for _, r in ipairs(rows) do
    local all, in_path, path = true, 0, r.path:lower()
    for _, w in ipairs(words) do
      if not r.key:find(w, 1, true) then all = false; break end
      if path:find(w, 1, true) then in_path = in_path + 1 end
    end
    if all then found[#found + 1] = { row = r, score = in_path } end
  end
  table.sort(found, function(a, b)
    if a.score ~= b.score then return a.score > b.score end
    if a.row.target ~= b.row.target then return a.row.target < b.row.target end
    return a.row.path < b.row.path
  end)
  local out = {}
  for i = 1, math.min(#found, limit or values.LIMIT) do out[i] = found[i].row end
  return out, #found
end

function values.show(v)
  if type(v) == "number" then
    if v == math.floor(v) and math.abs(v) < 1e15 then return string.format("%d", v) end
    return (string.format("%.6g", v))
  end
  return tostring(v)
end

-- One line for tweaks/*.json that sets the value it has now.
function values.tweak(row)
  return string.format('{ "target": %s, "set": { %s: %s } }', json.encode(row.target), json.encode(row.path),
    json.encode(row.value))
end

-- Short name of a target for the second line of a row.
local function short(target)
  local kind, rest = target:match("^(%a+):(.+)$")
  if kind == "asset" then return "asset " .. (rest:match("([^/%.]+)$") or rest) end
  return target:gsub(":", " ", 1)
end

-- The menu. UI: a DCT.ui of the ModKit; copy(text) puts text on the clipboard and returns ok, where.
function values.menu(UI, copy)
  local rows, query, note = nil, "", nil
  local menu
  menu = UI.menu({
    title = "Find a value",
    subtitle = "Click a value to copy it as a line for tweaks/*.json",
    width = 760, height = 620,
    build = function(m)
      m:input("Search, e.g. freight seconds or DA_Build_Ups cost", function(text)
        query, note = text, nil
        menu:refresh()
      end, query)
      if note then m:text(note) end
      local found, total = values.search(rows or {}, query)
      if query:match("%S") == nil then
        m:text(string.format("%d values of the running game. Type words from the name of a value or of its target.",
          #(rows or {})))
      elseif total == 0 then
        m:text("No value matches.")
      else
        if total > #found then m:text(string.format("%d values match, the first %d are shown. Add a word.", total, #found)) end
        for _, r in ipairs(found) do
          m:item(r.path, short(r.target), values.show(r.value), function()
            local line = values.tweak(r)
            local ok, where = copy(line)
            note = ok and ("Copied: " .. line) or ("Not copied (" .. tostring(where) .. "): " .. line)
            menu:refresh()
          end)
        end
      end
      m:button("Close", "Secondary", function() menu:close() end)
    end,
  })

  local self = {}
  function self.toggle()
    if menu:is_open() then menu:close(); return end
    local t = os.clock()
    rows = values.collect()                               -- the values of now, after the tweaks of mods
    util.log("find a value: %d values read in %.2f s", #rows, os.clock() - t)
    note = nil
    if not menu:open() then util.log("find a value: close the menu of the game first") end
  end
  return self
end

return values
