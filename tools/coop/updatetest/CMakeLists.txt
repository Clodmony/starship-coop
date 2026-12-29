# Test program for the in-game update center, driven by tools/coop/update_center_test.py. Not part of the default build.
add_executable(coop_update_test EXCLUDE_FROM_ALL coop_update_test.cpp)
target_link_libraries(coop_update_test PRIVATE coop_update)
set_target_properties(coop_update_test PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/coop-update-test
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
)
