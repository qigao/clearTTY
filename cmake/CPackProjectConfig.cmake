if(NOT CPACK_BUILD_CONFIG STREQUAL "Release")
  message(FATAL_ERROR "The standalone release package requires the Release configuration")
endif()
