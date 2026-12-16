-- Data per save: a mod keeps its own values with the save they belong to.
--
-- The game does not tell which save is loaded. It reads a save into a DCTSaveGame object (Info.Slot, Name, Level,
-- Money) when it loads one, when it writes one and when the menu lists them. The ModKit looks at each such object
-- 30 and 330 ms after it appears (never longer: heavier work while the game saves froze it in GlasfaserSchrank):
--   - written while a game runs and its numbers are the live ones: the game was just saved to that slot;
--   - at game_ready: the newest object of the last 3 minutes whose numbers fit the world is the save just loaded.
-- A new game has no slot until its first save; its data is kept until then, like the game keeps the world.
-- The data of a mod is the file DCTMods/_saves/<mod id>/<slot>.json, written each time the game saves. Not in the mod's
-- own folder: a launcher replaces that folder on every update of the mod. Folders that start with "_" are no mods for
-- the ModKit nor for the launcher.
-- Idea and measurements from GlasfaserSchrank by shinobiofgloom (MIT).
local util = require("dctmk.util")
local ue = require("dctmk.ue")
local json = require("dctmk.json")
local events = require("dctmk.events")

local saves = {
  slot = nil,          -- slot of the save in play ("DCT_20261213202729_Testing"), nil for a new game
  name = nil,          -- its name as the game shows it
  seen = {},           -- recent save objects: { slot, name, level, money, t }
  data = {},           -- mod id -> table for the current save
  dirs = {},           -- mod id -> mod folder
  watching = false,
  world = nil,         -- full name of the game state the data belongs to
}

local function live()
  local gs = ue.find_current("DCTGameState")
  if not gs then return nil end
  local level, money
  pcall(function() level = gs.Progression.Level end)
  pcall(function() money = gs.CompanyMoney end)
  if type(level) ~= "number" or type(money) ~= "number" then return nil end
  return { level = level, money = money, gs = ue.full_name(gs) }
end

-- Money moves while the game runs: a save written 30 ms ago is nearly exact, a loaded one is some seconds old.
local function close(a, b, share, least)
  if type(a) ~= "number" or type(b) ~= "number" then return false end
  return math.abs(a - b) <= math.max(least, math.abs(b) * share)
end

local function str(v)
  local ok, s = pcall(function() return v:ToString() end)
  return ok and s or nil
end

-- "Backup_..." are the game's own backups, never the save in play.
local function valid_slot(s)
  return type(s) == "string" and s:match("^[%w_%-%.]+$") ~= nil and #s <= 120 and not s:find("^Backup_")
end

-- DCTMods/_saves/<mod id>: next to the mod folders
local function dir_of(id)
  local mods = saves.dirs[id]:match("^(.*)[/\\][^/\\]+[/\\]?$") or saves.dirs[id]
  return util.join(mods, "_saves", id)
end
local function file_of(id, slot) return util.join(dir_of(id), slot .. ".json") end

local function read(id, slot)
  local src = util.read_file(file_of(id, slot))
  if not src then return {} end
  local ok, doc = pcall(json.decode, src)
  if ok and type(doc) == "table" and type(doc.data) == "table" then return doc.data end
  util.warn("[%s] data of save %s can't be read, starting empty", id, slot)
  return {}
end

-- Writes every mod's data to the current slot. Only the host saves.
function saves.write_all(why)
  if not saves.slot or not ue.has_authority() then return 0 end
  local n = 0
  for id, t in pairs(saves.data) do
    if next(t) ~= nil or util.exists(file_of(id, saves.slot)) then
      -- one level at a time: the native helper makes no parent folders
      util.mkdir((dir_of(id):gsub("[/\\][^/\\]+$", "")))
      util.mkdir(dir_of(id))
      local doc = { slot = saves.slot, name = saves.name, written = os.date("%Y-%m-%d %H:%M:%S"), data = t }
      local ok, text = pcall(json.encode, doc, true)
      if not ok then
        util.err("[%s] data of save %s not written: %s", id, saves.slot, tostring(text))
      else
        local w, e = util.write_file(file_of(id, saves.slot), text)
        if w then n = n + 1 else util.err("[%s] can't write %s: %s", id, file_of(id, saves.slot), tostring(e)) end
      end
    end
  end
  if n > 0 then util.log("data of %d mod(s) written for save %s (%s)", n, saves.slot, why) end
  return n
end

local function set_slot(slot, name, why)
  if saves.slot == slot then saves.name = name or saves.name; return end
  util.log("save in play: %s -> %s (%s)", tostring(saves.slot), slot, why)
  saves.slot, saves.name = slot, name
end

-- One save object: a save of the running game, or one to remember for game_ready.
function saves.note(slot, name, level, money)
  if not valid_slot(slot) then return end
  local now = live()
  table.insert(saves.seen, { slot = slot, name = name, level = level, money = money, t = os.time() })
  while #saves.seen > 30 do table.remove(saves.seen, 1) end
  if now and saves.world == now.gs and level == now.level and close(money, now.money, 0.002, 1000) then
    -- A new game's first save, or the player saved under a new name: the data so far goes to that slot.
    set_slot(slot, name, "game saved")
    events.emit("game_saved", slot)
    saves.write_all("game saved")
  end
end

local function scan()
  for _, s in ipairs(ue.find_all_current("DCTSaveGame")) do
    if ue.valid(s) then
      local slot, name, level, money
      local ok = pcall(function()
        local info = s.Info
        slot, name, level, money = str(info.Slot), str(info.Name), info.Level, info.Money
      end)
      -- The game reuses object names: the key holds what the object says, so a new save is never taken for an old one.
      local key = ok and slot and string.format("%s|%s|%s|%s", ue.full_name(s), slot, tostring(level), tostring(money))
      if key and not saves.read_objects[key] then
        saves.read_count = (saves.read_count or 0) + 1
        if saves.read_count > 2000 then saves.read_objects, saves.read_count = {}, 0 end
        saves.read_objects[key] = true
        saves.note(slot, name, level, money)
      end
    end
  end
end
saves.read_objects = {}

function saves.start()
  if saves.watching then return end
  saves.watching = true
  local due = false
  ue.notify_on_new("/Script/AITycoon.DCTSaveGame", function()
    -- Keep nothing here: only plan the look.
    if due then return end
    due = true
    ue.delay(30, function()
      due = false
      util.try("save objects", scan)
      ue.delay(300, function() util.try("save objects", scan) end)
    end)
  end)
end

-- From kit at every game_ready: which save is this?
function saves.game_ready()
  if not saves.watching then return end
  local now = live()
  -- read_objects stays: a save object read before must not count again as a fresh save
  saves.data, saves.slot, saves.name = {}, nil, nil
  saves.world = now and now.gs or nil
  if now then
    for i = #saves.seen, 1, -1 do
      local s = saves.seen[i]
      if os.time() - s.t <= 180 and s.level == now.level and close(s.money, now.money, 0.02, 5000) then
        set_slot(s.slot, s.name, "loaded")
        break
      end
    end
  end
  if not saves.slot then util.log("save in play: none yet (a new game, or the save was not seen)") end
  events.emit("save_loaded", saves.slot, saves.name)
end

-- The table of mod `id` for the current save; nil without a game.
function saves.data_of(id, dir)
  saves.dirs[id] = dir
  saves.start()
  local now = live()
  if not saves.world or not now or now.gs ~= saves.world then return nil end
  local t = saves.data[id]
  if not t then
    t = saves.slot and read(id, saves.slot) or {}
    saves.data[id] = t
  end
  return t
end

return saves
