# The phone's app, built by the Android branch of the top CMakeLists.txt into <build>/AI_Filament.apk. The room is baked by
# the Windows build's cook_room and the materials compiled by its matc, so that build comes first.
set(_src "${CMAKE_SOURCE_DIR}/src")
add_library(native_app_glue STATIC "${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c")
target_include_directories(native_app_glue SYSTEM PUBLIC "${ANDROID_NDK}/sources/android/native_app_glue")

add_library(phone SHARED main.cpp "${_src}/phone_run.cpp" "${_src}/room_view.cpp" "${_src}/cooked_room.cpp" "${_src}/bake/bake.cpp"
	"${_src}/home_run.cpp" "${_src}/cooked_home.cpp" "${_src}/home.cpp" "${_src}/district_run.cpp" "${_src}/cooked_district.cpp" "${_src}/district.cpp" "${_src}/mesh_view.cpp" "${_src}/cpu_time.cpp"
	"${_src}/bake/light_grid.cpp" "${_src}/bake/scene.cpp" "${_src}/bake/scene_bake.cpp")
target_include_directories(phone PRIVATE "${_src}" "${CMAKE_SOURCE_DIR}/rimgui/include")
target_link_libraries(phone PRIVATE native_app_glue filament android nativewindow log EGL GLESv3)
target_compile_options(phone PRIVATE -Wall -Wextra)
# Nothing in the library calls the glue's entry point; Android does.
target_link_options(phone PRIVATE "-u" "ANativeActivity_onCreate" "-Wl,-z,max-page-size=16384")

set(_assets "${CMAKE_BINARY_DIR}/assets")
set(_cook "${AIF_HOST_BUILD_DIR}/bin/cook_room.exe")
if(NOT EXISTS "${_cook}")
	message(FATAL_ERROR "Build for Windows first: no ${_cook}")
endif()
add_custom_command(OUTPUT "${_assets}/test.room"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${_assets}/materials"
	COMMAND "${_cook}" "${_assets}/test.room"
	DEPENDS "${_cook}" VERBATIM)
set(_cook_district "${AIF_HOST_BUILD_DIR}/bin/cook_district.exe")
if(NOT EXISTS "${_cook_district}")
	message(FATAL_ERROR "Build for Windows first: no ${_cook_district}")
endif()
add_custom_command(OUTPUT "${_assets}/test.district"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${_assets}/materials"
	COMMAND "${_cook_district}" "${_assets}/test.district"
	DEPENDS "${_cook_district}" VERBATIM)
set(_cook_home "${AIF_HOST_BUILD_DIR}/bin/cook_home.exe")
if(NOT EXISTS "${_cook_home}")
	message(FATAL_ERROR "Build for Windows first: no ${_cook_home}")
endif()
add_custom_command(OUTPUT "${_assets}/test.home"
	COMMAND ${CMAKE_COMMAND} -E make_directory "${_assets}/materials"
	COMMAND "${_cook_home}" "${_assets}/test.home"
	DEPENDS "${_cook_home}" VERBATIM)
set(_files "${_assets}/test.room" "${_assets}/test.district" "${_assets}/test.home")
file(GLOB _parts CONFIGURE_DEPENDS "${CMAKE_SOURCE_DIR}/materials/*.glsl")
foreach(_name ambient baked baked_one probe grid table)
	add_custom_command(OUTPUT "${_assets}/materials/${_name}.filamat"
		COMMAND ${CMAKE_COMMAND} -E make_directory "${_assets}/materials"
		COMMAND "${AIF_MATC}" -p ${AIF_MATC_PLATFORM} -a opengl -o "${_assets}/materials/${_name}.filamat" "${CMAKE_SOURCE_DIR}/materials/${_name}.mat"
		DEPENDS "${AIF_MATC}" "${CMAKE_SOURCE_DIR}/materials/${_name}.mat" ${_parts} VERBATIM)
	list(APPEND _files "${_assets}/materials/${_name}.filamat")
endforeach()

set(AIF_ANDROID_PLATFORM "android-36" CACHE STRING "The Android platform whose android.jar the manifest is linked against")
get_filename_component(_sdk "${ANDROID_NDK}/../.." ABSOLUTE)
set(_apk "${CMAKE_BINARY_DIR}/AI_Filament.apk")
add_custom_command(OUTPUT "${_apk}"
	COMMAND powershell -NoProfile -ExecutionPolicy Bypass -File "${CMAKE_SOURCE_DIR}/tools/build_apk.ps1"
		-Sdk "${_sdk}" -Platform "${AIF_ANDROID_PLATFORM}" -Manifest "${CMAKE_CURRENT_SOURCE_DIR}/AndroidManifest.xml"
		-Assets "${_assets}" -Library "$<TARGET_FILE:phone>" -Abi "${ANDROID_ABI}"
		-Keystore "${CMAKE_BINARY_DIR}/debug.keystore" -Out "${_apk}"
	DEPENDS phone ${_files} AndroidManifest.xml "${CMAKE_SOURCE_DIR}/tools/build_apk.ps1" VERBATIM)
add_custom_target(apk ALL DEPENDS "${_apk}")
