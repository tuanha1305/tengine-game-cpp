# Nhân vật, animation và trang bị

Cập nhật ngày 2026-12-21. Cả `10_scene_viewer` và `20_town` nhận `--character <tên>`. Nếu thiếu định nghĩa hợp lệ, viewer giữ đường nạp player cũ. Android đọc `debug.tengine.character`.

## Tạo và chạy nhân vật

1. Chuẩn bị GLB có skeleton và các clip đã gắn vào rig. Với nguồn Unity đã trích, dùng [inject_clips.py](../tools/unity_extract/README.md). Chọn tên clip có trong GLB, kiểm tra trục của bàn tay và tên xương phân biệt hoa thường.
2. Khai báo chuyển động, marker và trang bị theo [JSON mẫu](../tests/assets/clips/character.json). Đặt `initial` cho lựa chọn mặc định từng slot. Mỗi món có thể có `x/y/z`, `pitch/yaw/roll` (độ) và `scale` dương. `eventsFrom` cùng `eventMap` chuyển thời điểm sự kiện đã trích sang phase clip.
3. Chạy exporter và cooker. Ví dụ dưới dùng dữ liệu do chính dự án chuẩn bị trong thư mục riêng. Thêm `--input` cho từng GLB có trong định nghĩa. Với dữ liệu tham chiếu, dùng `--source-class reference` và giữ cả thư mục đầu ra ngoài Git.

```powershell
python -I -B tools/unity_extract/export_character.py --driver private/hero.glb --recipe private/hero.json --out build/hero.xml
$bin = 'build/windows-gcc-debug'
& "$bin/tools/cooker/te_cooker.exe" --input private/models --input private/hero.glb --character build/hero.xml --source-class reference --platform desktop --script samples/10_scene_viewer/scripts/combat.luau --vfx samples/10_scene_viewer/vfx --output build/actors --name actors --single-pak
& "$bin/samples/10_scene_viewer/sample_10_scene_viewer.exe" --pak private/008_SZ.pak --pak build/actors/actors.pak --scene 008_SZ --target -143,50,133 --character hero
```

Thêm `--audio` cho các clip âm thanh, xem [cú pháp cooker](../tools/cooker/README.md). Trên máy không có tài nguyên riêng, chạy CTest sau khi build tools và tests. Các fixture `te_unity_extract_inject`, `te_export_character` và `te_cooker_character` tạo dữ liệu kiểm thử từ rig mẫu và clip tổng hợp.

| Thao tác | Kết quả |
|---|---|
| Bấm lên mặt đất | Di chuyển trên navmesh khi map có dữ liệu |
| F6 | Đổi lớp quần áo, hoặc đổi thân nếu bộ đồ thay toàn thân |
| F7 / F8 | Đổi tóc / vũ khí, đi hết danh sách sẽ tháo |
| F9 | Thử attack, skill, hit, death và reset |
| 1 / 2 / 3 khi offline | Thử attack / skill / hit |
| Tab rồi 1 / 2 / 3 khi có server | Chọn mục tiêu và gửi lệnh cast theo bộ kỹ năng đã đăng ký |

## API Luau

```lua
te.on("character:impact", function(state, phase)
    te.log(state .. " @ " .. tostring(phase))
end)
-- Gọi sau khi player đã được tạo.
if te.character.state() ~= "unavailable" then
    te.character.equip("test_blade")
    te.character.rate(1.1)
    te.character.play("attack", true)
end
```

`equip` trả về trạng thái nhận yêu cầu. Dùng `unequip("weapon")` để tháo. `rate` nhận 0–8. `play` nhận hành động hoặc `reset`, tham số thứ hai cho phép ngắt. Idle, walk và run do tốc độ di chuyển điều khiển. Ngoài impact có `character:footstep`, `character:sound`, `character:effect`. Marker có thể gọi audio 3D và VFX. CombatClient báo cast, hit và HP. Server xác nhận sát thương. Luau nhận marker sau khi controller cập nhật xong để callback có thể đổi hành động an toàn.

## Vòng đời và giới hạn

