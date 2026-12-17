# te_add_module(<name>
#   [SOURCES ...] [HEADERS ...]
#   [PUBLIC_DEPS ...] [PRIVATE_DEPS ...]
#   [INTERFACE])
#
# Tao static library te_<name> voi alias te::<name>, include public tai
# engine/<name>/include, ap compiler flags va platform defines dung chung.
# Quy tac: PUBLIC_DEPS chi duoc la module tang DUOI (xem docs/02 §2).
function(te_add_module name)
  cmake_parse_arguments(ARG "INTERFACE" "" "SOURCES;HEADERS;PUBLIC_DEPS;PRIVATE_DEPS" ${ARGN})
  set(target te_${name})

  if(ARG_INTERFACE OR NOT ARG_SOURCES)
    add_library(${target} INTERFACE)
    add_library(te::${name} ALIAS ${target})
    target_include_directories(${target} INTERFACE
      $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
    target_link_libraries(${target} INTERFACE te::platform_defs ${ARG_PUBLIC_DEPS})
    if(ARG_HEADERS)
      target_sources(${target} INTERFACE FILE_SET HEADERS
        BASE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/include FILES ${ARG_HEADERS})
    endif()
  else()
    add_library(${target} STATIC ${ARG_SOURCES} ${ARG_HEADERS})
    add_library(te::${name} ALIAS ${target})
    target_include_directories(${target}
      PUBLIC  $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
      PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(${target}
      PUBLIC  te::platform_defs ${ARG_PUBLIC_DEPS}
      PRIVATE te::compiler_flags ${ARG_PRIVATE_DEPS})
    set_target_properties(${target} PROPERTIES FOLDER "engine")
  endif()
endfunction()

# te_add_executable(<name> SOURCES ... DEPS ...)
function(te_add_executable name)
  cmake_parse_arguments(ARG "" "FOLDER" "SOURCES;DEPS" ${ARGN})
  add_executable(${name} ${ARG_SOURCES})
  target_link_libraries(${name} PRIVATE te::compiler_flags te::platform_defs ${ARG_DEPS})
  if(ARG_FOLDER)
    set_target_properties(${name} PROPERTIES FOLDER "${ARG_FOLDER}")
  endif()
endfunction()

function(te_print_summary)
  message(STATUS "")
  message(STATUS "TienEngine ${PROJECT_VERSION}")
  message(STATUS "  Platform      : ${TE_PLATFORM_NAME} (desktop host: ${TE_HOST_DESKTOP})")
  message(STATUS "  Compiler      : ${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
  message(STATUS "  Build type    : ${CMAKE_BUILD_TYPE}${CMAKE_CONFIGURATION_TYPES}")
  message(STATUS "  RHI backends  : vulkan=${TE_RHI_VULKAN} metal=${TE_RHI_METAL} gles3=${TE_RHI_GLES3} null=${TE_RHI_NULL}")
  message(STATUS "  Tests/Samples : ${TE_BUILD_TESTS}/${TE_BUILD_SAMPLES}  Tools: ${TE_BUILD_TOOLS}")
  message(STATUS "  Asserts/Prof  : ${TE_ENABLE_ASSERTS}/${TE_ENABLE_PROFILER}")
  message(STATUS "")
endfunction()
