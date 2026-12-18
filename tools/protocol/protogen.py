#!/usr/bin/env python3
"""protogen.py - sinh code protocol TEngine tu schema .tep (docs/02 §4.13).

Schema (1 file, nhieu khai bao; # chu thich):
    enum Name : u8 { A = 0, B, C = 5 }
    struct Name { type field; type[] list; }
    message Name id=0x0101 { ... }        # id 16-bit duy nhat, < 0xFF00 (0xFF00+ danh cho session)
Kieu: bool u8 u16 u32 u64 i8 i16 i32 i64 f32 f64 string bytes, ten struct/enum, T[] (mang <= 65535 phan tu).
Dinh dang day (te/net/protocol.h): LE, bool 1 byte, string/bytes [u16 len][data], mang [u16 count][...], enum theo kieu goc.

Sinh:
    <out>/protocol.h     C++: namespace te::proto, struct + write(ByteWriter&)/read(ByteReader&), kId, messageName(id)
    <out>/protocol.luau  Luau: module { Name = { id, encode(t) -> buffer, decode(buf, pos?) -> t, size(t) }, encodeMessage,
                         decodeMessage, nameOf }; u64/i64 -> number (chinh xac toi 2^53)
Dung: python tools/protocol/protogen.py game/protocol/tengine.tep --out game/protocol/gen
"""
import argparse
import re
import sys
from pathlib import Path

SCALARS = {
    # name: (cpp, size, luau read, luau write)
    "bool": ("bool", 1, "readu8", "writeu8"),
    "u8": ("u8", 1, "readu8", "writeu8"),
    "i8": ("i8", 1, "readi8", "writei8"),
    "u16": ("u16", 2, "readu16", "writeu16"),
    "i16": ("i16", 2, "readi16", "writei16"),
    "u32": ("u32", 4, "readu32", "writeu32"),
    "i32": ("i32", 4, "readi32", "writei32"),
    "u64": ("u64", 8, None, None),
    "i64": ("i64", 8, None, None),
    "f32": ("f32", 4, "readf32", "writef32"),
    "f64": ("f64", 8, "readf64", "writef64"),
}
CPP_WRITE = {"bool": "bool_", "u8": "u8_", "i8": "i8_", "u16": "u16_", "i16": "i16_", "u32": "u32_", "i32": "i32_",
             "u64": "u64_", "i64": "i64_", "f32": "f32_", "f64": "f64_"}


class Field:
    def __init__(self, type_name, name, is_array):
        self.type = type_name
        self.name = name
        self.array = is_array


class Decl:
    def __init__(self, kind, name):
        self.kind = kind  # enum | struct | message
        self.name = name
        self.fields = []
        self.base = "u8"
        self.values = []  # enum: (name, value)
        self.id = None


def parse(text, path):
    decls = []
    text = re.sub(r"#[^\n]*", "", text)
    pos = 0
    pat = re.compile(r"\s*(enum|struct|message)\s+([A-Za-z_]\w*)\s*(?::\s*(\w+))?\s*(?:id\s*=\s*(0x[0-9A-Fa-f]+|\d+))?\s*\{([^}]*)\}", re.S)
    while True:
        m = pat.match(text, pos)
        if not m:
            if text[pos:].strip():
                raise SystemExit(f"{path}: khong hieu tu '{text[pos:pos+60].strip()}'")
            break
        pos = m.end()
        kind, name, base, mid, body = m.groups()
        d = Decl(kind, name)
        if kind == "enum":
            d.base = base or "u8"
            if d.base not in ("u8", "u16", "u32", "i8", "i16", "i32"):
                raise SystemExit(f"{path}: enum {name}: kieu goc {d.base} khong hop le")
            nxt = 0
            for item in body.split(","):
                item = item.strip()
                if not item:
                    continue
                em = re.match(r"([A-Za-z_]\w*)\s*(?:=\s*(0x[0-9A-Fa-f]+|-?\d+))?$", item)
                if not em:
                    raise SystemExit(f"{path}: enum {name}: '{item}'")
                val = int(em.group(2), 0) if em.group(2) else nxt
                d.values.append((em.group(1), val))
                nxt = val + 1
        else:
            if kind == "message":
                if mid is None:
                    raise SystemExit(f"{path}: message {name} thieu id=")
                d.id = int(mid, 0)
                if not (0 <= d.id < 0xFF00):
                    raise SystemExit(f"{path}: message {name}: id {d.id:#x} ngoai [0, 0xFF00)")
            elif base or mid:
                raise SystemExit(f"{path}: struct {name} khong nhan ':' hay 'id='")
            for stmt in body.split(";"):
                stmt = stmt.strip()
                if not stmt:
                    continue
                fm = re.match(r"([A-Za-z_]\w*)\s*(\[\s*\])?\s+([A-Za-z_]\w*)$", stmt)
                if not fm:
                    raise SystemExit(f"{path}: {kind} {name}: truong '{stmt}' khong hop le")
                d.fields.append(Field(fm.group(1), fm.group(3), fm.group(2) is not None))
        decls.append(d)
    return decls


