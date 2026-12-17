# te_add_spirv_shaders(<target> SHADERS <file.vert|file.frag|file.comp>...)
#
# Compile GLSL -> SPIR-V (glslang, Vulkan 1.1) va sinh header C `shaders/compiled/<name>.spv.h`
# chua mang `k_<name>_spv`. Header duoc COMMIT vao repo de build Android/iOS (cross) khong can host tool.
# Tren host desktop co TE_BUILD_SHADERS: header duoc sinh lai tu dong khi source doi.
function(te_add_spirv_shaders target)
  cmake_parse_arguments(ARG "" "" "SHADERS" ${ARGN})
  set(out_dir "${CMAKE_SOURCE_DIR}/shaders/compiled")
  set(headers "")
  foreach(src ${ARG_SHADERS})
    get_filename_component(abs "${src}" ABSOLUTE)
    get_filename_component(name "${src}" NAME)
    string(REPLACE "." "_" cname "${name}")
    set(header "${out_dir}/${cname}.spv.h")
    list(APPEND headers "${header}")
    if(TE_BUILD_SHADERS AND TARGET glslang-standalone)
      set(spv "${CMAKE_CURRENT_BINARY_DIR}/${cname}.spv")
      add_custom_command(
        OUTPUT "${header}"
        COMMAND glslang-standalone -V --target-env vulkan1.1 -o "${spv}" "${abs}"
        COMMAND ${CMAKE_COMMAND} -DIN=${spv} -DOUT=${header} -DNAME=k_${cname}_spv
                -P ${CMAKE_SOURCE_DIR}/cmake/Bin2Header.cmake
        DEPENDS "${abs}" glslang-standalone "${CMAKE_SOURCE_DIR}/cmake/Bin2Header.cmake"
        COMMENT "SPIR-V: ${name}"
        VERBATIM)
    elseif(NOT EXISTS "${header}")
      message(FATAL_ERROR "Thieu shader da compile '${header}'. Build tren desktop voi TE_BUILD_SHADERS=ON de sinh.")
    endif()
  endforeach()
  add_custom_target(${target}_shaders DEPENDS ${headers})
  add_dependencies(${target} ${target}_shaders)
  target_include_directories(${target} PRIVATE "${CMAKE_SOURCE_DIR}/shaders")
endfunction()
