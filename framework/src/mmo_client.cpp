#include <te/framework/mmo_client.h>

namespace te::framework {

bool MmoClientGame::onInit(Engine&) {
    TE_LOG_INFO("framework", "MmoClientGame init (login %s:%u)", m_config.loginHost, m_config.loginPort);
    return true;
}
void MmoClientGame::onShutdown(Engine&) { TE_LOG_INFO("framework", "MmoClientGame shutdown, %llu tick",
                                                      static_cast<unsigned long long>(m_fixedTicks)); }
void MmoClientGame::onFixedUpdate(Engine&, f32) { ++m_fixedTicks; }
void MmoClientGame::onUpdate(Engine&, f32, f32) {}
void MmoClientGame::onExtract(Engine&) {}
void MmoClientGame::onLowMemory(Engine&, MemoryPressure level) {
    TE_LOG_WARN("framework", "memory pressure level %d", static_cast<int>(level));
}
void MmoClientGame::onAppEvent(Engine&, AppEvent event) {
    TE_LOG_INFO("framework", "app event %d", static_cast<int>(event));
}

} // namespace te::framework
