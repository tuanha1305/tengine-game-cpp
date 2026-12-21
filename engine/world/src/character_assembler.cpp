#include <te/world/character_assembler.h>

namespace te::world {
using namespace te::resource;
using renderer::SceneHandle;

bool CharacterAssembler::init(renderer::SceneRenderer& renderer, ResourceSystem& resources, SceneHandle driver) {
    shutdown();
    if (!renderer.sceneId(driver)) return false;
    m_renderer = &renderer;
    m_resources = &resources;
    m_driver = driver;
    m_failures = 0;
    return true;
}

void CharacterAssembler::cancel(Part& p) {
    if (p.load.isValid()) m_resources->releaseLoad(p.load);
    if (p.candidate.isValid()) m_renderer->removeScene(p.candidate);
    p.candidate = {};
    p.load = {};
    p.loading = false;
}

void CharacterAssembler::shutdown() {
    if (!m_renderer) return;
    for (Part& p : m_parts) {
        cancel(p);
        if (p.active.isValid()) m_renderer->removeScene(p.active);
        p = {};
    }
    m_renderer->hideDriverMesh(m_driver, false);
    m_renderer = nullptr;
    m_resources = nullptr;
    m_driver = {};
}

bool CharacterAssembler::equip(PartSlot slot, const Equipment& item) {
    if (!m_renderer || slot >= PartSlot::Count || !m_renderer->sceneId(m_driver)) return false;
    Part& p = m_parts[static_cast<u32>(slot)];
    cancel(p);
    if (!item.scene) {
        if (p.active.isValid()) m_renderer->removeScene(p.active);
        if (slot == PartSlot::Body) m_renderer->hideDriverMesh(m_driver, false);
        p = {};
        return true;
    }
    if (!m_resources->hasAsset(item.scene)) {
        ++m_failures;
        return false;
    }
    p.request = item;
    p.serial = m_resources->changeSerial();
    p.loading = true;
    return true;
}

SceneHandle CharacterAssembler::equipped(PartSlot slot) const {
    return slot < PartSlot::Count ? m_parts[static_cast<u32>(slot)].active : SceneHandle{};
}

bool CharacterAssembler::pending(PartSlot slot) const {
    return slot < PartSlot::Count && m_parts[static_cast<u32>(slot)].loading;
}

void CharacterAssembler::tick() {
    if (!m_renderer) return;
    if (!m_renderer->sceneId(m_driver)) {
        shutdown();
        return;
    }
    for (Part& p : m_parts) {
        if (p.active.isValid() && !m_renderer->sceneId(p.active)) p.active = {};
        if (!p.loading) continue;
        // A remount during decompression invalidates the staged scene. Reissue on the new generation.
        if (p.serial != m_resources->changeSerial()) {
            for (AssetId id : m_resources->changesSince(p.serial)) {
                if (id == p.request.scene) {
                    cancel(p);
                    p.loading = true;
                    break;
                }
            }
            p.serial = m_resources->changeSerial();
        }
        if (!p.candidate.isValid()) {
            if (!p.load.isValid()) {
                const auto result = m_resources->requestLoad(p.request.scene, p.load, AssetType::Scene);
                if (result == LoadRequestResult::Busy) continue;
                if (result != LoadRequestResult::Ok) {
                    ++m_failures;
                    cancel(p);
                    continue;
                }
            }
            if (m_resources->loadState(p.load) == LoadState::Loading) continue;
            Vector<u8> blob;
            const bool ok = m_resources->takeBlob(p.load, blob);
            p.load = {};
            if (ok && !blob.empty())
                p.candidate = m_renderer->addLoadedScene(p.request.scene, m_renderer->sceneRoot(m_driver), blob.span());
            if (!m_renderer->attachPart(p.candidate, m_driver, p.request.socket, p.request.offset)) {
                ++m_failures;
                cancel(p);
                continue;
            }
            m_renderer->setSceneVisible(p.candidate, false);
            continue;
        }
        if (m_renderer->sceneId(p.candidate) && (!m_renderer->isSceneReady(p.candidate) ||
            !m_renderer->isSceneReady(m_driver) || m_renderer->partWaitingForDriver(p.candidate))) continue;
        if (!m_renderer->partReady(p.candidate)) {
            ++m_failures;
            cancel(p);
            continue;
        }
        if (p.active.isValid()) m_renderer->removeScene(p.active);
        p.active = p.candidate;
        m_renderer->setSceneVisible(p.active, true);
        p.candidate = {};
        p.loading = false;
    }
    const auto body = equipped(PartSlot::Body);
    m_renderer->hideDriverMesh(m_driver, body.isValid() && m_renderer->partReady(body));
}
} // namespace te::world
