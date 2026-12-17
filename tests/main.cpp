#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest/doctest.h>

#include <te/core/assert.h>
#include <te/core/log.h>

namespace {
// Assert that bai trong test -> fail test thay vi trap.
bool testAssertHandler(const char* expr, const char* file, int line, const char* msg, void*) {
    ADD_FAIL_AT(file, line, "TE_ASSERT(" << expr << ") " << msg);
    return true;
}
} // namespace

int main(int argc, char** argv) {
    te::setAssertHandler(testAssertHandler, nullptr);
    te::setLogLevel(te::LogLevel::Warn);
    doctest::Context ctx;
    ctx.applyCommandLine(argc, argv);
    return ctx.run();
}
