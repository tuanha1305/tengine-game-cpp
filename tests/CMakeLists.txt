add_executable(te_tests
  main.cpp
  test_core_memory.cpp
  test_core_containers.cpp
  test_core_math.cpp
  test_core_jobs.cpp
  test_core_misc.cpp
  test_platform_touch.cpp
  test_rhi_null.cpp
  test_rhi_golden.cpp
  test_resource_pak.cpp
  test_texture_decode.cpp
  test_renderer_scene.cpp
  test_animation.cpp
  test_runtime_engine.cpp
)
te_add_spirv_shaders(te_tests SHADERS ${CMAKE_SOURCE_DIR}/shaders/test_solid.vert ${CMAKE_SOURCE_DIR}/shaders/test_solid.frag)

# Override warning cho test: phai la INTERFACE lib lien ket SAU te::compiler_flags de cac co -Wno-* dung sau -W*.
add_library(te_test_flags INTERFACE)
target_compile_options(te_test_flags INTERFACE
  # doctest 2.4.11 specialize std::tuple -> C5285 tren MSVC 19.5x
  $<$<CXX_COMPILER_ID:MSVC>:/wd5285>
  # doctest include <ciso646> (deprecated C++20) -> #warning trong libstdc++ tren Clang 20
  "$<$<CXX_COMPILER_ID:Clang,AppleClang>:-Wno-#warnings>"
  # doctest::Approx nhan double; test dung f32
  "$<$<CXX_COMPILER_ID:Clang,AppleClang,GNU>:-Wno-double-promotion>"
)
target_compile_definitions(te_tests PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS)
target_link_libraries(te_tests PRIVATE te::compiler_flags te_test_flags te::runtime doctest::doctest)
target_include_directories(te_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR})
set_target_properties(te_tests PROPERTIES FOLDER "tests")
add_test(NAME te_tests COMMAND te_tests)

# Cook model skinned mau (skeleton + 3 clip) -> kiem tra cooker skin/animation khong hong (tests/assets/gltf/README.md).
if(TARGET te_cooker)
  add_test(NAME te_cooker_fox
    COMMAND te_cooker --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/Fox.glb --output ${CMAKE_BINARY_DIR}/cooked_test
            --name fox --source-class production --platform desktop --texture-format rgba8)
endif()
