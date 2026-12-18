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

## Đã kiểm chứng (2026-12-18)

| Model | Prefab | Joint (skin + tổ tiên) | Clip | Kết quả |
|---|---|---|---|---|
| `npc_10yingwei` | 10001070 | 21 + 1 (`Bip01`) | 6 (idle, run, gongji1, shouji, daodisiwang, shiti; rig dùng chung `npc_heiyitouling`) | đứng thẳng, chạy đúng; Vulkan + GLES3 + MuMu |
| `npc_duanyu1year` | 10000016 | 63 + 1 | 31 (đủ bộ đứng/đi/chạy/cảnh giác/tấn công 1–3/trúng đòn/chết…) | đúng; 0,07 ms anim CPU |
| `boss_dongkulong` | 17000325 | 148 + 3 | 2 (`chuchang` vào sân, `siwang` chết; clip chiến đấu nằm ở bảng khác) | 151 joint (cap 160), 0,17 ms anim |

Fixture test không phụ thuộc tham chiếu: `tests/assets/clips/rigged_simple_spin.json` + `RiggedSimple.glb` → ctest
`te_unity_extract_inject` (ghép) và `te_cooker_rigged_anim` (cooker thêm 2 node tổ tiên `Z_UP/Armature` làm joint).

## Chưa làm

Clip `Take 001` dạng lạ (assert trong `clips.py`), kênh Euler, `events` (bước chân/âm) và `floats`; retarget giữa rig
khác tên xương; bảng clip của quái/boss (MonsterAttrExTable); nén clip (ozz) — xem roadmap Phase 2.
