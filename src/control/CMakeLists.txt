find_package(ZLIB CONFIG REQUIRED)
find_package(iniparser 4.3.2 EXACT CONFIG REQUIRED)
add_library(cleartty_control STATIC config.c config_watch.c quick_terminal.c hints.c components.c actions.c input.c vi_input.c keyboard.c palette.c split_layout.c tab_topology.c window_tabs.c window.c window_reaper.c window_registry.c count_budget.c session.c session_registry.c tab_registry.c process.c bootstrap.c workspace.c workspace_capture.c workspace_restore.c workspace_save.c)
add_library(ClearTTY::Control ALIAS cleartty_control)
target_include_directories(cleartty_control PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_control PUBLIC c_std_11)
target_link_libraries(cleartty_control
  PUBLIC ClearTTY::Render Salts::CMeta Salts::Core Salts::Component Salts::CSTL
  PRIVATE ZLIB::ZLIB iniparser-static $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_control PROPERTIES EXPORT_NAME Control FOLDER "ClearTTY")
