#pragma once
// Cua so desktop (SDL3) cho tool/sample. Khong compile tren Android/iOS (ho co lifecycle rieng).
#include <te/core/containers/span.h>
#include <te/core/types.h>
#include <te/platform/input.h>

namespace te::platform {

struct WindowDesc {
    const char* title = "TEngine";
    u32 width = 1280, height = 720;
    bool resizable = true;
    bool vulkan = true; // SDL_WINDOW_VULKAN (desktop Vulkan)
    bool metal = false; // SDL_WINDOW_METAL (macOS): metalLayer() tra ve CAMetalLayer*
    bool gles = false;  // SDL_WINDOW_OPENGL + context OpenGL ES 3.0 (createGlContext())
    bool hidden = false; // SDL_WINDOW_HIDDEN (test headless can context GL)
};

class Window {
public:
    Window() = default;
    ~Window();
    TE_NONCOPYABLE(Window);

    bool create(const WindowDesc& desc);
    void destroy();
    // Xu ly event cua frame; tra ve false khi nguoi dung dong cua so.
    bool pollEvents();
    const InputState& input() const noexcept { return m_input; }

    u32 width() const noexcept { return m_width; }
    u32 height() const noexcept { return m_height; }
    u32 pixelWidth() const noexcept { return m_pixelWidth; } // drawable (HiDPI)
    u32 pixelHeight() const noexcept { return m_pixelHeight; }
    void* nativeHandle() const; // HWND / NSWindow* / X11 Window
    void* sdlWindow() const noexcept { return m_window; } // SDL_Window* (editor: backend ImGui SDL3)
    void setTitle(const char* title);
    // Hook nhan moi SDL_Event tho truoc khi Window xu ly (editor: ImGui). Tra ve true = da nuot (Window bo qua su kien
    // chuot/phim do; su kien cua so (resize/quit) van duoc xu ly).
    using EventHook = bool (*)(const void* sdlEvent, void* user);
    void setEventHook(EventHook hook, void* user) noexcept {
        m_hook = hook;
        m_hookUser = user;
    }
    // Bat/tat nhan chu go (SDL_StartTextInput): khi bat, InputState::text nhan UTF-8 moi frame (o nhap UI dang focus).
    void setTextInput(bool on);
    bool textInput() const noexcept { return m_textInput; }

    // Vulkan
    Span<const char* const> vulkanInstanceExtensions() const;
    bool createVulkanSurface(void* vkInstance, void* outVkSurfaceKHR) const;
    // Dung lam DeviceDesc::createSurface voi user = Window*
    static bool surfaceCreateThunk(void* instance, void* user, void* outSurface);

    // Metal (macOS): CAMetalLayer* cho DeviceDesc::nativeWindow; tao view lan dau goi. nullptr neu khong ho tro.
    void* metalLayer();

    // OpenGL ES 3.0 (WindowDesc::gles): tao context + make current. Dung voi DeviceDesc::glGetProcAddress/
    // glSwapBuffers/glSetSwapInterval (user = Window*).
    bool createGlContext();
    static void* glGetProcAddress(const char* name);
    static void glSwapThunk(void* user);
    static void glSwapIntervalThunk(void* user, int interval);

private:
    void* m_window = nullptr;    // SDL_Window*
    void* m_metalView = nullptr; // SDL_MetalView
    void* m_glContext = nullptr; // SDL_GLContext
    InputState m_input;
    EventHook m_hook = nullptr;
    bool m_textInput = false;
    void* m_hookUser = nullptr;
    u32 m_width = 0, m_height = 0, m_pixelWidth = 0, m_pixelHeight = 0;
};

} // namespace te::platform
