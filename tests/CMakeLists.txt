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
# doctest la header ben thu ba: SYSTEM include de khong ap -Werror cua minh (vd <ciso646> tren Clang 20)
target_include_directories(te_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR})
target_compile_definitions(te_tests PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS)
if(MSVC)
  # doctest 2.4.11 specialize std::tuple -> C5285 tren MSVC 19.5x
  target_compile_options(te_tests PRIVATE /wd5285)
endif()
# doctest 2.4.11 include <ciso646> (deprecated C++20) -> #warning trong libstdc++ tren Clang 20
target_compile_options(te_tests PRIVATE "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-#warnings>")
# doctest::Approx nhan double; test dung f32 -> tat double-promotion rieng cho test
target_compile_options(te_tests PRIVATE "$<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-Wno-double-promotion>")
set_target_properties(te_tests PROPERTIES FOLDER "tests")
add_test(NAME te_tests COMMAND te_tests)
