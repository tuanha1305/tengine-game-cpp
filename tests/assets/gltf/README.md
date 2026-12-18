# Model glTF mẫu cho test cooker / skinning

Lấy từ [KhronosGroup/glTF-Sample-Assets](https://github.com/KhronosGroup/glTF-Sample-Assets) (bản `glTF-Binary`), chỉ dùng làm
fixture test và demo skinning (không phải tài nguyên game).

| File | Nội dung | Giấy phép |
|---|---|---|
| `Fox.glb` | 1 mesh skinned 576 tri, 24 joint, 3 clip (`Survey`, `Walk`, `Run`), texture 1024² | Model: PixelMannen, CC0 1.0. Rigging & animation: tomkranis, CC BY 4.0. Chuyển glTF: @AsoboStudio và @scurest, CC BY 4.0 |
| `RiggedSimple.glb` | 1 mesh skinned, 2 joint, 1 clip | © 2017 Cesium, CC BY 4.0 |

CTest `te_cooker_fox` cook `Fox.glb` (`--source-class production --platform desktop`) vào `<build>/cooked_test/` để kiểm tra
skeleton/animation cooker không hỏng. Xem bằng tay:

```
te_cooker --input tests/assets/gltf/Fox.glb --output cooked_fox --name fox --source-class production --platform desktop
sample_10_scene_viewer --manifest cooked_fox/fox.manifest --scene Fox --anim Run      # F2 đổi clip
```
