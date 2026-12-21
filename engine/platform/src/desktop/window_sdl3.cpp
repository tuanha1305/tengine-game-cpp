#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/platform/window.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_metal.h>
#include <SDL3/SDL_vulkan.h>

#include <cstring>

namespace te::platform {
namespace {

u32 g_sdlRefCount = 0;

KeyCode mapKey(SDL_Keycode k) {
    switch (k) {
    case SDLK_ESCAPE: return KeyCode::Escape;
    case SDLK_BACKSPACE: return KeyCode::Backspace;
    case SDLK_SPACE: return KeyCode::Space;
    case SDLK_RETURN: return KeyCode::Enter;
    case SDLK_LEFT: return KeyCode::Left;
    case SDLK_RIGHT: return KeyCode::Right;
    case SDLK_UP: return KeyCode::Up;
    case SDLK_DOWN: return KeyCode::Down;
    case SDLK_W: return KeyCode::W;
    case SDLK_A: return KeyCode::A;
    case SDLK_S: return KeyCode::S;
    case SDLK_D: return KeyCode::D;
    case SDLK_Q: return KeyCode::Q;
    case SDLK_E: return KeyCode::E;
    case SDLK_F1: return KeyCode::F1;
    case SDLK_F2: return KeyCode::F2;
    case SDLK_F3: return KeyCode::F3;
    case SDLK_F4: return KeyCode::F4;
    case SDLK_F5: return KeyCode::F5;
    case SDLK_F6: return KeyCode::F6;
    case SDLK_F7: return KeyCode::F7;
    case SDLK_F8: return KeyCode::F8;
    case SDLK_F9: return KeyCode::F9;
    case SDLK_TAB: return KeyCode::Tab;
    case SDLK_1: return KeyCode::Num1;
    case SDLK_2: return KeyCode::Num2;
    case SDLK_3: return KeyCode::Num3;
    case SDLK_4: return KeyCode::Num4;
    default: return KeyCode::Unknown;
    }
}

SDL_Window* sdl(void* p) { return static_cast<SDL_Window*>(p); }

} // namespace

Window::~Window() { destroy(); }

bool Window::create(const WindowDesc& desc) {
    TE_ASSERT(!m_window);
    if (g_sdlRefCount == 0) {
        if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS)) {
            TE_LOG_ERROR("platform", "SDL_Init that bai: %s", SDL_GetError());
            return false;
        }
    }
    ++g_sdlRefCount;
    SDL_WindowFlags flags = SDL_WINDOW_HIGH_PIXEL_DENSITY;
    if (desc.resizable) {
        flags |= SDL_WINDOW_RESIZABLE;
    }
    if (desc.vulkan) {
        flags |= SDL_WINDOW_VULKAN;
    }
    if (desc.metal) {
        flags |= SDL_WINDOW_METAL;
    }
    if (desc.gles) {
        flags |= SDL_WINDOW_OPENGL;
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_ES);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 3);
        SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 0);
        SDL_GL_SetAttribute(SDL_GL_RED_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_GREEN_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_BLUE_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_ALPHA_SIZE, 8);
        SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 24); // depth cua default framebuffer (backend GLES3 dung)
        SDL_GL_SetAttribute(SDL_GL_DOUBLEBUFFER, 1);
    }
    if (desc.hidden) {
        flags |= SDL_WINDOW_HIDDEN;
    }
    m_window = SDL_CreateWindow(desc.title, static_cast<int>(desc.width), static_cast<int>(desc.height), flags);
    if (!m_window) {
        TE_LOG_ERROR("platform", "SDL_CreateWindow that bai: %s", SDL_GetError());
        destroy();
        return false;
    }
    int w = 0, h = 0, pw = 0, ph = 0;
    SDL_GetWindowSize(sdl(m_window), &w, &h);
    SDL_GetWindowSizeInPixels(sdl(m_window), &pw, &ph);
    m_width = static_cast<u32>(w > 0 ? w : 0);
    m_height = static_cast<u32>(h > 0 ? h : 0);
    m_pixelWidth = static_cast<u32>(pw > 0 ? pw : 0);
    m_pixelHeight = static_cast<u32>(ph > 0 ? ph : 0);
    TE_LOG_INFO("platform", "Window '%s' %ux%u (pixels %ux%u)", desc.title, m_width, m_height, m_pixelWidth,
                m_pixelHeight);
    return true;
}

