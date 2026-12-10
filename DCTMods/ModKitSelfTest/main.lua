-- Self test for DCT.hook and all:-tweaks. Ctrl+F5 prints the report.
local EXPECTED_PRIORITY = 2.5

local report = {
  engine_hook = { pre = 0, post = 0, self_ok = false },
  rack_hooks = { registered = 0, failed = 0, calls = {} },
  functions_listed = 0,
  existing = { checked = 0, ok = 0, values = {} },
  spawned = { checked = 0, ok = 0, values = {} },
}

-- 1) Engine function, fires when a save is loaded (player restarts).
DCT.hook("/Script/Engine.PlayerController:ClientRestart",
  function(self)
    report.engine_hook.pre = report.engine_hook.pre + 1
    local pc = self:get()
    report.engine_hook.self_ok = pc ~= nil and pc:IsValid()
  end,
  function(self)
    report.engine_hook.post = report.engine_hook.post + 1
  end)

-- 2) List the reflected functions of a few game classes and hook every
--    function of DCTServerRack to count which ones the game calls.
local function list_functions(class_name)
  local cls = StaticFindObject("/Script/AITycoon." .. class_name)
  local out = DCT.json.array()
  if not cls or not cls:IsValid() then return out end
  cls:ForEachFunction(function(fn)
    out[#out + 1] = (fn:GetFullName():gsub("^Function ", ""))
  end)
  table.sort(out)
  return out
end

local hooked = false
local function hook_rack_functions()
  if hooked then return end
  hooked = true
  local listing = {}
  for _, cls in ipairs({ "DCTServerRack", "DCTGameState", "DCTPlayerController", "DCTFinanceComponent",
                         "DCTSupplyComponent", "DCTStaffComponent", "DCTLoanComponent", "DCTMarketComponent" }) do
    listing[cls] = list_functions(cls)
    report.functions_listed = report.functions_listed + #listing[cls]
  end
  local out_dir = DCT.mod.dir .. "/../_dump"
  local f = io.open(out_dir .. "/functions.json", "wb")
  if f then f:write(DCT.json.encode(listing, true)); f:close() end

  for _, path in ipairs(listing["DCTServerRack"]) do
    local ok = pcall(DCT.hook, path, function()
      report.rack_hooks.calls[path] = (report.rack_hooks.calls[path] or 0) + 1
    end)
    if ok then report.rack_hooks.registered = report.rack_hooks.registered + 1
    else report.rack_hooks.failed = report.rack_hooks.failed + 1 end
  end
  DCT.log("listed %d functions, hooked %d DCTServerRack functions (%d failed)",
    report.functions_listed, report.rack_hooks.registered, report.rack_hooks.failed)
end

local function check_rack(rack, bucket)
  local ok, v = pcall(DCT.get, rack, "NetPriority")
  bucket.checked = bucket.checked + 1
  if ok and type(v) == "number" and math.abs(v - EXPECTED_PRIORITY) < 1e-4 then
    bucket.ok = bucket.ok + 1
  end
  if #bucket.values < 5 then bucket.values[#bucket.values + 1] = ok and tostring(v) or ("error: " .. tostring(v)) end
end

-- 3) all:-target on racks that already exist when the save is loaded.
DCT.on("game_ready", function()
  DCT.after(1000, function()
    hook_rack_functions()
    for _, rack in ipairs(DCT.find_all("DCTServerRack")) do check_rack(rack, report.existing) end
    DCT.log("existing racks: %d/%d have NetPriority %.1f", report.existing.ok, report.existing.checked, EXPECTED_PRIORITY)
  end)
end)

-- 4) all:-target on racks built afterwards (the tweak lands ~100 ms after spawn).
DCT.on_spawn("DCTServerRack", function(rack)
  DCT.after(1000, function()
    if rack:IsValid() then
      check_rack(rack, report.spawned)
      DCT.log("new rack %s: NetPriority = %s", DCT.value(rack:GetFName()), report.spawned.values[#report.spawned.values] or "?")
    end
  end)
end)

local function pass(b) return b and "PASS" or "FAIL" end

DCT.key("F5", { "CONTROL" }, function()
  local e = report.engine_hook
  local lines = { "==== ModKit self test ====" }
  lines[#lines + 1] = string.format("[%s] engine hook ClientRestart: pre %d, post %d, self:get() valid: %s",
    pass(e.pre > 0 and e.post > 0 and e.self_ok), e.pre, e.post, tostring(e.self_ok))
  local called, total_calls = {}, 0
  for p, n in pairs(report.rack_hooks.calls) do called[#called + 1] = string.format("    %6d  %s", n, p); total_calls = total_calls + n end
  table.sort(called)
  lines[#lines + 1] = string.format("[%s] game hooks: %d registered, %d failed, %d functions called (%d calls)",
    pass(report.rack_hooks.registered > 0 and #called > 0), report.rack_hooks.registered, report.rack_hooks.failed, #called, total_calls)
  for _, l in ipairs(called) do lines[#lines + 1] = l end
  local x, s = report.existing, report.spawned
  lines[#lines + 1] = string.format("[%s] all: existing racks %d/%d  values: %s",
    pass(x.checked > 0 and x.ok == x.checked), x.ok, x.checked, table.concat(x.values, ", "))
  lines[#lines + 1] = string.format("[%s] all: newly built racks %d/%d  values: %s",
    pass(s.checked > 0 and s.ok == s.checked), s.ok, s.checked, table.concat(s.values, ", "))
  lines[#lines + 1] = "functions listed: " .. report.functions_listed .. " (see DCTMods/_dump/functions.json)"
  DCT.log("\n" .. table.concat(lines, "\n"))
end)
