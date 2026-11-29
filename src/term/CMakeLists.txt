add_library(cleartty_term STATIC terminal.c render_state.c preedit.c transcript.c session_options.c selection_owner.c navigation_owner.c clipboard_owner.c notification_owner.c)
add_library(ClearTTY::Term ALIAS cleartty_term)
target_include_directories(cleartty_term PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_term PUBLIC c_std_11)
target_link_libraries(cleartty_term PUBLIC ClearTTY::VT PRIVATE $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_term PROPERTIES EXPORT_NAME Term FOLDER "ClearTTY")
