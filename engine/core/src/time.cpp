#include <te/core/time.h>

#include <chrono>

namespace te {

u64 nowNs() noexcept {
    using namespace std::chrono;
    return static_cast<u64>(duration_cast<nanoseconds>(steady_clock::now().time_since_epoch()).count());
}

} // namespace te
