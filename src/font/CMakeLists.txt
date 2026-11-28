find_package(Freetype REQUIRED)
find_package(Iconv 1.19 REQUIRED)
find_package(ZLIB CONFIG REQUIRED)
find_package(BZip2 1.0.8 REQUIRED)
find_package(PNG CONFIG REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)
find_package(expat 2.9.0 CONFIG REQUIRED)
add_library(cleartty_font STATIC nf_table.c constraint.c font.c language.c source.c source_lzw.c legacy.c pcf.c charset.c winfont.c colr.c colr_paint.c colr_blend.c
  svg.c svg_parse.c svg_color.c svg_geometry.c svg_bounds.c svg_paint.c svg_dash.c svg_stroke.c svg_render.c svg_image.c svg_surface.c svg_mask.c svg_vector.c svg_arcs.c svg_region.c svg_tiles.c svg_tiles_parse.c svg_math.c svg_css_linear.c)
add_library(ClearTTY::Font ALIAS cleartty_font)
target_include_directories(cleartty_font PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_font PUBLIC c_std_11)
target_link_libraries(cleartty_font PUBLIC ClearTTY::Render Salts::Core
 PRIVATE CMeta::CSTL CMeta::CMeta Freetype::Freetype Iconv::Iconv harfbuzz::harfbuzz PNG::PNG ZLIB::ZLIB BZip2::BZip2 expat::expat $<BUILD_INTERFACE:cleartty_warnings>)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_libraries(cleartty_font PRIVATE m)
endif()
set_target_properties(cleartty_font PROPERTIES EXPORT_NAME Font FOLDER "ClearTTY")
