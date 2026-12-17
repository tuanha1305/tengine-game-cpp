// te_cooker: asset pipeline offline (docs/02 §4.14, docs/06 §7). Skeleton CLI.
#include <te/core/core.h>
#include <te/platform/platform.h>

#include <cstdio>
#include <cstring>

namespace {

enum class SourceClass : te::u8 { Production, Licensed, Reference };

struct CookOptions {
    const char* input = nullptr;
    const char* output = "cooked";
    const char* platform = "android";
    const char* tier = "all";
    SourceClass sourceClass = SourceClass::Production;
    bool release = false;
};

void usage() {
    std::puts("te_cooker - TienEngine asset cooker (skeleton)\n"
              "Usage: te_cooker --input <dir|file> [--output <dir>] [--platform android|ios|desktop]\n"
              "                 [--tier low|mid|high|all] [--source-class production|licensed|reference]\n"
              "                 [--release]\n"
              "Steps (Phase 1): import glTF -> dedupe -> quantize/LOD -> ASTC/ETC2 -> atlas -> pak.");
}

bool parse(int argc, char** argv, CookOptions& o) {
    for (int i = 1; i < argc; ++i) {
        const char* a = argv[i];
        auto next = [&](const char*& dst) {
            if (i + 1 >= argc) {
                return false;
            }
            dst = argv[++i];
            return true;
        };
        if (!std::strcmp(a, "--input")) {
            if (!next(o.input)) return false;
        } else if (!std::strcmp(a, "--output")) {
            if (!next(o.output)) return false;
        } else if (!std::strcmp(a, "--platform")) {
            if (!next(o.platform)) return false;
        } else if (!std::strcmp(a, "--tier")) {
            if (!next(o.tier)) return false;
        } else if (!std::strcmp(a, "--source-class")) {
            const char* v = nullptr;
            if (!next(v)) return false;
            if (!std::strcmp(v, "production")) o.sourceClass = SourceClass::Production;
            else if (!std::strcmp(v, "licensed")) o.sourceClass = SourceClass::Licensed;
            else if (!std::strcmp(v, "reference")) o.sourceClass = SourceClass::Reference;
            else return false;
        } else if (!std::strcmp(a, "--release")) {
            o.release = true;
        } else if (!std::strcmp(a, "--help") || !std::strcmp(a, "-h")) {
            return false;
        } else {
            std::fprintf(stderr, "Tham so khong biet: %s\n", a);
            return false;
        }
    }
    return o.input != nullptr;
}

} // namespace

int main(int argc, char** argv) {
    CookOptions opt;
    if (!parse(argc, argv, opt)) {
        usage();
        return 2;
    }
    // Ranh gioi phap ly (docs/06 §0): asset Reference khong bao gio vao build Release.
    if (opt.release && opt.sourceClass == SourceClass::Reference) {
        TE_LOG_ERROR("cooker", "Tu choi: --source-class reference khong duoc cook voi --release");
        return 3;
    }
    if (!te::platform::fileExists(opt.input)) {
        // Thu muc cung tra ve false voi fopen tren vai he dieu hanh; Phase 1 dung filesystem that.
        TE_LOG_WARN("cooker", "Khong mo duoc input '%s' (thu muc?) - pipeline Phase 1 se duyet thu muc", opt.input);
    }
    TE_LOG_INFO("cooker", "input=%s output=%s platform=%s tier=%s sourceClass=%d release=%d", opt.input, opt.output,
                opt.platform, opt.tier, static_cast<int>(opt.sourceClass), opt.release);
    TE_LOG_INFO("cooker", "Chua implement pipeline (Phase 1). Xem docs/06 §7 cho danh sach buoc.");
    return 0;
}
