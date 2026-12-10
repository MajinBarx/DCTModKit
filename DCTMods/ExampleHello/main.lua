-- Example Lua mod. `DCT` is the ModKit API (see DCTMods/README.md).
local cfg = DCT.config({ greeting = "Hello, datacenter!", report_every_seconds = 0 })

local racks_built = 0

DCT.on("mods_loaded", function()
  DCT.log("%s (ModKit %s)", cfg.greeting, DCT.version)
end)

DCT.on("game_ready", function(game_state)
  DCT.log("game ready: %s, host/solo: %s", DCT.value(game_state:GetFullName()), tostring(DCT.has_authority()))
end)

-- Called for every server rack placed from now on.
DCT.on_spawn("DCTServerRack", function(rack)
  racks_built = racks_built + 1
end)

-- Ctrl+F6: how many racks are in the world right now?
DCT.key("F6", { "CONTROL" }, function()
  DCT.log("server racks in world: %d (spawned this session: %d)", #DCT.find_all("DCTServerRack"), racks_built)
end)

if cfg.report_every_seconds > 0 then
  DCT.every(cfg.report_every_seconds * 1000, function()
    DCT.log("racks: %d", #DCT.find_all("DCTServerRack"))
  end)
end
