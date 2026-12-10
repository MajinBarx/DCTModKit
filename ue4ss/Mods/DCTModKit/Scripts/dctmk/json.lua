-- Minimal JSON decoder/encoder for DCT ModKit (no external dependencies).
local json = {}

local function decode_error(str, pos, msg)
  local line, col = 1, 1
  for i = 1, pos - 1 do
    if str:sub(i, i) == "\n" then line = line + 1; col = 1 else col = col + 1 end
  end
  error(string.format("JSON error at line %d, col %d: %s", line, col, msg), 0)
end

local function skip_ws(str, pos)
  while true do
    local c = str:sub(pos, pos)
    if c == " " or c == "\t" or c == "\n" or c == "\r" then
      pos = pos + 1
    elseif c == "/" and str:sub(pos + 1, pos + 1) == "/" then
      -- allow // comments (handy for hand-written mod files)
      local e = str:find("\n", pos, true)
      pos = e and e + 1 or #str + 1
    else
      return pos
    end
  end
end

local escapes = { ['"'] = '"', ["\\"] = "\\", ["/"] = "/", b = "\b", f = "\f", n = "\n", r = "\r", t = "\t" }

local function utf8_char(cp)
  if cp < 0x80 then return string.char(cp)
  elseif cp < 0x800 then return string.char(0xC0 | (cp >> 6), 0x80 | (cp & 0x3F))
  elseif cp < 0x10000 then return string.char(0xE0 | (cp >> 12), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F))
  else return string.char(0xF0 | (cp >> 18), 0x80 | ((cp >> 12) & 0x3F), 0x80 | ((cp >> 6) & 0x3F), 0x80 | (cp & 0x3F)) end
end

local parse_value

