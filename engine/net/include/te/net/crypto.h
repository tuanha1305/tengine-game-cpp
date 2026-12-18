#pragma once
// Ham bam BLAKE2b (Monocypher) cho tang tren te_net: patch flow kiem tra file, token, id tu chuoi. Monocypher la PRIVATE dep
// cua te_net nen boc o day thay vi include truc tiep.
#include <te/core/containers/span.h>
#include <te/core/types.h>

namespace te::net {

// out = BLAKE2b(data), outLen 1..64 byte.
TE_API void blake2b(Span<const u8> data, u8* out, usize outLen);
inline void blake2b32(Span<const u8> data, u8 out[32]) { blake2b(data, out, 32); }

// Bam tang dan (file lon doc theo khuc).
class Blake2b {
public:
    TE_API explicit Blake2b(usize outLen = 32);
    TE_API void update(const void* data, usize size);
    TE_API void update(Span<const u8> data) { update(data.data(), data.size()); }
    // Ghi outLen byte vao out; sau do phai reset() de dung lai.
    TE_API void finish(u8* out);
    TE_API void reset(usize outLen = 32);
    usize outLen() const noexcept { return m_outLen; }

private:
    alignas(8) u8 m_ctx[256];
    usize m_outLen = 32;
};

// Hex thuong (2 ky tu/byte), out phai co 2*n + 1 byte.
TE_API void toHex(Span<const u8> bytes, char* out);
// Doc hex (ca hoa/thuong) dung n byte. false = ky tu sai/thieu.
TE_API bool fromHex(const char* hex, u8* out, usize n);

} // namespace te::net
