add_executable(te_tests
  main.cpp
  test_core_memory.cpp
  test_core_containers.cpp
  test_core_math.cpp
  test_core_jobs.cpp
  test_core_misc.cpp
  test_rhi_null.cpp
  test_runtime_engine.cpp
)
target_link_libraries(te_tests PRIVATE te::compiler_flags te::runtime doctest::doctest)
target_compile_definitions(te_tests PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS)
if(MSVC)
  # doctest 2.4.11 specialize std::tuple -> C5285 tren MSVC 19.5x
  target_compile_options(te_tests PRIVATE /wd5285)
endif()
set_target_properties(te_tests PROPERTIES FOLDER "tests")
add_test(NAME te_tests COMMAND te_tests)