void Window::destroy() {
    if (m_glContext) {
        SDL_GL_DestroyContext(static_cast<SDL_GLContext>(m_glContext));
        m_glContext = nullptr;
    }
    if (m_metalView) {
        SDL_Metal_DestroyView(static_cast<SDL_MetalView>(m_metalView));
        m_metalView = nullptr;
    }
    if (m_window) {
        SDL_DestroyWindow(sdl(m_window));
        m_window = nullptr;
    }
    if (g_sdlRefCount > 0 && --g_sdlRefCount == 0) {
        SDL_Quit();
    }
}

bool Window::pollEvents() {
    std::memset(m_input.keyPressed, 0, sizeof(m_input.keyPressed));
    m_input.mouseDx = m_input.mouseDy = m_input.wheel = 0.0f;
    m_input.resized = false;
    m_input.text[0] = '\0';
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
        const bool eaten = m_hook && m_hook(&e, m_hookUser);
        if (eaten) {
            // ImGui giu chuot/phim: khong cap nhat trang thai input cua app, nhung nut dang giu phai nha ra
            switch (e.type) {
            case SDL_EVENT_KEY_UP: {
                const KeyCode k = mapKey(e.key.key);
                if (k != KeyCode::Unknown) m_input.keyDown[static_cast<usize>(k)] = false;
                continue;
            }
            case SDL_EVENT_MOUSE_BUTTON_UP:
                if (e.button.button >= 1 && e.button.button <= 3) m_input.mouseDown[e.button.button - 1] = false;
                continue;
            case SDL_EVENT_MOUSE_MOTION:
                m_input.mouseX = e.motion.x;
                m_input.mouseY = e.motion.y;
                continue;
            case SDL_EVENT_KEY_DOWN:
            case SDL_EVENT_MOUSE_BUTTON_DOWN:
            case SDL_EVENT_MOUSE_WHEEL:
            case SDL_EVENT_TEXT_INPUT: continue;
            default: break; // su kien cua so van xu ly
            }
        }
        switch (e.type) {
        case SDL_EVENT_QUIT: m_input.quitRequested = true; break;
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED: m_input.quitRequested = true; break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_RESIZED: {
            int w = 0, h = 0, pw = 0, ph = 0;
            SDL_GetWindowSize(sdl(m_window), &w, &h);
            SDL_GetWindowSizeInPixels(sdl(m_window), &pw, &ph);
            m_width = static_cast<u32>(w > 0 ? w : 0);
            m_height = static_cast<u32>(h > 0 ? h : 0);
            m_pixelWidth = static_cast<u32>(pw > 0 ? pw : 0);
            m_pixelHeight = static_cast<u32>(ph > 0 ? ph : 0);
            m_input.resized = true;
            break;
        }
        case SDL_EVENT_WINDOW_MINIMIZED: m_input.minimized = true; break;
        case SDL_EVENT_WINDOW_RESTORED: m_input.minimized = false; break;
        case SDL_EVENT_KEY_DOWN:
        case SDL_EVENT_KEY_UP: {
            const KeyCode k = mapKey(e.key.key);
            if (k != KeyCode::Unknown) {
                const usize i = static_cast<usize>(k);
                const bool down = e.type == SDL_EVENT_KEY_DOWN;
                if (down && !m_input.keyDown[i]) {
                    m_input.keyPressed[i] = true;
                }
                m_input.keyDown[i] = down;
            }
            break;
        }
        case SDL_EVENT_MOUSE_MOTION:
            m_input.mouseX = e.motion.x;
            m_input.mouseY = e.motion.y;
            m_input.mouseDx += e.motion.xrel;
            m_input.mouseDy += e.motion.yrel;
            break;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const u32 b = e.button.button;
            if (b >= 1 && b <= 3) {
                m_input.mouseDown[b - 1] = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            }
            break;
        }
        case SDL_EVENT_MOUSE_WHEEL: m_input.wheel += e.wheel.y; break;
        case SDL_EVENT_TEXT_INPUT: {
            const usize have = std::strlen(m_input.text), add = std::strlen(e.text.text);
            if (have + add < sizeof(m_input.text)) std::memcpy(m_input.text + have, e.text.text, add + 1);
            break;
        }
        default: break;
        }
    }
    return !m_input.quitRequested;
}

