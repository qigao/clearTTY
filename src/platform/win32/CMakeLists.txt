find_package(glad CONFIG REQUIRED)
find_package(Freetype REQUIRED)
find_package(cleartty-conpty CONFIG REQUIRED)
file(MAKE_DIRECTORY "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}")
configure_file("${cleartty_conpty_host}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/OpenConsole.exe" COPYONLY)
configure_file("${cleartty_conpty_dll}" "${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/conpty.dll" COPYONLY)
install(FILES "${cleartty_conpty_host}" "${cleartty_conpty_dll}" DESTINATION bin COMPONENT Runtime)
# Terminal transport owns the native child, byte I/O and local image source.
# It does not depend on the private WGL renderer or on a GUI/window library.
add_library(cleartty_transport STATIC
  pty_win32.c termio_win32.c image_media_win32.c ../session_native.c ../render_source_native.c)
add_library(ClearTTY::Transport ALIAS cleartty_transport)
target_include_directories(cleartty_transport PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_transport PUBLIC c_std_11)
target_compile_definitions(cleartty_transport PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=NTDDI_WIN10_RS5)
target_link_libraries(cleartty_transport
 PUBLIC ClearTTY::Common ClearTTY::Term Salts::Core CMeta::CMeta
 PRIVATE kernel32 cleartty-conpty::conpty Salts::Unicode
 $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_transport PROPERTIES
  EXPORT_NAME Transport FOLDER "ClearTTY")

# The retiring Windows GL renderer and native render worker live here.
# New hosts can link Platform and Transport without opengl32 or GLAD.
add_library(cleartty_win32_render STATIC render_thread_win32.c gl_renderer_win32.c)
add_library(ClearTTY::Win32Render ALIAS cleartty_win32_render)
target_include_directories(cleartty_win32_render PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_win32_render PUBLIC c_std_11)
target_compile_definitions(cleartty_win32_render PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=NTDDI_WIN10_RS5)
target_link_libraries(cleartty_win32_render
 PUBLIC ClearTTY::Transport ClearTTY::Render ClearTTY::Font Salts::Core
 PRIVATE kernel32 user32 gdi32 opengl32 glad::glad
 $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_win32_render PROPERTIES
  EXPORT_NAME Win32Render FOLDER "ClearTTY")

add_library(cleartty_platform STATIC
  font_discovery.c ../font_file.c file_win32.c file_watch_win32.c system_theme_win32.c backdrop_win32.c hotkeys_win32.c progress_win32.c notification_win32.c drop_win32.c hint_command_win32.c)
add_library(ClearTTY::Platform ALIAS cleartty_platform)
target_include_directories(cleartty_platform PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_platform PUBLIC c_std_11)
target_compile_definitions(cleartty_platform PRIVATE
  WIN32_LEAN_AND_MEAN NOMINMAX
  _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=NTDDI_WIN10_RS5)
target_link_libraries(cleartty_platform
 PUBLIC ClearTTY::Common ClearTTY::Term ClearTTY::Font Salts::Core
 PRIVATE kernel32 advapi32 ktmw32 user32 gdi32 dwmapi shell32 ole32 uuid Freetype::Freetype Salts::Unicode
 $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_platform PROPERTIES
  EXPORT_NAME Platform FOLDER "ClearTTY")
