find_package(Threads REQUIRED)

file(GLOB_RECURSE TE_CORE_HEADERS CONFIGURE_DEPENDS include/*.h)

te_add_module(core
  SOURCES
    src/assert.cpp
    src/log.cpp
    src/allocator.cpp
    src/job_system.cpp
    src/time.cpp
    src/cvar.cpp
    src/string_id.cpp
    src/math.cpp
  HEADERS ${TE_CORE_HEADERS}
  PUBLIC_DEPS Threads::Threads
)

if(ANDROID)
  target_link_libraries(te_core PUBLIC log)
endif()
if(TE_ENABLE_PROFILER AND TARGET TracyClient)
  target_link_libraries(te_core PUBLIC TracyClient)
endif()