void Window::setTextInput(bool on) {
    if (on == m_textInput || !m_window) return;
    m_textInput = on;
    if (on) SDL_StartTextInput(sdl(m_window));
    else SDL_StopTextInput(sdl(m_window));
}

void* Window::nativeHandle() const {
    if (!m_window) {
        return nullptr;
    }
    SDL_PropertiesID props = SDL_GetWindowProperties(sdl(m_window));
#if defined(TE_PLATFORM_WINDOWS)
    return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_WIN32_HWND_POINTER, nullptr);
#elif defined(TE_PLATFORM_MACOS)
    return SDL_GetPointerProperty(props, SDL_PROP_WINDOW_COCOA_WINDOW_POINTER, nullptr);
#else
    TE_UNUSED(props);
    return nullptr;
#endif
}

void Window::setTitle(const char* title) {
    if (m_window) {
        SDL_SetWindowTitle(sdl(m_window), title);
    }
}

Span<const char* const> Window::vulkanInstanceExtensions() const {
    Uint32 count = 0;
    const char* const* exts = SDL_Vulkan_GetInstanceExtensions(&count);
    return Span<const char* const>(exts, count);
}

bool Window::createVulkanSurface(void* vkInstance, void* outVkSurfaceKHR) const {
    TE_ASSERT(m_window && vkInstance && outVkSurfaceKHR);
    VkSurfaceKHR surface{};
    if (!SDL_Vulkan_CreateSurface(sdl(m_window), static_cast<VkInstance>(vkInstance), nullptr, &surface)) {
        TE_LOG_ERROR("platform", "SDL_Vulkan_CreateSurface that bai: %s", SDL_GetError());
        return false;
    }
    *static_cast<VkSurfaceKHR*>(outVkSurfaceKHR) = surface;
    return true;
}

bool Window::surfaceCreateThunk(void* instance, void* user, void* outSurface) {
    return static_cast<const Window*>(user)->createVulkanSurface(instance, outSurface);
}

bool Window::createGlContext() {
    TE_ASSERT(m_window && !m_glContext);
    m_glContext = SDL_GL_CreateContext(sdl(m_window));
    if (!m_glContext) {
        TE_LOG_ERROR("platform", "SDL_GL_CreateContext (ES 3.0) that bai: %s", SDL_GetError());
        return false;
    }
    if (!SDL_GL_MakeCurrent(sdl(m_window), static_cast<SDL_GLContext>(m_glContext))) {
        TE_LOG_ERROR("platform", "SDL_GL_MakeCurrent that bai: %s", SDL_GetError());
        return false;
    }
    return true;
}

void* Window::glGetProcAddress(const char* name) {
    SDL_FunctionPointer fn = SDL_GL_GetProcAddress(name);
    void* p = nullptr;
    static_assert(sizeof(fn) == sizeof(p));
    std::memcpy(&p, &fn, sizeof(p));
    return p;
}

void Window::glSwapThunk(void* user) {
    Window* w = static_cast<Window*>(user);
    if (w && w->m_window) {
        SDL_GL_SwapWindow(sdl(w->m_window));
    }
}

void Window::glSwapIntervalThunk(void*, int interval) {
    if (!SDL_GL_SetSwapInterval(interval)) {
        TE_LOG_WARN("platform", "SDL_GL_SetSwapInterval(%d) that bai: %s", interval, SDL_GetError());
    }
}

void* Window::metalLayer() {
    if (!m_window) {
        return nullptr;
    }
    if (!m_metalView) {
        m_metalView = SDL_Metal_CreateView(sdl(m_window));
        if (!m_metalView) {
            TE_LOG_ERROR("platform", "SDL_Metal_CreateView that bai: %s", SDL_GetError());
            return nullptr;
        }
    }
    return SDL_Metal_GetLayer(static_cast<SDL_MetalView>(m_metalView));
}

} // namespace te::platform
