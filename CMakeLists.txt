# AI_Filament: lighting research on Google Filament, in R_ImGUI's RenderLab (https://github.com/Anamikeya/R_ImGUI).
#   cmd /c "tools\msvc.cmd cmake -G Ninja -B build -DCMAKE_BUILD_TYPE=Release"
#   cmd /c "tools\msvc.cmd cmake --build build"
#   cmd /c "tools\msvc.cmd ctest --test-dir build --output-on-failure"
cmake_minimum_required(VERSION 3.24)
project(AI_Filament LANGUAGES C CXX ASM)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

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
add_library(aif_bake STATIC src/bake/bake.h src/bake/bake.cpp)
target_include_directories(aif_bake PUBLIC src)
target_link_libraries(aif_bake PUBLIC rimgui_rt_core)

add_executable(AI_Filament
	src/main.cpp
	src/room.h src/room.cpp
	src/filament_room.h src/filament_room.cpp
	src/techniques.h src/techniques.cpp
	src/template_techniques.h src/template_techniques.cpp
)
target_link_libraries(AI_Filament PRIVATE aif_bake rimgui_rt filament)
set_target_properties(AI_Filament PROPERTIES RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
rimgui_add_shaders(AI_Filament shaders)
rimgui_windows_app(AI_Filament)
aif_add_materials(AI_Filament materials/baked.mat materials/probe.mat materials/ambient.mat)

foreach(_target aif_bake AI_Filament)
	if(MSVC)
		target_compile_options(${_target} PRIVATE /W4 /permissive- /utf-8)
		target_compile_definitions(${_target} PRIVATE NOMINMAX WIN32_LEAN_AND_MEAN _CRT_SECURE_NO_WARNINGS)
	endif()
endforeach()

enable_testing()
add_subdirectory(tests)
