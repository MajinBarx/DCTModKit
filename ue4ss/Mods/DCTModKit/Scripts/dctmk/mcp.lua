-- The game side of the MCP server (dctmk_mcp.exe): lets an AI assistant such as Claude look into the running game,
-- run Lua there and start the tests of mods. A developer tool, off unless DCTMods/mcp.txt says "on".
--
-- The server writes DCTMods/_mcp/request.json (one request at a time), the ModKit answers with response.json.
-- Both are written to a .tmp file first and then renamed, so neither side reads half a file. Only programs on this
-- PC can reach the folder. Whoever can write there can run code in the game, as anyone who can install a mod.
local util = require("dctmk.util")
local ue = require("dctmk.ue")
local json = require("dctmk.json")

local mcp = { tests = {} }   -- tests: { mod, name, fn }

-- Is the switch on? DCTMods/mcp.txt, first word "on". Read once at game start.
function mcp.enabled(mods_dir)
  local s = util.read_file(util.join(mods_dir, "mcp.txt"))
  if not s then return false end
  s = util.trim(s:gsub("^\239\187\191", "")):lower()
  return s:match("^on%f[%W]") ~= nil or s == "on"
end

-- Values as text ---------------------------------------------------------------

local function utype(v) return ue.utype and ue.utype(v) or type(v) end

