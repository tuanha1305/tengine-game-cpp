# 07. UI (XML) & Script (Luau)

> Quyết định: **layout UI viết bằng XML**, cook offline sang binary; logic UI bằng **Luau**; render qua RHI của engine trong subpass cuối của main pass (docs/03 §2). Tài liệu này là đặc tả cho `engine/ui/` và `engine/script/`.

---

## 1. Mục tiêu & ràng buộc

| Mục tiêu | Cách đạt |
|---|---|
| MMO có hàng trăm màn hình, team UI làm song song với engine | XML data-driven, hot-reload trên desktop và device, không cần build lại C++ |
| 1–3 draw call cho toàn bộ UI trên máy yếu | Retained tree → batcher sort theo atlas + clip rect, 1 vertex buffer động/frame |
| Chữ tiếng Việt + CJK sắc nét ở mọi DPI | FreeType glyph cache động (R8 atlas) + MSDF cho chữ lớn; UI vẽ ở độ phân giải native |
| Bộ nhớ UI ≤ 30 MB tier Low (docs/04) | Atlas ASTC 4×4, virtualized list, widget pool, layout binary memcpy |
| Hot-update không qua store | XML cook → `.uib` + Luau bytecode đóng pak, tải CDN, ký Ed25519 |
| Quen thuộc với dev từ Android/Unity | Cú pháp gần Android layout XML + XAML; thuộc tính flexbox (Yoga) |

---

## 2. Schema XML

### 2.1 Ví dụ

```xml
<!-- ui/screens/shop.xml -->
<Screen name="Shop" style="@styles/common.xml" script="screens/shop.luau" safeArea="all">
  <Panel id="root" flexDirection="column" flexGrow="1" padding="16" background="@tex/ui/bg_panel" slice="24">

    <Row id="header" height="72" alignItems="center" justifyContent="space-between">
      <Text text="@str/shop.title" font="title" size="32" color="#F2E6C9"/>
      <Button id="btnClose" image="@tex/ui/ic_close" width="56" height="56" onTap="OnClose"/>
    </Row>

    <TabBar id="tabs" items="{{shop.categories}}" selected="{{shop.selectedTab}}" onChange="OnTabChanged"/>

    <!-- Danh sach ao hoa: chi tao widget nhin thay -->
    <List id="items" flexGrow="1" itemTemplate="@tpl/shop_item" items="{{shop.items}}"
          orientation="vertical" spacing="8" virtualized="true" onItemTap="OnItemTap"/>

    <Row height="88" alignItems="center" justifyContent="flex-end" gap="12">
      <Text text="{{player.gold | number}}" font="body" size="24" color="#FFD866"/>
      <Image src="@tex/ui/ic_gold" width="32" height="32"/>
      <Button id="btnBuy" text="@str/shop.buy" style="primary" enabled="{{shop.canBuy}}" onTap="OnBuy"/>
    </Row>
  </Panel>
</Screen>
```

```xml
<!-- ui/templates/shop_item.xml -->
<Template name="shop_item" width="100%" height="96">
  <Row padding="8" gap="12" background="@tex/ui/row_bg" slice="12" pressedTint="#DDDDDD">
    <Image src="{{item.icon}}" width="80" height="80"/>
    <Column flexGrow="1" justifyContent="center">
      <Text text="{{item.name}}" font="body" size="22" color="{{item.rarityColor}}"/>
      <Text text="{{item.desc}}" font="body" size="16" color="#A8A090" maxLines="2" ellipsis="true"/>
    </Column>
    <Text text="{{item.price | number}}" font="body" size="22" color="#FFD866" alignSelf="center"/>
  </Row>
</Template>
```

### 2.2 Phần tử (widget)

