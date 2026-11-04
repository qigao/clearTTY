if(CLEARTTY_BUILD_TESTS)
  cleartty_add_test(cleartty_vt_fuzz_test vt_fuzz_test.c vt_fuzz_oracle.c)
  target_link_libraries(cleartty_vt_fuzz_test PRIVATE ClearTTY::VT Salts::Core)
  target_compile_definitions(cleartty_vt_fuzz_test PRIVATE
    "CLEARTTY_FUZZ_CORPUS_PATH=\"${PROJECT_SOURCE_DIR}/tests/data/vt_fuzz\"")
  set_target_properties(cleartty_vt_fuzz_test PROPERTIES FOLDER "ClearTTY/tests/fuzz")
  set_tests_properties(cleartty_vt_fuzz_test PROPERTIES TIMEOUT 60 LABELS "fuzz;headless")
endif()

if(CLEARTTY_BUILD_FUZZERS)
  add_executable(cleartty_vt_coverage_fuzz vt_fuzz_entry.c vt_fuzz_oracle.c)
  target_link_libraries(cleartty_vt_coverage_fuzz PRIVATE ClearTTY::VT Salts::Core cleartty_warnings)
  set_target_properties(cleartty_vt_coverage_fuzz PROPERTIES FOLDER "ClearTTY/tests/fuzz")
  set(_vt_corpus "${CMAKE_CURRENT_BINARY_DIR}/corpus")
  set(_vt_artifacts "${CMAKE_CURRENT_BINARY_DIR}/artifacts")
  file(MAKE_DIRECTORY "${_vt_corpus}" "${_vt_artifacts}")
  add_test(NAME cleartty_vt_coverage_fuzz_test COMMAND cleartty_vt_coverage_fuzz
    -runs=4096 -max_len=4096 -seed=424242 -timeout=5 -rss_limit_mb=1024
    -print_final_stats=1 "-artifact_prefix=${_vt_artifacts}/"
    "${_vt_corpus}" "${PROJECT_SOURCE_DIR}/tests/data/vt_fuzz")
  set_tests_properties(cleartty_vt_coverage_fuzz_test PROPERTIES
    TIMEOUT 180 LABELS "fuzz;coverage;headless")
endif()