function mcp.describe(v, depth)
  depth = depth or 0
  local t = type(v)
  if t == "nil" or t == "boolean" or t == "number" then return tostring(v) end
  if t == "string" then return string.format("%q", v) end
  if t == "table" and type(rawget(v, "ToString")) == "function" then
    local ok, s = pcall(v.ToString, v)
    if ok and type(s) == "string" then return string.format("%q", s) end
  end
  if t == "table" then
    if depth >= 2 then return "{...}" end
    local parts, n = {}, 0
    for k, x in pairs(v) do
      n = n + 1
      if n > 30 then parts[#parts + 1] = "..."; break end
      parts[#parts + 1] = (type(k) == "string" and k or "[" .. tostring(k) .. "]") .. " = " .. mcp.describe(x, depth + 1)
    end
    return "{ " .. table.concat(parts, ", ") .. " }"
  end
  if t == "function" then return "function" end
  -- userdata from UE4SS. A method call on an empty object reference can crash the game (pcall does not help), so
  -- objects are checked first; strings, names, texts and arrays are no objects and have no IsValid.
  local ut = utype(v)
  if ut ~= "FString" and ut ~= "FName" and ut ~= "FText" and ut ~= "TArray" and ut ~= "TMap" and ut ~= "TSet"
     and ut ~= "userdata" and not ue.is_valid(v) then
    return "(empty)"
  end
  local ok, s = pcall(function() return v:ToString() end)
  if ok and type(s) == "string" then return string.format("%q", s) end
  ok, s = pcall(function() return v:GetFullName() end)
  if ok and type(s) == "string" then return s end
  ok, s = pcall(function() return v:GetArrayNum() end)
  if ok and type(s) == "number" then
    local parts = {}
    for i = 1, math.min(s, 20) do
      local okx, x = pcall(function() return v[i] end)
      parts[#parts + 1] = okx and mcp.describe(x, depth + 1) or "?"
    end
    if s > 20 then parts[#parts + 1] = "... (" .. s .. ")" end
    return "[" .. table.concat(parts, ", ") .. "]"
  end
  return tostring(v) .. " (" .. tostring(utype(v)) .. ")"
end

-- Time limit -----------------------------------------------------------------------

-- Runs fn(...) and stops it with an error after `seconds` (code that never ends would hang the game for good).
-- Counts Lua steps, so it stops loops in Lua, not one long call into the game.
function mcp.with_limit(seconds, fn, ...)
  local deadline = os.clock() + seconds
  local old = table.pack(debug.gethook())
  debug.sethook(function()
    if os.clock() > deadline then
      debug.sethook()
      error(string.format("stopped after %g s (time limit)", seconds), 2)
    end
  end, "", 10000)
  local res = table.pack(xpcall(fn, debug.traceback, ...))
  debug.sethook(table.unpack(old, 1, old.n))
  if not res[1] then error(res[2], 0) end
  return table.unpack(res, 2, res.n)
end

-- The time a request may take on the game thread: the server's wait minus a second, so the answer still arrives.
local function limit_of(args)
  local t = tonumber(args.timeout_seconds) or 10
  return math.max(0.5, math.min(t, 120) - 1)
end

-- Tools --------------------------------------------------------------------------

local tools = {}

function tools.status(_, ctx)
  local kit = ctx.kit
  local lines = { "DCT ModKit " .. ctx.version .. ", mods folder " .. tostring(kit.mods_dir) }
  local world = ue.world()
  lines[#lines + 1] = "world: " .. (world and ue.full_name(world) or "none (main menu or loading)")
  local ok, gs = pcall(ue.find_current, "DCTGameState")
  lines[#lines + 1] = "save loaded: " .. tostring(ok and gs ~= nil)
  lines[#lines + 1] = ""
  lines[#lines + 1] = kit.status_text()
  lines[#lines + 1] = string.format("tests registered: %d", #mcp.tests)
  return table.concat(lines, "\n")
end

function tools.lua(args, ctx)
  if type(args.code) ~= "string" or args.code == "" then error("'code' is missing", 0) end
  local out = {}
  local env = setmetatable({
    DCT = ctx.dct(),
    print = function(...)
      local p = {}
      for i = 1, select("#", ...) do p[i] = tostring((select(i, ...))) end
      out[#out + 1] = table.concat(p, "\t")
    end,
    show = function(v) out[#out + 1] = mcp.describe(v) end,
  }, { __index = _G })
  local chunk, e = load("return " .. args.code, "=mcp", "t", env)
  if not chunk then chunk, e = load(args.code, "=mcp", "t", env) end
  if not chunk then error("syntax: " .. tostring(e), 0) end
  local res = table.pack(pcall(mcp.with_limit, limit_of(args), chunk))
  local text = table.concat(out, "\n")
  if not res[1] then
    -- Only the part of the traceback inside the code that was sent.
    local msg = tostring(res[2]):gsub("\n%s*%[C%]: in function 'xpcall'.*$", "")
    error((text ~= "" and text .. "\n" or "") .. "error: " .. msg, 0)
  end
  local vals = {}
  for i = 2, res.n do vals[#vals + 1] = mcp.describe(res[i]) end
  if #vals > 0 then text = (text ~= "" and text .. "\n" or "") .. "=> " .. table.concat(vals, ", ") end
  return text ~= "" and text or "(no output)"
end

function tools.find(args)
  local class = args.class
  if type(class) ~= "string" or class == "" then error("'class' is missing", 0) end
  local limit = math.tointeger(args.limit) or 50
  local list = ue.find_all_current(class) or {}
  local lines = { string.format("%d objects of %s in the current world", #list, class) }
  for i = 1, math.min(#list, limit) do lines[#lines + 1] = ue.full_name(list[i]) end
  if #list > limit then lines[#lines + 1] = string.format("... %d more", #list - limit) end
  return table.concat(lines, "\n")
end

-- "first:DCTServerRack", "DCTServerRack#3" or a full path.
local function resolve(name)
  if type(name) ~= "string" or name == "" then error("'object' is missing", 0) end
  local class, idx = name:match("^first:(.+)$"), 1
  if not class then class, idx = name:match("^([%w_]+)#(%d+)$") end
  if class then
    local list = ue.find_all_current(class) or {}
    local o = list[tonumber(idx) or 1]
    if not o then error("no object " .. name, 0) end
    return o
  end
  local o = StaticFindObject(name)
  if not ue.is_valid(o) then error("no object " .. name, 0) end
  return o
end

function tools.inspect(args)
  local o = resolve(args.object)
  local filter = type(args.filter) == "string" and args.filter:lower() or nil
  local limit = math.tointeger(args.limit) or 200
  local lines = { ue.full_name(o) }
  local seen, n = {}, 0
  local ok, cls = pcall(function() return o:GetClass() end)
  while ok and cls and ue.is_valid(cls) and n < limit do
    local okp = pcall(function()
      cls:ForEachProperty(function(p)
        local name = p:GetFName():ToString()
        if not seen[name] and (not filter or name:lower():find(filter, 1, true)) and n < limit then
          seen[name] = true
          n = n + 1
          local okv, v = pcall(function() return o[name] end)
          lines[#lines + 1] = string.format("%s = %s", name, okv and mcp.describe(v) or "(cannot read)")
        end
      end)
    end)
    if not okp then break end
    local oks, super = pcall(function() return cls:GetSuperStruct() end)
    if not oks or not ue.is_valid(super) then break end
    cls = super
  end
  if n == 0 then lines[#lines + 1] = "(no properties" .. (filter and " matching '" .. args.filter .. "'" or "") .. ")" end
  return table.concat(lines, "\n")
end

function tools.tests(args)
  local want_mod = type(args.mod) == "string" and args.mod:lower() or nil
  local want = type(args.name) == "string" and args.name:lower() or nil
  local lines, passed, failed = {}, 0, 0
  for _, t in ipairs(mcp.tests) do
    if (not want_mod or t.mod:lower() == want_mod) and (not want or t.name:lower():find(want, 1, true)) then
      local notes = {}
      local fails = 0
      local check = {
        ok = function(cond, msg) if not cond then fails = fails + 1; notes[#notes + 1] = "not ok: " .. tostring(msg or "check failed") end return cond end,
        equal = function(a, b, msg)
          if a ~= b then fails = fails + 1; notes[#notes + 1] = string.format("%s: expected %s, got %s", tostring(msg or "equal"), mcp.describe(b), mcp.describe(a)) end
          return a == b
        end,
        note = function(msg) notes[#notes + 1] = tostring(msg) end,
      }
      local ok, e = pcall(mcp.with_limit, limit_of(args), t.fn, check)
      if not ok then fails = fails + 1; notes[#notes + 1] = "error: " .. tostring(e) end
      if fails == 0 then passed = passed + 1 else failed = failed + 1 end
      lines[#lines + 1] = string.format("%s  [%s] %s", fails == 0 and "PASS" or "FAIL", t.mod, t.name)
      for _, l in ipairs(notes) do lines[#lines + 1] = "      " .. l end
    end
  end
  table.insert(lines, 1, string.format("%d passed, %d failed", passed, failed))
  if passed + failed == 0 then lines[1] = "no tests match (mods register them with DCT.test)" end
  return table.concat(lines, "\n")
end

-- Registers a test of a mod. fn(check) uses check.ok(cond, msg), check.equal(got, want, msg), check.note(msg).
function mcp.add_test(mod, name, fn)
  if type(name) ~= "string" or type(fn) ~= "function" then error("DCT.test(name, fn)", 2) end
  for i, t in ipairs(mcp.tests) do
    if t.mod == mod and t.name == name then mcp.tests[i].fn = fn; return end
  end
  mcp.tests[#mcp.tests + 1] = { mod = mod, name = name, fn = fn }
end

-- The request loop ---------------------------------------------------------------

mcp.MAX_REQUEST = 1024 * 1024   -- bytes; code to run is short

-- Answers one request if there is one. Returns true when it answered.
function mcp.poll(dir, ctx)
  local req_path = util.join(dir, "request.json")
  local f = io.open(req_path, "rb")
  if not f then return false end
  local size = f:seek("end") or 0
  local raw
  f:seek("set")
  local head = f:read(200) or ""   -- the id comes first
  if size <= mcp.MAX_REQUEST then f:seek("set"); raw = f:read("a") end
  f:close()
  os.remove(req_path)
  local ok, req
  if raw then ok, req = pcall(json.decode, raw) else ok, req = false, "larger than " .. mcp.MAX_REQUEST .. " bytes" end
  local resp
  if not ok or type(req) ~= "table" then
    -- the server waits for its own id: take it from the text when it is there, else 0 ("for any request")
    local id = math.tointeger(tonumber((raw or head):match('"id"%s*:%s*(%d+)'))) or 0
    resp = { id = id, ok = false, text = "bad request: " .. tostring(req) }
  else
    local tool = tools[req.tool]
    if not tool then
      resp = { id = req.id, ok = false, text = "unknown tool " .. tostring(req.tool) }
    else
      local okt, text = pcall(tool, type(req.args) == "table" and req.args or {}, ctx)
      resp = { id = req.id, ok = okt, text = tostring(text) }
    end
  end
  local tmp = util.join(dir, "response.tmp")
  util.write_file(tmp, json.encode(resp))
  os.remove(util.join(dir, "response.json"))
  os.rename(tmp, util.join(dir, "response.json"))
  return true
end

function mcp.start(mods_dir, ctx)
  if mcp.started then return end
  mcp.started = true
  local dir = util.join(mods_dir, "_mcp")
  util.mkdir(dir)
  os.remove(util.join(dir, "request.json"))
  util.log("MCP bridge on (DCTMods/mcp.txt): AI assistants on this PC can look into the game and run code in it")
  ue.loop(100, function()
    util.try("MCP request", mcp.poll, dir, ctx)
  end)
end

return mcp
