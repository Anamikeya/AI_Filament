# AI_Filament: lighting research on Google Filament, in R_ImGUI's RenderLab (https://github.com/Anamikeya/R_ImGUI).
#   cmd /c "tools\msvc.cmd cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release"
#   cmd /c "tools\msvc.cmd cmake --build build"
#   cmd /c "tools\msvc.cmd ctest --test-dir build --output-on-failure"
cmake_minimum_required(VERSION 3.25)
project(AI_Filament LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The phone's app is a program of its own (phone/main.cpp).
if(ANDROID)
	if(NOT ANDROID_ABI MATCHES "^(arm64-v8a|x86_64)$")
		message(FATAL_ERROR "Configure with -DANDROID_ABI=arm64-v8a (phones) or x86_64 (the emulator), not ${ANDROID_ABI}")
	endif()
	include(cmake/Filament.cmake)
	add_subdirectory(phone)
	return()
endif()

# ImGui and GLFW: IdlyEngine's copies when they are there (the same commits), else fetched at the kit's pins.
get_filename_component(_resources "${CMAKE_CURRENT_SOURCE_DIR}/../GameEngine/resources" ABSOLUTE)
foreach(_lib imgui glfw)
	string(TOUPPER ${_lib} _upper)
	if(EXISTS "${_resources}/${_lib}/.git" AND NOT DEFINED CACHE{RIMGUI_${_upper}_DIR})
		set(RIMGUI_${_upper}_DIR "${_resources}/${_lib}" CACHE PATH "A local checkout")
	endif()
endforeach()
set(RIMGUI_VULKAN OFF CACHE STRING "The kit's Vulkan half is not used here")
add_subdirectory(rimgui)
include(cmake/Filament.cmake)

# The baker: no graphics API, so its answers can be tested on their own.
add_library(aif_bake STATIC src/bake/bake.h src/bake/bake.cpp src/bake/parts.h src/bake/paths.h src/bake/vec.h src/bake/light_grid.h src/bake/light_grid.cpp src/bake/scene.h src/bake/scene.cpp src/bake/scene_bake.cpp)
target_include_directories(aif_bake PUBLIC src)
target_link_libraries(aif_bake PUBLIC rimgui_rt_core)

add_executable(AI_Filament
	src/main.cpp
	src/room.h src/room.cpp src/room_layout.h src/room_layout.cpp
	src/filament_room.h src/filament_room.cpp
	src/techniques.h src/techniques.cpp
	src/template_techniques.h src/template_techniques.cpp
)
target_link_libraries(AI_Filament PRIVATE aif_bake rimgui_rt filament)
set_target_properties(AI_Filament PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
rimgui_add_shaders(AI_Filament shaders)
rimgui_windows_app(AI_Filament)
aif_add_materials(AI_Filament materials/baked.mat materials/probe.mat materials/table.mat materials/ambient.mat materials/baked_one.mat materials/grid.mat)

# For the phone (phone/): cook_room bakes the room into one file, phone_rehearsal runs the phone's measuring here, and
# show_picture makes a PNG of a picture the phone took.
add_library(aif_cooked STATIC src/bytes.h src/cooked_district.h src/cooked_district.cpp src/district.h src/district.cpp src/home.h src/home.cpp src/cooked_home.h src/cooked_home.cpp
	src/cooked_room.h src/cooked_room.cpp src/room_layout.h src/room_layout.cpp)
target_link_libraries(aif_cooked PUBLIC aif_bake)
add_executable(cook_room src/cook_room.cpp)
target_link_libraries(cook_room PRIVATE aif_cooked)
add_executable(cook_district src/cook_district.cpp)
target_link_libraries(cook_district PRIVATE aif_cooked)
add_executable(cook_home src/cook_home.cpp)
target_link_libraries(cook_home PRIVATE aif_cooked)
add_executable(phone_rehearsal src/phone_rehearsal.cpp src/home_run.h src/home_run.cpp src/phone_run.h src/phone_run.cpp src/room_view.h src/room_view.cpp
	src/district_run.h src/district_run.cpp src/mesh_view.h src/mesh_view.cpp src/cpu_time.h src/cpu_time.cpp)
target_link_libraries(phone_rehearsal PRIVATE aif_cooked filament)
add_dependencies(phone_rehearsal AI_Filament_materials)
add_executable(show_picture src/show_picture.cpp)
target_link_libraries(show_picture PRIVATE aif_cooked)
# A district of triangle meshes, baked, drawn by Filament and held against a path-traced picture of it.
add_executable(district_pictures src/district_pictures.cpp src/district.h src/district.cpp src/mesh_view.h src/mesh_view.cpp src/cpu_time.h src/cpu_time.cpp
	src/scene_reference.h src/scene_reference.cpp src/picture.h)
target_link_libraries(district_pictures PRIVATE aif_bake filament)
add_dependencies(district_pictures AI_Filament_materials)
add_executable(district_cost src/district_cost.cpp src/district.h src/district.cpp src/mesh_view.h src/mesh_view.cpp src/cpu_time.h src/cpu_time.cpp src/scene_reference.h src/picture.h)
target_link_libraries(district_cost PRIVATE aif_bake filament)
add_dependencies(district_cost AI_Filament_materials)
# The home by daylight and by its lamps, the same way.
add_executable(home_pictures src/home_pictures.cpp src/mesh_view.h src/mesh_view.cpp src/cpu_time.h src/cpu_time.cpp
	src/scene_reference.h src/scene_reference.cpp src/picture.h)
target_link_libraries(home_pictures PRIVATE aif_cooked filament)
add_dependencies(home_pictures AI_Filament_materials)
set_target_properties(cook_room cook_district cook_home home_pictures phone_rehearsal show_picture district_pictures district_cost PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")

foreach(_target aif_bake aif_cooked cook_room cook_district cook_home home_pictures phone_rehearsal show_picture district_pictures district_cost AI_Filament)
	if(MSVC)
		target_compile_options(${_target} PRIVATE /W4 /permissive- /utf-8)
		target_compile_definitions(${_target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
	endif()
endforeach()

enable_testing()
add_subdirectory(tests)
