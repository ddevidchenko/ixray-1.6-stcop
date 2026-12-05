local script = assert(arg[1], "weather script path is required")
local variant = assert(arg[2], "asset variant is required")
local cop = variant == "gamedata"
local cs = variant == "gamedata_cs"
local coc = variant == "gamedata_coc"
local soc = variant == "gamedata_soc"
local epoch = 4294967296

local function expect(actual, expected, message)
	assert(actual == expected, variant .. ": " .. message ..
		" (expected " .. tostring(expected) .. ", got " .. tostring(actual) .. ")")
end

local function forbidden()
	error("weather touched actor-owned state")
end

local function fixture()
	local clock = {tick = 1, hour = 6, minute = 0, day = 1, map = "checkpoint", effect = false, emissions_disabled = false}
	local choices = {}
	local maps = {checkpoint = {weathers = coc and "atmosfear" or soc and "default" or "dynamic_default"},
		underground = {weathers = "indoor"}, story_map = {weathers = "story_only"},
		zaton = {weathers = coc and "atmosfear" or "dynamic_default"},
		l13_generators = {weathers = "atmosfear"}}
	local graphs = {dynamic_default = {clear = 1}, atmosfear_clear = {clear = 1}}
	local options = {atmosfear_default_parameters = {opt_night_brightness = "dark", opt_moon_phase = "8days",
		opt_checkpoint_period_good = "clear", opt_checkpoint_period_good_length = 4,
		opt_enable_blowout = 1, opt_blowout_freq = 48}}
	local function ini(data)
		return {data = data, section_exist = function(_, name) return data[name] ~= nil end,
			line_exist = function(_, name, key) return data[name] ~= nil and data[name][key] ~= nil end,
			r_string = function(_, name, key) return assert(data[name][key]) end,
			r_u32 = function(_, name, key) return tonumber(data[name][key]) end}
	end
	local function ini_file(name)
		if name == "game.ltx" or name == "game_maps_single.ltx" then return ini(maps) end
		if name == [[environment\dynamic_weather_graphs.ltx]] then return ini(graphs) end
		if name == "atmosfear_default_settings.ltx" then return ini(options) end
		error("unexpected worker ini " .. name)
	end
	local function parse(ltx, section) return ltx.data[section] end
	local env = setmetatable({
		level = {
			name = function() return clock.map end,
			get_worker_simulation_time = function() return epoch + clock.tick * 20 end,
			get_time_hours = function() return clock.hour end,
			get_time_minutes = function() return clock.minute end,
			get_time_days = function() return clock.day end,
			is_wfx_playing = function() return clock.effect end,
			get_weather = function() return "emission" end,
			get_wfx_time = function() return 30 end,
			set_weather = function(name, forced) choices[#choices + 1] = {name, forced} end,
			add_pp_effector = forbidden,
			remove_pp_effector = forbidden,
		},
		game = {get_game_time = function()
			return {get = function() return 2001, 1, clock.day, clock.hour end}
		end},
		ini_file = ini_file, get_cached_ini = function(name)
			if name == "game_levels.ltx" then return ini(maps) end
			return ini_file(name)
		end,
		system_ini = function() return ini(maps) end,
		ffx_ltx_utils = {ini_section_exists = function(ltx, name) return ltx:section_exist(name) end,
			parse_section_to_array = parse},
		ffx_table_utils = {get_size = function(items) return #items end},
		xr_s = {parse_ini_section_to_array = parse},
		alun_utils = {parse_ini_section_to_array = parse},
		xr_logic = {
			parse_condlist = function(actor, _, _, value)
				expect(actor, nil, "weather rules have no actor context")
				local rules = {{section = "story", infop_check = {true}, infop_set = {}},
					{section = "side_effect", infop_check = {}, infop_set = {true}}}
				if value ~= "story_only" then rules[3] = {section = value, infop_check = {}, infop_set = {}} end
				return rules
			end,
			pick_section_from_condlist = forbidden,
		},
		FFxRandom = function(seed)
			assert(seed >= 0 and seed < epoch, "random seed must fit the engine binding")
			return {get_seed = function() return seed end, get_counter = function() return 0 end,
				next_int_range = function(_, first) return first end,
				next_float_range = function() return 1 / 60 end}
		end,
		IXRLog = function() end, IXRLogUseFileLog = forbidden, IXRLogUseConsoleLog = forbidden,
		printf = function() end,
		GetRegistryValue = function(_, key)
			expect(key, "disable_emissions", "worker policy reads the emission setting")
			return clock.emissions_disabled
		end,
		time_global = forbidden, GetStorageVar = forbidden, SetStorageVar = forbidden,
		ini_file_ex = forbidden, particles_object = forbidden, sound_object = forbidden,
	}, {__index = _G})
	env.class = function(name)
		local methods = {}
		env[name] = setmetatable(methods, {__call = function(_, ...)
			local manager = setmetatable({}, {__index = methods})
			manager:__init(...)
			return manager
		end})
	end
	setfenv(assert(loadfile(script)), env)()
	return clock, choices, env, options.atmosfear_default_parameters
end

local clock, choices, env, defaults = fixture()
local factory = assert(env.create_worker_update, variant .. ": missing worker weather factory")
local update = factory()
expect(type(update), "function", "the factory returns the map update callback")
expect(#choices, 0, "creating the callback does not change weather before Boundary")
update()
expect(#choices, 1, "the first tick installs the initial map weather without an actor")
expect(choices[1][1], coc and "af3_dark_clear_4" or soc and "default" or "default_clear",
	"the map policy selects its authored worker cycle")
expect(choices[1][2], true, "the initial cycle is applied before decisions")
update()
expect(#choices, 1, "weather is not selected twice for the same calendar sample")

clock.tick = 2
if cop then
	clock.minute = 1
elseif soc then
	clock.day = 2
else
	clock.hour = 7
end
update()
expect(#choices, (coc or soc) and 1 or 2, "calendar change honors each variant's polling interval")
clock.tick = soc and 501 or 151
update()
expect(#choices, 2, "the authored update reaches the next eligible worker boundary")
expect(choices[2][2], false, "later changes can hand off at a native keyframe")

clock.map = "underground"
clock.effect = true
local restarted = factory()
expect(#choices, 2, "a new map callback waits for its own boundary")
restarted()
expect(choices[3][1], "indoor", "a fresh worker manager reads its own map config")
expect(choices[3][2], false, "initialization respects an already active weather effect")

restarted()
expect(#choices, 3, "the fresh indoor map selects its cycle once")

clock.map = "checkpoint"
local during_effect = factory()
during_effect()
expect(choices[4][1], choices[1][1], "the outdoor map chooses its initial return cycle during an effect")
expect(choices[4][2], false, "the outdoor return cycle preserves its active effect")
if cs or soc then
	clock.map = "story_map"
	local story_map_update = factory()
	story_map_update()
	expect(#choices, 4, "actor-only weather rules leave the native cycle in charge")
end

if cop or coc then
	env.db = setmetatable({}, {__index = forbidden, __newindex = forbidden})
	env.has_alife_info = forbidden
	local shelter_config = assert(env.get_worker_emission_shelter_config, "missing worker shelter catalog policy")
	expect(shelter_config(), [[misc\surge_manager.ltx]], "the worker uses the authored shelter catalog")
	clock.emissions_disabled = true
	expect(shelter_config(), [[misc\surge_manager.ltx]], "geometry stays available when automatic emissions are disabled")
	clock.emissions_disabled = false
	clock.map = "zaton"
	local policy = assert(env.get_worker_emission_policy(), "outdoor map should supply an emission policy")
	expect(policy.initial_min, (coc and 24 or 2) * 3600, "initial game-time delay")
	expect(policy.initial_max, (coc and 48 or 4) * 3600, "maximum initial delay")
	expect(policy.repeat_min, (coc and 24 or 12) * 3600, "minimum recurring delay")
	expect(policy.repeat_max, (coc and 48 or 24) * 3600, "maximum recurring delay")
	expect(policy.day_effect, coc and "fx_blowout_day" or "fx_surge_day_3", "authored day emission")
	expect(policy.night_effect, coc and "fx_blowout_night" or policy.day_effect, "authored night emission")
	expect(policy.warning_seconds, coc and 108 or 140, "simulation-time warning duration")
	expect(policy.impact_seconds, coc and 102 or 35, "simulation-time impact duration")
	expect(policy.recovery_seconds, coc and 12 or 15, "simulation-time recovery duration")
	clock.emissions_disabled = true
	expect(env.get_worker_emission_policy(), nil, "the session emission setting disables automatic starts")
	clock.emissions_disabled = false
	if coc then
		defaults.opt_enable_blowout = 0
		expect(env.get_worker_emission_policy(), nil, "the AtmosFear defaults can disable automatic starts")
		defaults.opt_enable_blowout = 1
		defaults.opt_blowout_freq = 12
		expect(env.get_worker_emission_policy().repeat_min, 6 * 3600, "configured blowout frequency sets the delay range")
	end
	clock.map = "underground"
	expect(env.get_worker_emission_policy(), nil, "indoor maps have no recurring emissions")
	clock.map = "l13_generators"
	expect(env.get_worker_emission_policy(), nil, "excluded maps have no recurring emissions")
else
	expect(env.get_worker_emission_policy, nil, "story-driven packs have no default worker schedule")
	expect(env.get_worker_emission_shelter_config, nil, "story-driven packs do not declare a worker shelter catalog")
end
