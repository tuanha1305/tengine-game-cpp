#pragma once
// Ghi/doc byte little-endian co kiem tra bien cho protocol (docs/02 §4.13). Codegen tools/protocol/protogen.py sinh struct
// message C++ (write/read) va module Luau (buffer) tu schema .tep -> cung dinh dang: so LE, bool 1 byte, string/bytes
// [u16 len][data], mang [u16 count][phan tu]. Message tren day = [u16 id][payload].
#include <te/core/containers/span.h>
#include <te/core/containers/vector.h>
#include <te/core/types.h>

#include <cstring>

namespace te::net {

class ByteWriter {
public:
    explicit ByteWriter(Vector<u8>& out) : m_out(out) {}
    Vector<u8>& buffer() noexcept { return m_out; }
    usize size() const noexcept { return m_out.size(); }

    void bytesRaw(const void* p, usize n) {
        const usize at = m_out.size();
        m_out.resize(at + n);
        if (n) std::memcpy(m_out.data() + at, p, n);
    }
    void u8_(u8 v) { m_out.pushBack(v); }
    void i8_(i8 v) { u8_(static_cast<u8>(v)); }
    void bool_(bool v) { u8_(v ? 1 : 0); }
    void u16_(u16 v) {
        u8_(static_cast<u8>(v));
        u8_(static_cast<u8>(v >> 8));
    }
    void i16_(i16 v) { u16_(static_cast<u16>(v)); }
    void u32_(u32 v) {
        u16_(static_cast<u16>(v));
        u16_(static_cast<u16>(v >> 16));
    }
    void i32_(i32 v) { u32_(static_cast<u32>(v)); }
    void u64_(u64 v) {
        u32_(static_cast<u32>(v));
        u32_(static_cast<u32>(v >> 32));
    }
    void i64_(i64 v) { u64_(static_cast<u64>(v)); }
    void f32_(f32 v) {
        u32 b;
        std::memcpy(&b, &v, 4);
        u32_(b);
    }
    void f64_(f64 v) {
        u64 b;
        std::memcpy(&b, &v, 8);
        u64_(b);
    }
    // [u16 len][byte]; cat o 65535
    void str_(const char* s, usize len) {
        if (len > 0xFFFF) len = 0xFFFF;
        u16_(static_cast<u16>(len));
        bytesRaw(s, len);
    }
    void str_(const char* s) { str_(s, s ? std::strlen(s) : 0); }
    void bytes_(Span<const u8> b) {
        const usize n = b.size() > 0xFFFF ? 0xFFFF : b.size();
        u16_(static_cast<u16>(n));
        bytesRaw(b.data(), n);
    }
    bool count_(usize n) { // so phan tu mang
        if (n > 0xFFFF) return false;
        u16_(static_cast<u16>(n));
        return true;
    }

private:
    Vector<u8>& m_out;
};

class ByteReader {
public:
    explicit ByteReader(Span<const u8> data) : m_data(data) {}
    bool ok() const noexcept { return m_ok; }
    usize position() const noexcept { return m_pos; }
    usize remaining() const noexcept { return m_data.size() - m_pos; }
    bool atEnd() const noexcept { return m_pos == m_data.size(); }
    void fail() noexcept { m_ok = false; }

    bool bytesRaw(void* dst, usize n) {
        if (!m_ok || remaining() < n) {
            m_ok = false;
            return false;
        }
        if (n) std::memcpy(dst, m_data.data() + m_pos, n);
        m_pos += n;
        return true;
    }
    u8 u8_() {
        u8 v = 0;
        bytesRaw(&v, 1);
        return v;
    }
    i8 i8_() { return static_cast<i8>(u8_()); }
    bool bool_() { return u8_() != 0; }
    u16 u16_() {
        u8 b[2] = {};
        bytesRaw(b, 2);
        return static_cast<u16>(b[0] | (b[1] << 8));
    }
    i16 i16_() { return static_cast<i16>(u16_()); }
    u32 u32_() {
        u8 b[4] = {};
        bytesRaw(b, 4);
        return static_cast<u32>(b[0]) | (static_cast<u32>(b[1]) << 8) | (static_cast<u32>(b[2]) << 16) | (static_cast<u32>(b[3]) << 24);
    }
    i32 i32_() { return static_cast<i32>(u32_()); }
    u64 u64_() {
        const u32 lo = u32_();
        const u32 hi = u32_();
        return static_cast<u64>(lo) | (static_cast<u64>(hi) << 32);
    }
    i64 i64_() { return static_cast<i64>(u64_()); }
    f32 f32_() {
        const u32 b = u32_();
        f32 v;
        std::memcpy(&v, &b, 4);
        return v;
    }
    f64 f64_() {
        const u64 b = u64_();
        f64 v;
        std::memcpy(&v, &b, 8);
        return v;
    }
    // Chuoi: tra ve span vao buffer goc (khong ket thuc 0). len=0 neu loi.
    Span<const u8> bytes_() {
        const u16 n = u16_();
        if (!m_ok || remaining() < n) {
            m_ok = false;
            return {};
        }
        const Span<const u8> s(m_data.data() + m_pos, n);
        m_pos += n;
        return s;
    }
    usize count_() { // so phan tu mang; 0 neu loi. Moi phan tu >= 1 byte -> count > remaining la hong.
        const u16 n = u16_();
        if (!m_ok || n > remaining()) {
            m_ok = false;
            return 0;
        }
        return n;
    }

private:
    Span<const u8> m_data;
    usize m_pos = 0;
    bool m_ok = true;
};

// Chuoi protocol: Vector<char> luon ket thuc 0 (c_str an toan), copy tu span.
struct ProtoString {
    Vector<char> data;
    const char* c_str() const noexcept { return data.empty() ? "" : data.data(); }
    usize length() const noexcept { return data.empty() ? 0 : data.size() - 1; }
    void set(const char* s, usize n) {
        data.resize(n + 1);
        if (n) std::memcpy(data.data(), s, n);
        data[n] = '\0';
    }
    void set(const char* s) { set(s, s ? std::strlen(s) : 0); }
    void write(ByteWriter& w) const { w.str_(c_str(), length()); }
    bool read(ByteReader& r) {
        const Span<const u8> s = r.bytes_();
        if (!r.ok()) return false;
        set(reinterpret_cast<const char*>(s.data()), s.size());
        return true;
    }
    bool operator==(const char* s) const noexcept { return std::strcmp(c_str(), s ? s : "") == 0; }
};

struct ProtoBytes {
    Vector<u8> data;
    void write(ByteWriter& w) const { w.bytes_(data.span()); }
    bool read(ByteReader& r) {
        const Span<const u8> s = r.bytes_();
        if (!r.ok()) return false;
        data.resize(s.size());
        if (!s.empty()) std::memcpy(data.data(), s.data(), s.size());
        return true;
    }
};

// Dong goi message [u16 id][payload] (tang app, truoc khi session ma hoa).
inline void writeMessageHeader(ByteWriter& w, u16 id) { w.u16_(id); }
template <class Msg>
void encodeMessage(const Msg& m, Vector<u8>& out) {
    out.clear();
    ByteWriter w(out);
    w.u16_(Msg::kId);
    m.write(w);
}
template <class Msg>
bool decodeMessage(Span<const u8> payload, Msg& out) { // payload = sau id
    ByteReader r(payload);
    return out.read(r) && r.ok();
}

} // namespace te::net
