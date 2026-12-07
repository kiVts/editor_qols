cmake_minimum_required(VERSION 3.24)
project(editor_qol LANGUAGES C CXX)

# Needs the SWML repo: cmake -B build -A x64 -DSWML_SDK_DIR=path/to/swml/sdk -DSWML_GAME_DATA_DIR=path/to/generated/headers
set(SWML_SDK_DIR "" CACHE PATH "SWML SDK folder (the one with SwmlMod.cmake)")
if(NOT EXISTS "${SWML_SDK_DIR}/SwmlMod.cmake")
  message(FATAL_ERROR "Set SWML_SDK_DIR to the SWML SDK folder")
endif()
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
add_subdirectory("${SWML_SDK_DIR}" swml_sdk)

swml_add_mod(editor_qol SOURCES
  src/main.cpp
  src/qol_status.cpp
  src/pipes/native_adapter.cpp
  src/settings_copy/native.cpp
  src/spawn_info/spawn_info.cpp
  src/build_time/build_time.cpp
  src/logic_focus/logic_focus.cpp
  src/hex_color/hex_color.cpp
  src/autosave_thumb/autosave_thumb.cpp
  src/save_folders/save_folders.cpp
  src/save_folders/folder_picture.cpp
  src/centre_of_lift/centre_of_lift.cpp
  src/build_area/build_area.cpp
  src/tooltip_fit/tooltip_fit.cpp
)
target_include_directories(editor_qol PRIVATE src)
target_link_libraries(editor_qol PRIVATE windowscodecs ole32) # Save Folders' folder pictures (WIC)