def check(decls):
    names = {}
    ids = {}
    for d in decls:
        if d.name in names:
            raise SystemExit(f"trung ten {d.name}")
        names[d.name] = d
    for d in decls:
        if d.kind == "message":
            if d.id in ids:
                raise SystemExit(f"message {d.name}: id {d.id:#x} trung voi {ids[d.id]}")
            ids[d.id] = d.name
        for f in d.fields:
            if f.type in SCALARS or f.type in ("string", "bytes"):
                continue
            if f.type not in names or names[f.type].kind == "message":
                raise SystemExit(f"{d.kind} {d.name}.{f.name}: kieu '{f.type}' khong biet (struct/enum phai khai bao trong file)")
    # thu tu: struct phu thuoc truoc (C++ can dinh nghia truoc)
    order = []
    seen = set()

    def visit(d):
        if d.name in seen:
            return
        for f in d.fields:
            if f.type in names and names[f.type].kind != "message":
                visit(names[f.type])
        seen.add(d.name)
        order.append(d)

    for d in decls:
        visit(d)
    return names, order


def cpp_type(t, names):
    if t in SCALARS:
        return SCALARS[t][0]
    if t == "string":
        return "net::ProtoString"
    if t == "bytes":
        return "net::ProtoBytes"
    return t


def gen_cpp(order, names, src_name):
    out = []
    w = out.append
    w("// Sinh tu %s boi tools/protocol/protogen.py - KHONG SUA TAY." % src_name)
    w("#pragma once")
    w("#include <te/net/protocol.h>")
    w("")
    w("namespace te::proto {")
    w("")
    for d in order:
        if d.kind == "enum":
            w(f"enum class {d.name} : {SCALARS[d.base][0]} {{")
            for n, v in d.values:
                w(f"    {n} = {v},")
            w("};")
            w(f"inline const char* {d.name}Name({d.name} v) noexcept {{")
            w("    switch (v) {")
            done = set()
            for n, v in d.values:
                if v in done:
                    continue
                done.add(v)
                w(f"    case {d.name}::{n}: return \"{n}\";")
            w("    }")
            w("    return \"?\";")
            w("}")
            w("")
    for d in order:
        if d.kind == "enum":
            continue
        w(f"struct {d.name} {{")
        if d.kind == "message":
            w(f"    static constexpr u16 kId = {d.id:#06x};")
            w(f"    static constexpr const char* kName = \"{d.name}\";")
        for f in d.fields:
            ct = cpp_type(f.type, names)
            if f.array:
                w(f"    Vector<{ct}> {f.name};")
            elif f.type in SCALARS:
                init = "false" if f.type == "bool" else "0"
                w(f"    {ct} {f.name} = {init};")
            elif f.type in names and names[f.type].kind == "enum":
                e = names[f.type]
                first = e.values[0][0] if e.values else None
                w(f"    {ct} {f.name} = {ct}::{first};" if first else f"    {ct} {f.name}{{}};")
            else:
                w(f"    {ct} {f.name};")
        w("")
        w("    void write(net::ByteWriter& w) const {")
        for f in d.fields:
            if f.array:
                w(f"        w.count_({f.name}.size());")
                w(f"        for (usize i = 0; i < {f.name}.size() && i < 0xFFFF; ++i) {{")
                w("            " + cpp_write_expr(f.type, f"{f.name}[i]", names))
                w("        }")
            else:
                w("        " + cpp_write_expr(f.type, f.name, names))
        if not d.fields:
            w("        (void)w;")
        w("    }")
        w("    bool read(net::ByteReader& r) {")
        for f in d.fields:
            if f.array:
                w(f"        {{")
                w(f"            const usize n = r.count_();")
                w(f"            if (!r.ok()) return false;")
                w(f"            {f.name}.clear();")
                w(f"            {f.name}.resize(n);")
                w(f"            for (usize i = 0; i < n; ++i) {{")
                w("                " + cpp_read_expr(f.type, f"{f.name}[i]", names))
                w("            }")
                w("        }")
            else:
                w("        " + cpp_read_expr(f.type, f.name, names))
        w("        return r.ok();")
        w("    }")
        w("};")
        w("")
    msgs = [d for d in order if d.kind == "message"]
    w("inline const char* messageName(u16 id) noexcept {")
    w("    switch (id) {")
    for d in sorted(msgs, key=lambda x: x.id):
        w(f"    case {d.id:#06x}: return \"{d.name}\";")
    w("    default: return nullptr;")
    w("    }")
    w("}")
    w(f"inline constexpr u32 kMessageCount = {len(msgs)};")
    w("")
    w("} // namespace te::proto")
    w("")
    return "\n".join(out)


