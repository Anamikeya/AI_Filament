# The baker against answers known without it. No window, no graphics API.
add_executable(bake_tests bake_tests.cpp)
target_link_libraries(bake_tests PRIVATE aif_bake)
foreach(case open_sky furnace closed_box sun_bounce harmonics probe_leak packing repeatable)
	add_test(NAME bake.${case} COMMAND bake_tests ${case})
endforeach()

# Two pictures of the same size compared: compare_images a.png b.png [--max-rmse x].
add_executable(compare_images compare_images.cpp)
target_link_libraries(compare_images PRIVATE rimgui_rt_core)

# Every technique draws in a hidden window, one after the other: they share the graphics card.
add_test(NAME techniques COMMAND AI_Filament --check --hidden WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(techniques PROPERTIES RUN_SERIAL ON TIMEOUT 300)

add_test(NAME baked_matches_reference COMMAND ${CMAKE_COMMAND} -DLAB=$<TARGET_FILE:AI_Filament> -DCOMPARE=$<TARGET_FILE:compare_images>
	-DOUT=${CMAKE_BINARY_DIR}/tests/pictures -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_techniques.cmake WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(baked_matches_reference PROPERTIES RUN_SERIAL ON TIMEOUT 300)
