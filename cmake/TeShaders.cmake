# te_add_spirv_shaders(<target> SHADERS <file.vert|file.frag|file.comp>...)
#
# Compile GLSL -> SPIR-V (glslang, Vulkan 1.1) va sinh header C `shaders/compiled/<name>.spv.h`
# (mang `k_<name>_spv`), roi SPIR-V -> MSL blob (te_spv2msl) `<name>.msl.h` (mang `k_<name>_msl`) va
# SPIR-V -> GLSL ES 3.00 (te_spv2glsl) `<name>.glsl.h` (mang `k_<name>_glsl`, NUL-terminated).
# Header duoc COMMIT vao repo de build Android/iOS (cross) khong can host tool.
# Tren host desktop co TE_BUILD_SHADERS: header duoc sinh lai tu dong khi source doi.
function(te_add_spirv_shaders target)
  cmake_parse_arguments(ARG "" "" "SHADERS" ${ARGN})
  set(out_dir "${CMAKE_SOURCE_DIR}/shaders/compiled")
  set(headers "")
  file(GLOB shader_includes "${CMAKE_SOURCE_DIR}/shaders/*.glsl") # than dung chung (#include) -> rebuild khi doi
  foreach(src ${ARG_SHADERS})
    get_filename_component(abs "${src}" ABSOLUTE)
    get_filename_component(name "${src}" NAME)
    string(REPLACE "." "_" cname "${name}")
    set(header "${out_dir}/${cname}.spv.h")
    set(msl_header "${out_dir}/${cname}.msl.h")
    set(glsl_header "${out_dir}/${cname}.glsl.h")
    list(APPEND headers "${header}" "${msl_header}" "${glsl_header}")
    if(TE_BUILD_SHADERS AND TARGET glslang-standalone AND TARGET te_spv2msl AND TARGET te_spv2glsl)
      set(spv "${CMAKE_CURRENT_BINARY_DIR}/${cname}.spv")
      set(msl "${CMAKE_CURRENT_BINARY_DIR}/${cname}.mslblob")
      set(glsl "${CMAKE_CURRENT_BINARY_DIR}/${cname}.essl")
      add_custom_command(
        OUTPUT "${header}" "${msl_header}" "${glsl_header}"
        COMMAND glslang-standalone -V --target-env vulkan1.1 -I${CMAKE_SOURCE_DIR}/shaders -o "${spv}" "${abs}"
        COMMAND ${CMAKE_COMMAND} -DIN=${spv} -DOUT=${header} -DNAME=k_${cname}_spv
                -P ${CMAKE_SOURCE_DIR}/cmake/Bin2Header.cmake
        COMMAND te_spv2msl "${spv}" "${msl}"
        COMMAND ${CMAKE_COMMAND} -DIN=${msl} -DOUT=${msl_header} -DNAME=k_${cname}_msl
                -P ${CMAKE_SOURCE_DIR}/cmake/Bin2Header.cmake
        COMMAND te_spv2glsl "${spv}" "${glsl}"
        COMMAND ${CMAKE_COMMAND} -DIN=${glsl} -DOUT=${glsl_header} -DNAME=k_${cname}_glsl
                -P ${CMAKE_SOURCE_DIR}/cmake/Bin2Header.cmake
        DEPENDS "${abs}" ${shader_includes} glslang-standalone te_spv2msl te_spv2glsl "${CMAKE_SOURCE_DIR}/cmake/Bin2Header.cmake"
        COMMENT "Shader: ${name} (SPIR-V + MSL + ESSL)"
        VERBATIM)
    elseif(NOT EXISTS "${header}" OR NOT EXISTS "${msl_header}" OR NOT EXISTS "${glsl_header}")
      message(FATAL_ERROR "Thieu shader da compile '${header}' / '${msl_header}' / '${glsl_header}'. Build tren desktop voi TE_BUILD_SHADERS=ON de sinh.")
    endif()
  endforeach()
  add_custom_target(${target}_shaders DEPENDS ${headers})
  add_dependencies(${target} ${target}_shaders)
  target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}/shaders")
endfunction()