| Phần tử | Mô tả | Thuộc tính riêng |
|---|---|---|
| `Screen` | Gốc 1 màn hình; 1 Luau module | `script`, `style`, `safeArea`, `modal`, `layer` (hud/window/popup/toast) |
| `Panel` / `Row` / `Column` | Container flex (`Row` = flexDirection row, `Column` = column) | `background`, `slice` (9-slice), `clip` |
| `Image` | Ảnh atlas/texture | `src`, `tint`, `slice`, `fill` (stretch/fit/cover), `fillAmount`, `fillDir` |
| `Text` | Chữ | `text`, `font`, `size`, `color`, `align`, `maxLines`, `ellipsis`, `outline`, `shadow`, `rich` |
| `Button` | Image/Text + state | `text`, `image`, `pressedTint`, `disabledTint`, `enabled`, `onTap`, `onLongPress` |
| `Toggle`, `Slider`, `ProgressBar` | Điều khiển cơ bản | `value`, `min`, `max`, `onChange`, `fillImage` |
| `Input` | Ô nhập (IME native qua platform). *Đã làm:* `placeholder` (`@str`), `maxLength` (0 = 255), `password` (`*`), `onSubmit` → `ui:<Handler>(screen, text)` khi Enter/Done, `onChange` mỗi lần sửa; desktop SDL3 text input + Backspace/Esc, Android bàn phím ảo GameTextInput (`AndroidHost::setSoftKeyboard/setImeText`); con trỏ nhấp nháy, chạm ngoài = bỏ focus, phím scene bị chặn khi đang nhập | `placeholder`, `maxLength`, `password`, `onSubmit`, `onChange` |
| `ScrollView` | Cuộn 1 trục | `orientation`, `inertia`, `scrollbar` |
| `List` / `Grid` | Danh sách ảo hoá | `items`, `itemTemplate`, `virtualized`, `spacing`, `columns`, `onItemTap` |
| `TabBar` | Tab | `items`, `selected`, `onChange` |
| `Spacer` | Khoảng trống flex | `flexGrow` |
| `Include` | Chèn XML khác | `src`, tham số `p:*` |
| `Template` | Mẫu item cho List/Grid | — |
| `Canvas3D` | Texture từ RenderGraph pass (preview nhân vật) | `renderTarget`, `width`, `height` |
| `WorldAnchor` | Neo widget vào vị trí world (tên, HP bar) | `entity`, `offset`, `scaleWithDistance` |

Thuộc tính layout dùng đúng tên **Yoga/flexbox**: `width/height/minWidth/maxHeight` (px, `%`, `auto`), `flexGrow/flexShrink/flexBasis`, `flexDirection`, `justifyContent`, `alignItems`, `alignSelf`, `flexWrap`, `gap`, `margin*`, `padding*`, `position` (relative/absolute), `left/top/right/bottom`, `aspectRatio`, `display` (flex/none). Đơn vị px là **dp** (scale theo DPI; tham chiếu 720p = 1.0).

Thuộc tính chung: `id`, `style` (class trong file style), `visible`, `opacity`, `rotation`, `scale`, `pivot`, `hitTest`, `tooltip`, `anim` (tên animation khai báo).

### 2.3 Tham chiếu & binding

| Cú pháp | Ý nghĩa |
|---|---|
| `@tex/ui/ic_gold` | Asset texture (hash → AssetId), cooker thay bằng handle + atlas rect |
| `@str/shop.title` | Chuỗi localization (bảng theo ngôn ngữ, tiếng Việt mặc định) |
| `@styles/common.xml`, `@tpl/shop_item` | Style sheet / template |
| `{{shop.items}}` | **Data binding** một chiều từ Luau `view model`; `{{a.b \| number}}` qua formatter (`number`, `time`, `percent`, `upper`) |
| `onTap="OnBuy"` | Gọi hàm `OnBuy(self, widget, event)` trong module Luau của Screen |
| `#RRGGBB[AA]` | Màu sRGB |

Style sheet:

