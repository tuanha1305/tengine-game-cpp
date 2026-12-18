# unity_extract — lấy clip thật từ bộ tham chiếu qua `lacduong-threejs`

Hai script Python bắc cầu giữa trình xem three.js `D:\tengine-unity\TEngine\lacduong-threejs` (đã giải mã AnimationClip,
bảng game, prefab của Tân Thiên Long 3D) và cooker của TEngine. **Không** viết lại bằng UnityPy. Mọi thứ sinh ra là tài
nguyên **tham chiếu** (xem `docs/06` §0): ghi ra ngoài repo (`D:\tengine-unity\TEngine\resource3d-anim\`), cook với
`--source-class reference`, không commit, không phát hành.

```
decode_clips.py  (cần Python có NumPy, đọc pipeline lacduong)        inject_clips.py (chỉ thư viện chuẩn)
prefab ──CharModelEx──► BaseAnimGroup/ExtAnimGroup ──► AnimResTable   GLB tham chiếu + <id>.json + cây prefab
       └─(không có)──► bundle <prefab>.t ──► CAB tham chiếu có clip      │ dựng lại node thiếu (Bip01…), gắn lại cha
                                   │ clips.convert (pipeline/clips.py)   │ TRS bind = cây prefab (hoặc frame 0 clip)
                                   ▼                                     │ lấy mẫu Hermite theo rate gốc → LINEAR
                        <out>/<id>.json + clips.json ───────────────────►▼ GLB có animation ──► te_cooker ──► pak
```

## decode_clips.py

```
python tools/unity_extract/decode_clips.py --lacduong D:/tengine-unity/TEngine/lacduong-threejs \
    --out D:/tengine-unity/TEngine/resource3d-anim/clips --prefab 10001070 --prefab 10000016 --prefab 17000325 --all
```

- `--prefab`: số trong cột `prefabs` của `resource3d/models.csv` (bỏ `.t`). Mặc định chỉ lấy 4 vai chuẩn
  `zhanli/zoulu/paobu/jingjie` → `idle/walk/run/alert`; `--all` lấy mọi clip trong nhóm anim (tấn công `gongji1-3`,
  trúng đòn `shouji`, chết `daodisiwang`, xác `shiti`, nghỉ `xiuxian`…), tên clip giữ nguyên pinyin.
- Prefab không có trong CharModelEx (boss/quái `17xxxxxx`) → đi theo bundle `<prefab>.t` và các CAB nó tham chiếu
  (cột `animations` của `goc/bundles.csv`).
- Clip đã có trong `lacduong/assets/maps/npc/actions/<id>.json` thì sao chép; chưa có thì giải mã từ `UnityFS.zip`
  hoặc chỉ mục APK (bundle chỉ có trên MuMu cần `--device`, chậm). Clip có kênh Euler hoặc chỉ có track camera bị bỏ.
- Ghi thêm **cây transform của prefab** (`hierarchy`: đường dẫn + TRS cục bộ từng node, đã đổi trục sang glTF) để
  inject đặt lại cả joint không có track.
- Chỉ **đọc** lacduong (thêm `pipeline/` vào `sys.path`, `chdir` sang đó). Cần cùng Python đã chạy pipeline
  (3.13 + NumPy; `pip install numpy` nếu thiếu).

Định dạng `<id>.json` (của `pipeline/clips.py`): `tracks{đường dẫn xương → {q:[t,x,y,z,w…], p:[t,x,y,z…], s}}`,
`tangents` (1 hoặc 2 tiếp tuyến/key, đơn vị giá trị/giây), `rate` (25), `wrap` (2 loop, 1/8 once, 4 ping-pong),
`events`, `floats` (kênh không phải TRS, chưa dùng).

## inject_clips.py

```
python tools/unity_extract/inject_clips.py --glb <resource3d>/npc/models/npc_10yingwei__194_9_….glb \
    --out D:/tengine-unity/TEngine/resource3d-anim/npc_10yingwei.glb \
    --manifest D:/tengine-unity/TEngine/resource3d-anim/clips/clips.json --prefab 10001070
python tools/unity_extract/inject_clips.py --glb a.glb --out b.glb --clip idle=50009189.json --clip run=50009187.json
```

`--part <glb>` (lặp lại): ghép GLB part cùng rig vào GLB gốc **trước** bước dựng cây: buffer/bufferView/accessor/ảnh/
texture/material của part nối vào; node joint của part map theo tên (thiếu thì tạo, cây prefab đặt lại cha sau); skin
hợp nhất = joint gốc + joint mới của part (inverse bind của part, cảnh báo nếu joint trùng tên mà inverse bind khác);
`JOINTS_0` của primitive part đánh lại số theo skin hợp nhất; primitive thêm vào mesh thân → cooker ra **1 skeleton,
1 skin instance** cho cả NPC (vũ khí theo tay, tóc theo đầu).

Part **không skin** (mesh cứng, `models/<prefab>.json` không có `joints`):

- `--part-bone part.glb=Bip01/.../Weapon_R/X` (lacduong `attached`): node X được dựng theo đường dẫn (cây prefab đặt TRS),
  thêm vào skin nếu chưa là joint (inverse bind = identity); primitive nhận `JOINTS_0 = X`, `WEIGHTS_0 = 1`. Nếu X đã là
  joint có inverse bind, đỉnh/pháp tuyến được nhân `inverse(inverseBind)` để vào không gian bind → cùng 1 skin instance.
- `--root-transform <16 số>` + `--part-transform part.glb=<16 số>` (mô hình tĩnh, lacduong `rootTransform × part.transform`,
  thường xoay X −90°): nhân vào node gốc GLB / tạo node mới mang mesh part với `matrix` đó.
- `--texture part.glb:0=anh.png` (hoặc tên GLB gốc): thay texture màu của primitive thứ 0 bằng PNG → material mới
  (sampler giữ), dùng cho bảng vật liệu NPC `assets/maps/npc/actor-materials/index.json`.
- Chưa: `rigidBone` (part cứng gắn xương bằng ma trận riêng, 1 prefab `npc_damuyu` 005_TLS).

Vì sao cần dựng lại cây: GLB tham chiếu chỉ giữ joint **có trọng số**, ở không gian mesh (nằm dọc trục Z), bỏ node cha
không biến dạng. Với rig Biped, `Bip01` (hướng đứng + root motion) bị bỏ, `Bip01 Pelvis` thành gốc; boss còn thiếu
node trung gian (lb_04 treo dưới lb_02 vì thiếu lb_03). Script:

1. Có cây prefab: mọi node GLB có tên trong cây được đặt đúng cha (tạo node thiếu, gắn lại node gốc hoặc node đang treo
   dưới tổ tiên xa hơn) và TRS cục bộ = prefab (bind = tư thế nghỉ Unity). Không có cây: bind = frame 0 clip đầu.
2. Mỗi track: lấy mẫu Hermite (hoặc tuyến tính nếu không có tiếp tuyến; quaternion chuẩn hoá lại) đều theo `rate`
   gốc (`--fps` để đổi) → sampler `LINEAR`; track 1 key → 1 keyframe. Track của node tạo mới không phải tổ tiên node
   GLB nào (camera, helper) bị bỏ. Animation glTF mang `extras.te_source/te_wrap/te_rate`.
3. Node có track được đổi `matrix` → TRS (glTF bắt buộc).

Sau đó cooker (`tools/cooker/README.md`, mục skeleton): node tổ tiên có animation được giữ làm joint không trọng số nên
`Bip01` áp đúng; `skinRadius` đo trong không gian joint (inverse bind × đỉnh) và bounds renderable skinned lấy từ joint
ở bind pose, không phụ thuộc tư thế của node trong GLB.

## export_spawns.py — vị trí NPC theo map → bảng spawn

```
python -X utf8 tools/unity_extract/export_spawns.py --lacduong D:/tengine-unity/TEngine/lacduong-threejs \
    --resource3d D:/tengine-unity/TEngine/resource3d --map 008_SZ --out D:/tengine-unity/TEngine/resource3d-anim --inject
te_cooker --input <resource3d>/map/levels/008_SZ.glb --input <resource3d-anim>/npc/008_SZ \
    --spawns <resource3d-anim>/spawns/008_SZ.txt --output cooked --name zones --platform android --source-class reference \
    --overrides tools/cooker/overrides/008_SZ.txt
sample_10_scene_viewer --manifest cooked/zones.manifest --scene 008_SZ --target -66,50,52 --dist-scale 0.025
```

- Đọc `assets/maps/npc/<map>.json` (mục `type: quest` = `ClientSceneNpc`: prefab, `x/z` toạ độ bản đồ, `yaw` độ, tên tiếng
  Việt, uid; `navigation` = điểm AutoSearch, bỏ) + `models/<prefab>.json` (GLB từng part, `scale`, `static`, clip mặc định).
  Quy ước giống `map-npc.js`: vị trí glTF `(-x, nền, z)`, `rotation.y = -yaw°`, scale uniform. Trùng (prefab, x, z) (NPC
  theo điều kiện nhiệm vụ) → 1 thể hiện. Cao độ **không có** trong bảng game (three.js raycast lúc chạy) → cooker đo nền.
- `--inject`: 1 lần `decode_clips.py` cho mọi prefab của map (vai `idle/walk/run/alert`), rồi `inject_clips.py` từng
  prefab → `<out>/npc/<map>/<scene>.glb`, tên scene = `<stem GLB thân>_<prefab>` (vd `npc_duanyu1year_10000016`).
  **NPC nhiều part**: thân = part nhiều joint nhất (thứ tự part không cố định: vũ khí/khiên/tóc có thể đứng trước), các
  part còn lại có GLB → `--part` ghép vào thân (xem dưới); NPC kiểu người chơi có thân `close_*` không có trong
  `resource3d` → bỏ cả prefab (vũ khí đứng một mình vô nghĩa). Không giải mã được clip / mô hình tĩnh 1 part → sao chép
  GLB, dòng spawn ghi `clip=none`. GLB cũ không còn prefab nào dùng bị xoá (cooker sẽ coi GLB thừa là zone riêng).
- **Điều kiện nhiệm vụ**: `conditions [start, kiểu vào, end, kiểu ra]` của ClientSceneNpc ghi nguyên thành
  `quest=start,kiểu,end,kiểu`; không lọc gì ở bước xuất (chỉ gộp mục trùng prefab + chỗ + điều kiện). Runtime
  `world::spawnVisible` (chuyển từ `mission-state.js present()`) quyết định hiện/ẩn theo trạng thái quest của người chơi
  (`NpcQuestSource`: None / Query / Window / All). `008_SZ`: **mọi** NPC đều có điều kiện (kể cả "thường trực" như Đóa Hoa
  `[1003001, 1, 0, 0]` = sau khi nộp quest mở đầu); 56 NPC ở 3 "kho" có kiểu vào 3 (chỉ khi đang làm quest) → viewer chế
  độ `window` (mặc định: coi quest mở đã nộp, quest đóng chưa đụng) hiện 62/132, `--quests all` hiện hết.
- Part cứng / texture: `static` → `--root-transform rootTransform × transform` (+ `--part-transform` cho part phụ);
  `attached` → `--part-bone`; `actor-materials/index.json` (`usage[prefab][file]` có `models` → `overrides` → `materials[..].tid`)
  → `--texture`. Trường `texture: prefab|prefab_variant|direct` trong `models/*.json` chỉ là nhãn cách pipeline khớp texture,
  không phải texture khác.
- Ghi `<out>/spawns/<map>.txt` (`zone`, mỗi dòng `npc scene= x= z= yaw= scale= clip= [static=1] [quest=] prefab= uid= name=`),
  cooker `--spawns` (xem `tools/cooker/README.md`) → asset `spawns/<zone>`, runtime `world::NpcSpawner`.
- `008_SZ`: 157 mục quest → 132 spawn (25 không có model/GLB thân), 76 prefab, 68 GLB có clip; 6 prefab nhiều part (thân +
  vũ khí: `npc_daozeibing`, `npc_fuzeibing`; thân + khiên `npc_youji`; tóc + chân + thân `npc_abi`; thổ phỉ + thú cưỡi
  `npc_tufei` 2 rig Bip01/Bip02 → 61 joint); 3 mô hình tĩnh xoay X −90° (Lò Thuốc, Đóa Hoa, Mạn Thù Sa Hoa); 5 prefab
  thay texture (Âu Dương Tu `npc_chenfuzhi02`, Huyền Cơ Thần Tướng, Thực Cốt Độc Cáp, Thụy Bà Bà, Tiểu Ngải). Cook:
  132/132 trúng nền (27 trên sàn). Part gắn xương kiểm bằng prefab 10001828 Hư Trúc (031_LY: `npc_2026chun_ji` → `Bone016`).

## export_audio.py — bank âm thanh theo map

```
python -X utf8 tools/unity_extract/export_audio.py --lacduong D:/tengine-unity/TEngine/lacduong-threejs \
  --map 008_SZ --out D:/tengine-unity/TEngine/resource3d-anim
```

Đọc `assets/maps/audio/<map>.json` (pipeline `audio_catalog.py` của lacduong: `music`/`ambient` = id track, `conditional`
= AudioSource đặt trong cảnh với `position` **đã ở không gian three.js/glTF** (không đổi dấu x như spawn), `near`/`far`,
`volume`, `pitch`, `loop`), chép các Ogg (đã giải mã từ FSB5 bởi lacduong) sang `<out>/audio/<map>/` và ghi
`<out>/audio/<map>.txt` cho `te_cooker --audio`. `008_SZ`: nhạc 10012, môi trường 10716, 6 nguồn nước (`HJ_Chengshi_Neihe`).
Tài nguyên tham chiếu: ngoài repo, không commit.

## Đã kiểm chứng (2026-12-18)

| Model | Prefab | Joint (skin + tổ tiên) | Clip | Kết quả |
|---|---|---|---|---|
| `npc_10yingwei` | 10001070 | 21 + 1 (`Bip01`) | 6 (idle, run, gongji1, shouji, daodisiwang, shiti; rig dùng chung `npc_heiyitouling`) | đứng thẳng, chạy đúng; Vulkan + GLES3 + MuMu |
| `npc_duanyu1year` | 10000016 | 63 + 1 | 31 (đủ bộ đứng/đi/chạy/cảnh giác/tấn công 1–3/trúng đòn/chết…) | đúng; 0,07 ms anim CPU |
| `boss_dongkulong` | 17000325 | 148 + 3 | 2 (`chuchang` vào sân, `siwang` chết; clip chiến đấu nằm ở bảng khác) | 151 joint (cap 160), 0,17 ms anim |

Fixture test không phụ thuộc tham chiếu: `tests/assets/clips/rigged_simple_spin.json` + `RiggedSimple.glb` → ctest
`te_unity_extract_inject` (ghép clip + `--part` chính nó: skin hợp nhất 2 joint, 2 primitive) và `te_cooker_rigged_anim`
(cooker thêm 2 node tổ tiên `Z_UP/Armature` làm joint, 2 renderable skinned chung skeleton).

## Chưa làm

Clip `Take 001` dạng lạ (assert trong `clips.py`), kênh Euler, `events` (bước chân/âm) và `floats`; retarget giữa rig
khác tên xương; bảng clip của quái/boss (MonsterAttrExTable); nén clip (ozz); part `rigidBone`; NPC kiểu người chơi
(thân `close_*` không có trong `resource3d`), điểm navigation; nguồn trạng thái quest thật (hiện game chưa có hệ nhiệm vụ,
viewer giả lập bằng `--quests`) — xem roadmap Phase 2.
