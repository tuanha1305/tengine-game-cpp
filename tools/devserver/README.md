# te_devserver — server dev tối giản

Server MMO authoritative tối giản (roadmap 70, `framework/include/te/framework/dev_server.h`) để chạy viewer/bot
mà không cần server thật: KCP/UDP + TCP cùng cổng, session mã hoá (`te/net/session.h`), protocol
`game/protocol/tengine.tep`.

```
te_devserver [--port 7777] [--bots 20] [--aoi 100] [--hz 20] [--spawn x,y,z] [--bot-radius 30] [--bot-speed 2.5]
             [--zone-id 1] [--manifest cooked/zones.manifest --zone 008_SZ] [--seconds N] [--no-encrypt] [--no-tcp] [--verbose]
```

- **Login**: mọi account đều vào được (`characterId` = hash account); `clientVersion` < 1 bị từ chối.
- **EnterZone**: spawn `Player` quanh `--spawn` (bán kính 4 m); `S2C_ZoneReady` trả vị trí.
- **MoveInput**: vị trí client là dự đoán; server kẹp quãng đường XZ theo `playerMaxSpeed` 6 m/s × 1,25 → vượt thì client
  nhận correction (snap nếu > 4 m). Có `--manifest/--zone` thì nạp collision/navmesh của zone để bám y phía server.
- **AOI**: `world::SpatialGrid` (lưới XZ), vào ≤ 100 m, ra > 110 m (hysteresis). Mỗi tick (20 Hz) gửi
  `S2C_EntitySpawn` cho entity mới vào và `S2C_Snapshot` toàn trạng thái AOI + `removed` + `ackInputTick`.
- **Bot**: `--bots N` lang thang trong `--bot-radius`, nghỉ 2 s giữa 2 điểm; `templateId` 1 → viewer vẽ `npc_10yingwei`.
- **CastSkill**: tra `SkillTable` (`DevServerConfig::skills`, mặc định `SkillTable::defaults`: 1 Kiếm Khí cd 1 s / 15 m, 2 Hỏa Cầu cd 3 s / 15 m, 3 Lôi Kích cd 6 s / 12 m): cooldown phía server (+50 ms slack) → `result 2`, ngoài tầm → `result 1`, kỹ năng lạ → `result 3`; trúng → damage `baseDamage + skillId % 7`, `S2C_SkillResult` tới mọi peer thấy caster; hp ≤ 0 hồi sinh. Thống kê `skillsRejected`.
- **Chat**: kênh 0 → người trong AOI; kênh khác → toàn server.
- Log mỗi 5 s: peer/bot, ms/tick, snapshot, input bị kẹp, AOI vào/ra, byte vào/ra.

Client: viewer `--server host:port [--account ten] [--tcp]` (Android: `setprop debug.tengine.server 192.168.0.137:7788`;
Windows phải cho `te_devserver.exe` nhận UDP/TCP qua firewall, không thì `adb reverse tcp:7788 tcp:7788` + server
`127.0.0.1:7788` + `debug.tengine.tcp 1`), hoặc `te::framework::MmoClient` trong game. Test tích hợp:
`te_tests -tc="framework:*"`.

Đo (desktop RTX, 12 bot, 1 người chơi): tick 0,02 ms (max 0,85 ms khi bám nền); KCP localhost RTT 12–16 ms, TCP 6 ms;
Redmi Note 11 qua adb reverse (TCP): RTT 8 ms, 20 snapshot/s ≈ 7,7 KB/s về / 0,9 KB/s lên, 44 s ổn định.

Chưa: delta/dirty bits, nhiều zone, persistence, lag compensation, chữ ký patch manifest.
