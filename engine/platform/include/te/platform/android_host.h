#pragma once
// Host Android qua GameActivity (AGDK) + android_native_app_glue. Chi compile khi TE_ANDROID_GAMEACTIVITY.
// Mo hinh: android_main() cua app tao AndroidHost, dang ky handler, moi vong lap goi pollEvents() roi ve.
// Event duoc giao DONG BO trong pollEvents(): SurfaceLost phai huy swapchain/device ngay trong handler,
// vi sau khi glue tra ve TERM_WINDOW thi ANativeWindow bi huy.
#include <te/core/containers/vector.h>
#include <te/core/types.h>
#include <te/platform/touch.h>

struct android_app;
struct ANativeWindow;

namespace te::platform {

enum class AndroidEvent : u8 {
    SurfaceReady,   // co ANativeWindow -> tao device/swapchain (host.window(), width(), height())
    SurfaceLost,    // window sap bi huy -> huy swapchain/device NGAY trong handler
    SurfaceResized, // xoay man hinh / resize
    Pause,
    Resume,
    LowMemory,
    Destroy,
};

using AndroidEventFn = void (*)(void* user, AndroidEvent event);

class AndroidHost {
public:
    explicit AndroidHost(android_app* app);
    ~AndroidHost();
    TE_NONCOPYABLE(AndroidHost);

    void setEventHandler(AndroidEventFn fn, void* user) noexcept {
        m_handler = fn;
        m_handlerUser = user;
    }

    // Xu ly toan bo event dang cho (goi handler dong bo). Tra ve false khi activity bi destroy.
    // block = true: ngu cho den khi co event (dung khi khong co surface / dang pause).
    bool pollEvents(bool block);

    bool hasSurface() const noexcept { return m_window != nullptr; }
    bool isResumed() const noexcept { return m_resumed; }
    bool hasFocus() const noexcept { return m_focused; }
    ANativeWindow* window() const noexcept { return m_window; }
    u32 width() const noexcept { return m_width; }
    u32 height() const noexcept { return m_height; }
    android_app* app() const noexcept { return m_app; }
    // Su kien cham cua lan pollEvents() gan nhat (GameActivityMotionEvent -> TouchEvent, theo thu tu); xoa o lan sau.
    Span<const TouchEvent> touchEvents() const noexcept { return m_touch.span(); }
    // Duong dan internal storage (files dir) de luu cache/pipeline cache.
    const char* internalDataPath() const;
    // JNIEnv* cua thread android_main (attach lan dau, detach khi huy host) va jobject GameActivity:
    // dung cho DeviceDesc::androidJniEnv/androidActivity (Swappy). Tra ve void* de khong keo jni.h vao header.
    void* jniEnv();
    void* javaActivity() const;

private:
    static void onAppCmd(android_app* app, int32_t cmd);
    void handleCmd(int32_t cmd);
    void emit(AndroidEvent e);
    void refreshSize();

    android_app* m_app = nullptr;
    ANativeWindow* m_window = nullptr;
    AndroidEventFn m_handler = nullptr;
    void* m_handlerUser = nullptr;
    u32 m_width = 0, m_height = 0;
    Vector<TouchEvent> m_touch;
    bool m_resumed = false, m_focused = false, m_destroyed = false;
    void* m_jniEnv = nullptr;
    bool m_jniAttached = false;
};

} // namespace te::platform