```xml
<Styles>
  <Style name="primary" base="button">
    <Set background="@tex/ui/btn_gold" slice="20" font="body" size="24" color="#3A2A10" height="64" paddingHorizontal="32"/>
    <State pressed tint="#D0D0D0" scale="0.97"/>
    <State disabled tint="#808080" opacity="0.6"/>
  </Style>
  <Animation name="popIn" duration="0.18" ease="outBack">
    <Key t="0" scale="0.8" opacity="0"/>
    <Key t="1" scale="1" opacity="1"/>
  </Animation>
</Styles>
```

### 2.4 Quy ước

- Tên phần tử PascalCase, thuộc tính camelCase, id snake_case hoặc camelCase ổn định (Luau truy cập qua `self.ui.btnBuy`).
- Một `Screen` = 1 file XML + 1 module Luau cùng tên. Template và style dùng chung nằm trong `ui/templates/`, `ui/styles/`.
- Không có logic trong XML (không if/for); điều kiện hiển thị đi qua binding (`visible="{{quest.hasReward}}"`), danh sách đi qua `List`.
- Schema XSD sinh từ reflection widget (`tools/reflect`) để IDE autocomplete và cooker validate.

---

## 3. Pipeline: XML → binary

```
ui/**/*.xml ──▶ cooker (pugixml) ──▶ validate XSD ──▶ resolve @tex/@str/@tpl/@styles
            ──▶ flatten Include/Template ──▶ bảng binding + bảng handler
            ──▶ .uib (binary widget tree, POD, memcpy) + manifest phụ thuộc (texture, font, luau)
```

- Runtime **không parse XML**. `.uib`: header (version, số node, số binding, số string), mảng node SoA (type, parent, layout props đã nén, style ref, asset ref), bảng string UTF-8, bảng binding (path hash → node/attr), bảng handler (tên → StringId).
- **Hot-reload**: desktop/dev build có đường parse XML trực tiếp (pugixml trong `te_ui_dev` chỉ link ở dev build) + file watcher; trên device nhận `.uib` mới qua lệnh editor.
- Validate lúc cook: thuộc tính không hợp lệ, asset thiếu, binding không khớp schema view model (khai báo trong Luau bằng type annotation), vượt ngân sách (số node/màn hình, số atlas tham chiếu).

---

## 4. Runtime `engine/ui/`

```
UiSystem
 ├─ ScreenStack (layer: hud / window / popup / toast; modal, back handling)
 ├─ WidgetTree (SoA: Transform, Layout(Yoga node), Style, Visual, HitTest, Binding)
 ├─ LayoutEngine (Yoga; chỉ tính lại subtree dirty)
 ├─ Binding (ViewModel từ Luau → dirty flag → cập nhật widget)
 ├─ Input (touch → hit test theo z-order/clip → gesture tap/long/drag/scroll → handler Luau)
 ├─ Anim (tween POD theo keyframe trong style; chạy C++)
 ├─ Text (FreeType + glyph cache R8 atlas 1024²–2048², MSDF cho size > 48, HarfBuzz tuỳ chọn)
 └─ Batcher → RenderWorld.uiBatches (vertex: pos f32x2, uv u16x2, color u8x4 = 16 B)
```

- **Render**: `renderer/` nhận `UiBatch[] {atlasTexture, clipRect, vertexRange}`; vẽ trong **subpass cuối** của main pass (không depth, blend premultiplied alpha, sRGB-aware). Khi render scale < 1, UI vẽ pass riêng ở độ phân giải native. Mục tiêu ≤ 3 draw call (atlas UI, atlas chữ, Canvas3D/texture lẻ).
- **Canvas3D**: RenderGraph pass "ui_preview" render nhân vật vào texture transient, widget hiển thị như Image; chỉ chạy khi widget visible.
- **WorldAnchor**: mỗi frame chiếu vị trí entity → screen (job), ẩn khi ngoài màn hoặc quá xa; cùng batcher.
- **Virtualized List**: chỉ instantiate template cho item nhìn thấy + 2 hàng đệm; widget pool tái sử dụng; binding theo item index.
- **Bộ nhớ**: widget SoA ~96 B/node; màn hình 500 node ≈ 48 KB; atlas UI 2 × 2048² ASTC 4×4 = 8 MB; glyph atlas 2 MB; ngân sách tier Low 30 MB (docs/04).
- **Safe area / DPI**: `Screen safeArea` tự chèn padding theo notch; dp scale = min(width/1280, height/720) có clamp.

