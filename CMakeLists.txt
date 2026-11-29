cmake_minimum_required(VERSION 3.25)

include(CMakeOptions.cmake)
include(cmake/WindowsToolchain.cmake)
project(ClearTTY VERSION 0.1.0 LANGUAGES C)

cleartty_check_windows_compiler()
if(NOT WIN32 AND CLEARTTY_BUILD_APP)
  message(FATAL_ERROR "The native application currently requires Windows; select the headless library profile")
endif()
include(cmake/Sanitizers.cmake)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")
set_property(GLOBAL PROPERTY USE_FOLDERS ON)

# One selected split SDK graph, matching the Stun release baseline.
find_package(SaltsBase 0.1.8 EXACT CONFIG REQUIRED
  PATHS "$ENV{SALTS_BASE_ROOT}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)
find_package(CMeta 0.1.7 EXACT CONFIG REQUIRED
  PATHS "$ENV{CMETA_ROOT}" NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH)

# The vcpkg-selected zlib 1.3.2 config exports ZLIB::ZLIBSTATIC for
# static packages and ZLIB::ZLIB for shared packages. Use CMake FindZLIB
# consistently to express the selected library as the standard ZLIB::ZLIB
# target, visible to every production and test subdirectory.
find_package(ZLIB 1.3.2 EXACT MODULE REQUIRED)

add_library(cleartty_warnings INTERFACE)
if(MSVC)
  target_compile_options(cleartty_warnings INTERFACE /W4 /WX)
else()
  target_compile_options(cleartty_warnings INTERFACE
    -Wall -Wextra -Wpedantic -Wconversion -Werror)
endif()

add_subdirectory(src/common)
add_subdirectory(src/vt)
add_subdirectory(src/term)
add_subdirectory(src/render)
add_subdirectory(src/font)
add_subdirectory(src/control)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux" OR CMAKE_SYSTEM_NAME STREQUAL "Darwin")
  add_subdirectory(src/platform/posix)
endif()
if(WIN32)
  add_subdirectory(src/platform/win32)
  if(CLEARTTY_BUILD_APP)
    add_subdirectory(src/apprt/win32)
  endif()
endif()

# Explicit local launch after the requested build graph. Invoking this target
# through a build preset retains that profile's SDK/vendor runtime environment.
if(WIN32 AND CLEARTTY_BUILD_APP)
  add_custom_target(run-program
    COMMAND "${CMAKE_COMMAND}" -DLOCAL_ACTION=run
      "-DTURBOAGENT_CROSSCOMPILING=${CMAKE_CROSSCOMPILING}"
      -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/RunLocal.cmake"
    WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
    USES_TERMINAL VERBATIM)
  set_target_properties(run-program PROPERTIES FOLDER "ClearTTY/tools")
endif()

include(CTest)
if(BUILD_TESTING AND CLEARTTY_BUILD_TESTS)
  add_subdirectory(tests)
elseif(BUILD_TESTING AND CLEARTTY_BUILD_FUZZERS)
  add_subdirectory(tests/fuzz)
elseif(CLEARTTY_BUILD_FUZZERS)
  message(FATAL_ERROR "The VT fuzz profile requires BUILD_TESTING")
endif()

include(GNUInstallDirs)
include(CMakePackageConfigHelpers)
set(CLEARTTY_INSTALL_CMAKEDIR "${CMAKE_INSTALL_LIBDIR}/cmake/ClearTTY")
configure_package_config_file(
  "${CMAKE_CURRENT_SOURCE_DIR}/cmake/ClearTTYConfig.cmake.in"
  "${CMAKE_CURRENT_BINARY_DIR}/ClearTTYConfig.cmake"
  INSTALL_DESTINATION "${CLEARTTY_INSTALL_CMAKEDIR}")
write_basic_package_version_file(
  "${CMAKE_CURRENT_BINARY_DIR}/ClearTTYConfigVersion.cmake"
  VERSION "${PROJECT_VERSION}"
  COMPATIBILITY SameMajorVersion)
install(DIRECTORY include/ DESTINATION "${CMAKE_INSTALL_INCLUDEDIR}")
set(CLEARTTY_INSTALL_TARGETS
  cleartty_common cleartty_vt cleartty_term cleartty_render cleartty_font
  cleartty_control)
if(WIN32)
  list(APPEND CLEARTTY_INSTALL_TARGETS cleartty_transport cleartty_win32_render)
endif()
if(TARGET cleartty_platform)
  list(APPEND CLEARTTY_INSTALL_TARGETS cleartty_platform)
endif()
if(TARGET cleartty_posix_pty)
  list(APPEND CLEARTTY_INSTALL_TARGETS cleartty_posix_pty cleartty_posix_termio)
endif()
install(TARGETS ${CLEARTTY_INSTALL_TARGETS}
  EXPORT ClearTTYTargets
  ARCHIVE DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  LIBRARY DESTINATION "${CMAKE_INSTALL_LIBDIR}"
  RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}")
install(EXPORT ClearTTYTargets
  FILE ClearTTYTargets.cmake
  NAMESPACE ClearTTY::
  DESTINATION "${CLEARTTY_INSTALL_CMAKEDIR}")
install(FILES
  "${CMAKE_CURRENT_BINARY_DIR}/ClearTTYConfig.cmake"
  "${CMAKE_CURRENT_BINARY_DIR}/ClearTTYConfigVersion.cmake"
  DESTINATION "${CLEARTTY_INSTALL_CMAKEDIR}")
install(FILES LICENSE NOTICE THIRD_PARTY_NOTICES.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty" COMPONENT Runtime)
install(DIRECTORY themes/ DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/themes" COMPONENT Runtime)
install(DIRECTORY keybindings/ DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/keybindings" COMPONENT Runtime)
install(DIRECTORY shell-integration/ DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/shell-integration" COMPONENT Runtime)
install(DIRECTORY examples/ DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/examples" COMPONENT Runtime)
foreach(dependency IN ITEMS glad freetype harfbuzz tre cleartty-conpty libpng zlib bzip2 expat libjpeg-turbo libiconv iniparser aklomp-base64)
  if((dependency STREQUAL "glad" OR dependency STREQUAL "cleartty-conpty") AND NOT WIN32)
    continue()
  endif()
  install(FILES
    "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/${dependency}/copyright"
    DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/${dependency}" COMPONENT Runtime)
endforeach()
install(FILES ports/libjpeg-turbo/instance-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/libjpeg-turbo" COMPONENT Runtime)
install(FILES ports/tre/instance-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/tre" COMPONENT Runtime)
install(FILES ports/harfbuzz/buffer-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/blob-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/face-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/font-plan-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/ot-cache-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/glyf-storage-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/shaping-storage-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/unicode-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/set-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/lookup-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/plan-storage-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/script-plan-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/aat-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/arabic-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/kern-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/cff-dict-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/cff-blend-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/cmap-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/gdef-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/context-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/language-owner-allocator.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES ports/harfbuzz/language-conversion-failure.md
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/harfbuzz" COMPONENT Runtime)
install(FILES "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/share/freetype/variation-allocation-rollback.md"
  DESTINATION "${CMAKE_INSTALL_DATADIR}/cleartty/licenses/freetype" COMPONENT Runtime)

if(CLEARTTY_BUILD_PACKAGE)
  if(NOT WIN32 OR NOT CLEARTTY_BUILD_APP)
    message(FATAL_ERROR "CLEARTTY_BUILD_PACKAGE requires the Windows application")
  endif()
  include(cmake/Packaging.cmake)
endif()
