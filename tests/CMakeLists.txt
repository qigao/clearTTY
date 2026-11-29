function(cleartty_add_test target)
  cmake_parse_arguments(CTY_TEST "NATIVE" "FILTER" "" ${ARGN})
  add_executable(${target} ${CTY_TEST_UNPARSED_ARGUMENTS})
  target_link_libraries(${target} PRIVATE Salts::TinyTest cleartty_warnings)
  target_compile_features(${target} PRIVATE c_std_11)
  if(MSVC)
    # TinyTest's generated suite entry point intentionally accepts the runner
    # context even when an individual suite has no direct use for it.
    target_compile_options(${target} PRIVATE /wd4100)
  endif()
  set_target_properties(${target} PROPERTIES FOLDER "ClearTTY/tests")
  set(test_arguments)
  if(DEFINED CTY_TEST_FILTER)
    list(APPEND test_arguments --filter "${CTY_TEST_FILTER}")
  endif()
  if(CTY_TEST_NATIVE)
    target_sources(${target} PRIVATE native_runner.c)
    target_compile_definitions(${target} PRIVATE TINYTEST_NO_MAIN)
    list(APPEND test_arguments --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/${target}.xml")
  endif()
  add_test(NAME ${target} COMMAND ${target} ${test_arguments})
endfunction()

add_subdirectory(fuzz)
if(TARGET cleartty_platform)
  cleartty_add_test(cleartty_font_asset_file_test font_asset_file_test.c)
  target_link_libraries(cleartty_font_asset_file_test PRIVATE ClearTTY::Platform ClearTTY::Font ClearTTY::Term)
  target_compile_definitions(cleartty_font_asset_file_test PRIVATE
    "CLEARTTY_FONT_REGULAR_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\""
    "CLEARTTY_FONT_BOLD_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Bold.ttf\""
    "CLEARTTY_FONT_DIRECTORY=\"${PROJECT_SOURCE_DIR}/assets/fonts\"")
endif()
if(TARGET cleartty_posix_pty)
  add_executable(cleartty_pty_posix_child pty_posix_child.c)
  target_compile_features(cleartty_pty_posix_child PRIVATE c_std_11)
  target_link_libraries(cleartty_pty_posix_child PRIVATE cleartty_warnings)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(cleartty_pty_posix_child PRIVATE _GNU_SOURCE)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_compile_definitions(cleartty_pty_posix_child PRIVATE _DARWIN_C_SOURCE)
  endif()
  cleartty_add_test(cleartty_pty_posix_test pty_posix_test.c)
  find_package(Threads REQUIRED)
  target_link_libraries(cleartty_pty_posix_test PRIVATE ClearTTY::PosixPTY Threads::Threads)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(cleartty_pty_posix_test PRIVATE _GNU_SOURCE)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_compile_definitions(cleartty_pty_posix_test PRIVATE _DARWIN_C_SOURCE)
  endif()
  target_compile_definitions(cleartty_pty_posix_test PRIVATE
    "CLEARTTY_POSIX_PTY_CHILD=\"$<TARGET_FILE:cleartty_pty_posix_child>\"")
  add_dependencies(cleartty_pty_posix_test cleartty_pty_posix_child)
  set_tests_properties(cleartty_pty_posix_test PROPERTIES TIMEOUT 30)
  cleartty_add_test(cleartty_termio_posix_test termio_posix_test.c)
  target_link_libraries(cleartty_termio_posix_test PRIVATE ClearTTY::PosixTermIO ClearTTY::Control ClearTTY::Render Salts::Core)
  if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    target_compile_definitions(cleartty_termio_posix_test PRIVATE _GNU_SOURCE)
  elseif(CMAKE_SYSTEM_NAME STREQUAL "Darwin")
    target_compile_definitions(cleartty_termio_posix_test PRIVATE _DARWIN_C_SOURCE)
  endif()
  target_compile_definitions(cleartty_termio_posix_test PRIVATE
    "CLEARTTY_POSIX_PTY_CHILD=\"$<TARGET_FILE:cleartty_pty_posix_child>\"")
  add_dependencies(cleartty_termio_posix_test cleartty_pty_posix_child)
  set_tests_properties(cleartty_termio_posix_test PROPERTIES TIMEOUT 30)
endif()
find_package(harfbuzz CONFIG REQUIRED)
cleartty_add_test(cleartty_hb_buffer_allocator_test hb_buffer_allocator_test.c)
target_link_libraries(cleartty_hb_buffer_allocator_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
cleartty_add_test(cleartty_hb_blob_allocator_test hb_blob_allocator_test.c)
target_link_libraries(cleartty_hb_blob_allocator_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
cleartty_add_test(cleartty_hb_face_allocator_test hb_face_allocator_test.c)
target_link_libraries(cleartty_hb_face_allocator_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_face_allocator_test PROPERTIES TIMEOUT 30)
cleartty_add_test(cleartty_hb_font_plan_allocator_test hb_font_plan_allocator_test.c)
target_link_libraries(cleartty_hb_font_plan_allocator_test PRIVATE ClearTTY::Common harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_font_plan_allocator_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft" TIMEOUT 30)
cleartty_add_test(cleartty_hb_ot_cache_allocator_test hb_ot_cache_allocator_test.c)
target_link_libraries(cleartty_hb_ot_cache_allocator_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_ot_cache_allocator_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_shaping_storage_allocator_test hb_shaping_storage_allocator_test.c)
target_link_libraries(cleartty_hb_shaping_storage_allocator_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_shaping_storage_allocator_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_unicode_owner_test hb_unicode_owner_test.c)
target_link_libraries(cleartty_hb_unicode_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_unicode_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_set_owner_test hb_set_owner_test.c)
target_link_libraries(cleartty_hb_set_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_set_owner_test PROPERTIES TIMEOUT 30)
cleartty_add_test(cleartty_hb_lookup_owner_test hb_lookup_owner_test.c)
target_link_libraries(cleartty_hb_lookup_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_lookup_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_plan_storage_test hb_plan_storage_test.c)
target_link_libraries(cleartty_hb_plan_storage_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_plan_storage_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_script_plan_owner_test hb_script_plan_owner_test.c)
target_link_libraries(cleartty_hb_script_plan_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_script_plan_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_aat_owner_test hb_aat_owner_test.c)
target_link_libraries(cleartty_hb_aat_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_aat_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_arabic_owner_test hb_arabic_owner_test.c)
target_link_libraries(cleartty_hb_arabic_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_arabic_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_kern_owner_test hb_kern_owner_test.c)
target_link_libraries(cleartty_hb_kern_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_kern_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_cff_dict_owner_test hb_cff_dict_owner_test.c)
target_link_libraries(cleartty_hb_cff_dict_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_cff_dict_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_cff_blend_owner_test hb_cff_blend_owner_test.c)
target_link_libraries(cleartty_hb_cff_blend_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_cff_blend_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_cmap_owner_test hb_cmap_owner_test.c)
target_link_libraries(cleartty_hb_cmap_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_cmap_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_gdef_owner_test hb_gdef_owner_test.c)
target_link_libraries(cleartty_hb_gdef_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_gdef_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_context_owner_test hb_context_owner_test.c)
target_link_libraries(cleartty_hb_context_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_context_owner_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_hb_language_owner_test hb_language_owner_test.c FILTER "selected process language storage")
target_link_libraries(cleartty_hb_language_owner_test PRIVATE ClearTTY::Common Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_hb_language_owner_test PROPERTIES TIMEOUT 30)
add_test(NAME cleartty_hb_language_standard_test COMMAND cleartty_hb_language_owner_test --filter "independent process language storage")
set_tests_properties(cleartty_hb_language_standard_test PROPERTIES TIMEOUT 30)
cleartty_add_test(cleartty_font_language_test font_language_test.c)
target_link_libraries(cleartty_font_language_test PRIVATE ClearTTY::Font ClearTTY::Term ClearTTY::VT Salts::Core harfbuzz::harfbuzz)
set_tests_properties(cleartty_font_language_test PROPERTIES ENVIRONMENT "HB_FONT_FUNCS=ft;HB_SHAPER_LIST=fallback" TIMEOUT 30)
cleartty_add_test(cleartty_base64_test base64_test.c)
target_link_libraries(cleartty_base64_test PRIVATE ClearTTY::Common Salts::Core)
cleartty_add_test(cleartty_owned_bytes_test owned_bytes_test.c)
target_link_libraries(cleartty_owned_bytes_test PRIVATE ClearTTY::Common)
cleartty_add_test(cleartty_drop_test drop_test.c)
target_link_libraries(cleartty_drop_test PRIVATE ClearTTY::Common)
cleartty_add_test(cleartty_config_file_owner_test config_file_owner_test.c)
target_link_libraries(cleartty_config_file_owner_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_config_storage_test config_storage_test.c)
target_link_libraries(cleartty_config_storage_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_config_diagnostic_test config_diagnostic_test.c)
target_link_libraries(cleartty_config_diagnostic_test PRIVATE ClearTTY::Control)

cleartty_add_test(cleartty_gpu_budget_test gpu_budget_test.c)
target_link_libraries(cleartty_gpu_budget_test PRIVATE ClearTTY::Common Salts::Core)

cleartty_add_test(cleartty_vt_test vt_test.c)
cleartty_add_test(cleartty_shell_directory_test shell_directory_test.c)
cleartty_add_test(cleartty_progress_test progress_test.c)
cleartty_add_test(cleartty_notification_test notification_test.c)
target_link_libraries(cleartty_notification_test PRIVATE ClearTTY::Term)
target_link_libraries(cleartty_progress_test PRIVATE ClearTTY::Term)
target_link_libraries(cleartty_shell_directory_test PRIVATE ClearTTY::VT)
cleartty_add_test(cleartty_shell_semantics_test shell_semantics_test.c)
target_link_libraries(cleartty_shell_semantics_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_text_navigation_test text_navigation_test.c)
target_link_libraries(cleartty_text_navigation_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_browse_cursor_test browse_cursor_test.c)
target_link_libraries(cleartty_browse_cursor_test PRIVATE ClearTTY::Term)
find_package(JPEG REQUIRED)
find_package(BZip2 1.0.8 REQUIRED)
cleartty_add_test(cleartty_raster_codec_test raster_codec_test.c)
cleartty_add_test(cleartty_jpeg_allocator_test jpeg_allocator_test.c)
target_link_libraries(cleartty_jpeg_allocator_test PRIVATE ClearTTY::Common JPEG::JPEG ZLIB::ZLIB)
cleartty_add_test(cleartty_image_sender_test image_sender_test.c)
target_link_libraries(cleartty_image_sender_test PRIVATE ClearTTY::Render JPEG::JPEG ZLIB::ZLIB)
target_link_libraries(cleartty_raster_codec_test PRIVATE ClearTTY::Common JPEG::JPEG ZLIB::ZLIB)
target_link_libraries(cleartty_vt_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_image_test image_test.c)
target_link_libraries(cleartty_image_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_media_allocation_test media_allocation_test.c)
target_link_libraries(cleartty_media_allocation_test PRIVATE ClearTTY::Render JPEG::JPEG ZLIB::ZLIB)
cleartty_add_test(cleartty_font_colrv1_test font_colrv1_test.c)
target_link_libraries(cleartty_font_colrv1_test PRIVATE ClearTTY::Font harfbuzz::harfbuzz)
cleartty_add_test(cleartty_font_svg_test font_svg_test.c)
target_link_libraries(cleartty_font_svg_test PRIVATE ClearTTY::Font harfbuzz::harfbuzz ZLIB::ZLIB JPEG::JPEG)
cleartty_add_test(cleartty_font_svg_marker_test font_svg_marker_test.c)
target_link_libraries(cleartty_font_svg_marker_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)
cleartty_add_test(cleartty_font_svg_color_test font_svg_color_test.c)
target_link_libraries(cleartty_font_svg_color_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)
cleartty_add_test(cleartty_font_svg_mask_test font_svg_mask_test.c)
target_link_libraries(cleartty_font_svg_mask_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz ZLIB::ZLIB JPEG::JPEG)
cleartty_add_test(cleartty_font_svg_vector_test font_svg_vector_test.c)
target_link_libraries(cleartty_font_svg_vector_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz ZLIB::ZLIB)
cleartty_add_test(cleartty_font_svg_join_test font_svg_join_test.c)
target_link_libraries(cleartty_font_svg_join_test PRIVATE ClearTTY::Font harfbuzz::harfbuzz ZLIB::ZLIB)
cleartty_add_test(cleartty_font_svg_arcs_test font_svg_arcs_test.c)
target_link_libraries(cleartty_font_svg_arcs_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz ZLIB::ZLIB)
cleartty_add_test(cleartty_font_svg_region_test font_svg_region_test.c)
target_link_libraries(cleartty_font_svg_region_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz CMeta::CMeta)
cleartty_add_test(cleartty_font_svg_tiles_test font_svg_tiles_test.c)
cleartty_add_test(cleartty_font_svg_math_test font_svg_math_test.c)
cleartty_add_test(cleartty_font_source_test font_source_test.c)
cleartty_add_test(cleartty_font_bdf_test font_bdf_test.c)
target_link_libraries(cleartty_font_bdf_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)
cleartty_add_test(cleartty_font_charset_test font_charset_test.c)
target_link_libraries(cleartty_font_charset_test PRIVATE ClearTTY::Font)
target_link_libraries(cleartty_font_source_test PRIVATE ClearTTY::Font ZLIB::ZLIB BZip2::BZip2)
cleartty_add_test(cleartty_font_svg_linear_test font_svg_linear_test.c)
target_link_libraries(cleartty_font_svg_linear_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)
target_link_libraries(cleartty_font_svg_math_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)
target_link_libraries(cleartty_font_svg_tiles_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)
cleartty_add_test(cleartty_font_svg_bounds_test font_svg_bounds_test.c)
target_link_libraries(cleartty_font_svg_bounds_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz)

cleartty_add_test(cleartty_vt_modes_test vt_modes_test.c)
target_link_libraries(cleartty_vt_modes_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_vt_color_test vt_color_test.c)
target_link_libraries(cleartty_vt_color_test PRIVATE ClearTTY::Term Salts::Core)
target_compile_definitions(cleartty_vt_color_test PRIVATE
  "CLEARTTY_X11_COLORS_PATH=\"${PROJECT_SOURCE_DIR}/assets/colors/x11-rgb.txt\"")

cleartty_add_test(cleartty_vt_reply_test vt_reply_test.c)
target_link_libraries(cleartty_vt_reply_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_synchronized_output_test synchronized_output_test.c)
target_link_libraries(cleartty_synchronized_output_test PRIVATE ClearTTY::Term)
set_tests_properties(cleartty_synchronized_output_test PROPERTIES LABELS headless)
cleartty_add_test(cleartty_osc52_test osc52_test.c)
target_link_libraries(cleartty_osc52_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_vt_charset_test vt_charset_test.c)
target_link_libraries(cleartty_vt_charset_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_vt_tab_reset_test vt_tab_reset_test.c)
target_link_libraries(cleartty_vt_tab_reset_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_vt_title_test vt_title_test.c)
target_link_libraries(cleartty_vt_title_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_hyperlink_test hyperlink_test.c)
target_link_libraries(cleartty_hyperlink_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_link_table_allocation_test link_table_allocation_test.c)
target_link_libraries(cleartty_link_table_allocation_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_link_snapshot_test link_snapshot_test.c)
target_link_libraries(cleartty_link_snapshot_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_preedit_test preedit_test.c)
target_link_libraries(cleartty_preedit_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_history_test history_test.c)
target_link_libraries(cleartty_history_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_transcript_test transcript_test.c)
target_link_libraries(cleartty_transcript_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_screen_allocation_test screen_allocation_test.c)
target_link_libraries(cleartty_screen_allocation_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_reflow_test reflow_test.c)
target_link_libraries(cleartty_reflow_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_selection_test selection_test.c)
target_link_libraries(cleartty_selection_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_search_test search_test.c)
target_link_libraries(cleartty_search_test PRIVATE ClearTTY::Term)
cleartty_add_test(cleartty_regex_matches_test regex_matches_test.c)
target_link_libraries(cleartty_regex_matches_test PRIVATE ClearTTY::Term)
find_package(unofficial-tre 0.9.0 CONFIG REQUIRED)
cleartty_add_test(cleartty_tre_allocator_test tre_allocator_test.c)
target_link_libraries(cleartty_tre_allocator_test PRIVATE ClearTTY::Common unofficial::tre::tre)
cleartty_add_test(cleartty_regex_snapshot_test regex_snapshot_test.c)
target_link_libraries(cleartty_regex_snapshot_test PRIVATE ClearTTY::Term)

cleartty_add_test(cleartty_render_test render_test.c)
target_link_libraries(cleartty_render_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_scene_test render_scene_test.c)
target_link_libraries(cleartty_render_scene_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_pipeline_test render_pipeline_test.c)
target_link_libraries(cleartty_render_pipeline_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_allocation_test render_allocation_test.c)
target_link_libraries(cleartty_render_allocation_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_barrier_test render_barrier_test.c)
target_link_libraries(cleartty_render_barrier_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_worker_test render_worker_test.c)
target_link_libraries(cleartty_render_worker_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_request_test render_request_test.c)
target_link_libraries(cleartty_render_request_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_render_frame_test render_frame_test.c)
target_link_libraries(cleartty_render_frame_test PRIVATE ClearTTY::Render)
cleartty_add_test(cleartty_glyph_batch_test glyph_batch_test.c)
target_link_libraries(cleartty_glyph_batch_test PRIVATE ClearTTY::Render)

cleartty_add_test(cleartty_grapheme_test grapheme_test.c)
target_link_libraries(cleartty_grapheme_test PRIVATE ClearTTY::Render)

cleartty_add_test(cleartty_window_registry_test window_registry_test.c)
target_link_libraries(cleartty_window_registry_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_bootstrap_test bootstrap_test.c)
target_link_libraries(cleartty_bootstrap_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_config_test config_test.c)
cleartty_add_test(cleartty_quick_terminal_test quick_terminal_test.c)
target_link_libraries(cleartty_quick_terminal_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_config_watch_test config_watch_test.c)
target_link_libraries(cleartty_config_watch_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_config_source_test config_source_test.c)
target_link_libraries(cleartty_config_source_test PRIVATE ClearTTY::Control)
target_compile_definitions(cleartty_config_source_test PRIVATE
  "CLEARTTY_THEME_DIR=\"${PROJECT_SOURCE_DIR}/themes\""
  "CLEARTTY_HINTS_PATH=\"${PROJECT_SOURCE_DIR}/examples/hints.ini\"")
cleartty_add_test(cleartty_workspace_test workspace_test.c)
cleartty_add_test(cleartty_workspace_capture_test workspace_capture_test.c)
target_link_libraries(cleartty_workspace_capture_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_workspace_restore_test workspace_restore_test.c)
target_link_libraries(cleartty_workspace_restore_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_workspace_save_test workspace_save_test.c)
target_link_libraries(cleartty_workspace_save_test PRIVATE ClearTTY::Control)
target_link_libraries(cleartty_workspace_test PRIVATE ClearTTY::Control ZLIB::ZLIB)
cleartty_add_test(cleartty_workspace_storage_test workspace_storage_test.c)
target_link_libraries(cleartty_workspace_storage_test PRIVATE ClearTTY::Control)
target_link_libraries(cleartty_config_test PRIVATE ClearTTY::Control)
target_compile_definitions(cleartty_config_test PRIVATE
  "CLEARTTY_EXAMPLE_CONFIG_PATH=\"${PROJECT_SOURCE_DIR}/examples/cleartty.ini\""
  "CLEARTTY_EXAMPLE_KEYS_PATH=\"${PROJECT_SOURCE_DIR}/examples/cleartty.keys\"")

cleartty_add_test(cleartty_font_test font_test.c)
cleartty_add_test(cleartty_font_cache_test font_cache_test.c)
target_link_libraries(cleartty_font_cache_test PRIVATE ClearTTY::Common CMeta::CSTL)
cleartty_add_test(cleartty_font_chain_test font_chain_test.c)
cleartty_add_test(cleartty_font_shared_blob_test font_shared_blob_test.c)
target_link_libraries(cleartty_font_shared_blob_test PRIVATE ClearTTY::Font harfbuzz::harfbuzz)
set_tests_properties(cleartty_font_shared_blob_test PROPERTIES ENVIRONMENT "HB_SHAPER_LIST=fallback")
cleartty_add_test(cleartty_font_svg_allocation_test font_svg_allocation_test.c)
target_link_libraries(cleartty_font_svg_allocation_test PRIVATE ClearTTY::Font Freetype::Freetype harfbuzz::harfbuzz ZLIB::ZLIB)
target_link_libraries(cleartty_font_chain_test PRIVATE ClearTTY::Font harfbuzz::harfbuzz)
target_link_libraries(cleartty_font_test PRIVATE ClearTTY::Font)

cleartty_add_test(cleartty_control_test control_test.c)
target_link_libraries(cleartty_control_test PRIVATE ClearTTY::Control)

cleartty_add_test(cleartty_actions_test actions_test.c)
target_link_libraries(cleartty_actions_test PRIVATE ClearTTY::Control)

cleartty_add_test(cleartty_input_test input_test.c)
target_link_libraries(cleartty_input_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_vi_input_test vi_input_test.c)
target_link_libraries(cleartty_vi_input_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_keyboard_protocol_test keyboard_protocol_test.c)
target_link_libraries(cleartty_keyboard_protocol_test PRIVATE ClearTTY::Control)
set_tests_properties(cleartty_keyboard_protocol_test PROPERTIES LABELS headless)
cleartty_add_test(cleartty_keyboard_modes_test keyboard_modes_test.c)
target_link_libraries(cleartty_keyboard_modes_test PRIVATE ClearTTY::Term)
set_tests_properties(cleartty_keyboard_modes_test PROPERTIES LABELS headless)
cleartty_add_test(cleartty_keybindings_test keybindings_test.c)
target_link_libraries(cleartty_keybindings_test PRIVATE ClearTTY::Control Salts::Core)
target_compile_definitions(cleartty_keybindings_test PRIVATE "CLEARTTY_KEYS_DIR=\"${PROJECT_SOURCE_DIR}/keybindings\"")

cleartty_add_test(cleartty_palette_test palette_test.c)
target_link_libraries(cleartty_palette_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_tab_topology_test tab_topology_test.c)
target_link_libraries(cleartty_tab_topology_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_window_tabs_test window_tabs_test.c)
target_link_libraries(cleartty_window_tabs_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_session_test session_test.c)
cleartty_add_test(cleartty_hints_test hints_test.c)
target_link_libraries(cleartty_hints_test PRIVATE ClearTTY::Control)
target_link_libraries(cleartty_session_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_session_registry_test session_registry_test.c)
target_link_libraries(cleartty_session_registry_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_tab_registry_test tab_registry_test.c)
target_link_libraries(cleartty_tab_registry_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_count_budget_test count_budget_test.c)
target_link_libraries(cleartty_count_budget_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_window_test window_test.c)
target_link_libraries(cleartty_window_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_window_reaper_test window_reaper_test.c)
target_link_libraries(cleartty_window_reaper_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_process_test process_test.c)
target_link_libraries(cleartty_process_test PRIVATE ClearTTY::Control)
cleartty_add_test(cleartty_split_layout_test split_layout_test.c)
target_link_libraries(cleartty_split_layout_test PRIVATE ClearTTY::Control)

if(WIN32)
  add_executable(cleartty_native_runner_fixture native_runner_fixture.c native_runner.c)
  target_link_libraries(cleartty_native_runner_fixture PRIVATE Salts::TinyTest cleartty_warnings)
  target_compile_features(cleartty_native_runner_fixture PRIVATE c_std_11)
  target_compile_definitions(cleartty_native_runner_fixture PRIVATE TINYTEST_NO_MAIN)
  if(MSVC)
    target_compile_options(cleartty_native_runner_fixture PRIVATE /wd4100)
  endif()
  set_target_properties(cleartty_native_runner_fixture PROPERTIES FOLDER "ClearTTY/tests")
  cleartty_add_test(cleartty_native_runner_test native_runner_test.c)
  target_link_libraries(cleartty_native_runner_test PRIVATE Salts::Core)
  target_compile_definitions(cleartty_native_runner_test PRIVATE
    "CLEARTTY_NATIVE_RUNNER_FIXTURE=\"$<TARGET_FILE:cleartty_native_runner_fixture>\"")
  add_dependencies(cleartty_native_runner_test cleartty_native_runner_fixture)
  set_tests_properties(cleartty_native_runner_test PROPERTIES TIMEOUT 30)
  if(CLEARTTY_BUILD_APP)
    cleartty_add_test(cleartty_config_check_test config_check_test.c)
    target_link_libraries(cleartty_config_check_test PRIVATE cleartty_app_settings Salts::Unicode harfbuzz::harfbuzz ZLIB::ZLIB)
    target_compile_definitions(cleartty_config_check_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      "CLEARTTY_CONFIG_CHECK_PATH=\"$<TARGET_FILE:cleartty-config>\""
      "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
    add_dependencies(cleartty_config_check_test cleartty-config)
    set_tests_properties(cleartty_config_check_test PROPERTIES TIMEOUT 90)
  endif()
  cleartty_add_test(cleartty_win32_file_test file_win32_test.c)
  cleartty_add_test(cleartty_checkpoint_test checkpoint_win32_test.c)
  target_link_libraries(cleartty_checkpoint_test PRIVATE ClearTTY::Platform advapi32)
  target_compile_definitions(cleartty_checkpoint_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    _WIN32_WINNT=0x0A00 WINVER=0x0A00 "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
  set_tests_properties(cleartty_checkpoint_test PROPERTIES TIMEOUT 20)
  target_link_libraries(cleartty_win32_file_test PRIVATE ClearTTY::Platform)
  target_compile_definitions(cleartty_win32_file_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
  find_package(glad CONFIG REQUIRED)
  find_package(Freetype REQUIRED)
  find_package(harfbuzz CONFIG REQUIRED)
  cleartty_add_test(cleartty_font_bitmap_test font_bitmap_test.c)
  target_link_libraries(cleartty_font_bitmap_test PRIVATE ClearTTY::Platform Freetype::Freetype harfbuzz::harfbuzz ZLIB::ZLIB BZip2::BZip2)
  target_compile_definitions(cleartty_font_bitmap_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
  cleartty_add_test(cleartty_font_charset_allocation_test font_charset_allocation_test.c)
  target_link_libraries(cleartty_font_charset_allocation_test PRIVATE ClearTTY::Platform Freetype::Freetype harfbuzz::harfbuzz ZLIB::ZLIB BZip2::BZip2)
  target_compile_definitions(cleartty_font_charset_allocation_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
  cleartty_add_test(cleartty_font_axes_test font_axes_test.c)
  target_link_libraries(cleartty_font_axes_test PRIVATE ClearTTY::Font ClearTTY::Control
 Freetype::Freetype harfbuzz::harfbuzz)
  target_compile_definitions(cleartty_font_axes_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_tests_properties(cleartty_font_axes_test PROPERTIES TIMEOUT 30)
  cleartty_add_test(cleartty_font_discovery_test font_discovery_test.c)
  target_link_libraries(cleartty_font_discovery_test PRIVATE ClearTTY::Platform Freetype::Freetype)
  target_compile_definitions(cleartty_font_discovery_test PRIVATE
    "CLEARTTY_CHAIN_PRIMARY_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\"")
  cleartty_add_test(cleartty_font_raster_test font_raster_test.c)
  cleartty_add_test(cleartty_font_emoji_test font_emoji_test.c)
  target_link_libraries(cleartty_font_emoji_test PRIVATE ClearTTY::Font Salts::Core Freetype::Freetype harfbuzz::harfbuzz)
  target_compile_definitions(cleartty_font_emoji_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_tests_properties(cleartty_font_emoji_test PROPERTIES TIMEOUT 30)
  target_compile_definitions(cleartty_font_raster_test PRIVATE
    "CLEARTTY_BOLD_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Bold.ttf\"")
  target_link_libraries(cleartty_font_raster_test PRIVATE ClearTTY::Font Salts::Core Freetype::Freetype)
  target_compile_definitions(cleartty_font_raster_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_definitions(cleartty_font_raster_test PRIVATE
    "CLEARTTY_SYMBOLS_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf\""
    "CLEARTTY_NERD_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\"")
  set_tests_properties(cleartty_font_raster_test PROPERTIES TIMEOUT 30)

  cleartty_add_test(cleartty_font_golden_test font_golden_test.c)
  target_link_libraries(cleartty_font_golden_test PRIVATE ClearTTY::Font Salts::Core Freetype::Freetype
 ole32 windowscodecs uuid bcrypt)
  target_compile_definitions(cleartty_font_golden_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_UNPATCHED_FONT_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/JetBrainsMonoNoNF-Regular.ttf\""
    "CLEARTTY_NERD_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\""
    "CLEARTTY_SYMBOLS_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf\""
    "CLEARTTY_GOLDEN_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/golden\""
    "CLEARTTY_GOLDEN_OUTPUT=\"${PROJECT_BINARY_DIR}/Testing/Temporary/nf-golden\"")
  file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/Testing/Temporary/nf-golden")
  set_tests_properties(cleartty_font_golden_test PROPERTIES TIMEOUT 30 LABELS golden)
  cleartty_add_test(cleartty_render_golden_test render_golden_test.c)
  target_link_libraries(cleartty_render_golden_test PRIVATE ClearTTY::Render Salts::Core
 Freetype::Freetype harfbuzz::harfbuzz ole32 windowscodecs uuid bcrypt)
  target_compile_definitions(cleartty_render_golden_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_RENDER_FONT=\"${CMAKE_CURRENT_SOURCE_DIR}/data/JetBrainsMonoNoNF-Regular.ttf\""
    "CLEARTTY_RENDER_GOLDEN=\"${CMAKE_CURRENT_SOURCE_DIR}/data/golden\""
    "CLEARTTY_RENDER_OUTPUT=\"${PROJECT_BINARY_DIR}/Testing/Temporary/render-golden\"")
  file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/Testing/Temporary/render-golden")
  set_tests_properties(cleartty_render_golden_test PROPERTIES TIMEOUT 30 LABELS "headless;golden")

  add_executable(cleartty_pty_child pty_child.c)
  cleartty_add_test(cleartty_file_watch_test file_watch_test.c)
  target_link_libraries(cleartty_file_watch_test PRIVATE ClearTTY::Platform)
  target_compile_definitions(cleartty_file_watch_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_WATCH_TEST_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
  set_tests_properties(cleartty_file_watch_test PROPERTIES TIMEOUT 20)
  cleartty_add_test(cleartty_backdrop_test NATIVE backdrop_win32_test.c)
  target_link_libraries(cleartty_backdrop_test PRIVATE ClearTTY::Platform dwmapi)
  target_compile_definitions(cleartty_backdrop_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_tests_properties(cleartty_backdrop_test PROPERTIES TIMEOUT 20 LABELS "desktop;e2e")
  cleartty_add_test(cleartty_hotkeys_test NATIVE hotkeys_win32_test.c)
  cleartty_add_test(cleartty_progress_win32_test NATIVE progress_win32_test.c)
  cleartty_add_test(cleartty_notification_queue_test notification_queue_test.c)
  cleartty_add_test(cleartty_drop_win32_test drop_win32_test.c)
  target_link_libraries(cleartty_drop_win32_test PRIVATE ClearTTY::Platform)
  target_compile_definitions(cleartty_drop_win32_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  target_link_libraries(cleartty_notification_queue_test PRIVATE ClearTTY::Transport)
  cleartty_add_test(cleartty_notification_win32_test NATIVE notification_win32_test.c)
  target_link_libraries(cleartty_notification_win32_test PRIVATE ClearTTY::Platform)
  target_compile_definitions(cleartty_notification_win32_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  set_tests_properties(cleartty_notification_win32_test PROPERTIES TIMEOUT 20 LABELS "desktop;e2e")
  target_link_libraries(cleartty_progress_win32_test PRIVATE ClearTTY::Platform ole32 uuid)
  target_compile_definitions(cleartty_progress_win32_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  set_tests_properties(cleartty_progress_win32_test PROPERTIES TIMEOUT 20 LABELS "e2e")
  target_link_libraries(cleartty_hotkeys_test PRIVATE ClearTTY::Platform)
  target_compile_definitions(cleartty_hotkeys_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  set_tests_properties(cleartty_hotkeys_test PROPERTIES TIMEOUT 20 LABELS "desktop;e2e")
  target_compile_features(cleartty_pty_child PRIVATE c_std_11)
  target_compile_definitions(cleartty_pty_child PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_link_libraries(cleartty_pty_child PRIVATE cleartty_warnings shell32)
  set_target_properties(cleartty_pty_child PROPERTIES FOLDER "ClearTTY/tests")
  cleartty_add_test(cleartty_hint_command_test hint_command_test.c)
  target_link_libraries(cleartty_hint_command_test PRIVATE ClearTTY::Platform ClearTTY::Control)
  target_compile_definitions(cleartty_hint_command_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_hint_command_test cleartty_pty_child)
  set_tests_properties(cleartty_hint_command_test PROPERTIES TIMEOUT 20 LABELS headless)

  cleartty_add_test(cleartty_image_media_test image_media_test.c)
  target_link_libraries(cleartty_image_media_test PRIVATE ClearTTY::Transport)
  if(TARGET cleartty-icat)
    target_compile_definitions(cleartty_image_media_test PRIVATE
      "CLEARTTY_ICAT_PATH=\"$<TARGET_FILE:cleartty-icat>\"")
    add_dependencies(cleartty_image_media_test cleartty-icat)
  endif()
  target_compile_definitions(cleartty_image_media_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\""
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_image_media_test cleartty_pty_child)
  set_tests_properties(cleartty_image_media_test PROPERTIES TIMEOUT 15)

  cleartty_add_test(cleartty_pty_test pty_test.c)
  target_link_libraries(cleartty_pty_test PRIVATE ClearTTY::Transport)
  target_compile_definitions(cleartty_pty_test PRIVATE
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_pty_test cleartty_pty_child)
  set_tests_properties(cleartty_pty_test PROPERTIES TIMEOUT 15)

  cleartty_add_test(cleartty_native_session_test native_session_test.c)
  target_link_libraries(cleartty_native_session_test PRIVATE ClearTTY::Transport ClearTTY::Control)
  target_compile_definitions(cleartty_native_session_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_native_session_test cleartty_pty_child)
  set_tests_properties(cleartty_native_session_test PROPERTIES TIMEOUT 20 LABELS "headless;conpty")

  cleartty_add_test(cleartty_termio_test termio_test.c)
  cleartty_add_test(cleartty_progress_session_test progress_session_test.c)
  cleartty_add_test(cleartty_notification_session_test notification_session_test.c)
  target_link_libraries(cleartty_notification_session_test PRIVATE ClearTTY::Transport)
  target_compile_definitions(cleartty_notification_session_test PRIVATE
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_notification_session_test cleartty_pty_child)
  set_tests_properties(cleartty_notification_session_test PROPERTIES TIMEOUT 10)
  target_link_libraries(cleartty_progress_session_test PRIVATE ClearTTY::Transport)
  target_compile_definitions(cleartty_progress_session_test PRIVATE
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_progress_session_test cleartty_pty_child)
  set_tests_properties(cleartty_progress_session_test PROPERTIES TIMEOUT 10)
  target_link_libraries(cleartty_termio_test PRIVATE ClearTTY::Transport ClearTTY::Control)
  target_compile_definitions(cleartty_termio_test PRIVATE
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_termio_test cleartty_pty_child)
  # The205-case real-child matrix reached202 cases at the old15s suite limit.
  # Keep the suite bounded while allowing complete construction/join coverage.
  set_tests_properties(cleartty_termio_test PROPERTIES TIMEOUT 30)

  find_program(CLEARTTY_TEST_PWSH NAMES pwsh REQUIRED)
  cleartty_add_test(cleartty_powershell_test powershell_test.c)
  target_link_libraries(cleartty_powershell_test PRIVATE ClearTTY::Transport ClearTTY::Control)
  target_compile_definitions(cleartty_powershell_test PRIVATE
    "CLEARTTY_TEST_PWSH=\"${CLEARTTY_TEST_PWSH}\""
    "CLEARTTY_POWERSHELL_FIXTURE=\"${CMAKE_CURRENT_SOURCE_DIR}/data/powershell_bootstrap.ps1\""
    "CLEARTTY_POWERSHELL_INTEGRATION=\"${PROJECT_SOURCE_DIR}/shell-integration/powershell/cleartty.ps1\""
    "CLEARTTY_POWERSHELL_OUTPUT=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
  set_tests_properties(cleartty_powershell_test PROPERTIES TIMEOUT 60 LABELS "shell;headless")

  cleartty_add_test(cleartty_render_thread_test render_thread_test.c)
  target_link_libraries(cleartty_render_thread_test PRIVATE ClearTTY::Transport ClearTTY::Render)
  target_compile_definitions(cleartty_render_thread_test PRIVATE
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
  add_dependencies(cleartty_render_thread_test cleartty_pty_child)
  set_tests_properties(cleartty_render_thread_test PROPERTIES TIMEOUT 15)

  cleartty_add_test(cleartty_gl_renderer_test gl_renderer_test.c)
  cleartty_add_test(cleartty_gl_gpu_budget_test gl_gpu_budget_test.c)
  cleartty_add_test(cleartty_gl_allocation_test gl_allocation_test.c)
  target_link_libraries(cleartty_gl_allocation_test PRIVATE ClearTTY::Win32Render ClearTTY::Platform harfbuzz::harfbuzz)
  target_compile_definitions(cleartty_gl_allocation_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_tests_properties(cleartty_gl_allocation_test PROPERTIES TIMEOUT 20 LABELS headless)
  target_link_libraries(cleartty_gl_gpu_budget_test PRIVATE ClearTTY::Win32Render ClearTTY::Platform glad::glad)
  target_compile_definitions(cleartty_gl_gpu_budget_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  set_tests_properties(cleartty_gl_gpu_budget_test PROPERTIES TIMEOUT 45 LABELS gpu)
  cleartty_add_test(cleartty_gl_transparency_test NATIVE FILTER "alpha raster and native-output pixels:" gl_transparency_test.c)
  target_link_libraries(cleartty_gl_transparency_test PRIVATE ClearTTY::Win32Render ClearTTY::Platform glad::glad)
  target_compile_definitions(cleartty_gl_transparency_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00 WINVER=0x0A00)
  set_tests_properties(cleartty_gl_transparency_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_desktop_transparency_test COMMAND cleartty_gl_transparency_test --filter "desktop alpha composition:"
    --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_desktop_transparency_test.xml")
  set_tests_properties(cleartty_desktop_transparency_test PROPERTIES TIMEOUT 30 LABELS "gpu;desktop;e2e")
  target_link_libraries(cleartty_gl_renderer_test PRIVATE ClearTTY::Win32Render ClearTTY::Platform glad::glad harfbuzz::harfbuzz ZLIB::ZLIB BZip2::BZip2 JPEG::JPEG)
  target_compile_definitions(cleartty_gl_renderer_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
  target_compile_definitions(cleartty_gl_renderer_test PRIVATE
    "CLEARTTY_SYMBOLS_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf\""
    "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\""
    "CLEARTTY_NERD_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\"")
  add_dependencies(cleartty_gl_renderer_test cleartty_pty_child)
  # Full SVG/bitmap matrices reached180s while still executing later cases.
  # Keep headroom for the expanded readback/presentation matrices and all assertions.
  set_tests_properties(cleartty_gl_renderer_test PROPERTIES TIMEOUT 240 LABELS gpu)
  add_test(NAME cleartty_font_styles_gpu_test COMMAND cleartty_gl_renderer_test --filter "extended SGR")
  set_tests_properties(cleartty_font_styles_gpu_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_dynamic_colors_gpu_test COMMAND cleartty_gl_renderer_test --filter "dynamic OSC")
  set_tests_properties(cleartty_dynamic_colors_gpu_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_live_theme_gpu_test COMMAND cleartty_gl_renderer_test --filter "live configured theme")
  set_tests_properties(cleartty_live_theme_gpu_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_synchronized_output_gpu_test COMMAND cleartty_gl_renderer_test --filter "synchronized output pixels")
  set_tests_properties(cleartty_synchronized_output_gpu_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_font_coverage_gpu_test COMMAND cleartty_gl_renderer_test
    --filter "replaces the Chinese primary atlas")
  set_tests_properties(cleartty_font_coverage_gpu_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_image_layers_gpu_test COMMAND cleartty_gl_renderer_test --filter "Kitty")
  set_tests_properties(cleartty_image_layers_gpu_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_cursor_theme_test COMMAND cleartty_gl_renderer_test --filter "configured cursor")
  set_tests_properties(cleartty_cursor_theme_test PROPERTIES TIMEOUT 30 LABELS gpu)
  add_test(NAME cleartty_svg_math_gpu_test COMMAND cleartty_gl_renderer_test --filter "renders SVG constant and used length math")
  set_tests_properties(cleartty_svg_math_gpu_test PROPERTIES TIMEOUT 120 LABELS gpu)
  cleartty_add_test(cleartty_gl_golden_test gl_golden_test.c)
  target_link_libraries(cleartty_gl_golden_test PRIVATE ClearTTY::Win32Render ClearTTY::Platform
 ole32 windowscodecs uuid opengl32)
  target_compile_definitions(cleartty_gl_golden_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
    "CLEARTTY_GPU_FONT=\"${CMAKE_CURRENT_SOURCE_DIR}/data/JetBrainsMonoNoNF-Regular.ttf\""
    "CLEARTTY_GPU_SYMBOLS=\"${PROJECT_SOURCE_DIR}/assets/fonts/SymbolsOnly/SymbolsNerdFont-Regular.ttf\""
    "CLEARTTY_GPU_GOLDEN=\"${CMAKE_CURRENT_SOURCE_DIR}/data/golden\""
    "CLEARTTY_GPU_OUTPUT=\"${PROJECT_BINARY_DIR}/Testing/Temporary/gl-golden\"")
  file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/Testing/Temporary/gl-golden")
  set_tests_properties(cleartty_gl_golden_test PROPERTIES TIMEOUT 30 LABELS "gpu;golden")
  if(CLEARTTY_BUILD_APP)
    cleartty_add_test(cleartty_app_components_test app_components_test.c
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c")
    target_link_libraries(cleartty_app_components_test PRIVATE cleartty_app_settings ClearTTY::Win32Render)
    cleartty_add_test(cleartty_keyboard_win32_test keyboard_win32_test.c)
    target_link_libraries(cleartty_keyboard_win32_test PRIVATE cleartty_app_settings)
    target_compile_definitions(cleartty_keyboard_win32_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    cleartty_add_test(cleartty_clipboard_win32_test clipboard_win32_test.c)
    target_link_libraries(cleartty_clipboard_win32_test PRIVATE cleartty_app_settings)
    target_compile_definitions(cleartty_clipboard_win32_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    cleartty_add_test(cleartty_native_text_scratch_test native_text_scratch_test.c)
    target_link_libraries(cleartty_native_text_scratch_test PRIVATE ClearTTY::Control user32)
    target_compile_definitions(cleartty_native_text_scratch_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    cleartty_add_test(cleartty_app_startup_test NATIVE FILTER "startup cases:" app_startup_test.c
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c"
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/hyperlink_open.c"
      "${PROJECT_BINARY_DIR}/src/apprt/win32/resources.rc")
    target_link_libraries(cleartty_app_startup_test PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 ole32 user32 gdi32 imm32 comdlg32 comctl32 harfbuzz::harfbuzz)
    target_compile_definitions(cleartty_app_startup_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\""
      "CLEARTTY_PRIMARY_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\""
      "CLEARTTY_BOLD_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Bold.ttf\"")
    target_compile_definitions(cleartty_app_startup_test PRIVATE
      "CLEARTTY_DAILY_CONFIG_PATH=\"${PROJECT_SOURCE_DIR}/cleartty.ini\""
      "CLEARTTY_THEME_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/theme-startup.ini\""
      "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
    add_dependencies(cleartty_app_startup_test cleartty_pty_child)
    set_tests_properties(cleartty_app_startup_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_app_language_test COMMAND cleartty_app_startup_test --filter "language cases:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_app_language_test.xml")
    set_tests_properties(cleartty_app_language_test PROPERTIES TIMEOUT 30 LABELS headless)
    # Startup, tab topology and input/menu scenarios share one fixture/binary.
    # Each CTest runs all cases in its group with the original bounded deadline.
    add_test(NAME cleartty_app_tabs_test COMMAND cleartty_app_startup_test --filter "tab cases:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_app_tabs_test.xml")
    add_test(NAME cleartty_tab_editing_test COMMAND cleartty_app_startup_test --filter "tab editing cases:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_tab_editing_test.xml")
    set_tests_properties(cleartty_tab_editing_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_app_interaction_test COMMAND cleartty_app_startup_test --filter "interaction cases:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_app_interaction_test.xml")
    add_test(NAME cleartty_keyboard_window_test COMMAND cleartty_app_startup_test --filter "keyboard integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_keyboard_window_test.xml")
    set_tests_properties(cleartty_keyboard_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_shell_directory_window_test COMMAND cleartty_app_startup_test --filter "shell integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_shell_directory_window_test.xml")
    set_tests_properties(cleartty_shell_directory_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_browse_window_test COMMAND cleartty_app_startup_test --filter "browse integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_browse_window_test.xml")
    set_tests_properties(cleartty_browse_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_regex_session_window_test COMMAND cleartty_app_startup_test --filter "regex Session integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_regex_session_window_test.xml")
    set_tests_properties(cleartty_regex_session_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_hints_window_test COMMAND cleartty_app_startup_test --filter "hint picker integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_hints_window_test.xml")
    set_tests_properties(cleartty_hints_window_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_live_theme_window_test COMMAND cleartty_app_startup_test --filter "live theme integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_live_theme_window_test.xml")
    set_tests_properties(cleartty_live_theme_window_test PROPERTIES TIMEOUT 45 LABELS "gpu;e2e")
    add_test(NAME cleartty_system_theme_window_test COMMAND cleartty_app_startup_test --filter "system theme integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_system_theme_window_test.xml")
    set_tests_properties(cleartty_system_theme_window_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_appearance_window_test COMMAND cleartty_app_startup_test --filter "window appearance integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_appearance_window_test.xml")
    set_tests_properties(cleartty_appearance_window_test PROPERTIES TIMEOUT 45 LABELS "gpu;e2e")
    add_test(NAME cleartty_quick_window_test COMMAND cleartty_app_startup_test --filter "quick-terminal window integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_quick_window_test.xml")
    set_tests_properties(cleartty_quick_window_test PROPERTIES TIMEOUT 45 LABELS "gpu;e2e")
    add_test(NAME cleartty_progress_window_test COMMAND cleartty_app_startup_test --filter "taskbar progress integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_progress_window_test.xml")
    set_tests_properties(cleartty_progress_window_test PROPERTIES TIMEOUT 30 LABELS "desktop;gpu;e2e")
    add_test(NAME cleartty_notification_window_test COMMAND cleartty_app_startup_test --filter "desktop notification integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_notification_window_test.xml")
    set_tests_properties(cleartty_notification_window_test PROPERTIES TIMEOUT 35 LABELS "desktop;gpu;e2e")
    add_test(NAME cleartty_drop_window_test COMMAND cleartty_app_startup_test --filter "file drop window integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_drop_window_test.xml")
    set_tests_properties(cleartty_drop_window_test PROPERTIES TIMEOUT 35 LABELS "desktop;gpu;e2e")
    add_test(NAME cleartty_config_watch_window_test COMMAND cleartty_app_startup_test --filter "configuration watch integration:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_config_watch_window_test.xml")
    set_tests_properties(cleartty_config_watch_window_test PROPERTIES TIMEOUT 45 LABELS "gpu;e2e")
    add_test(NAME cleartty_hint_configured_window_test COMMAND cleartty_app_startup_test
      --filter "starts a native surface from the user daily INI theme font and keyboard selections"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_hint_configured_window_test.xml")
    set_tests_properties(cleartty_hint_configured_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    set_tests_properties(cleartty_app_tabs_test cleartty_app_interaction_test
      PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    cleartty_add_test(cleartty_app_session_test NATIVE FILTER "Session owner cases:" app_session_test.c
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c"
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/hyperlink_open.c"
      "${PROJECT_BINARY_DIR}/src/apprt/win32/resources.rc")
    target_link_libraries(cleartty_app_session_test PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 ole32 user32 gdi32 imm32 comdlg32 comctl32)
    target_compile_definitions(cleartty_app_session_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
    add_dependencies(cleartty_app_session_test cleartty_pty_child)
    # The19-case lifecycle matrix reached16 cases at the old20s suite limit.
    set_tests_properties(cleartty_app_session_test PROPERTIES TIMEOUT 45 LABELS "gpu;e2e")
    add_test(NAME cleartty_osc52_window_test COMMAND cleartty_app_session_test
      --filter "desktop clipboard cases:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_osc52_window_test.xml")
    set_tests_properties(cleartty_osc52_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e;desktop")
    cleartty_add_test(cleartty_app_detach_test NATIVE FILTER "detach cases:" app_detach_test.c
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c"
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/hyperlink_open.c"
      "${PROJECT_BINARY_DIR}/src/apprt/win32/resources.rc")
    target_link_libraries(cleartty_app_detach_test PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 ole32 user32 gdi32 imm32 comdlg32 comctl32)
    target_compile_definitions(cleartty_app_detach_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\""
      "CLEARTTY_PRIMARY_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/detach.ini\"")
    target_compile_definitions(cleartty_app_detach_test PRIVATE
      "CLEARTTY_DEFAULT_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/primary.ini\"")
    add_dependencies(cleartty_app_detach_test cleartty_pty_child)
    # The complete22-case native suite reached29.5s with normal per-case times.
    # Keep its existing operation deadlines; allow the full suite/teardown budget.
    set_tests_properties(cleartty_app_detach_test PROPERTIES TIMEOUT 45 LABELS "gpu;e2e")
    add_test(NAME cleartty_tab_transfer_test COMMAND cleartty_app_detach_test
      --filter "tab transfer cases:"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_tab_transfer_test.xml")
    set_tests_properties(cleartty_tab_transfer_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e;desktop")
    cleartty_add_test(cleartty_app_profile_test NATIVE app_profile_test.c
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c"
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/hyperlink_open.c"
      "${PROJECT_BINARY_DIR}/src/apprt/win32/resources.rc")
    target_link_libraries(cleartty_app_profile_test PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 ole32 user32 gdi32 imm32 comdlg32 comctl32)
    target_compile_definitions(cleartty_app_profile_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\""
      "CLEARTTY_PROFILES_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/profiles.ini\""
      "CLEARTTY_PROFILE_DIRECTORY=\"${CMAKE_CURRENT_SOURCE_DIR}\""
      "CLEARTTY_TEST_PWSH=\"${CLEARTTY_TEST_PWSH}\""
      "CLEARTTY_POWERSHELL_FIXTURE=\"${CMAKE_CURRENT_SOURCE_DIR}/data/powershell_bootstrap.ps1\""
      "CLEARTTY_POWERSHELL_INTEGRATION=\"${PROJECT_SOURCE_DIR}/shell-integration/powershell/cleartty.ps1\""
      "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\"")
    add_dependencies(cleartty_app_profile_test cleartty_pty_child)
    set_tests_properties(cleartty_app_profile_test PROPERTIES TIMEOUT 35 LABELS "gpu;e2e")
    cleartty_add_test(cleartty_app_workspace_test NATIVE app_workspace_test.c
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c"
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/hyperlink_open.c"
      "${PROJECT_BINARY_DIR}/src/apprt/win32/resources.rc")
    target_link_libraries(cleartty_app_workspace_test PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 ole32 user32 gdi32 imm32 comdlg32 comctl32)
    target_compile_definitions(cleartty_app_workspace_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\""
      "CLEARTTY_WORKSPACE_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/profiles.ini\""
      "CLEARTTY_CONFIGURED_STARTUP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/configured-startup.ini\""
      "CLEARTTY_NO_STARTUP_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/no-startup.ini\""
      "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\""
      "CLEARTTY_APP_PATH=\"$<TARGET_FILE:cleartty>\"")
    add_dependencies(cleartty_app_workspace_test cleartty_pty_child cleartty)
    # Full multi-window/child/save-dialog coverage needs a separate suite budget;
    # per-operation deadlines and all failure assertions remain unchanged.
    set_tests_properties(cleartty_app_workspace_test PROPERTIES TIMEOUT 120 LABELS "gpu;e2e")
    # Isolate fresh-process acceptance from the cancel-then-accept sequence;
    # both reuse the original native picker cases and their unchanged oracles.
    add_test(NAME cleartty_save_picker_accept_test COMMAND cleartty_app_workspace_test
      --filter "opens the actual native Save as picker and consumes accept or cancel accept=1"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_save_picker_accept_test.xml")
    add_test(NAME cleartty_save_picker_sequence_test COMMAND cleartty_app_workspace_test
      --filter "opens the actual native Save as picker and consumes accept or cancel"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_save_picker_sequence_test.xml")
    add_test(NAME cleartty_save_picker_teardown_test COMMAND cleartty_app_workspace_test
      --filter "keeps the actual native Save as picker usable after queued-message fixture teardown"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_save_picker_teardown_test.xml")
    set_tests_properties(cleartty_save_picker_accept_test cleartty_save_picker_sequence_test cleartty_save_picker_teardown_test
      PROPERTIES TIMEOUT 30 LABELS "desktop;gpu;e2e")
    add_test(NAME cleartty_config_watch_restore_test COMMAND cleartty_app_workspace_test --filter "restores configuration watching"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_config_watch_restore_test.xml")
    set_tests_properties(cleartty_config_watch_restore_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_system_theme_restore_test COMMAND cleartty_app_workspace_test --filter "restores the current OS theme"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_system_theme_restore_test.xml")
    set_tests_properties(cleartty_system_theme_restore_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_appearance_restore_test COMMAND cleartty_app_workspace_test --filter "restores archived window appearance"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_appearance_restore_test.xml")
    set_tests_properties(cleartty_appearance_restore_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_quick_restore_test COMMAND cleartty_app_workspace_test --filter "restores process-wide quick bindings"
      --junit "${PROJECT_BINARY_DIR}/Testing/Temporary/cleartty_quick_restore_test.xml")
    set_tests_properties(cleartty_quick_restore_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    # Exercise complete clicks through the production app/window/ConPTY path,
    # replacing only OS opening/pointer queries with job-owned observations.
    add_executable(cleartty_link_app_fixture WIN32
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app.c"
      "${PROJECT_SOURCE_DIR}/src/apprt/win32/app_components.c" hyperlink_open_probe.c
      "${PROJECT_BINARY_DIR}/src/apprt/win32/resources.rc")
    if(MINGW)
      target_link_options(cleartty_link_app_fixture PRIVATE -municode)
    endif()
    target_link_libraries(cleartty_link_app_fixture PRIVATE cleartty_app_settings ClearTTY::Win32Render
 shell32 user32 gdi32 imm32 comdlg32 comctl32 cleartty_warnings)
    target_compile_definitions(cleartty_link_app_fixture PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00)
    set_target_properties(cleartty_link_app_fixture PROPERTIES FOLDER "ClearTTY/tests")
    add_executable(cleartty_wgl_lifetime_child wgl_lifetime_child.c)
    target_compile_features(cleartty_wgl_lifetime_child PRIVATE c_std_11)
    target_compile_definitions(cleartty_wgl_lifetime_child PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(cleartty_wgl_lifetime_child PRIVATE cleartty_warnings user32 gdi32 opengl32 bcrypt comctl32)
    set_target_properties(cleartty_wgl_lifetime_child PROPERTIES FOLDER "ClearTTY/tests")

    cleartty_add_test(cleartty_app_test app_test.c FILTER "window:")
    target_link_libraries(cleartty_app_test PRIVATE user32 gdi32 dbghelp Salts::Core ClearTTY::VT)
    target_compile_definitions(cleartty_app_test PRIVATE WIN32_LEAN_AND_MEAN NOMINMAX
      _WIN32_WINNT=0x0A00 WINVER=0x0A00 NTDDI_VERSION=NTDDI_WIN10_RS5
      "CLEARTTY_LINK_APP_PATH=\"$<TARGET_FILE:cleartty_link_app_fixture>\""
      "CLEARTTY_APP_PATH=\"$<TARGET_FILE:cleartty>\""
      "CLEARTTY_APP_BIN_DIR=\"$<TARGET_FILE_DIR:cleartty>\""
      "CLEARTTY_WGL_CHILD_PATH=\"$<TARGET_FILE:cleartty_wgl_lifetime_child>\""
      "CLEARTTY_TEST_DUMP_DIR=\"${PROJECT_BINARY_DIR}/Testing/Temporary\""
      "CLEARTTY_TEST_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/input.keys\"")
    target_compile_definitions(cleartty_app_test PRIVATE
      "CLEARTTY_PRIMARY_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Regular.ttf\""
      "CLEARTTY_BOLD_FONT_PATH=\"${PROJECT_SOURCE_DIR}/assets/fonts/JetBrainsMonoNerdFont-Bold.ttf\""
      "CLEARTTY_PRIMARY_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/primary.ini\""
      "CLEARTTY_CJK_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/cjk.ini\""
      "CLEARTTY_HISTORY_CJK_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/history-cjk.ini\""
      "CLEARTTY_SPLITS_CJK_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/splits-cjk.ini\""
      "CLEARTTY_HISTORY_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/history.ini\""
      "CLEARTTY_LINKS_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/links.keys\""
      "CLEARTTY_EMOJI_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/emoji.ini\""
      "CLEARTTY_SEARCH_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/search.keys\""
      "CLEARTTY_PALETTE_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/palette.keys\""
      "CLEARTTY_TABS_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/tabs.keys\""
      "CLEARTTY_DETACH_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/detach.keys\""
      "CLEARTTY_PROFILES_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/profiles.keys\""
      "CLEARTTY_PROFILES_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/profiles.ini\""
      "CLEARTTY_SPLITS_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/splits.keys\""
      "CLEARTTY_DIVIDER_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/divider.keys\""
      "CLEARTTY_SPLITS_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/splits.ini\""
      "CLEARTTY_CONTRAST_CONFIG_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/contrast.ini\""
      "CLEARTTY_RELOAD_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/reload.keys\""
      "CLEARTTY_HISTORY_KEYS_PATH=\"${CMAKE_CURRENT_SOURCE_DIR}/data/history.keys\""
      "CLEARTTY_PTY_CHILD_PATH=\"$<TARGET_FILE:cleartty_pty_child>\"")
    add_dependencies(cleartty_app_test cleartty cleartty_link_app_fixture cleartty_pty_child cleartty_wgl_lifetime_child)
    set_tests_properties(cleartty_app_test PROPERTIES TIMEOUT 35 LABELS "gpu;e2e")
    add_test(NAME cleartty_strict_failure_window_test COMMAND cleartty_app_test --filter "strict failure:")
    set_tests_properties(cleartty_strict_failure_window_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_font_config_window_test COMMAND cleartty_app_test --filter "font config integration:")
    add_test(NAME cleartty_config_error_window_test COMMAND cleartty_app_test --filter "configuration error integration:")
    set_tests_properties(cleartty_config_error_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    set_tests_properties(cleartty_font_config_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_palette_window_test COMMAND cleartty_app_test --filter "palette integration:")
    set_tests_properties(cleartty_palette_window_test PROPERTIES TIMEOUT 25 LABELS "gpu;e2e")
    add_test(NAME cleartty_tabs_window_test COMMAND cleartty_app_test --filter "tabs integration:")
    set_tests_properties(cleartty_tabs_window_test PROPERTIES TIMEOUT 35 LABELS "gpu;e2e")
    add_test(NAME cleartty_detach_window_test COMMAND cleartty_app_test --filter "detach integration:")
    set_tests_properties(cleartty_detach_window_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_profile_window_test COMMAND cleartty_app_test --filter "profile integration:")
    set_tests_properties(cleartty_profile_window_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_splits_window_test COMMAND cleartty_app_test --filter "splits integration:")
    set_tests_properties(cleartty_splits_window_test PROPERTIES TIMEOUT 35 LABELS "gpu;e2e")
    add_test(NAME cleartty_divider_window_test COMMAND cleartty_app_test --filter "divider integration:")
    set_tests_properties(cleartty_divider_window_test PROPERTIES TIMEOUT 35 LABELS "gpu;e2e")
    add_test(NAME cleartty_hyperlink_window_test COMMAND cleartty_app_test --filter "hyperlink integration:")
    set_tests_properties(cleartty_hyperlink_window_test PROPERTIES TIMEOUT 25 LABELS "gpu;e2e")
    add_test(NAME cleartty_link_picker_window_test COMMAND cleartty_app_test --filter "link picker integration:")
    set_tests_properties(cleartty_link_picker_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_preedit_window_test COMMAND cleartty_app_test --filter "preedit integration:")
    set_tests_properties(cleartty_preedit_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_selection_window_test COMMAND cleartty_app_test --filter "selection integration:")
    set_tests_properties(cleartty_selection_window_test PROPERTIES TIMEOUT 30 LABELS "gpu;e2e")
    add_test(NAME cleartty_search_window_test COMMAND cleartty_app_test --filter "search integration:")
    set_tests_properties(cleartty_search_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_vt_window_test COMMAND cleartty_app_test --filter "VT integration:")
    set_tests_properties(cleartty_vt_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_config_reload_test COMMAND cleartty_app_test --filter "config reload:")
    set_tests_properties(cleartty_config_reload_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_icon_height_window_test COMMAND cleartty_app_test --filter "icon height integration:")
    set_tests_properties(cleartty_icon_height_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_font_selection_window_test COMMAND cleartty_app_test --filter "font selection integration:")
    set_tests_properties(cleartty_font_selection_window_test PROPERTIES TIMEOUT 25 LABELS "gpu;e2e")
    add_test(NAME cleartty_font_axes_window_test COMMAND cleartty_app_test --filter "font axes integration:")
    set_tests_properties(cleartty_font_axes_window_test PROPERTIES TIMEOUT 25 LABELS "gpu;e2e")
    add_test(NAME cleartty_grapheme_window_test COMMAND cleartty_app_test --filter "grapheme integration:")
    set_tests_properties(cleartty_grapheme_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_emoji_window_test COMMAND cleartty_app_test --filter "emoji integration:")
    set_tests_properties(cleartty_emoji_window_test PROPERTIES TIMEOUT 20 LABELS "gpu;e2e")
    add_test(NAME cleartty_wgl_exit_test COMMAND cleartty_app_test --filter "bare WGL")
    set_tests_properties(cleartty_wgl_exit_test PROPERTIES TIMEOUT 20 LABELS gpu)
    add_test(NAME cleartty_wgl_tabs_exit_test COMMAND cleartty_app_test --filter "tab-control WGL baseline:")
    set_tests_properties(cleartty_wgl_tabs_exit_test PROPERTIES TIMEOUT 20 LABELS gpu)
    add_test(NAME cleartty_crash_capture_test COMMAND cleartty_app_test --filter "diagnostics:")
    set_tests_properties(cleartty_crash_capture_test PROPERTIES TIMEOUT 20)
  endif()
endif()