---

## 5. Script `engine/script/` (Luau)

### 5.1 Mô hình

- 1 VM Luau chính trên main thread; mỗi Screen là 1 module trả về bảng `{ OnOpen, OnClose, OnBuy, ... }` + `viewModel`.
- **ViewModel** là bảng Luau được engine quan sát: ghi `vm.shop.canBuy = true` → engine đánh dấu dirty binding `shop.canBuy` (qua `__newindex` proxy hoặc API `vm:set(path, value)` cho hot path).
- Handler nhận `(self, widget, event)`; `widget` là userdata nhẹ (handle 32-bit), `event` là bảng tái sử dụng (không cấp phát mới mỗi tap).

```lua
-- screens/shop.luau
--!strict
local Shop = {}
Shop.viewModel = {
    shop = { categories = {}, selectedTab = 1, items = {}, canBuy = false },
    player = { gold = 0 },
}

function Shop.OnOpen(self: Screen, args: {category: number?})
    self.vm.shop.categories = Net.request("shop.categories")
    self.vm.player.gold = Player.gold()
    self:PlayAnim("root", "popIn")
end

function Shop.OnItemTap(self: Screen, w: Widget, e: ItemEvent)
    self.selected = self.vm.shop.items[e.index]
    self.vm.shop.canBuy = Player.gold() >= self.selected.price
end

function Shop.OnBuy(self: Screen)
    Net.send("shop.buy", { id = self.selected.id }, function(ok, err)
        if ok then UI.toast("@str/shop.bought") else UI.toast(err) end
    end)
end

return Shop
```

### 5.2 API engine cho Luau (sinh bằng codegen từ reflection)

| Module | Hàm chính |
|---|---|
| `UI` | `open(screen, args)`, `close(screen)`, `toast(str)`, `find(screen, id)`, `setVisible`, `playAnim`, `scrollTo` |
| `Widget` | `:set(attr, value)`, `:get(attr)`, `:bind(path)`, `:on(event, fn)` |
| `Net` | `send(msg, tbl, cb)`, `request`, `on(msg, fn)` (FlatBuffers accessor codegen) |
| `World` / `Entity` | `get(id)`, `pos`, `component(name)` (accessor chỉ đọc theo mặc định) |
| `Player`, `Inventory`, `Skill` | lớp framework MMO |
| `Audio` | `play(sfx)`, `playBgm` |
| `Timer` | `after(s, fn)`, `every(s, fn)`, coroutine `wait(s)` cho quest script |
| `Str` | `get(key, ...)` localization + format |

