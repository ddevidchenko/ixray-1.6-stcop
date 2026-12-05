local script = assert(arg[1], "xr_logic script path is required")
local variant = assert(arg[2], "asset variant is required")
local coc = variant == "gamedata_coc"
local epoch = 4294967296
local frame, simulation, game_seconds
local clock_reads = 0

local function expect(actual, expected, message)
	assert(actual == expected, variant .. ": " .. message .. " (expected " ..
		tostring(expected) .. ", got " .. tostring(actual) .. ")")
end

local function game_time(seconds)
	return {seconds = seconds, diffSec = function(self, other) return self.seconds - other.seconds end}
end

local function noop() end
local function write(packet, kind, value)
	table.insert(packet.values, {kind, value})
end
local function read(packet, kind)
	packet.read = packet.read + 1
	local field = assert(packet.values[packet.read], "missing " .. kind .. " field")
	expect(field[1], kind, "save field order")
	return field[2]
end

local env = setmetatable({
	PROF_EVENT_CLOSURE = function(_, work) return work() end,
	time_global = function() return frame end,
	db = {storage = {}, actor = {}},
	modules = {stype_item = 1, stype_stalker = 2},
	schemes = {ph_door = "door_adapter", ph_idle = "door_adapter"},
	schemes_by_stype = {[1] = {ph_door = true, ph_idle = true}},
	door_adapter = {set_scheme = noop},
	game = {get_game_time = function() return game_time(game_seconds) end},
	utils = {
		get_scheme_by_section = function(section) return string.match(section, "^[^@]+") end,
		w_CTime = function(packet, stamp) write(packet, "CTime", stamp.seconds) end,
		r_CTime = function(packet) return game_time(read(packet, "CTime")) end,
	},
	alun_utils = {
		w_stpk = function(packet, kind, value)
			if kind == "CTime" then value = value.seconds end
			write(packet, kind, value)
		end,
	},
	set_save_marker = noop,
}, {__index = _G})
env._G = env
setfenv(assert(loadfile(script)), env)()
env.cfg_get_overrides = noop
env.reset_generic_schemes_on_scheme_switch = noop
env.issue_event = noop
env.pstor_load_all = noop
env.pstor_save_all = noop
env.pick_section_from_condlist = function(_, _, section) return section end

local door = {}
function door:id() return 7 end
function door:name() return "checkpoint door" end
function door:worker_door_time()
	clock_reads = clock_reads + 1
	return simulation
end

local ini = {section_exist = function() return true end}
local function fresh()
	env.db.storage[door:id()] = {stype = 1}
	return env.db.storage[door:id()]
end
local function activate(section, loading)
	env.activate_by_section(door, ini, section, "", loading)
end
local function due(delay, target, condition)
	return not not env.try_switch_to_another_section(door, {
		logic = {{name = condition or "on_timer", v1 = delay, condlist = target}},
		ini = ini,
	}, env.db.actor)
end

local function packet(values)
	return {
		values = values or {}, read = 0,
		w_stringZ = function(self, value) write(self, "stringZ", value) end,
		w_s32 = function(self, value) write(self, "s32", value) end,
		r_stringZ = function(self) return read(self, "stringZ") end,
		r_s32 = function(self) return read(self, "s32") end,
	}
end