def cpp_write_expr(t, expr, names):
    if t in SCALARS:
        return f"w.{CPP_WRITE[t]}({expr});"
    if t in ("string", "bytes"):
        return f"{expr}.write(w);"
    d = names[t]
    if d.kind == "enum":
        return f"w.{CPP_WRITE[d.base]}(static_cast<{SCALARS[d.base][0]}>({expr}));"
    return f"{expr}.write(w);"


def cpp_read_expr(t, expr, names):
    if t in SCALARS:
        return f"{expr} = r.{CPP_WRITE[t]}();"
    if t in ("string", "bytes"):
        return f"if (!{expr}.read(r)) return false;"
    d = names[t]
    if d.kind == "enum":
        return f"{expr} = static_cast<{t}>(r.{CPP_WRITE[d.base]}());"
    return f"if (!{expr}.read(r)) return false;"


# ---------------- Luau ----------------

def gen_luau(order, names, src_name):
    out = []
    w = out.append
    w("-- Sinh tu %s boi tools/protocol/protogen.py - KHONG SUA TAY." % src_name)
    w("-- Cung dinh dang voi te/net/protocol.h (LE; string/bytes [u16 len]; mang [u16 count]). u64/i64 -> number (<= 2^53).")
    w("--!strict")
    w("local P = {}")
    w("")
    w("local function readu64(b: buffer, o: number): number")
    w("    return buffer.readu32(b, o) + buffer.readu32(b, o + 4) * 4294967296")
    w("end")
    w("local function writeu64(b: buffer, o: number, v: number)")
    w("    local hi = math.floor(v / 4294967296)")
    w("    buffer.writeu32(b, o, v - hi * 4294967296)")
    w("    buffer.writeu32(b, o + 4, hi)")
    w("end")
    w("local function readi64(b: buffer, o: number): number")
    w("    return buffer.readu32(b, o) + buffer.readi32(b, o + 4) * 4294967296")
    w("end")
    w("local function writei64(b: buffer, o: number, v: number)")
    w("    local hi = math.floor(v / 4294967296)")
    w("    buffer.writeu32(b, o, v - hi * 4294967296)")
    w("    buffer.writei32(b, o + 4, hi)")
    w("end")
    w("local function readstr(b: buffer, o: number): (string, number)")
    w("    local n = buffer.readu16(b, o)")
    w("    return buffer.readstring(b, o + 2, n), o + 2 + n")
    w("end")
    w("local function writestr(b: buffer, o: number, s: string): number")
    w("    local n = math.min(#s, 65535)")
    w("    buffer.writeu16(b, o, n)")
    w("    buffer.writestring(b, o + 2, s, n)")
    w("    return o + 2 + n")
    w("end")
    w("")
    for d in order:
        if d.kind == "enum":
            w(f"P.{d.name} = {{")
            for n, v in d.values:
                w(f"    {n} = {v},")
            w("}")
            w(f"P.{d.name}Name = {{")
            done = set()
            for n, v in d.values:
                if v in done:
                    continue
                done.add(v)
                w(f"    [{v}] = \"{n}\",")
            w("}")
            w("")
    for d in order:
        if d.kind == "enum":
            continue
        w(f"P.{d.name} = {{}}")
        if d.kind == "message":
            w(f"P.{d.name}.id = {d.id:#06x}")
        w(f"P.{d.name}.name = \"{d.name}\"")
        # size
        w(f"function P.{d.name}.size(t: any): number")
        w("    local n = 0")
        for f in d.fields:
            w(luau_size(f, names, "    "))
        w("    return n")
        w("end")
        # write at offset
        w(f"function P.{d.name}.writeAt(b: buffer, o: number, t: any): number")
        for f in d.fields:
            w(luau_write(f, names, "    "))
        w("    return o")
        w("end")
        w(f"function P.{d.name}.readAt(b: buffer, o: number): (any, number)")
        w("    local t = {}")
        for f in d.fields:
            w(luau_read(f, names, "    "))
        w("    return t, o")
        w("end")
        w(f"function P.{d.name}.encode(t: any): buffer")
        w(f"    local b = buffer.create(P.{d.name}.size(t))")
        w(f"    P.{d.name}.writeAt(b, 0, t)")
        w("    return b")
        w("end")
        w(f"function P.{d.name}.decode(b: buffer, o: number?): any")
        w(f"    local t = P.{d.name}.readAt(b, o or 0)")
        w("    return t")
        w("end")
        w("")
    msgs = [d for d in order if d.kind == "message"]
    w("P.byId = {")
    for d in sorted(msgs, key=lambda x: x.id):
        w(f"    [{d.id:#06x}] = P.{d.name},")
    w("}")
    w("function P.nameOf(id: number): string?")
    w("    local m = P.byId[id]")
    w("    return if m then m.name else nil")
    w("end")
    w("-- [u16 id][payload] (tang app; session ma hoa them)")
    w("function P.encodeMessage(m: any, t: any): buffer")
    w("    local b = buffer.create(2 + m.size(t))")
    w("    buffer.writeu16(b, 0, m.id)")
    w("    m.writeAt(b, 2, t)")
    w("    return b")
    w("end")
    w("function P.decodeMessage(b: buffer): (string?, any)")
    w("    local m = P.byId[buffer.readu16(b, 0)]")
    w("    if not m then return nil, nil end")
    w("    local t = m.readAt(b, 2)")
    w("    return m.name, t")
    w("end")
    w("")
    w("return P")
    w("")
    return "\n".join(out)