*Đã làm (binding tay, chưa codegen):* `te.log/warn/time/dt/on/emit/schedule/every/cancel`, `te.cvar`, `te.world.*`, `te.audio.*`, `te.ui.*` (`open/close/set/setItems/find/text/visible/scroll` + ô nhập `value(s, w [, text])/focus(s, w)/blur()/focused()`; sự kiện `ui:<Handler>(screen, index)` cho Tap/ItemTap và `ui:<Handler>(screen, text)` cho Submit/Change), `te.vfx.*` (`spawn(tên, pos[, yaw, scale])/stop(id[, ngay])/move(id, pos[, yaw])/scale(id, s)/alive(id)/count()` + v13: `param(id, 0..3[, giá trị])` tham số động cho node `dyn=`, `target(id, pos|nil)` cho node `aim`/lực attract, `trigger(id, 1..4)` cho node `start/stopOn/killOn`; trong `te_script`); tầng framework (roadmap 71) đăng ký thêm qua `ScriptConfig::registerExtra`: `te.net.state()/rtt()/ownId()/entities()/entity(id)/position(id)/name(id)/hp(id)/chat(text, kênh)/send(id, bytes)` và `te.combat.define{ {id, name, cooldownMs, range, castMs, baseDamage, vfxCast, vfxHit, anim}, ... }/skills()/skill(id)/cast(id) → ok, lý do/target()/setTarget(id)/cycleTarget([tầm])/cooldown(id)`; sự kiện `combat:target(netId)`, `combat:cast(skillId, targetId)`, `combat:hit(caster, target, damage, skillId)`, `combat:reject(skillId, mã)`, `net:stage(tên)`, `net:chat(from, text, kênh)`; host viewer/town (`ViewerApp::registerLuauExtra`, nối tiếp glue framework trong cùng slot `registerExtra`) thêm `te.zone.switch(tên, netZoneId[, x, y, z])/name()/switching()/id()` + sự kiện `zone:changed(tên)` (roadmap 74). Ví dụ `samples/10_scene_viewer/scripts/combat.luau`, `samples/20_town/scripts/town.luau` (đổi zone, thanh combat, autoplay).

### 5.3 Ràng buộc hiệu năng & an toàn

- Ngân sách script/frame: CVar `script.budgetMs` (Low 3 ms); vượt → log + profiler mark; GC `step` theo ngân sách, `full` khi đổi màn hình.
- Không `loadstring` runtime; bytecode compile offline (`luau-compile -O2`), ký Ed25519, verify khi load.
- Sandbox: không `io`, không `os.execute`; `require` chỉ trong pak.
- Hot-update: pak `scripts_<ver>` + `ui_<ver>` (cả `.uib`) tải CDN → đổi phiên bản khi về màn hình login hoặc theo lệnh server.

---

## 6. Tooling

- **Cooker**: pugixml parse, XSD validate, flatten, sinh `.uib` + báo cáo (node/màn hình, atlas tham chiếu, binding chưa dùng).
- **Editor UI** (Phase 2, ImGui): mở XML, preview live trên desktop ở nhiều tỉ lệ màn hình/notch, chọn node → highlight, xuất lại XML giữ format.
- **Device remote**: push `.uib`/bytecode sang điện thoại, xem lại ngay.
- **Font pipeline**: Be Vietnam Pro / Noto Sans (Việt) + Noto Sans SC (CJK) subset theo bảng chuỗi; MSDF sinh bằng msdf-atlas-gen cho font tiêu đề.

---

## 7. Ngân sách UI (bổ sung docs/04)

| Hạng mục | Low | High |
|---|---|---|
| Node hiển thị đồng thời | ≤ 1.500 | ≤ 4.000 |
| Draw call UI | ≤ 3 (+1/Canvas3D) | ≤ 6 |
| Layout time/frame (chỉ dirty) | ≤ 0.8 ms | ≤ 0.5 ms |
| Script UI/frame | ≤ 1.5 ms (trong 3 ms script) | ≤ 1.5 ms |
| Atlas UI | 2 × 2048² ASTC 4×4 | 3 × 2048² |
| Glyph atlas | 1 × 2048² R8 | 2 × 2048² |
| `.uib`/màn hình | ≤ 64 KB | ≤ 128 KB |

---

## 8. Roadmap UI/Script

| Phase | Việc |
|---|---|
| 1 | Batcher + Text + Image/Panel/Button, `.uib` loader, cooker XML tối thiểu, hot-reload desktop |
| 2 | Yoga layout đầy đủ, List ảo hoá, Input IME (*đã làm*, roadmap 65: SDL3 + GameTextInput), style/anim, Luau VM + binding codegen, ViewModel binding, editor preview |
| 3 | Canvas3D, WorldAnchor, localization, hot-update pak, device remote |
| 4 | HarfBuzz tuỳ chọn, rich text (icon inline, link), accessibility cơ bản (scale chữ) |
