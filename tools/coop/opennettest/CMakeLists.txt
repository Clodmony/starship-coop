# Test program for the Open Net transport, driven by tools/coop/open_net_test.py against a real open-net server with
# the room kit. Not part of the default build. EXCLUDE_FROM_ALL goes here, see tools/coop/nettest/CMakeLists.txt.
find_package(SDL2 REQUIRED)
add_executable(coop_open_net_test EXCLUDE_FROM_ALL
    coop_open_net_test.c
    ${CMAKE_SOURCE_DIR}/src/port/coop/net/net_core.c
    ${CMAKE_SOURCE_DIR}/src/port/coop/net/transport_open_net.c
    ${CMAKE_SOURCE_DIR}/src/port/coop/net/open_net/psnr.c
    ${CMAKE_SOURCE_DIR}/src/port/coop/net/open_net/psnr_peer.c
    ${CMAKE_SOURCE_DIR}/src/port/coop/net/open_net/psnr_room.c
)
target_include_directories(coop_open_net_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(coop_open_net_test PRIVATE USE_NETWORKING)
target_link_libraries(coop_open_net_test PRIVATE ${COOP_SDL2_NET}
    "$<IF:$<TARGET_EXISTS:SDL2::SDL2>,SDL2::SDL2,SDL2::SDL2-static>")
if(WIN32)
    target_link_libraries(coop_open_net_test PRIVATE ws2_32)
endif()
set_target_properties(coop_open_net_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/coop-open-net-test
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