def luau_size(f, names, ind):
    t = f.type
    if f.array:
        inner = luau_size_expr(t, "v", names)
        return (f"{ind}n = n + 2\n{ind}for _, v in ipairs(t.{f.name} or {{}}) do\n{ind}    n = n + {inner}\n{ind}end")
    return f"{ind}n = n + {luau_size_expr(t, 't.' + f.name, names)}"


def luau_size_expr(t, expr, names):
    if t in SCALARS:
        return str(SCALARS[t][1])
    if t in ("string", "bytes"):
        return f"2 + math.min(#({expr} or \"\"), 65535)"
    d = names[t]
    if d.kind == "enum":
        return str(SCALARS[d.base][1])
    return f"P.{t}.size({expr})"


def luau_write(f, names, ind):
    t = f.type
    if f.array:
        return (f"{ind}do\n{ind}    local arr = t.{f.name} or {{}}\n{ind}    buffer.writeu16(b, o, #arr); o += 2\n"
                f"{ind}    for _, v in ipairs(arr) do\n{luau_write_one(t, 'v', names, ind + '        ')}\n{ind}    end\n{ind}end")
    return luau_write_one(t, f"t.{f.name}", names, ind)


def luau_write_one(t, expr, names, ind):
    if t == "bool":
        return f"{ind}buffer.writeu8(b, o, if {expr} then 1 else 0); o += 1"
    if t in SCALARS:
        _, size, _, wr = SCALARS[t]
        if t == "u64":
            return f"{ind}writeu64(b, o, {expr} or 0); o += 8"
        if t == "i64":
            return f"{ind}writei64(b, o, {expr} or 0); o += 8"
        return f"{ind}buffer.{wr}(b, o, {expr} or 0); o += {size}"
    if t in ("string", "bytes"):
        return f"{ind}o = writestr(b, o, {expr} or \"\")"
    d = names[t]
    if d.kind == "enum":
        _, size, _, wr = SCALARS[d.base]
        return f"{ind}buffer.{wr}(b, o, {expr} or 0); o += {size}"
    return f"{ind}o = P.{t}.writeAt(b, o, {expr} or {{}})"