- Một prefab có tối đa 32 lựa chọn cho body, head, face, hair, clothes, weapon và accessory. Scene gốc cung cấp skeleton. Mỗi slot giữ món đang dùng cho tới khi scene mới nạp qua ResourceSystem và remap thành công. Yêu cầu mới thay yêu cầu đang chờ. Handle có generation, đổi zone hoặc hủy driver giải phóng scene con. Renderer giữ cache tài nguyên theo tham chiếu và ngân sách.
- Mesh dùng chung tên xương lấy model pose của driver. Xương phụ giữ bind transform cục bộ. Socket điều khiển gốc rig tóc/mặt hoặc gắn vật cứng vào joint. Một bộ đồ ở slot body che mesh gốc sau khi sẵn sàng. Món sai socket giữ nguyên món cũ. Tên xương trùng nhau cần bind pose tương thích.
- `--hot-reload` theo dõi pak. Metadata cùng driver thay được lúc chạy. Đổi driver cần tạo lại nhân vật. Thay trang phục là trạng thái cục bộ. Giao thức NPC và replication hiện có tiếp tục đồng bộ di chuyển và chiến đấu. Chưa truyền bộ đồ tùy chọn cho client khác.
- Controller trộn idle–walk–run theo phase, hỗ trợ rig thiếu walk, crossfade và một lớp hành động có mask cây con hoặc additive theo bind pose. Death giữ frame cuối đến reset. Mỗi state tối đa 12 marker, phát bù tối đa 8 vòng mỗi tick. Root motion lấy dịch chuyển joint 0 của hành động, xử lý qua capsule offline. Khi nối mạng dùng chuyển động từ simulation.
- Clip v16 lưu một mẫu cho kênh TRS hằng sau lượng tử hóa. Runtime vẫn đọc v15. Controller yêu cầu trước clip trong graph. NPC dùng chung pose khi khớp clip, skeleton, thời gian lấy mẫu và mức chi tiết. Mặc định sau 40 m lấy mẫu mỗi 3 frame, sau 150 m giữ pose. Đường NPC giảm track phụ theo tên Finger, Hair, Cloth, QunBai ở xa. Số joint trong palette không đổi.

## Đánh giá ozz-animation

