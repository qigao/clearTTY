find_package(JPEG REQUIRED)
find_package(PNG CONFIG REQUIRED)
find_package(ZLIB CONFIG REQUIRED)
find_package(base64 CONFIG REQUIRED)
add_library(cleartty_common STATIC status.c drop.c font_axes.c font_families.c image_codec.c image_sender.c allocation.c owned_bytes.c base64.c gpu_budget.c)
add_library(ClearTTY::Common ALIAS cleartty_common)
target_include_directories(cleartty_common PUBLIC
  $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/include>
  $<INSTALL_INTERFACE:include>)
target_compile_features(cleartty_common PUBLIC c_std_11)
target_link_libraries(cleartty_common PUBLIC Salts::Core CMeta::CSTL PRIVATE aklomp::base64 JPEG::JPEG PNG::PNG ZLIB::ZLIB $<BUILD_INTERFACE:cleartty_warnings>)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
  target_link_libraries(cleartty_common PRIVATE m)
endif()
set_target_properties(cleartty_common PROPERTIES
  EXPORT_NAME Common FOLDER "ClearTTY")