def luau_read(f, names, ind):
    t = f.type
    if f.array:
        return (f"{ind}do\n{ind}    local n = buffer.readu16(b, o); o += 2\n{ind}    local arr = table.create(n)\n"
                f"{ind}    for i = 1, n do\n{luau_read_one(t, 'arr[i]', names, ind + '        ', True)}\n{ind}    end\n"
                f"{ind}    t.{f.name} = arr\n{ind}end")
    return luau_read_one(t, f"t.{f.name}", names, ind, False)


def luau_read_one(t, target, names, ind, in_array):
    if t == "bool":
        return f"{ind}{target} = buffer.readu8(b, o) ~= 0; o += 1"
    if t in SCALARS:
        _, size, rd, _ = SCALARS[t]
        if t == "u64":
            return f"{ind}{target} = readu64(b, o); o += 8"
        if t == "i64":
            return f"{ind}{target} = readi64(b, o); o += 8"
        return f"{ind}{target} = buffer.{rd}(b, o); o += {size}"
    if t in ("string", "bytes"):
        return f"{ind}{target}, o = readstr(b, o)"
    d = names[t]
    if d.kind == "enum":
        _, size, rd, _ = SCALARS[d.base]
        return f"{ind}{target} = buffer.{rd}(b, o); o += {size}"
    return f"{ind}{target}, o = P.{t}.readAt(b, o)"


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("schema", help="file .tep")
    ap.add_argument("--out", required=True, help="thu muc sinh (protocol.h + protocol.luau)")
    ap.add_argument("--check", action="store_true", help="chi kiem tra file sinh khop (CI), khong ghi")
    a = ap.parse_args()
    path = Path(a.schema)
    decls = parse(path.read_text(encoding="utf-8"), path)
    names, order = check(decls)
    outdir = Path(a.out)
    files = {outdir / "protocol.h": gen_cpp(order, names, path.name), outdir / "protocol.luau": gen_luau(order, names, path.name)}
    if a.check:
        bad = [str(p) for p, txt in files.items() if not p.exists() or p.read_text(encoding="utf-8").replace("\r\n", "\n") != txt]
        if bad:
            print("protogen: file sinh cu, chay lai protogen.py: " + ", ".join(bad), file=sys.stderr)
            return 1
        print("protogen: khop")
        return 0
    outdir.mkdir(parents=True, exist_ok=True)
    for p, txt in files.items():
        p.write_text(txt, encoding="utf-8", newline="\n")
    msgs = sum(1 for d in order if d.kind == "message")
    print(f"protogen: {len(order)} khai bao ({msgs} message) -> {outdir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
