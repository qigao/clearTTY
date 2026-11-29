add_library(cleartty_posix_pty STATIC pty_posix.c)
add_library(ClearTTY::PosixPTY ALIAS cleartty_posix_pty)
target_include_directories(cleartty_posix_pty PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_posix_pty PUBLIC c_std_11)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_compile_definitions(cleartty_posix_pty PRIVATE _GNU_SOURCE)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  target_compile_definitions(cleartty_posix_pty PRIVATE _DARWIN_C_SOURCE)
endif()
target_link_libraries(cleartty_posix_pty PUBLIC ClearTTY::Common
  PRIVATE $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_posix_pty PROPERTIES EXPORT_NAME PosixPTY FOLDER "ClearTTY")

add_library(cleartty_posix_termio STATIC termio_posix.c ../session_native.c ../render_source_native.c)
add_library(ClearTTY::PosixTermIO ALIAS cleartty_posix_termio)
target_include_directories(cleartty_posix_termio PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_posix_termio PUBLIC c_std_11)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_compile_definitions(cleartty_posix_termio PRIVATE _GNU_SOURCE)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  target_compile_definitions(cleartty_posix_termio PRIVATE _DARWIN_C_SOURCE)
endif()
target_link_libraries(cleartty_posix_termio PUBLIC ClearTTY::PosixPTY ClearTTY::Term CMeta::CMeta
  PRIVATE Salts::Core CMeta::CSTL $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_posix_termio PROPERTIES EXPORT_NAME PosixTermIO FOLDER "ClearTTY")


# Native control-plane file services, independent of PTY and GUI.
add_library(cleartty_platform STATIC ../font_file.c font_file_posix.c font_discovery_posix.c)
add_library(ClearTTY::Platform ALIAS cleartty_platform)
target_include_directories(cleartty_platform PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_platform PUBLIC c_std_11)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  find_package(Fontconfig REQUIRED)
  target_sources(cleartty_platform PRIVATE font_family_linux.c)
  target_compile_definitions(cleartty_platform PRIVATE _GNU_SOURCE)
  target_link_libraries(cleartty_platform PRIVATE Fontconfig::Fontconfig)
elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  find_library(CLEARTTY_CORETEXT CoreText REQUIRED)
  find_library(CLEARTTY_COREFOUNDATION CoreFoundation REQUIRED)
  target_sources(cleartty_platform PRIVATE font_family_darwin.c)
  target_compile_definitions(cleartty_platform PRIVATE _DARWIN_C_SOURCE)
  target_link_libraries(cleartty_platform PRIVATE "${CLEARTTY_CORETEXT}" "${CLEARTTY_COREFOUNDATION}")
endif()
target_link_libraries(cleartty_platform PUBLIC ClearTTY::Common ClearTTY::Font
  PRIVATE $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_platform PROPERTIES EXPORT_NAME Platform FOLDER "ClearTTY")
