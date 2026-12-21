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
  test_upscale.cpp
  test_quality_governor.cpp
  test_crash_analytics.cpp
  test_debug_draw.cpp
  test_animation.cpp
  test_controller.cpp
  test_physics.cpp
  test_audio.cpp
  test_script.cpp
  test_ui.cpp
  test_vfx.cpp
  test_light.cpp
  test_zone_env.cpp
  test_world_core.cpp
  test_world_npc.cpp
  test_world_zone.cpp
  test_world_crowd.cpp
  test_runtime_engine.cpp
  test_net.cpp
  test_framework.cpp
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
target_compile_definitions(te_tests PRIVATE DOCTEST_CONFIG_NO_EXCEPTIONS_BUT_WITH_ALL_ASSERTS
  TE_TEST_BINARY_DIR="${CMAKE_BINARY_DIR}" TE_TEST_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
target_include_directories(te_tests PRIVATE ${CMAKE_SOURCE_DIR}) # game/protocol/gen/protocol.h
target_link_libraries(te_tests PRIVATE te::compiler_flags te_test_flags te::runtime te::framework doctest::doctest)
target_include_directories(te_tests SYSTEM PRIVATE ${doctest_SOURCE_DIR})
set_target_properties(te_tests PROPERTIES FOLDER "tests")
add_test(NAME te_tests COMMAND te_tests)

# Cook model skinned mau (skeleton + 3 clip) -> kiem tra cooker skin/animation khong hong (tests/assets/gltf/README.md).
if(TARGET te_cooker)
  add_test(NAME te_cooker_fox
    COMMAND te_cooker --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/Fox.glb --output ${CMAKE_BINARY_DIR}/cooked_test
            --name fox --source-class production --platform desktop --texture-format rgba8)
endif()

# Bang spawn: --spawns dat 3 Fox vao zone ground.glb (fixture tong hop: dat y=0 splat, san y=1, mai y=5): A tren san,
# B tren dat (mai cao > 2,5 m bi bo), C ngoai hop -> giu y file (y= cho san, khong tinh 'khong do'). Fox la scene prefab
# -> khong thanh zone (manifest 1 zone, 1 pak; kiem tra o test_resource_pak).
if(TARGET te_cooker)
  # + --audio: bank am thanh zone (tests/assets/audio/ground.txt, beep.wav) -> te_tests (test_audio.cpp) doc lai
  add_test(NAME te_cooker_ground_spawns
    COMMAND te_cooker --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/ground.glb --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/Fox.glb
            --spawns ${CMAKE_SOURCE_DIR}/tests/assets/spawns/ground.txt --audio ${CMAKE_SOURCE_DIR}/tests/assets/audio/ground.txt
            --script ${CMAKE_SOURCE_DIR}/tests/assets/scripts
            --ui ${CMAKE_SOURCE_DIR}/tests/assets/ui --font ${CMAKE_SOURCE_DIR}/assets/fonts/NotoSans-Regular.ttf
            --vfx ${CMAKE_SOURCE_DIR}/tests/assets/vfx
            --output ${CMAKE_BINARY_DIR}/cooked_test/ground_spawns --name ground --source-class production --platform desktop
            --texture-format rgba8 --no-hlod --no-pvs)
  set_tests_properties(te_cooker_ground_spawns PROPERTIES FIXTURES_SETUP ground_pak
                       PASS_REGULAR_EXPRESSION "spawn 'spawns/ground': 4 NPC .* \\(1 theo nhiem vu\\); do nen 3 \\(1 tren san\\), 0 khong do, 6 tam giac.*audio: 1 bank, 1 clip \\(0.0 MB\\), 2 nguon dat, 0 thieu.*script: 1 module, .* 0 loi.*ui: 1 man hinh, 1[0-9] node, [0-9]+ binding, 1 template, 2 texture, 1 font, 0 thieu, 0 loi.*vfx: 2 hieu ung, 11 emitter, 1 texture, 1 mesh, 0 thieu, 0 loi.*light: 1 zone; bong [0-9]+x[0-9]+ .*, 25 probe \\(25 co dat")
  # cung lan cook: collision/ground (1 shape 6 tam giac) + navmesh/ground (Recast: dat 40 m + san + mai -> >= 10 poly);
  # te_tests (test_physics.cpp) doc pak nay qua fixture ground_pak
  add_test(NAME te_cooker_ground_physics
    COMMAND te_cooker --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/ground.glb --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/Fox.glb
            --spawns ${CMAKE_SOURCE_DIR}/tests/assets/spawns/ground.txt
            --output ${CMAKE_BINARY_DIR}/cooked_test/ground_physics --name ground --source-class production --platform desktop
            --texture-format rgba8 --no-hlod --no-pvs)
  set_tests_properties(te_cooker_ground_physics PROPERTIES
                       PASS_REGULAR_EXPRESSION "physics: 1 zone; collision 1 shape, 1 instance \\(0 bo vi nho\\), 6 tam giac, .*; navmesh [1-9][0-9]* poly")
  # Cau noi lacduong (--lacmap): fixture tong hop tests/assets/lacmap (make_fixture.py) -> te_tests (test_zone_env.cpp) doc
  # scene + env/mini + material lightmap/specular/wind/glow/bake dem/nuoc sau (bed depth) + mesh uv1
  add_test(NAME te_cooker_lacmap
    COMMAND te_cooker --lacmap ${CMAKE_SOURCE_DIR}/tests/assets/lacmap/mini.json
            --output ${CMAKE_BINARY_DIR}/cooked_test/lacmap --name lacmap --source-class production --platform desktop
            --texture-format rgba8 --no-hlod --no-pvs --no-navmesh --no-bake)
  set_tests_properties(te_cooker_lacmap PROPERTIES FIXTURES_SETUP lacmap_pak
                       PASS_REGULAR_EXPRESSION "lacmap '.*mini.json': 4 draw, 5 instance, [0-9]+ material \\(3 lightmap, 1 cut, 1 wind, 1 glow, 1 specular, 2 bake dem, 1 nuoc sau\\), [0-9]+ anh \\(0 thieu\\), 1 lop nen troi, apron 1, bed 1, skybox 1, env 1, bo qua troi 1.*env env/mini: 4 profile, fog mode 3 d=0.0282")
  set_tests_properties(te_tests PROPERTIES FIXTURES_REQUIRED "ground_pak;lacmap_pak")
endif()

# unity_extract: ghep clip JSON (dinh dang lacduong-threejs) + part vao GLB co skin, roi cooker phai giu node to tien co animation
# (Z_UP/Armature cua RiggedSimple) lam joint. Can Python 3 (chi thu vien chuan).
find_package(Python3 COMPONENTS Interpreter QUIET)
if(TARGET te_cooker AND Python3_Interpreter_FOUND)
  add_test(NAME te_unity_extract_inject
    COMMAND ${Python3_EXECUTABLE} -I ${CMAKE_SOURCE_DIR}/tools/unity_extract/inject_clips.py
            --glb ${CMAKE_SOURCE_DIR}/tests/assets/gltf/RiggedSimple.glb
            --part ${CMAKE_SOURCE_DIR}/tests/assets/gltf/RiggedSimple.glb
            --part ${CMAKE_SOURCE_DIR}/tests/assets/gltf/ground.glb --part-bone ground.glb=Z_UP/Armature/Bone
            --out ${CMAKE_BINARY_DIR}/cooked_test/rigged_simple_anim.glb
            --clip spin=${CMAKE_SOURCE_DIR}/tests/assets/clips/rigged_simple_spin.json)
  # --part: ghep chinh no lam part thu 2 -> skin hop nhat van 2 joint; ground.glb (3 primitive khong skin) gan vao joint
  # 'Bone' (skin 1 joint, trong so 1) -> mesh 5 primitive (cooker: 5 renderable skinned)
  set_tests_properties(te_unity_extract_inject PROPERTIES FIXTURES_SETUP rigged_anim_glb
                       PASS_REGULAR_EXPRESSION "2 part ghep \\(4 primitive, 3 gan xuong, 0 node cung\\); 0 texture thay; skin 2 joint; 1 animation them \\(tong 2\\), 26 frame")
  add_test(NAME te_export_character
    COMMAND ${Python3_EXECUTABLE} -I -B ${CMAKE_SOURCE_DIR}/tools/unity_extract/export_character.py
            --driver ${CMAKE_BINARY_DIR}/cooked_test/rigged_simple_anim.glb
            --recipe ${CMAKE_SOURCE_DIR}/tests/assets/clips/character.json
            --out ${CMAKE_BINARY_DIR}/cooked_test/actor.xml)
  set_tests_properties(te_export_character PROPERTIES FIXTURES_REQUIRED rigged_anim_glb FIXTURES_SETUP actor_xml)
  add_test(NAME te_cooker_character
    COMMAND te_cooker --input ${CMAKE_BINARY_DIR}/cooked_test/rigged_simple_anim.glb
            --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/RiggedSimple.glb
            --input ${CMAKE_SOURCE_DIR}/tests/assets/gltf/ground.glb
            --character ${CMAKE_BINARY_DIR}/cooked_test/actor.xml
            --output ${CMAKE_BINARY_DIR}/cooked_test/actor --name actor --source-class production --texture-format rgba8)
  set_tests_properties(te_cooker_character PROPERTIES FIXTURES_REQUIRED actor_xml FIXTURES_SETUP actor_pak)
  set_property(TEST te_tests APPEND PROPERTY FIXTURES_REQUIRED actor_pak)
  set_source_files_properties(test_controller.cpp PROPERTIES COMPILE_DEFINITIONS TE_TEST_ACTOR_PAK)
  add_test(NAME te_cooker_rigged_anim
    COMMAND te_cooker --input ${CMAKE_BINARY_DIR}/cooked_test/rigged_simple_anim.glb --output ${CMAKE_BINARY_DIR}/cooked_test/rigged
            --name rigged --source-class production --platform desktop --texture-format rgba8)
  set_tests_properties(te_cooker_rigged_anim PROPERTIES FIXTURES_REQUIRED rigged_anim_glb
                       PASS_REGULAR_EXPRESSION "them 2 node to tien co animation lam joint \\(4 joint\\)")
endif()