local function parse_string(str, pos)
  local buf, i = {}, pos + 1
  while true do
    local c = str:sub(i, i)
    if c == "" then decode_error(str, i, "unterminated string") end
    if c == '"' then return table.concat(buf), i + 1 end
    if c == "\\" then
      local n = str:sub(i + 1, i + 1)
      if n == "u" then
        local hex = str:sub(i + 2, i + 5)
        local cp = tonumber(hex, 16) or decode_error(str, i, "bad \\u escape")
        if cp >= 0xD800 and cp <= 0xDBFF and str:sub(i + 6, i + 7) == "\\u" then
          local lo = tonumber(str:sub(i + 8, i + 11), 16)
          if lo and lo >= 0xDC00 and lo <= 0xDFFF then
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00)
            i = i + 6
          end
        end
        buf[#buf + 1] = utf8_char(cp)
        i = i + 6
      else
        local e = escapes[n] or decode_error(str, i, "bad escape \\" .. n)
        buf[#buf + 1] = e
        i = i + 2
      end
    else
      buf[#buf + 1] = c
      i = i + 1
    end
  end
end

local function parse_number(str, pos)
  local s, e = str:find("^-?%d+%.?%d*[eE]?[-+]?%d*", pos)
  if not s then decode_error(str, pos, "bad number") end
  local n = tonumber(str:sub(s, e)) or decode_error(str, pos, "bad number")
  return n, e + 1
end

local function parse_array(str, pos)
  local arr, n = {}, 0
  pos = skip_ws(str, pos + 1)
  if str:sub(pos, pos) == "]" then return setmetatable(arr, json.array_mt), pos + 1 end
  while true do
    local v
    v, pos = parse_value(str, pos)
    n = n + 1; arr[n] = v
    pos = skip_ws(str, pos)
    local c = str:sub(pos, pos)
    if c == "]" then return setmetatable(arr, json.array_mt), pos + 1 end
    if c ~= "," then decode_error(str, pos, "expected ',' or ']'") end
    pos = skip_ws(str, pos + 1)
    if str:sub(pos, pos) == "]" then return setmetatable(arr, json.array_mt), pos + 1 end -- trailing comma
  end
end

local function parse_object(str, pos)
  local obj = {}
  pos = skip_ws(str, pos + 1)
  if str:sub(pos, pos) == "}" then return obj, pos + 1 end
  while true do
    if str:sub(pos, pos) ~= '"' then decode_error(str, pos, "expected string key") end
    local k
    k, pos = parse_string(str, pos)
    pos = skip_ws(str, pos)
    if str:sub(pos, pos) ~= ":" then decode_error(str, pos, "expected ':'") end
    pos = skip_ws(str, pos + 1)
    obj[k], pos = parse_value(str, pos)
    pos = skip_ws(str, pos)
    local c = str:sub(pos, pos)
    if c == "}" then return obj, pos + 1 end
    if c ~= "," then decode_error(str, pos, "expected ',' or '}'") end
    pos = skip_ws(str, pos + 1)
    if str:sub(pos, pos) == "}" then return obj, pos + 1 end -- trailing comma
  end
end

json.null = setmetatable({}, { __tostring = function() return "null" end })
json.array_mt = { __jsontype = "array" }

-- An empty Lua table could be a list or an object; the encoder writes "{}"
-- unless the table is marked as a list. Mark lists with json.array(t)
-- (decoded JSON arrays are marked already). Returns t.
function json.array(t)
  return setmetatable(t or {}, json.array_mt)
end

parse_value = function(str, pos)
  pos = skip_ws(str, pos)
  local c = str:sub(pos, pos)
  if c == "{" then return parse_object(str, pos)
  elseif c == "[" then return parse_array(str, pos)
  elseif c == '"' then return parse_string(str, pos)
  elseif c == "-" or c:match("%d") then return parse_number(str, pos)
  elseif str:sub(pos, pos + 3) == "true" then return true, pos + 4
  elseif str:sub(pos, pos + 4) == "false" then return false, pos + 5
  elseif str:sub(pos, pos + 3) == "null" then return json.null, pos + 4
  end
  decode_error(str, pos, "unexpected '" .. c .. "'")
end

function json.decode(str)
  if str:sub(1, 3) == "\239\187\191" then str = str:sub(4) end -- strip UTF-8 BOM
  local v, pos = parse_value(str, 1)
  pos = skip_ws(str, pos)
  if pos <= #str then decode_error(str, pos, "trailing data") end
  return v
end

local function is_array(t)
  local mt = getmetatable(t)
  if mt and mt.__jsontype == "array" then return true end
  local n = 0
  for k in pairs(t) do
    if type(k) ~= "number" then return false end
    n = n + 1
  end
  return n > 0 and n == #t
end

local function encode_string(s)
  return '"' .. s:gsub('[%c"\\]', function(c)
    local m = { ['"'] = '\\"', ["\\"] = "\\\\", ["\n"] = "\\n", ["\r"] = "\\r", ["\t"] = "\\t" }
    return m[c] or string.format("\\u%04x", c:byte())
  end) .. '"'
end

local function encode(v, indent, depth)
  local t = type(v)
  if v == nil or v == json.null then return "null"
  elseif t == "boolean" then return tostring(v)
  elseif t == "number" then
    if v ~= v or v == math.huge or v == -math.huge then return "null" end
    if math.type(v) == "integer" then return tostring(v) end
    return string.format("%.14g", v)
  elseif t == "string" then return encode_string(v)
  elseif t == "table" then
    local nl = indent and "\n" .. string.rep(indent, depth + 1) or ""
    local close = indent and "\n" .. string.rep(indent, depth) or ""
    local sep = indent and ": " or ":"
    local parts = {}
    if is_array(v) then
      for i = 1, #v do parts[i] = encode(v[i], indent, depth + 1) end
      if #parts == 0 then return "[]" end
      return "[" .. nl .. table.concat(parts, "," .. nl) .. close .. "]"
    end
    local keys = {}
    for k in pairs(v) do keys[#keys + 1] = tostring(k) end
    table.sort(keys)
    for _, k in ipairs(keys) do
      local val = v[k]
      if val == nil then val = v[tonumber(k)] end
      parts[#parts + 1] = encode_string(k) .. sep .. encode(val, indent, depth + 1)
    end
    if #parts == 0 then return "{}" end
    return "{" .. nl .. table.concat(parts, "," .. nl) .. close .. "}"
  end
  return encode_string(tostring(v))
end

function json.encode(v, pretty)
  return encode(v, pretty and "  " or nil, 0)
end

return json