[ozz-animation](https://github.com/guillaumeblanc/ozz-animation) có [SamplingJob](https://github.com/guillaumeblanc/ozz-animation/blob/master/include/ozz/animation/runtime/sampling_job.h) và [BlendingJob](https://github.com/guillaumeblanc/ozz-animation/blob/master/include/ozz/animation/runtime/blending_job.h). Điểm tích hợp phù hợp là bước chuyển pose cục bộ sang model. Một thử nghiệm cần chuyển clip ở cooker, giữ thứ tự joint và mask, cấp context lấy mẫu, chuyển SoA sang layout palette của renderer và so sai số pose, bộ nhớ, thời gian CPU với cùng AOI. Giữ sampler hiện tại để tận dụng pak v15/v16, remap và cache đã có. Đây là đánh giá kiến trúc. Chưa tích hợp hoặc đo A/B với ozz.

## Đo hiệu năng

`[actors]` ghi số actor theo driver trong pass màu. Các part gắn cùng driver không làm tăng tổng. `drawn` là actor có mesh skinned được gửi vẽ, `hidden` do `r.maxSkins`, `dropped` do thiếu ngân sách vẽ. `culled` là các actor còn lại sau lọc hiển thị, gồm frustum và mask. Đây là thống kê lệnh vẽ, chưa kiểm tra occlusion từng pixel. `draws` là số lệnh vẽ skin. `shared` đếm pose dùng lại, có thể gồm NPC ngoài khung hình. RSS lấy theo tiến trình tại thời điểm ghi log.

### Desktop

Windows, RTX 3060, GCC Debug, Vulkan Low, `20_town` với manifest 008_SZ, `--character hero --target -143,50,133 --tier low --cvar r.maxSkins=0 --crowd N --crowd-radius 30 --no-hud --no-shapes --no-ui --no-vsync --frames 610`. N bằng tổng trừ player. Bảng lấy số trung bình trượt tại frame 600 của bản 6a3ab3b. Đây là crowd cục bộ.

| Tổng | Vẽ | Cull | Ẩn | Bỏ | ms/frame | RSS MB | Palette | Draw skin |
|---:|---:|---:|---:|---:|---:|---:|---:|---:|
| 1 | 1 | 0 | 0 | 0 | 0,45 | 232,5 | 3 | 5 |
| 50 | 25 | 25 | 0 | 0 | 2,69 | 191,2 | 4 | 12 |
| 100 | 50 | 50 | 0 | 0 | 4,43 | 259,6 | 4 | 12 |
| 200 | 89 | 111 | 0 | 0 | 7,70 | 260,6 | 12 | 20 |

### Android thật

Redmi Note 11, Adreno 610, Vulkan, APK town Release, map 008_SZ qua lacmap, cook Android Low với `--hlod-ratio 0.10`. Server TCP qua USB, `--aoi 100 --bot-radius 30 --spawn -143,50,133`. Cấu hình Low đã tinh chỉnh bằng `debug.tengine.cvars` với `r.maxSkins=0,r.lodBias=5,r.cellBudget=2,r.viewDistance=82,r.governorTargetMs=30`. Khoảng cách hiển thị bao phủ bán kính bot. Governor giảm độ phân giải cảnh khi cần. Vị trí bot và điểm spawn thay đổi giữa lượt.

Bản 08e8873, mỗi lượt gồm player và N−1 bot. Lấy trung bình các khoảng 120 frame sau khi bỏ 240 frame đầu, tính FPS từ thời gian trung bình. Cột vẽ và cull là mẫu cuối, khoảng vẽ và cột ẩn/bỏ lấy trên tất cả mẫu sau khởi động. RSS cao nhất bao gồm mẫu khởi động. Thời gian giữa hai log có thể dao động theo governor, vì vậy không suy ra chi phí mỗi bot bằng cách trừ hai hàng.

| Tổng | Frame đo | Vẽ cuối | Khoảng vẽ | Cull cuối | Ẩn | Bỏ | ms/frame | FPS | RSS cao nhất MB |
|---:|---:|---:|:---:|---:|---:|---:|---:|---:|---:|
| 1 | 720 | 1 | 1 | 0 | 0 | 0 | 30,067 | 33,26 | 209,5 |
| 50 | 960 | 21 | 20–28 | 29 | 0 | 0 | 28,725 | 34,81 | 195,0 |
| 100 | 960 | 41 | 38–46 | 59 | 0 | 0 | 29,384 | 34,03 | 197,7 |
| 200 | 840 | 90 | 75–90 | 110 | 0 | 0 | 33,287 | 30,04 | 194,7 |

Ở 100 actor, governor hạ hệ số động từ 1 xuống 0,68. Với cấu hình này, mục tiêu 30 FPS và RSS dưới 600 MB đã đạt trong lượt đo ngắn. Chưa kiểm tra khả năng duy trì sau khi máy nóng trong thời gian dài.

Lượt riêng ở 6a3ab3b với 100 bot + player có 20 khoảng đo 120 frame sau khi bỏ 240 frame khởi động. Trung bình 28,986 ms/frame (34,50 FPS), RSS cao nhất ghi nhận 206,2 MB. Trong các mẫu ổn định có 35–45 actor gửi vẽ và 56–66 bị cull, 0 ẩn và 0 bỏ. Kết quả này áp dụng cho 101 actor trong AOI. Chưa đo 100 nhân vật cùng lọt vào khung hình. Bản đầu 1573056 ở 100 actor gồm player, tầm nhìn 75 m, HLOD scale 0,2 và governor 33,3 ms đạt 29,92 FPS.

### Kiểm tra tích hợp

- GCC và MSVC trên Windows chạy 9/9 CTest. Viewer Vulkan và GLES3 đã chụp ảnh trên 008_SZ, thay trang bị và nhận marker cho cả attack và skill. Vulkan Validation được bật cả khi chạy `--sync`. Kiểm tra TCP với 6 bot có phản hồi sát thương, voice WASAPI và VFX.
- Stress Vulkan 2.430 frame, 800 vòng thay thân/tóc/vũ khí, 8 lần đổi giữa 008_SZ và 018_JY và thay metadata trong pak đang dùng. Cache GPU sau mỗi lần đổi zone ổn định ở 241 mesh, 56 texture. Test teardown kiểm tra không còn load đang chờ. Đây là phép thử ngắn, chưa có kết luận về rò rỉ dài hạn.
- Thử spawn/despawn bằng server 100 bot, AOI 13 m, bán kính bot 24 m trên desktop. Sau 6.010 frame, 300 vòng yêu cầu đổi trang bị và số actor dao động 38–65, RSS từ 319,7 xuống 290,3 MB, heap engine từ 18,3 lên 18,4 MB, GPU tối đa 165,7 MB. Không thấy tăng liên tục trong 10 mẫu. Lượt khác kết thúc ở frame 1.279 có heap 18,3 → 18,2 MB.
- Trong một số lượt Debug có cảnh báo thời gian thực thi Luau vượt ngân sách 3 ms/frame khi phát sinh sự kiện. Các lượt đánh và dùng skill đã nhận sát thương từ server, marker, audio và VFX. Cần theo dõi chi phí callback và lần nạp đầu trên thiết bị đích.
- Tài nguyên và ảnh kiểm tra cục bộ không phát hành. Demo dùng clip và vật liệu thay thế khi rig thiếu dữ liệu, bao gồm tiếng bước chân tổng hợp. [CI desktop và Android](https://github.com/tuanha1305/tengine-game-cpp/actions/runs/50730675340) và [CI Apple chạy thủ công](https://github.com/tuanha1305/tengine-game-cpp/actions/runs/50730686220) đã thành công ở 08e8873. Chưa đo trên thiết bị iOS.
