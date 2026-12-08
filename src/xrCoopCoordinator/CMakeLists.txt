add_library(CoopCoordinatorRuntime STATIC
    CoopLanListener.cpp CoopLanListener.h
    CoopMapReplication.cpp CoopMapReplication.h
    CoopNpcRegistry.cpp CoopNpcRegistry.h
    CoopPortalRoutes.cpp CoopPortalRoutes.h
    CoopWorkerIpcPump.cpp CoopWorkerIpcPump.h
    ../xrNetServer/Multiplayer/CoopWorkerProcess.cpp
    ../xrNetServer/Multiplayer/WorkerSurvivorSnapshot.cpp
)
target_include_directories(CoopCoordinatorRuntime PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/../xrNetServer/Multiplayer")
target_link_libraries(CoopCoordinatorRuntime PUBLIC Steam::Sockets SDL3::SDL3 xrNetServerMultiplayer)
set_target_properties(CoopCoordinatorRuntime PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)

add_executable(CoopCoordinator main.cpp)
target_link_libraries(CoopCoordinator PRIVATE CoopCoordinatorRuntime)
set_target_properties(CoopCoordinator PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF)
