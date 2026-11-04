find_package(unofficial-tre 0.9.0 CONFIG REQUIRED)
add_library(cleartty_vt STATIC screen.c reflow.c parser.c progress.c notification.c keyboard.c colors.c osc52.c shell_directory.c shell_semantics.c text_navigation.c search.c regex_search.c regex_snapshot.c hyperlink.c plain_hyperlink.c link_snapshot.c grapheme.c image.c)
add_library(ClearTTY::VT ALIAS cleartty_vt)
target_include_directories(cleartty_vt PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_vt PUBLIC c_std_11)
target_link_libraries(cleartty_vt
  PUBLIC ClearTTY::Common Salts::Core Salts::CMeta
  PRIVATE Salts::Unicode Salts::UriParser unofficial::tre::tre $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_vt PROPERTIES EXPORT_NAME VT FOLDER "ClearTTY")

