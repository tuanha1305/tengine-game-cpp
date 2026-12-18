# tools/protocol — codegen protocol mạng

`protogen.py` đọc schema `.tep` (`game/protocol/tengine.tep`) và sinh:

- `game/protocol/gen/protocol.h` — C++ (`namespace te::proto`): struct với `write(net::ByteWriter&)` / `read(net::ByteReader&)` (kiểm tra biên, `false` khi cắt ngắn), `kId`/`kName` cho message, `messageName(id)`, enum + `<Enum>Name()`.
- `game/protocol/gen/protocol.luau` — module Luau dùng `buffer`: `P.<Msg>.encode(t) -> buffer`, `decode(buf) -> table`, `size(t)`, `P.encodeMessage(P.<Msg>, t)` (`[u16 id][payload]`), `P.decodeMessage(buf) -> name, t`, `P.nameOf(id)`, enum `P.<Enum>.<Tên>`.

Định dạng (như `te/net/protocol.h`): little-endian, `bool` 1 byte, `string`/`bytes` `[u16 len][data]`, mảng `[u16 count][...]`, enum theo kiểu gốc, `u64/i64` trong Luau là `number` (chính xác đến 2^53).

```
enum MoveFlags : u8 { None = 0, Running = 1 }
struct Vec3 { f32 x; f32 y; f32 z; }
message C2S_MoveInput id=0x0110 { u32 tick; Vec3 pos; f32 yaw; u8 flags; }
message S2C_Snapshot id=0x0210 { u32 tick; EntityState[] entities; u32[] removed; }
```

Chạy: `python tools/protocol/protogen.py game/protocol/tengine.tep --out game/protocol/gen`. File sinh **được commit**; CI chạy `--check` để bảo đảm khớp schema. Id message `< 0xFF00` (`0xFF00+` dành cho session: ping/pong/disconnect). Test khớp byte C++ ↔ Luau: `tests/test_net.cpp`.

Vì sao không FlatBuffers: xem docs/01 §4.10 (gói nhỏ, không cần zero-copy, tránh `flatc` + runtime Lua của FlatBuffers).
