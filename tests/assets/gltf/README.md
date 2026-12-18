# Model glTF mẫu cho test cooker / skinning

Lấy từ [KhronosGroup/glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets) (bản `glTF-Binary`), chỉ dùng làm
fixture test và demo skinning (không phải tài nguyên game).

| File | Nội dung | Giấy phép |
|---|---|---|
| `Fox.glb` | 1 mesh skinned 576 tri, 24 joint, 3 clip (`Survey`, `Walk`, `Run`), texture 1024² | Model: PixelMannen, CC0 1.0. Rigging & animation: tomkranis, CC BY 4.0. Chuyển glTF: @AsoboStudio và @scurest, CC BY 4.0 |
| `RiggedSimple.glb` | 1 mesh skinned, 2 joint, 1 clip | © 2017 Cesium, CC BY 4.0 |
| `ground.glb` | tổng hợp (`make_ground.py`, 1,7 KB): đất 40×40 m y=0 (`terrain_splat`), sàn 10×10 m y=1, mái y=5 | TEngine, không ràng buộc |

CTest `te_cooker_fox` cook `Fox.glb` (`--source-class production --platform desktop`) vào `<build>/cooked_test/` để kiểm tra
skeleton/animation cooker không hỏng. Xem bằng tay:

```
te_cooker --input tests/assets/gltf/Fox.glb --output cooked_fox --name fox --source-class production --platform desktop
sample_10_scene_viewer --manifest cooked_fox/fox.manifest --scene Fox --anim Run      # F2 đổi clip
```

`../clips/rigged_simple_spin.json` là clip tổng hợp (định dạng JSON của `lacduong-threejs/pipeline/clips.py`: track theo
đường dẫn `Z_UP/Armature/Bone`, quay 180° trong 1 s, 25 fps) cho ctest `te_unity_extract_inject` (ghép vào `RiggedSimple.glb`
bằng `tools/unity_extract/inject_clips.py`; `--part` chính nó + `--part-bone ground.glb=Z_UP/Armature/Bone` gắn 3 primitive
cứng vào joint `Bone`) và `te_cooker_rigged_anim` (cooker giữ `Z_UP`, `Armature` làm joint tổ tiên).

`ground.glb` + `../spawns/ground.txt` là fixture cho ctest `te_cooker_ground_spawns` (`--spawns`: 4 Fox đặt vào zone `ground`,
ray đo nền phải lấy sàn y=1 cho NPC A, đất y=0 cho NPC B dưới mái, giữ y file cho NPC C ngoài hộp; NPC D có `quest=`).
