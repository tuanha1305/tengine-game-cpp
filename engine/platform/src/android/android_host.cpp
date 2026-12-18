#include <te/core/assert.h>
#include <te/core/log.h>
#include <te/platform/android_host.h>

#include <android/input.h>
#include <android/keycodes.h>
#include <game-text-input/gametextinput.h>
#include <android/looper.h>
#include <jni.h>
#include <cstring>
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
    case APP_CMD_EDITOR_ACTION: // nut Enter/Gui/Xong tren ban phim ao (IME_ACTION_*)
        m_imeEnter = true;
        break;
    case APP_CMD_SOFTWARE_KB_VIS_CHANGED: // nguoi dung dong ban phim (Back) -> bao app bo focus o nhap
        if (m_softKeyboard && m_app->activity && !GameActivity_isSoftwareKeyboardVisible(m_app->activity)) {
            m_softKeyboard = false;
            m_imeDismissed = true;
            TE_LOG_INFO("android", "ban phim ao: nguoi dung dong");
        }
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
        for (u64 i = 0; i < ib->keyEventsCount; ++i) {
            const GameActivityKeyEvent& k = ib->keyEvents[i];
            if (k.action == AKEY_EVENT_ACTION_DOWN && (k.keyCode == AKEYCODE_ENTER || k.keyCode == AKEYCODE_NUMPAD_ENTER)) {
                m_imeEnter = true;
            }
        }
        if (ib->keyEventsCount) {
            android_app_clear_key_events(ib);
        }
    }
    // IME (GameTextInput) sua van ban: glue dat co textInputState, doc trang thai moi qua callback dong bo.
    if (m_app->textInputState && m_app->activity) {
        m_app->textInputState = 0;
        GameActivity_getTextInputState(m_app->activity, &AndroidHost::imeStateCb, this);
    }
    return !m_destroyed;
}

void AndroidHost::imeStateCb(void* ctx, const GameTextInputState* state) {
    AndroidHost* self = static_cast<AndroidHost*>(ctx);
    if (!self || !state) return;
    const char* src = state->text_UTF8 ? state->text_UTF8 : "";
    usize n = state->text_length > 0 ? static_cast<usize>(state->text_length) : 0;
    if (n >= sizeof(self->m_imeText)) n = sizeof(self->m_imeText) - 1;
    // IME bao Enter bang ky tu xuong dong trong van ban (mot so ban phim): coi nhu Enter + bo ky tu.
    char buf[sizeof(self->m_imeText)];
    usize out = 0;
    for (usize i = 0; i < n; ++i) {
        if (src[i] == '\n') {
            self->m_imeEnter = true;
            continue;
        }
        buf[out++] = src[i];
    }
    buf[out] = '\0';
    if (std::strcmp(buf, self->m_imeText) != 0) {
        std::memcpy(self->m_imeText, buf, out + 1);
        self->m_imeChanged = true;
    }
}

void AndroidHost::setSoftKeyboard(bool on) {
    if (on == m_softKeyboard || !m_app || !m_app->activity) return;
    m_softKeyboard = on;
    if (on) {
        GameActivity_setImeEditorInfo(m_app->activity, TYPE_CLASS_TEXT, IME_ACTION_SEND, IME_FLAG_NO_FULLSCREEN);
        GameActivity_showSoftInput(m_app->activity, 0);
    } else {
        GameActivity_hideSoftInput(m_app->activity, 0);
    }
    TE_LOG_INFO("android", "ban phim ao: %s", on ? "hien" : "an");
}

void AndroidHost::setImeText(const char* utf8) {
    if (!m_app || !m_app->activity) return;
    const char* s = utf8 ? utf8 : "";
    usize n = std::strlen(s);
    if (n >= sizeof(m_imeText)) n = sizeof(m_imeText) - 1;
    std::memcpy(m_imeText, s, n);
    m_imeText[n] = '\0';
    GameTextInputState st;
    st.text_UTF8 = m_imeText;
    st.text_length = static_cast<int32_t>(n);
    st.selection.start = st.selection.end = static_cast<int32_t>(n);
    st.composingRegion.start = st.composingRegion.end = SPAN_UNDEFINED;
    GameActivity_setTextInputState(m_app->activity, &st);
}

const char* AndroidHost::internalDataPath() const {
    return m_app && m_app->activity ? m_app->activity->internalDataPath : "";
}

} // namespace te::platform
