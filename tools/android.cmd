@echo off
rem Runs one command in the environment of the Android cross build, from the repository root.
rem
rem   cmd /c "tools\android.cmd cmake -G Ninja -B build-android -DCMAKE_BUILD_TYPE=Release -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-29"
rem   cmd /c "tools\android.cmd cmake --build build-android"
rem
rem ANDROID_HOME (default %LOCALAPPDATA%\Android\Sdk) needs NDK 29.0.14033849 and CMake 3.31.5, whose Ninja is used.
setlocal
rem Filament refuses to configure when MSYSTEM is set, and Git Bash sets it for every program it starts.
set "MSYSTEM="
cd /d "%~dp0.."
if errorlevel 1 exit /b 1
if not defined ANDROID_HOME set "ANDROID_HOME=%LOCALAPPDATA%\Android\Sdk"
set "NDK=%ANDROID_HOME%\ndk\29.0.14033849"
if not exist "%NDK%\build\cmake\android.toolchain.cmake" echo android.cmd: no NDK at "%NDK%" 1>&2 & exit /b 1
if not exist "%ANDROID_HOME%\cmake\3.31.5\bin\cmake.exe" echo android.cmd: no CMake 3.31.5 in "%ANDROID_HOME%" 1>&2 & exit /b 1
set "PATH=%ANDROID_HOME%\cmake\3.31.5\bin;%PATH%"
rem Read by CMake at the first configure of a folder.
set "CMAKE_TOOLCHAIN_FILE=%NDK:\=/%/build/cmake/android.toolchain.cmake"
%*
exit /b %ERRORLEVEL%
