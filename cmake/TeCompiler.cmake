# Cau hinh compiler dung chung: khong exception, khong RTTI, warning nghiem.
add_library(te_compiler_flags INTERFACE)
add_library(te::compiler_flags ALIAS te_compiler_flags)

if(MSVC)
  target_compile_options(te_compiler_flags INTERFACE
    /W4 /permissive- /Zc:__cplusplus /Zc:preprocessor /utf-8
    /GR-                       # no RTTI
    /EHs-c- /D_HAS_EXCEPTIONS=0 # no exceptions
    /wd4324                    # structure was padded due to alignment specifier
    /wd5105                    # Windows SDK cu + /Zc:preprocessor: 'defined' trong macro expansion
    $<$<BOOL:${TE_WARNINGS_AS_ERRORS}>:/WX>
  )
  target_compile_definitions(te_compiler_flags INTERFACE _CRT_SECURE_NO_WARNINGS NOMINMAX WIN32_LEAN_AND_MEAN)
  # Loai bo /EHsc mac dinh cua CMake
  string(REPLACE "/EHsc" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
  string(REPLACE "/GR" "" CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS}")
else()
  target_compile_options(te_compiler_flags INTERFACE
    -Wall -Wextra -Wpedantic -Wshadow -Wconversion -Wsign-conversion
    -Wnon-virtual-dtor -Wold-style-cast -Wcast-align -Wunused
    -Woverloaded-virtual -Wdouble-promotion -Wformat=2   # -Wnull-dereference: bo vi bao sai o -O2
    -Wno-format-zero-length   # TE_ASSERT(expr) khong message -> "" __VA_ARGS__
    -fno-exceptions -fno-rtti
    -fno-strict-aliasing
    -ffunction-sections -fdata-sections
    $<$<BOOL:${TE_WARNINGS_AS_ERRORS}>:-Werror>
    $<$<CXX_COMPILER_ID:GNU>:-Wno-missing-field-initializers>
  )
  if(ANDROID OR TE_PLATFORM_IOS)
    # Giam kich thuoc binary tren device
    target_compile_options(te_compiler_flags INTERFACE
      $<$<CONFIG:Release,MinSizeRel>:-fvisibility=hidden -fvisibility-inlines-hidden>)
    if(APPLE)
      target_link_options(te_compiler_flags INTERFACE $<$<CONFIG:Release,MinSizeRel>:-Wl,-dead_strip>)
    else()
      target_link_options(te_compiler_flags INTERFACE $<$<CONFIG:Release,MinSizeRel>:-Wl,--gc-sections>)
    endif()
  endif()
endif()

# Thu vien ben thu ba: khong ap warning cua minh len.
function(te_suppress_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W0 /WX-)
  else()
    target_compile_options(${target} PRIVATE -w)
  endif()
endfunction()
