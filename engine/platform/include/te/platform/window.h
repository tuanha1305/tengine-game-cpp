#pragma once
// Cua so desktop (SDL3) cho tool/sample. Khong compile tren Android/iOS (ho co lifecycle rieng).
#include <te/core/containers/span.h>
#include <te/core/types.h>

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

enum class KeyCode : u16 { Unknown = 0, Escape, Space, Enter, Left, Right, Up, Down, W, A, S, D, Q, E, F1, F2, F3, Count };

struct InputState {
    bool keyDown[static_cast<usize>(KeyCode::Count)] = {};
    bool keyPressed[static_cast<usize>(KeyCode::Count)] = {}; // trong frame nay
    f32 mouseX = 0, mouseY = 0, mouseDx = 0, mouseDy = 0, wheel = 0;
    bool mouseDown[3] = {};
    bool quitRequested = false;
    bool resized = false;
    bool minimized = false;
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
    void setTitle(const char* title);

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
    u32 m_width = 0, m_height = 0, m_pixelWidth = 0, m_pixelHeight = 0;
};

} // namespace te::platform
