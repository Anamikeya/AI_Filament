# Google Filament, built from a local checkout that this repository never writes to.
#   AIF_FILAMENT_DIR   the checkout (https://github.com/google/filament at AIF_FILAMENT_COMMIT)
#   AIF_HOST_BUILD_DIR   Android only: the finished Windows build, whose matc and other tools a cross build runs
# Its build folder must be on the same drive as the checkout: Filament takes its tool manifest as a relative path.
set(AIF_FILAMENT_COMMIT 4e2df5e24d745a332faacccd5dd10660f232e514) # rc/1.80.0, the commit IdlyEngine is pinned to
set(AIF_FILAMENT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../GameEngine/resources/filament" CACHE PATH "The Filament checkout")
get_filename_component(_filament "${AIF_FILAMENT_DIR}" ABSOLUTE)
if(NOT EXISTS "${_filament}/filament/include/filament/Engine.h")
	message(FATAL_ERROR "No Filament at ${_filament}. Clone https://github.com/google/filament, check out "
		"${AIF_FILAMENT_COMMIT}, and set AIF_FILAMENT_DIR to it.")
endif()
find_package(Git QUIET)
if(GIT_FOUND)
	execute_process(COMMAND "${GIT_EXECUTABLE}" -C "${_filament}" rev-parse HEAD OUTPUT_VARIABLE _head
		OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
	if(_head AND NOT _head STREQUAL AIF_FILAMENT_COMMIT)
		message(WARNING "Filament is at ${_head}; AI_Filament is tested with ${AIF_FILAMENT_COMMIT}")
	endif()
endif()

set(USE_STATIC_CRT OFF CACHE BOOL "" FORCE)
set(FILAMENT_BUILD_TESTING OFF CACHE BOOL "" FORCE)
set(SPIRV_SKIP_TESTS ON CACHE BOOL "" FORCE)
set(FILAMENT_SKIP_SAMPLES ON CACHE BOOL "" FORCE)
set(FILAMENT_SKIP_SDL2 ON CACHE BOOL "" FORCE)
set(FILAMENT_SUPPORTS_OPENGL ON CACHE BOOL "" FORCE)
set(FILAMENT_SUPPORTS_VULKAN OFF CACHE BOOL "" FORCE)
set(FILAMENT_SUPPORTS_WEBGPU OFF CACHE BOOL "" FORCE)
set(FILAMENT_ENABLE_MATDBG OFF CACHE BOOL "" FORCE)
set(FILAMENT_SHORTEN_MSVC_COMPILATION OFF CACHE BOOL "" FORCE)
set(_tools "${CMAKE_BINARY_DIR}/filament-tools")
set(AIF_MATC matc)
set(AIF_MATC_PLATFORM desktop)
if(ANDROID)
	set(AIF_HOST_BUILD_DIR "${CMAKE_CURRENT_SOURCE_DIR}/build" CACHE PATH "The Windows build whose tools are run")
	set(_tools "${AIF_HOST_BUILD_DIR}/filament-tools")
	set(AIF_MATC "${AIF_HOST_BUILD_DIR}/filament/tools/matc/matc.exe")
	set(AIF_MATC_PLATFORM mobile)
	if(NOT EXISTS "${_tools}" OR NOT EXISTS "${AIF_MATC}")
		message(FATAL_ERROR "Build for Windows first: no Filament tools in ${AIF_HOST_BUILD_DIR} (AIF_HOST_BUILD_DIR)")
	endif()
	set(FILAMENT_ENABLE_PERFETTO OFF CACHE BOOL "" FORCE)
	set(EGL TRUE) # As Filament's own toolchain file says; without it the EGL platform is left out.
	# With ccache on PATH, Filament wraps the compiler in a shell script, which Windows cannot run.
	set(ENV{CCACHE_DISABLE} 1)
	unset(CCACHE_PROGRAM CACHE)
endif()
# Filament's glslang caches a relative install prefix when it was defaulted, which breaks later configures.
set(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT OFF)
file(RELATIVE_PATH IMPORT_EXECUTABLES_DIR "${_filament}" "${_tools}")
if(IS_ABSOLUTE "${IMPORT_EXECUTABLES_DIR}")
	message(FATAL_ERROR "The build folder must be on the same drive as Filament (${_filament}): its build uses a relative path between them.")
endif()
add_subdirectory("${_filament}" "${CMAKE_BINARY_DIR}/filament" EXCLUDE_FROM_ALL SYSTEM)
if(ANDROID)
	# Filament quotes the assembler's include folder for a POSIX shell; Windows passes the quotes on. The same, unquoted.
	get_target_property(_dir filament SOURCE_DIR)
	get_target_property(_sources filament SOURCES)
	foreach(_source IN LISTS _sources)
		if(_source MATCHES "\\.S$")
			get_filename_component(_include "${_source}" DIRECTORY)
			set_source_files_properties("${_source}" DIRECTORY "${_dir}" PROPERTIES COMPILE_FLAGS "-I${_include}")
		endif()
	endforeach()
endif()

# aif_add_materials(<target> <file.mat>...): compiled by matc into materials/ beside the program.
function(aif_add_materials target)
	set(_out)
	file(GLOB _parts CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/materials/*.glsl") # What the materials include.
	foreach(_mat IN LISTS ARGN)
		get_filename_component(_name "${_mat}" NAME_WE)
		get_filename_component(_src "${_mat}" ABSOLUTE)
		set(_filamat "${CMAKE_BINARY_DIR}/bin/materials/${_name}.filamat")
		add_custom_command(OUTPUT "${_filamat}"
			COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_BINARY_DIR}/bin/materials"
			COMMAND "${AIF_MATC}" -p ${AIF_MATC_PLATFORM} -a opengl -o "${_filamat}" "${_src}"
			DEPENDS ${AIF_MATC} "${_src}" ${_parts} VERBATIM)
		list(APPEND _out "${_filamat}")
	endforeach()
	add_custom_target(${target}_materials DEPENDS ${_out})
	add_dependencies(${target} ${target}_materials)
endfunction()
