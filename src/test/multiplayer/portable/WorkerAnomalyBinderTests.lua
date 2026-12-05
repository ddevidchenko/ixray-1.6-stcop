local environment = setmetatable({
    level = {},
    object_binder = {},
}, { __index = _G })
local created, attached = 0, 0
local object = {
    bind_object = function(self, binder)
        assert(binder.object == self)
        attached = attached + 1
    end,
}
environment.class = function(name)
    return function(base)
        assert(base == environment.object_binder)
        environment[name] = setmetatable({}, {
            __call = function(_, value)
                created = created + 1
                return {object = value}
            end,
        })
    end
end

local chunk = assert(loadfile(arg[1]))
setfenv(chunk, environment)()

environment.level.is_standalone_map_worker = function() return true end
environment.bind(object)
assert(created == 0 and attached == 0, "the native map worker owns anomaly refresh and spawning")

environment.level.is_standalone_map_worker = function() return false end
environment.bind(object)
assert(created == 1 and attached == 1, "an ordinary session still attaches the legacy binder")

environment.level.is_standalone_map_worker = nil
environment.bind(object)
assert(created == 2 and attached == 2, "an engine without the worker API still attaches the legacy binder")
