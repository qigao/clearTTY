enable_language(RC)
add_library(cleartty_app_settings STATIC settings.c keyboard_win32.c clipboard_win32.c)
target_link_libraries(cleartty_app_settings PUBLIC ClearTTY::Platform ClearTTY::Control PRIVATE user32 cleartty_warnings)
target_compile_features(cleartty_app_settings PUBLIC c_std_11)
target_compile_definitions(cleartty_app_settings PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
set_target_properties(cleartty_app_settings PROPERTIES FOLDER "ClearTTY")
configure_file(resources.rc.in "${CMAKE_CURRENT_BINARY_DIR}/resources.rc" @ONLY)
set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/resources.rc" PROPERTIES
  OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/resource.h")
add_executable(cleartty WIN32 app.c app_components.c hyperlink_open.c "${CMAKE_CURRENT_BINARY_DIR}/resources.rc")
if(MINGW)
  target_link_options(cleartty PRIVATE -municode)
endif()

target_link_libraries(cleartty PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 ole32 user32 gdi32 imm32 comdlg32 comctl32 cleartty_warnings)
target_compile_definitions(cleartty PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
set_target_properties(cleartty PROPERTIES FOLDER "ClearTTY")
# UNKNOWN imported libraries do not contribute their runtime DLL to
# TARGET_RUNTIME_DLLS. Use the selected ABI's pinned port output names.
set(cleartty_vendor_bin "${VCPKG_INSTALLED_DIR}/${VCPKG_TARGET_TRIPLET}/$<$<CONFIG:Debug>:debug/>bin")
if(MINGW)
  set(cleartty_extra_runtimes
    "${cleartty_vendor_bin}/libharfbuzz-0.dll"
    "${cleartty_vendor_bin}/libjpeg-62.dll"
    "${cleartty_vendor_bin}/libbz2.dll"
    "${cleartty_vendor_bin}/libiconv-2.dll")
else()
  set(cleartty_extra_runtimes
    "${cleartty_vendor_bin}/harfbuzz.dll"
    "${cleartty_vendor_bin}/jpeg62.dll"
    "${cleartty_vendor_bin}/bz2$<$<CONFIG:Debug>:d>.dll"
    "${cleartty_vendor_bin}/iconv-2.dll")
endif()
list(APPEND cleartty_extra_runtimes ${CLEARTTY_COMPILER_RUNTIMES})
add_custom_command(TARGET cleartty POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:cleartty> ${cleartty_extra_runtimes} $<TARGET_FILE_DIR:cleartty>
  COMMAND_EXPAND_LISTS VERBATIM)
install(TARGETS cleartty RUNTIME DESTINATION bin COMPONENT Runtime)
add_executable(cleartty-icat icat.c)
if(MINGW)
  target_link_options(cleartty-icat PRIVATE -municode)
endif()
target_compile_definitions(cleartty-icat PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00)
target_link_libraries(cleartty-icat PRIVATE ClearTTY::Platform cleartty_warnings)
set_target_properties(cleartty-icat PROPERTIES FOLDER "ClearTTY")
add_custom_command(TARGET cleartty-icat POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:cleartty-icat>
    ${cleartty_extra_runtimes} $<TARGET_FILE_DIR:cleartty-icat>
  COMMAND_EXPAND_LISTS VERBATIM)
install(TARGETS cleartty-icat RUNTIME DESTINATION bin COMPONENT Runtime)
add_executable(cleartty-config config_check.c)
if(MINGW)
  target_link_options(cleartty-config PRIVATE -municode)
endif()
target_compile_definitions(cleartty-config PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
target_link_libraries(cleartty-config PRIVATE cleartty_app_settings Salts::Unicode cleartty_warnings)
set_target_properties(cleartty-config PROPERTIES FOLDER "ClearTTY")
add_custom_command(TARGET cleartty-config POST_BUILD
  COMMAND ${CMAKE_COMMAND} -E copy_if_different $<TARGET_RUNTIME_DLLS:cleartty-config>
    ${cleartty_extra_runtimes} $<TARGET_FILE_DIR:cleartty-config>
  COMMAND_EXPAND_LISTS VERBATIM)
install(TARGETS cleartty-config RUNTIME DESTINATION bin COMPONENT Runtime)
install(FILES $<TARGET_RUNTIME_DLLS:cleartty> ${cleartty_extra_runtimes} DESTINATION bin COMPONENT Runtime)
install(DIRECTORY "$ENV{SALTS_BASE_ROOT}/share/licenses/" DESTINATION share/cleartty/licenses/SaltsBase COMPONENT Runtime)
install(DIRECTORY "$ENV{CMETA_ROOT}/share/licenses/" DESTINATION share/cleartty/licenses/CMeta COMPONENT Runtime)
install(FILES "${PROJECT_SOURCE_DIR}/assets/fonts/OFL.txt"
  DESTINATION share/cleartty/licenses/JetBrainsMonoNerdFont COMPONENT Runtime)

if(MINGW)
  install(FILES "$ENV{LLVM_MINGW_ROOT}/LICENSE.TXT"
    "$ENV{LLVM_MINGW_ROOT}/x86_64-w64-mingw32/share/mingw32/COPYING.winpthreads.txt"
    "$ENV{LLVM_MINGW_ROOT}/x86_64-w64-mingw32/share/mingw32/COPYING.MinGW-w64-runtime.txt"
    DESTINATION share/cleartty/licenses/llvm-mingw COMPONENT Runtime)
endif()
