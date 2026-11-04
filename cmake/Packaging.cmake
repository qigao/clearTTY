# Package the existing Runtime installation component; never install into the
# user's configured prefix while producing an archive.
if(MSVC)
  # CMake 4.1's system-runtime module misidentifies VS18 as VC143 and can
  # select another VS installation. Admit only the active VsDevCmd payload.
  if(NOT IS_DIRECTORY "$ENV{VCToolsRedistDir}" OR NOT DEFINED ENV{VSCMD_ARG_TGT_ARCH})
    message(FATAL_ERROR "Packaging requires VCToolsRedistDir and VSCMD_ARG_TGT_ARCH from VsDevCmd")
  endif()
  file(TO_CMAKE_PATH "$ENV{VCToolsRedistDir}" runtime_root)
  string(TOLOWER "${CMAKE_C_COMPILER_ARCHITECTURE_ID}" runtime_architecture)
  if(NOT "$ENV{VSCMD_ARG_TGT_ARCH}" STREQUAL runtime_architecture)
    message(FATAL_ERROR "VsDevCmd target architecture does not match the configured compiler")
  endif()
  file(GLOB runtime_directories LIST_DIRECTORIES TRUE
    "${runtime_root}/$ENV{VSCMD_ARG_TGT_ARCH}/Microsoft.*.CRT")
  list(LENGTH runtime_directories runtime_directory_count)
  if(NOT runtime_directory_count EQUAL 1)
    message(FATAL_ERROR "Expected exactly one CRT payload in the selected compiler redistributables")
  endif()
  list(GET runtime_directories 0 runtime_directory)
  file(GLOB runtime_libraries LIST_DIRECTORIES FALSE "${runtime_directory}/*.dll")
  if(NOT EXISTS "${runtime_directory}/vcruntime140.dll" OR NOT EXISTS "${runtime_directory}/msvcp140.dll")
    message(FATAL_ERROR "The selected compiler CRT payload is incomplete")
  endif()
  install(PROGRAMS ${runtime_libraries} DESTINATION bin COMPONENT Runtime)
endif()
install(FILES "${PROJECT_SOURCE_DIR}/docs/PORTABLE.md" "${PROJECT_SOURCE_DIR}/docs/CONFIGURATION.md" DESTINATION . COMPONENT Runtime)
set(CPACK_PACKAGE_NAME ClearTTY)
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "ClearTTY Windows terminal")
set(CPACK_RESOURCE_FILE_LICENSE "${PROJECT_SOURCE_DIR}/LICENSE")
set(cleartty_package_name "ClearTTY-${PROJECT_VERSION}-${CMAKE_SYSTEM_NAME}-${CMAKE_SYSTEM_PROCESSOR}")
set(CPACK_PACKAGE_FILE_NAME "${cleartty_package_name}")
set(CPACK_PACKAGE_DIRECTORY "${PROJECT_BINARY_DIR}/packages")
set(CPACK_GENERATOR ZIP)
set(CPACK_PACKAGE_CHECKSUM SHA256)
set(CPACK_BUILD_CONFIG "${CMAKE_BUILD_TYPE}")
set(CPACK_ARCHIVE_COMPONENT_INSTALL ON)
set(CPACK_COMPONENTS_ALL Runtime)
set(CPACK_COMPONENTS_GROUPING ALL_COMPONENTS_IN_ONE)
set(CPACK_COMPONENT_INCLUDE_TOPLEVEL_DIRECTORY ON)
set(CPACK_PROJECT_CONFIG_FILE "${PROJECT_SOURCE_DIR}/cmake/CPackProjectConfig.cmake")
include(CPack)

if(TARGET cleartty_app_workspace_test)
  if(CLEARTTY_PACKAGE_BUILD_PRESET STREQUAL "")
    message(FATAL_ERROR "Packaging tests require the matching CLEARTTY_PACKAGE_BUILD_PRESET")
  endif()
  cleartty_add_test(cleartty_package_test "${PROJECT_SOURCE_DIR}/tests/package_win32_test.c")
  target_link_libraries(cleartty_package_test PRIVATE ClearTTY::Platform dbghelp user32)
  target_compile_definitions(cleartty_package_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00
    "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\""
    "CLEARTTY_TEST_DUMP_DIR_W=L\"${PROJECT_BINARY_DIR}/Testing/Temporary\""
    "CLEARTTY_CMAKE_PATH=\"${CMAKE_COMMAND}\""
    "CLEARTTY_PACKAGE_NAME=\"${cleartty_package_name}\""
    "CLEARTTY_PACKAGE_ARCHIVE=\"${CPACK_PACKAGE_DIRECTORY}/${cleartty_package_name}.zip\"")
  add_dependencies(cleartty_package_test cleartty)
  add_test(NAME cleartty_package_build
    COMMAND "${CMAKE_COMMAND}" --build --preset "${CLEARTTY_PACKAGE_BUILD_PRESET}")
  set_tests_properties(cleartty_package_build PROPERTIES
    WORKING_DIRECTORY "${PROJECT_SOURCE_DIR}" FIXTURES_SETUP cleartty_archive
    TIMEOUT 90 LABELS "package;e2e")
  set_tests_properties(cleartty_package_test PROPERTIES
    FIXTURES_REQUIRED cleartty_archive TIMEOUT 45 LABELS "package;e2e;gpu")
endif()
