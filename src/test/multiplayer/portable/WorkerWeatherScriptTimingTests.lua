local script = assert(arg[1], "weather script path is required")
local variant = assert(arg[2], "asset variant is required")
local epoch = 4294967296

local function expect(actual, expected, message)
	assert(actual == expected, variant .. ": " .. message .. " (expected " ..
		tostring(expected) .. ", got " .. tostring(actual) .. ")")
end

local function fixture(worker)
	local clock = {simulation = worker and epoch or 0, frame = 100000, hour = 22, day = 5, game_seconds = 0, factor = 12}
	local env = setmetatable({
		db = {actor = {}},
		level = {
			get_worker_simulation_time = function() return clock.simulation end,
			get_time_hours = function() return clock.hour end,
			get_time_minutes = function() return 10 end,
			get_time_days = function() return clock.day end,
			get_time_factor = function() return clock.factor end,
			is_wfx_playing = function() return false end,
			name = function() return "checkpoint" end,
		},
		game = {get_game_time = function()
			return {diffSec = function(_, start) return clock.game_seconds - start end}
		end},
		time_global = function() return clock.frame end,
		math = setmetatable({random = function(min) return min end}, {__index = math}),
		printf = function() end,
	}, {__index = _G})
	env.class = function(name) env[name] = {} end
	setfenv(assert(loadfile(script)), env)()

	local turns, weather_changes, lightning = {}, {times = {}}, {}
	local manager = setmetatable({
		update_time = 0,
		update_level = "checkpoint",
		weather_change_day = clock.day,
		last_hour = clock.hour,
		state = {},
		inited_time = 0,
		levelWeather = "atmosfear",
		curr_weather = "cloudy",
		next_weather = "cloudy",
		distant_storm_on = true,
		thunders = {},
		change_period = function() end,
		select_weather = function(self, forced)
			self.update_level = env.level.name()
			self.weather_change_day = env.level.get_time_days()
			table.insert(weather_changes, forced)
			table.insert(weather_changes.times, clock.simulation)
		end,
		meteorites = function() table.insert(turns, clock.simulation) end,
		lightning = function() table.insert(lightning, clock.simulation) end,
	}, {__index = env.WeatherManager})
	return clock, manager, turns, weather_changes, lightning
end

