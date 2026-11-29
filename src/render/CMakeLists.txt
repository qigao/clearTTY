add_library(cleartty_render STATIC cell_builder.c frame.c render_scene.c render_pipeline.c render_pipeline_frame.c render_request.c render_worker.c render_barrier.c glyph_batch.c)
add_library(ClearTTY::Render ALIAS cleartty_render)
target_include_directories(cleartty_render PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_render PUBLIC c_std_11)
target_link_libraries(cleartty_render PUBLIC ClearTTY::Term CMeta::CMeta PRIVATE $<BUILD_INTERFACE:cleartty_warnings>)
set_target_properties(cleartty_render PROPERTIES EXPORT_NAME Render FOLDER "ClearTTY")
