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
  f:write(content)
  f:close()
  return true
end

function util.exists(path)
  local f = io.open(path, "rb")
  if f then f:close(); return true end
  return false
end

function util.mkdir(path)
  -- Windows only; quiet if it already exists.
  os.execute('mkdir "' .. path:gsub("/", "\\") .. '" >nul 2>nul')
end

-- Lists entries of a directory. kind = "dir" | "file".
function util.list_dir(path, kind)
  local flag = kind == "dir" and "/ad" or "/a-d"
  local ok, p = pcall(io.popen, 'dir /b ' .. flag .. ' "' .. path:gsub("/", "\\") .. '" 2>nul')
  local out = {}
  if not ok or not p then return out end
  for line in p:lines() do
    line = line:gsub("\r", "")
    if line ~= "" then out[#out + 1] = line end
  end
  p:close()
  table.sort(out, function(a, b) return a:lower() < b:lower() end)
  return out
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
