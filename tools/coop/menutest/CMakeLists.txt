# Test program for the co-op menu, driven by tools/coop/menu_test.py. Not part of the default build. EXCLUDE_FROM_ALL goes
# here, see tools/coop/nettest/CMakeLists.txt.
#
# coop_menu_test_asan is the same program under AddressSanitizer and UBSan (menu_test.py --asan). The flags are on this
# target alone, so it shares the normal build directory. MSVC has no UBSan, so there it does not exist.
set(COOP_MENU_TEST_TARGETS coop_menu_test)
if(NOT MSVC)
    list(APPEND COOP_MENU_TEST_TARGETS coop_menu_test_asan)
endif()
find_package(SDL2 REQUIRED)
foreach(COOP_TARGET ${COOP_MENU_TEST_TARGETS})
    add_executable(${COOP_TARGET} EXCLUDE_FROM_ALL
        coop_menu_test.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/net_core.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/relay.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/transport_sdlnet.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/transport_open_net.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/open_net/psnr.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/open_net/psnr_peer.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/net/open_net/psnr_room.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/session/identity.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/session/session.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/log/coop_log.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/session/sim_cvars.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/chat/chat.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/chat/chat_font.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/game/balance.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/game/rules.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/game/ship_color.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/game/ship_model.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/ui/lobby.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/ui/menu.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/ui/status.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/ui/version_text.c
    )
    target_include_directories(${COOP_TARGET} PRIVATE ${CMAKE_SOURCE_DIR}/src)
    target_compile_definitions(${COOP_TARGET} PRIVATE USE_NETWORKING)
    target_link_libraries(${COOP_TARGET} PRIVATE ${COOP_SDL2_NET}
        "$<IF:$<TARGET_EXISTS:SDL2::SDL2>,SDL2::SDL2,SDL2::SDL2-static>")
    if(WIN32)
        target_link_libraries(${COOP_TARGET} PRIVATE ws2_32)
    endif()
    set_target_properties(${COOP_TARGET} PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/coop-menu-test
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
endforeach()
if(NOT MSVC)
    target_compile_options(coop_menu_test_asan PRIVATE
        -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer)
    target_link_options(coop_menu_test_asan PRIVATE -fsanitize=address,undefined)
endif()

# COOP: headless test of the RmlUi lobby document and mouse clicks (lobby_rml.cpp with a dummy renderer).
add_executable(coop_lobby_rml_test EXCLUDE_FROM_ALL
    coop_lobby_rml_test.cpp
    ${CMAKE_SOURCE_DIR}/src/port/coop/game/ship_model.c
    ${CMAKE_SOURCE_DIR}/src/port/coop/ui/lobby_rml.cpp
    ${CMAKE_SOURCE_DIR}/src/port/coop/game/ship_color.c
)
target_include_directories(coop_lobby_rml_test PRIVATE ${CMAKE_SOURCE_DIR}/src)
target_compile_definitions(coop_lobby_rml_test PRIVATE USE_NETWORKING COOP_LOBBY_RML_HEADLESS)
target_link_libraries(coop_lobby_rml_test PRIVATE rmlui_core)
set_target_properties(coop_lobby_rml_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/coop-menu-test
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)

# COOP: real-camera smoke test of the webcam picture (webcam.c and webcam_capture_win.cpp), built on demand; needs a
# connected webcam. tools/coop/webcam_test.py tests the module without a camera.
if(WIN32)
    add_executable(coop_webcam_camera_test EXCLUDE_FROM_ALL
        ${CMAKE_SOURCE_DIR}/tools/coop/webcamtest/camera_check.cpp
        ${CMAKE_SOURCE_DIR}/src/port/coop/game/webcam.c
        ${CMAKE_SOURCE_DIR}/src/port/coop/game/webcam_capture_win.cpp
    )
    target_include_directories(coop_webcam_camera_test PRIVATE ${CMAKE_SOURCE_DIR}/vfakes ${CMAKE_SOURCE_DIR}/src)
    target_link_libraries(coop_webcam_camera_test PRIVATE mf mfplat mfreadwrite mfuuid ole32)
    set_target_properties(coop_webcam_camera_test PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/coop-menu-test
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
endif()
