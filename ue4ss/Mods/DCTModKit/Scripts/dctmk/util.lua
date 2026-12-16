-- Logging, file system and small helpers for DCT ModKit.
local util = {}

local PREFIX = "[DCTModKit] "

-- UE4SS provides a global print that writes to UE4SS.log and the console.
function util.log(fmt, ...)
  local msg = select("#", ...) > 0 and string.format(fmt, ...) or tostring(fmt)
  print(PREFIX .. msg .. "\n")
end

function util.warn(fmt, ...)
  util.log("WARN: " .. fmt, ...)
end

function util.err(fmt, ...)
  util.log("ERROR: " .. fmt, ...)
end

-- Paths -----------------------------------------------------------------------

function util.norm(p)
  return (p:gsub("\\", "/"):gsub("/+", "/"))
end

function util.join(...)
  return util.norm(table.concat({ ... }, "/"))
end

function util.dirname(p)
  p = util.norm(p)
  return p:match("^(.*)/[^/]*$") or "."
end

-- Resolves "a/b/../c" style segments.
function util.resolve(p)
  p = util.norm(p)
  local drive, rest = p:match("^(%a:)(.*)$")
  rest = rest or p
  local out = {}
  for seg in rest:gmatch("[^/]+") do
    if seg == ".." then
      if #out > 0 then out[#out] = nil end
    elseif seg ~= "." then
      out[#out + 1] = seg
    end
  end
  return (drive or "") .. "/" .. table.concat(out, "/")
end

function util.read_file(path)
  local f = io.open(path, "rb")
  if not f then return nil end
  local s = f:read("a")
  f:close()
  return s
end

function util.write_file(path, content)
  local f, e = io.open(path, "wb")
  if not f then return false, e end
  local ok, we = f:write(content)   -- a full disk: nil and why
  local cok, ce = f:close()
  if not ok then return false, we end
  if not cok then return false, ce end
  return true
end

function util.exists(path)
  local f = io.open(path, "rb")
  if f then f:close(); return true end
  return false
end

-- Set by patches.init: sends one command to dctmk_native.dll, returns ok, message.
util.native = nil
local native_warned = false

local function try_native(line)
  if not util.native then return nil end
  local called, ok, msg = pcall(util.native, line)
  if called and ok then return msg end
  if not native_warned then
    native_warned = true
    util.warn("native helper can't read folders (%s), using cmd.exe instead", tostring(called and msg or ok))
  end
  return nil
end

function util.mkdir(path)
  if try_native("mkdir\t" .. path) then return end
  -- Quiet if it already exists.
  os.execute('mkdir "' .. path:gsub("/", "\\") .. '" >nul 2>nul')
end

-- cmd.exe prints this after the names. ":" can't be part of a name. Without it, cmd.exe
-- did not run or was stopped, and an empty list does not mean an empty folder.
local END = ":end:"

local function list_with_cmd(path, kind)
  local flag = kind == "dir" and "/ad" or "/a-d"
  local ok, p = pcall(io.popen, 'dir /b ' .. flag .. ' "' .. path:gsub("/", "\\") .. '" 2>nul & echo ' .. END)
  if not ok or not p then return nil end
  local out, complete = {}, false
  pcall(function()
    for line in p:lines() do
      line = line:gsub("%s+$", "")
      if line == END then complete = true elseif line ~= "" then out[#out + 1] = line end
    end
  end)
  pcall(p.close, p)
  return complete and out or nil
end

-- Lists entries of a directory. kind = "dir" | "file". A missing directory is empty.
-- Second result: false if the directory could not be read at all.
function util.list_dir(path, kind)
  local out
  local names = try_native("list\t" .. kind .. "\t" .. path)
  if names then
    out = {}
    for name in names:gmatch("[^/]+") do
      if name:sub(1, 1) ~= "?" then out[#out + 1] = name
      else util.warn("'%s' in %s is skipped: use only English letters and digits in its name", name:sub(2), path) end
    end
  else
    for try = 1, 3 do
      out = list_with_cmd(path, kind)
      if out then break end
      util.warn("could not read %s (try %d of 3)", path, try)
      local t = os.clock()
      while try < 3 and os.clock() - t < 0.3 do end
    end
    if not out then
      util.err("could not read %s: cmd.exe did not answer", path)
      return {}, false
    end
  end
  table.sort(out, function(a, b) return a:lower() < b:lower() end)
  return out, true
end

-- Misc ------------------------------------------------------------------------

function util.trim(s) return (s:gsub("^%s+", ""):gsub("%s+$", "")) end

function util.shallow_copy(t)
  local c = {}
  for k, v in pairs(t) do c[k] = v end
  return c
end

-- Calls fn with pcall and logs failures with context. Returns ok, result.
function util.try(context, fn, ...)
  local ok, res = pcall(fn, ...)
  if not ok then util.err("%s: %s", context, tostring(res)) end
  return ok, res
end

-- Compares "1.2.3" style versions. Returns -1, 0, 1.
function util.compare_versions(a, b)
  local function parts(v)
    local t = {}
    for n in tostring(v):gmatch("%d+") do t[#t + 1] = tonumber(n) end
    return t
  end
  local pa, pb = parts(a), parts(b)
  for i = 1, math.max(#pa, #pb) do
    local x, y = pa[i] or 0, pb[i] or 0
    if x < y then return -1 elseif x > y then return 1 end
  end
  return 0
end

return util
