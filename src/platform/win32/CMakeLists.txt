find_package(glad CONFIG REQUIRED)
find_package(Freetype REQUIRED)
find_package(cleartty-conpty CONFIG REQUIRED)
set(cleartty_gcanvas_source "${PROJECT_SOURCE_DIR}/build/dependencies/gcanvas-0.0.1/gcanvas")
if(NOT EXISTS "${cleartty_gcanvas_source}/font_discovery/discovery.c")
  message(FATAL_ERROR "Restore gCanvas v0.0.1 with slate exec restore-gcanvas")
endif()
add_library(cleartty_gcanvas_fonts STATIC
  "${cleartty_gcanvas_source}/font_discovery/discovery.c"
  "${cleartty_gcanvas_source}/font_discovery/win32.c")
target_include_directories(cleartty_gcanvas_fonts PUBLIC
  "$<BUILD_INTERFACE:${cleartty_gcanvas_source}/include>")
target_link_libraries(cleartty_gcanvas_fonts PRIVATE Freetype::Freetype gdi32)
file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
configure_file("${cleartty_conpty_host}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/OpenConsole.exe" COPYONLY)
configure_file("${cleartty_conpty_dll}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/conpty.dll" COPYONLY)
install(FILES "${cleartty_conpty_host}" "${cleartty_conpty_dll}" DESTINATION bin COMPONENT Runtime)
add_library(cleartty_platform STATIC
  pty_win32.c termio_win32.c render_thread_win32.c gl_renderer_win32.c font_discovery.c file_win32.c file_watch_win32.c system_theme_win32.c backdrop_win32.c hotkeys_win32.c progress_win32.c notification_win32.c drop_win32.c image_media_win32.c hint_command_win32.c)
add_library(ClearTTY::Platform ALIAS cleartty_platform)
target_include_directories(cleartty_platform PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_platform PUBLIC c_std_11)
target_compile_definitions(cleartty_platform PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=NTDDI_WIN10_RS5)
target_link_libraries(cleartty_platform
  PUBLIC ClearTTY::Common ClearTTY::Term ClearTTY::Render ClearTTY::Font Salts::Core
  PRIVATE kernel32 advapi32 ktmw32 user32 gdi32 dwmapi shell32 ole32 uuid opengl32 glad::glad Freetype::Freetype Salts::Unicode
    cleartty-conpty::conpty cleartty_gcanvas_fonts
    $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_platform PROPERTIES
  EXPORT_NAME Platform FOLDER "ClearTTY")
