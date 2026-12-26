# The baker against answers known without it. No window, no graphics API.
add_executable(bake_tests bake_tests.cpp)
target_link_libraries(bake_tests PRIVATE aif_bake)
foreach(case open_sky furnace closed_box sun_bounce harmonics probe_leak light_grid light_grid_sun stitch day packing repeatable)
	add_test(NAME bake.${case} COMMAND bake_tests ${case})
endforeach()

add_executable(mesh_tests mesh_tests.cpp)
target_link_libraries(mesh_tests PRIVATE aif_bake)
foreach(case rays turned tree same_light by_hand repeatable small_things rounding lamps lamp_layers)
	add_test(NAME mesh.${case} COMMAND mesh_tests ${case})
endforeach()

# Two pictures of the same size compared: compare_images a.png b.png [--max-rmse x].
add_executable(compare_images compare_images.cpp)
target_link_libraries(compare_images PRIVATE rimgui_rt_core)

# Every technique draws in a hidden window, one after the other: they share the graphics card.
foreach(technique "Filament, baked light" "Filament, light grid" "Filament, one ambient light" "Path-traced reference" "Forward PBR" "Forward Blinn-Phong" "Deferred + SSAO")
	string(MAKE_C_IDENTIFIER "${technique}" _name)
	add_test(NAME technique.${_name} COMMAND AI_Filament --check --hidden --technique "${technique}" WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
	set_tests_properties(technique.${_name} PROPERTIES RUN_SERIAL ON TIMEOUT 120)
endforeach()

add_test(NAME baked_matches_reference COMMAND ${CMAKE_COMMAND} -DLAB=$<TARGET_FILE:AI_Filament> -DCOMPARE=$<TARGET_FILE:compare_images>
	-DOUT=${CMAKE_BINARY_DIR}/tests/pictures -P ${CMAKE_CURRENT_SOURCE_DIR}/compare_techniques.cmake WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(baked_matches_reference PROPERTIES RUN_SERIAL ON TIMEOUT 300)

# The bridge to Filament over a long session.
add_executable(filament_room_tests filament_room_tests.cpp ../src/filament_room.cpp)
target_link_libraries(filament_room_tests PRIVATE aif_bake rimgui_rt filament)
target_compile_definitions(filament_room_tests PRIVATE AIF_MATERIALS="${CMAKE_BINARY_DIR}/bin/materials" NOMINMAX WIN32_LEAN_AND_MEAN)
add_dependencies(filament_room_tests AI_Filament)
add_test(NAME filament_room COMMAND filament_room_tests)
set_tests_properties(filament_room PROPERTIES RUN_SERIAL ON TIMEOUT 300)

# The room as the phone reads it, and the phone's run rehearsed here: its pictures must be as near the reference as the lab's.
add_executable(cooked_room_tests cooked_room_tests.cpp)
target_link_libraries(cooked_room_tests PRIVATE aif_cooked)
add_test(NAME cooked_room COMMAND cooked_room_tests)
add_test(NAME phone_rehearsal COMMAND ${CMAKE_COMMAND} -DCOOK=$<TARGET_FILE:cook_room> -DREHEARSAL=$<TARGET_FILE:phone_rehearsal>
	-DSHOW=$<TARGET_FILE:show_picture> -DLAB=$<TARGET_FILE:AI_Filament> -DCOMPARE=$<TARGET_FILE:compare_images>
	-DMATERIALS=${CMAKE_BINARY_DIR}/bin/materials -DOUT=${CMAKE_BINARY_DIR}/tests/phone_rehearsal
	-P ${CMAKE_CURRENT_SOURCE_DIR}/phone_rehearsal.cmake WORKING_DIRECTORY ${CMAKE_SOURCE_DIR})
set_tests_properties(phone_rehearsal PROPERTIES RUN_SERIAL ON TIMEOUT 300)

# The phone's run of the district, rehearsed here on a small one: every step goes through, and the table lights things as
# material instances of their own do.
add_test(NAME cook_district COMMAND cook_district ${CMAKE_BINARY_DIR}/tests/small.district --side 60 --places 16 --probes 64)
set_tests_properties(cook_district PROPERTIES FIXTURES_SETUP small_district)
add_test(NAME district_rehearsal COMMAND phone_rehearsal ${CMAKE_BINARY_DIR}/bin/materials ${CMAKE_BINARY_DIR}/tests/small.district
	${CMAKE_BINARY_DIR}/tests/district_rehearsal --rounds 2 --batch 0.02 --size 820x360)
set_tests_properties(district_rehearsal PROPERTIES FIXTURES_REQUIRED small_district RUN_SERIAL ON TIMEOUT 120)

# A district of meshes drawn with its grid, against the path-traced picture: nearer than the best ambient light, movers too.
add_test(NAME district_pictures COMMAND district_pictures ${CMAKE_BINARY_DIR}/bin/materials ${CMAKE_BINARY_DIR}/tests/district_small
	--side 60 --size 320x180 --paths 64 --places 64 --probes 256 --max-error 0.045)
set_tests_properties(district_pictures PROPERTIES RUN_SERIAL ON TIMEOUT 300)

# The home by daylight and by its lamps, against path-traced pictures: a lamp's light all from the grid, or in part in real time.
add_test(NAME home_pictures COMMAND home_pictures ${CMAKE_BINARY_DIR}/bin/materials ${CMAKE_BINARY_DIR}/tests/home_small
	--size 240x135 --paths 36 --spacing 0.33 --places 144 --probes 256 --max-error 0.032)
set_tests_properties(home_pictures PROPERTIES RUN_SERIAL ON TIMEOUT 300)
# And the phone's run of it, rehearsed.
add_test(NAME cook_home COMMAND cook_home ${CMAKE_BINARY_DIR}/tests/small.home --spacing 0.5 --places 16 --probes 64)
set_tests_properties(cook_home PROPERTIES FIXTURES_SETUP small_home)
add_test(NAME home_rehearsal COMMAND phone_rehearsal ${CMAKE_BINARY_DIR}/bin/materials ${CMAKE_BINARY_DIR}/tests/small.home
	${CMAKE_BINARY_DIR}/tests/home_rehearsal --rounds 2 --batch 0.02 --size 820x360)
set_tests_properties(home_rehearsal PROPERTIES FIXTURES_REQUIRED small_home RUN_SERIAL ON TIMEOUT 120)

# That the frames of the district can be timed, each way of lighting it; not how long they take. By hand, with the defaults,
# for the times.
add_test(NAME district_cost COMMAND district_cost ${CMAKE_BINARY_DIR}/bin/materials --side 60 --size 640x360 --frames 30 --rounds 1)
set_tests_properties(district_cost PROPERTIES RUN_SERIAL ON TIMEOUT 120)

# How long a bake the size of a district takes; run by hand.
add_executable(mesh_district mesh_district.cpp ../src/district.cpp)
target_link_libraries(mesh_district PRIVATE aif_bake)