local function check_coc_worker(catch_up)
	local clock, manager, turns, changes, lightning = fixture(true)
	local prior = 0
	for _, step in ipairs({0, 2980, 3000, 5980, 6000, 8980, 9000}) do
		if not catch_up then
			clock.frame = clock.frame + step - prior
		end
		prior = step
		clock.simulation = epoch + step
		clock.game_seconds = step < 9000 and math.min(step, 3000) / 1000 * 12 or 86400
		clock.factor = step < 3000 and 12 or 0
		clock.hour = step == 0 and 22 or 23
		manager:update()
		if step == 0 or step == 3000 then
			clock.frame = clock.frame + 50000
			manager:update()
		end
	end
	expect(table.concat(turns, ","), table.concat({epoch, epoch + 3000, epoch + 6000, epoch + 9000}, ","),
		"worker updates use a three-second simulation deadline across pauses and factor changes")
	expect(#changes, 1, "a game calendar jump within the same hour does not replay weather rules")
	expect(changes.times[1], epoch + 3000, "calendar hours still select weather at the next eligible update")
	expect(table.concat(lightning, ","), tostring(epoch + 6000),
		"storm lightning waits for elapsed simulation seconds even with the game clock frozen")
end

local function check_coc_storm_deadline()
	local clock, manager, _, _, lightning = fixture(true)
	local started = epoch + 640
	clock.simulation = started
	manager:update()
	clock.simulation = started + 4980
	manager:update()
	expect(#lightning, 0, "a partial simulation second cannot satisfy the five-second lightning delay")
	clock.simulation = started + 7980
	manager:update()
	expect(lightning[1], started + 7980, "late storm work runs once on the next eligible update")

	clock, manager, _, _, lightning = fixture(true)
	clock.simulation = started
	manager:update()
	clock.simulation = started + 5000
	manager:update()
	expect(lightning[1], started + 5000, "lightning can fire at the exact simulation deadline")
end

local function check_coc_thunder_lifetime()
	local clock, manager = fixture(true)
	local playback_count, stop_count = 0, 0
	local sound = {
		playing = function() return playback_count > stop_count end,
		play_at_pos = function() playback_count = playback_count + 1 end,
		stop = function() stop_count = stop_count + 1 end,
	}
	manager.distant_storm_on = false
	manager.thunders[1] = {start_time = clock.simulation, hit = false, sound = sound}
	manager:update()
	clock.simulation = epoch + 3980
	manager:update()
	expect(playback_count, 0, "thunder waits four simulation seconds after lightning")
	clock.simulation = epoch + 6980
	manager:update()
	expect(playback_count, 1, "thunder plays once at the next eligible update")
	clock.simulation = epoch + 26980
	manager:update()
	expect(manager.thunders[1].hit, true, "played thunder stays live until expiry")
	clock.simulation = epoch + 30000
	manager:update()
	expect(playback_count, 1, "played thunder does not trigger again")
	expect(stop_count, 1, "thunder playback stops on expiry")
	expect(manager.thunders[1], nil, "thunder expires at thirty simulation seconds")
end

local function check_coc_frame()
	local clock, manager, turns, _, lightning = fixture(false)
	clock.game_seconds = 12
	manager:update()
	clock.frame = clock.frame + 2999
	clock.game_seconds = 1200
	manager:update()
	expect(#turns, 1, "ordinary weather waits for its frame-time deadline")
	clock.frame = clock.frame + 1
	manager:update()
	expect(#turns, 2, "ordinary weather updates at the frame-time deadline")
	expect(#lightning, 1, "ordinary storms still use the normalized game-time delta")
end

local function check_soc_worker()
	local clock, manager, _, changes = fixture(true)
	manager.update_level = "old_map"
	manager:update()
	expect(changes[1], true, "the first worker poll handles the change of map")
	clock.day = 6
	clock.frame = clock.frame + 50000
	manager:update()
	clock.simulation = epoch + 9980
	manager:update()
	expect(#changes, 1, "paused and early polls cannot select a new day")
	clock.simulation = epoch + 10000
	manager:update()
	expect(changes[2], false, "the calendar change is processed on the exact ten-second deadline")
	clock.day = 7
	manager:update()
	expect(#changes, 2, "only one update can run per deadline")
	clock.simulation = epoch + 100000
	manager:update()
	clock.day = 8
	clock.simulation = epoch + 100020
	manager:update()
	expect(#changes, 3, "a late update starts a fresh interval")
end

local function check_soc_save_and_frame()
	local clock, manager, _, changes = fixture(false)
	local saved_deadline = clock.frame + 10000
	local packet = {
		r_stringZ = function() return "checkpoint" end,
		r_u32 = function() return saved_deadline end,
		w_stringZ = function(_, name) expect(name, "checkpoint", "saved map field") end,
		w_u32 = function(_, deadline) expect(deadline, saved_deadline, "saved legacy deadline field") end,
	}
	manager:load(packet)
	clock.day = 6
	manager:update()
	expect(#changes, 0, "ordinary saves retain the existing frame deadline")
	manager:save(packet)
	clock.simulation = epoch
	manager:update()
	expect(#changes, 1, "a worker can load a legacy save and sample weather immediately")
	manager:save(packet)
	manager:load(packet)
	clock.day = 7
	manager:update()
	expect(#changes, 2, "loading arms a fresh worker poll even if the previous deadline is pending")
	clock.simulation = 0
	clock.day = 8
	clock.frame = saved_deadline
	manager:update()
	expect(#changes, 3, "the ordinary timer remains usable after a worker update")
end

if variant == "gamedata_coc" then
	check_coc_worker(false)
	check_coc_worker(true)
	check_coc_storm_deadline()
	check_coc_thunder_lifetime()
	check_coc_frame()
else
	expect(variant, "gamedata_soc", "known asset variant")
	check_soc_worker()
	check_soc_save_and_frame()
end