local function save(offset)
	local data = packet()
	env.save_obj(door, data)
	local index = coc and 5 or 6
	expect(#data.values, index + 1, "packet field count")
	expect(data.values[index][1], "s32", "timer is saved as a signed relative offset")
	expect(data.values[index][2], offset, "saved timer offset")
	expect(data.values[index + 1][1], "CTime", "game time follows the timer offset")
	return data
end

local function load(data)
	local state = fresh()
	env.load_obj(door, packet(data.values))
	return state
end

frame, simulation, game_seconds = 5000, epoch + 60, 300
local state = fresh()
-- CoC passes loading=true for initial bind, even without saved data.
activate("ph_door@closed", coc)
expect(state.activation_time, simulation, "fresh door section activation uses simulation time")
expect(state.activation_game_time.seconds, game_seconds, "activation also records game time")

frame = 20000
expect(due(100, "ph_door@open"), false, "paused wall time does not expire a door timer")
simulation = simulation + 80
expect(due(100, "ph_door@open"), false, "timer has not expired on the preceding worker tick")
simulation = simulation + 20
expect(due(100, "ph_door@open"), true, "door transitions on the exact simulation deadline")
expect(state.active_section, "ph_door@open", "timer uses the standard section switch")
expect(state.activation_time, simulation, "a transition restamps the next section")
simulation = simulation + 40
expect(due(100, "ph_door@closed"), false, "catch-up ticks age the new section in the same frame")

local saved = save(-40)
frame, simulation = 100000, epoch
state = load(saved)
expect(state.activation_time, epoch - 40, "load rebases elapsed age before section initialization")
expect(state.activation_game_time.seconds, 300, "load keeps the saved game-time stamp")
save(-40)
frame, simulation = 130000, epoch + 20
activate(state.loaded_active_section, true)
expect(state.activation_time, epoch - 40, "initialization keeps the load stamp")
expect(due(100, "ph_door@closed"), false, "restored door still waits for the remaining duration")
simulation = epoch + 60
expect(due(100, "ph_door@closed"), true, "restored door expires after the remaining simulation time")

frame, simulation = 1000, 0
state = load(saved)
expect(state.activation_time, 960, "worker save remains usable with an ordinary frame clock")
activate(state.loaded_active_section, true)
frame = 1059
expect(due(100, "ph_door@closed"), false, "ordinary door is not yet due")
frame = 1060
expect(due(100, "ph_door@closed"), true, "ordinary door uses frame time")
frame = 1080
local legacy = save(-20)

frame, simulation = 1000, epoch
state = load(legacy)
expect(state.activation_time, epoch - 20, "worker reads a legacy signed offset")
activate(state.loaded_active_section, true)
frame = frame + 100
expect(due(100, "ph_door@open"), false, "legacy age on a worker ignores the frame clock")
simulation = simulation + 80
expect(due(100, "ph_door@open"), true, "legacy save expires at the rebased worker deadline")

simulation, frame, game_seconds = epoch + 100, 2030, 800
state = fresh()
activate("ph_door@closed", false)
frame = frame + 5000
expect(due(1, "ph_door@open", "on_game_timer"), false, "a paused door game timer ignores wall time")
simulation, game_seconds = simulation + 80, 800.8
expect(due(1, "ph_door@open", "on_game_timer"), false, "door waits through the previous scaled game tick")
local game_saved = save(-80)
simulation = epoch
state = load(game_saved)
activate(state.loaded_active_section, true)
expect(state.activation_game_time.seconds, 800, "the game timer retains its absolute start on reload")
expect(due(1, "ph_door@open", "on_game_timer"), false, "a reload preserves the remaining game-time delay")
simulation, game_seconds = simulation + 20, 801
expect(due(1, "ph_door@open", "on_game_timer"), true, "door uses the scaled game-time deadline")
expect(state.activation_game_time.seconds, game_seconds, "the next section stamps the current game time")
expect(state.activation_time, simulation, "a game-time transition also stamps the worker clock")

local reads = clock_reads
activate("ph_idle@rest", false)
expect(state.activation_time, frame, "a non-door section uses frame time on the same worker object")
simulation = simulation + 120
expect(due(100, "ph_idle@awake"), false, "a non-door timer ignores simulation time")
frame = frame + 100
expect(due(100, "ph_idle@awake"), true, "non-door timer uses its frame deadline")
expect(clock_reads, reads, "non-door sections do not read the door clock")


state = fresh()
simulation = epoch
activate("ph_door@closed", false)
simulation = epoch + 2147483660
save(-2147483648)
