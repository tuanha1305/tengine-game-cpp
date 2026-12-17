# Phase 0: te_spv2msl (SPIR-V -> MSL blob). Slang + ESSL + reflection JSON o Phase 1.
if(TARGET spirv-cross-msl)
  add_executable(te_spv2msl spv2msl.cpp)
  target_link_libraries(te_spv2msl PRIVATE te::platform_defs spirv-cross-msl)
  target_include_directories(te_spv2msl PRIVATE ${CMAKE_SOURCE_DIR}/engine/rhi/include)
  target_compile_features(te_spv2msl PRIVATE cxx_std_20)
  target_compile_definitions(te_spv2msl PRIVATE SPIRV_CROSS_EXCEPTIONS_TO_ASSERTIONS)
  set_target_properties(te_spv2msl PROPERTIES FOLDER "tools")
endif()
