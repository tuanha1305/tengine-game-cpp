#pragma once
#include <te/renderer/scene_renderer.h>
#include <te/resource/character.h>

namespace te::world {

using resource::character::PartSlot;
using resource::character::Equipment;

// The world owns driver, the assembler owns all other scenes. Shut down before
// destroying the renderer or resource system. A failed replacement keeps the previous part.
class CharacterAssembler {
public:
    CharacterAssembler() = default;
    CharacterAssembler(const CharacterAssembler&) = delete;
    CharacterAssembler& operator=(const CharacterAssembler&) = delete;
    ~CharacterAssembler() { shutdown(); }

    TE_API bool init(renderer::SceneRenderer& renderer, resource::ResourceSystem& resources, renderer::SceneHandle driver);
    TE_API void shutdown();
    TE_API bool equip(PartSlot slot, const Equipment& item);
    TE_API void tick();
    TE_API renderer::SceneHandle equipped(PartSlot slot) const;
    TE_API bool pending(PartSlot slot) const;
    u32 failures() const { return m_failures; }

private:
    struct Part {
        renderer::SceneHandle active, candidate;
        resource::LoadHandle load;
        Equipment request;
        u64 serial = 0;
        bool loading = false;
    };
    void cancel(Part& part);
    renderer::SceneRenderer* m_renderer = nullptr;
    resource::ResourceSystem* m_resources = nullptr;
    renderer::SceneHandle m_driver;
    Part m_parts[static_cast<u32>(PartSlot::Count)];
    u32 m_failures = 0;
};
} // namespace te::world
