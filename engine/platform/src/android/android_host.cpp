#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/platform/android_host.h>

#include <android/input.h>
#include <android/looper.h>
#include <jni.h>
#include <android/native_window.h>
#include <game-activity/native_app_glue/android_native_app_glue.h>

namespace te::platform {

namespace {
// GameActivity mac dinh chi nhan SOURCE_TOUCHSCREEN; gia lap PC (MuMu...) gui cham nhanh thanh click chuot (SOURCE_MOUSE)
// -> nhan ca chuot/stylus (lop pointer) de tap toi duoc app.
bool motionFilter(const GameActivityMotionEvent* ev) {
    const u32 src = static_cast<u32>(ev->source);
    return (src & static_cast<u32>(AINPUT_SOURCE_TOUCHSCREEN | AINPUT_SOURCE_MOUSE | AINPUT_SOURCE_STYLUS)) != 0u;
}
} // namespace

AndroidHost::AndroidHost(android_app* app) : m_app(app) {
    TE_ASSERT(app);
    app->userData = this;
    app->onAppCmd = &AndroidHost::onAppCmd;
    android_app_set_motion_event_filter(app, &motionFilter);
}

AndroidHost::~AndroidHost() {
    if (m_jniAttached && m_app && m_app->activity && m_app->activity->vm) {
        m_app->activity->vm->DetachCurrentThread();
    }
    if (m_app) {
        m_app->userData = nullptr;
        m_app->onAppCmd = nullptr;
    }
}

void* AndroidHost::jniEnv() {
    if (!m_jniEnv && m_app && m_app->activity && m_app->activity->vm) {
        JavaVM* vm = m_app->activity->vm;
        JNIEnv* env = nullptr;
        if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK && env) {
            m_jniEnv = env;
        } else if (vm->AttachCurrentThread(&env, nullptr) == JNI_OK) {
            m_jniEnv = env;
            m_jniAttached = true;
        } else {
            TE_LOG_ERROR("android", "AttachCurrentThread that bai");
        }
    }
    return m_jniEnv;
}

void* AndroidHost::javaActivity() const {
    return m_app && m_app->activity ? m_app->activity->javaGameActivity : nullptr;
}

void AndroidHost::onAppCmd(android_app* app, int32_t cmd) {
    if (auto* self = static_cast<AndroidHost*>(app->userData)) {
        self->handleCmd(cmd);
    }
}

void AndroidHost::emit(AndroidEvent e) {
    if (m_handler) {
        m_handler(m_handlerUser, e);
    }
}

void AndroidHost::refreshSize() {
    if (m_window) {
        const int32_t w = ANativeWindow_getWidth(m_window);
        const int32_t h = ANativeWindow_getHeight(m_window);
        m_width = w > 0 ? static_cast<u32>(w) : 0u;
        m_height = h > 0 ? static_cast<u32>(h) : 0u;
    } else {
        m_width = m_height = 0;
    }
}

void AndroidHost::handleCmd(int32_t cmd) {
    switch (cmd) {
    case APP_CMD_INIT_WINDOW:
        m_window = m_app->window;
        refreshSize();
        TE_LOG_INFO("android", "INIT_WINDOW %ux%u", m_width, m_height);
        emit(AndroidEvent::SurfaceReady);
        break;
    case APP_CMD_TERM_WINDOW:
        // Window van con hop le trong callback nay; sau khi return glue se tra window cho Java.
        TE_LOG_INFO("android", "TERM_WINDOW");
        emit(AndroidEvent::SurfaceLost);
        m_window = nullptr;
        refreshSize();
        break;
    case APP_CMD_WINDOW_RESIZED:
    case APP_CMD_CONFIG_CHANGED:
        if (m_window) {
            refreshSize();
            TE_LOG_INFO("android", "RESIZED %ux%u", m_width, m_height);
            emit(AndroidEvent::SurfaceResized);
        }
        break;
    case APP_CMD_GAINED_FOCUS: m_focused = true; break;
    case APP_CMD_LOST_FOCUS: m_focused = false; break;
    case APP_CMD_RESUME:
        m_resumed = true;
        emit(AndroidEvent::Resume);
        break;
    case APP_CMD_PAUSE:
        m_resumed = false;
        emit(AndroidEvent::Pause);
        break;
    case APP_CMD_LOW_MEMORY:
        TE_LOG_WARN("android", "LOW_MEMORY");
        emit(AndroidEvent::LowMemory);
        break;
    case APP_CMD_DESTROY:
        m_destroyed = true;
        emit(AndroidEvent::Destroy);
        break;
    default: break;
    }
}

bool AndroidHost::pollEvents(bool block) {
    m_touch.clear();
    for (;;) {
        android_poll_source* source = nullptr;
        const int timeoutMs = block ? -1 : 0;
        const int id = ALooper_pollOnce(timeoutMs, nullptr, nullptr, reinterpret_cast<void**>(&source));
        if (id == ALOOPER_POLL_ERROR) {
            TE_LOG_ERROR("android", "ALooper_pollOnce loi");
            break;
        }
        if (source) {
            source->process(m_app, source);
        }
        if (m_app->destroyRequested) {
            m_destroyed = true;
        }
        if (id < 0 || m_destroyed) {
            break; // het event (timeout/wake) hoac destroy
        }
        block = false; // da co 1 event, xa not phan con lai khong block
    }
    // Input buffer cua GameActivity: motion -> TouchEvent (phai xa de hang doi khong day).
    if (android_input_buffer* ib = android_app_swap_input_buffers(m_app)) {
        for (u64 i = 0; i < ib->motionEventsCount; ++i) {
            const GameActivityMotionEvent& ev = ib->motionEvents[i];
            const i32 act = ev.action & AMOTION_EVENT_ACTION_MASK;
            const u32 idx = static_cast<u32>(ev.action & AMOTION_EVENT_ACTION_POINTER_INDEX_MASK) >>
                            AMOTION_EVENT_ACTION_POINTER_INDEX_SHIFT;
            auto push = [&](u32 p, TouchPhase ph) {
                if (p >= ev.pointerCount) {
                    return;
                }
                TouchEvent t;
                t.id = ev.pointers[p].id;
                t.phase = ph;
                t.x = GameActivityPointerAxes_getX(&ev.pointers[p]);
                t.y = GameActivityPointerAxes_getY(&ev.pointers[p]);
                m_touch.pushBack(t);
            };
            switch (act) {
            case AMOTION_EVENT_ACTION_DOWN:
            case AMOTION_EVENT_ACTION_POINTER_DOWN: push(idx, TouchPhase::Down); break;
            case AMOTION_EVENT_ACTION_UP:
            case AMOTION_EVENT_ACTION_POINTER_UP: push(idx, TouchPhase::Up); break;
            case AMOTION_EVENT_ACTION_MOVE:
                for (u32 p = 0; p < ev.pointerCount; ++p) {
                    push(p, TouchPhase::Move);
                }
                break;
            case AMOTION_EVENT_ACTION_CANCEL:
                for (u32 p = 0; p < ev.pointerCount; ++p) {
                    push(p, TouchPhase::Cancel);
                }
                break;
            default: break;
            }
        }
        if (ib->motionEventsCount) {
            android_app_clear_motion_events(ib);
        }
        if (ib->keyEventsCount) {
            android_app_clear_key_events(ib);
        }
    }
    return !m_destroyed;
}

const char* AndroidHost::internalDataPath() const {
    return m_app && m_app->activity ? m_app->activity->internalDataPath : "";
}

} // namespace te::platform
