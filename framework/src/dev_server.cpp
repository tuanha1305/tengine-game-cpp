#include <te/framework/dev_server.h>

#include <te/core/hash.h>
#include <te/core/log.h>
#include <te/core/time.h>
#include <te/framework/replication.h> // wrapAngle
#include <te/world/world.h>

#include <cmath>
#include <cstdio>
#include <cstring>

namespace te::framework {

DevServer::DevServer() = default;

DevServer::~DevServer() { stop(); }

u32 DevServer::rng() noexcept {
    u32 x = m_rng;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    m_rng = x ? x : 1u;
    return m_rng;
}

bool DevServer::start(const DevServerConfig& cfg) {
    stop();
    m_cfg = cfg;
    if (m_cfg.tickHz == 0) m_cfg.tickHz = 20;
    m_rng = cfg.seed ? cfg.seed : 1u;
    net::ServerConfig sc;
    sc.port = cfg.port;
    sc.kcp = cfg.kcp;
    sc.tcp = cfg.tcp;
    sc.ipv6 = cfg.ipv6;
    sc.session = cfg.session;
    sc.maxPeers = cfg.maxPeers;
    if (!m_server.listen(sc)) return false;
    m_skills.clear();
    if (!cfg.skills || cfg.skills->skills.empty()) SkillTable::defaults(m_skills);
    else
        for (const SkillDef& d : cfg.skills->skills) m_skills.skills.pushBack(d);
    m_grid.init(cfg.aoiRadius > 16.0f ? cfg.aoiRadius * 0.25f : 4.0f);
    m_nextNetId = 1;
    m_tick = 0;
    m_nextTickMs = 0;
    m_stats = DevServerStats{};
    for (u32 i = 0; i < cfg.bots; ++i) {
        char name[32];
        std::snprintf(name, sizeof(name), "bot_%u", i + 1);
        const float3 p = randomAround(cfg.spawnPos, cfg.botRadius);
        DevEntity& e = createEntity(static_cast<u8>(proto::EntityKind::Npc), cfg.botTemplateId, name, p,
                                    rng01() * kTwoPi - kPi, 0);
        e.zoneId = cfg.zoneId;
        e.target = e.pos;
        e.idleLeft = rng01() * cfg.botIdleSec;
    }
    m_running = true;
    TE_LOG_INFO("framework", "devserver: UDP %u / TCP %u, tick %u Hz, AOI %.0f m, %u bot, zone %u", udpPort(), tcpPort(),
                m_cfg.tickHz, static_cast<f64>(cfg.aoiRadius), cfg.bots, cfg.zoneId);
    return true;
}

void DevServer::stop() {
    if (!m_running) return;
    m_server.stop();
    m_peers.forEach([](const u32&, Peer*& p) { delete p; });
    m_peers.clear();
    m_entities.forEach([](const u32&, DevEntity*& e) { delete e; });
    m_entities.clear();
    m_grid.clear();
    m_running = false;
}

u16 DevServer::udpPort() const { return m_server.udpPort(); }
u16 DevServer::tcpPort() const { return m_server.tcpPort(); }

const DevEntity* DevServer::findEntity(u32 netId) const noexcept {
    DevEntity* const* p = m_entities.find(netId);
    return p ? *p : nullptr;
}
DevEntity* DevServer::findEntity(u32 netId) noexcept {
    DevEntity** p = m_entities.find(netId);
    return p ? *p : nullptr;
}
DevServer::Peer* DevServer::findPeer(u32 peerId) noexcept {
    Peer** p = m_peers.find(peerId);
    return p ? *p : nullptr;
}
u32 DevServer::netIdOfPeer(u32 peerId) const noexcept {
    Peer* const* p = m_peers.find(peerId);
    return p ? (*p)->netId : 0;
}

float3 DevServer::snapGround(float3 p, u32 zoneId) const {
    const world::WorldSystem* w = (m_cfg.dungeonZoneId && zoneId == m_cfg.dungeonZoneId) ? m_cfg.dungeonWorld : m_cfg.world;
    if (!w) return p;
    float3 hit;
    if (w->pickGround(p + float3(0.0f, 3.0f, 0.0f), float3(0.0f, -1.0f, 0.0f), 60.0f, hit, p.y)) {
        p.y = hit.y;
    }
    return p;
}

float3 DevServer::randomAround(float3 c, f32 radius, u32 zoneId) {
    const f32 a = rng01() * kTwoPi;
    const f32 r = std::sqrt(rng01()) * radius;
    return snapGround(float3(c.x + std::cos(a) * r, c.y, c.z + std::sin(a) * r), zoneId);
}

DevEntity& DevServer::createEntity(u8 kind, u32 templateId, const char* name, float3 pos, f32 yaw, u32 peerId) {
    DevEntity* e = new DevEntity();
    e->netId = m_nextNetId++;
    e->kind = kind;
    e->templateId = templateId;
    std::strncpy(e->name, name ? name : "", sizeof(e->name) - 1);
    e->pos = pos;
    e->yaw = yaw;
    e->hp = e->hpMax = m_cfg.hpMax;
    e->peerId = peerId;
    m_entities.insert(e->netId, e);
    m_grid.insert(e->netId, pos);
    m_stats.entities = m_entities.size();
    if (peerId) ++m_stats.players;
    else ++m_stats.bots;
    return *e;
}

void DevServer::destroyEntity(u32 netId) {
    DevEntity* e = findEntity(netId);
    if (!e) return;
    if (e->peerId) --m_stats.players;
    else --m_stats.bots;
    m_grid.remove(netId);
    m_entities.erase(netId);
    delete e;
    m_stats.entities = m_entities.size();
}

bool DevServer::teleport(u32 netId, float3 pos) {
    DevEntity* e = findEntity(netId);
    if (!e) return false;
    e->pos = pos;
    e->target = pos;
    m_grid.update(netId, pos);
    return true;
}

template <class Msg>
void DevServer::sendTo(u32 peerId, const Msg& m) {
    m_buf.clear();
    net::ByteWriter w(m_buf);
    m.write(w);
    m_server.send(peerId, Msg::kId, m_buf.span());
}

template <class Msg>
void DevServer::sendToInterested(u32 netId, const Msg& m) {
    m_buf.clear();
    net::ByteWriter w(m_buf);
    m.write(w);
    m_peers.forEach([&](const u32&, Peer*& p) {
        if (p->netId && (p->netId == netId || p->interest.contains(netId))) {
            m_server.send(p->peerId, Msg::kId, m_buf.span());
        }
    });
}

void DevServer::removePeer(u32 peerId) {
    Peer* p = findPeer(peerId);
    if (!p) return;
    if (p->instanceId) leaveDungeon(*p, false); // huy boss cua pho ban rieng
    if (p->netId) destroyEntity(p->netId);
    m_peers.erase(peerId);
    delete p;
    m_stats.peers = m_peers.size();
}

void DevServer::onLogin(Peer& p, Span<const u8> payload) {
    proto::C2S_Login in;
    if (!net::decodeMessage(payload, in)) {
        ++m_stats.decodeErrors;
        return;
    }
    proto::S2C_LoginResult out;
    out.serverTimeMs = static_cast<u32>(net::nowMs());
    if (in.clientVersion < m_cfg.minClientVersion) {
        out.result = 1;
        out.message.set("phien ban client cu");
        ++m_stats.rejectedLogins;
        sendTo(p.peerId, out);
        return;
    }
    if (in.account.length() == 0) {
        out.result = 2;
        out.message.set("thieu account");
        ++m_stats.rejectedLogins;
        sendTo(p.peerId, out);
        return;
    }
    std::strncpy(p.account, in.account.c_str(), sizeof(p.account) - 1);
    p.loggedIn = true;
    p.characterId = (hashBytes(in.account.c_str(), in.account.length()) & 0xFFFFFFFFull) | 1ull;
    out.result = 0;
    out.characterId = p.characterId;
    out.message.set("ok");
    sendTo(p.peerId, out);
    TE_LOG_INFO("framework", "devserver: peer %u login '%s' (nhan vat %llu)", p.peerId, p.account,
                static_cast<unsigned long long>(p.characterId));
}

void DevServer::onEnterZone(Peer& p, Span<const u8> payload) {
    proto::C2S_EnterZone in;
    if (!net::decodeMessage(payload, in)) {
        ++m_stats.decodeErrors;
        return;
    }
    if (!p.loggedIn) return;
    if (!p.netId) {
        const float3 pos = randomAround(m_cfg.spawnPos, m_cfg.spawnSpread);
        DevEntity& e = createEntity(static_cast<u8>(proto::EntityKind::Player), 0, p.account, pos, m_cfg.spawnYaw, p.peerId);
        e.zoneId = m_cfg.zoneId;
        p.zoneId = m_cfg.zoneId;
        p.instanceId = 0;
        p.netId = e.netId;
        p.lastInputTick = 0;
        p.lastInputMs = 0;
    } else if (in.zoneId && in.zoneId != p.zoneId) { // doi zone khi dang trong zone: pho ban <-> thanh
        if (m_cfg.dungeonZoneId && in.zoneId == m_cfg.dungeonZoneId) enterDungeon(p);
        else if (in.zoneId == m_cfg.zoneId) leaveDungeon(p, true);
        else TE_LOG_WARN("framework", "devserver: peer %u xin zone %u khong co -> giu zone %u", p.peerId, in.zoneId, p.zoneId);
    } else if (in.zoneId && in.zoneId == p.zoneId && p.instanceId && p.dungeonCleared) {
        leaveDungeon(p, false); // vao lai pho ban da pha -> mo instance moi (boss moi)
        enterDungeon(p);
    }
    p.interest.clear(); // tick sau gui lai toan bo spawn (ca minh)
    const DevEntity* e = findEntity(p.netId);
    proto::S2C_ZoneReady out;
    out.zoneId = p.zoneId;
    out.ownNetId = p.netId;
    out.spawnPos = {e->pos.x, e->pos.y, e->pos.z};
    out.spawnYaw = e->yaw;
    sendTo(p.peerId, out);
    TE_LOG_INFO("framework", "devserver: peer %u vao zone %u (yeu cau %u, instance %u), net id %u tai (%.1f %.1f %.1f)", p.peerId,
                p.zoneId, in.zoneId, p.instanceId, p.netId, static_cast<f64>(e->pos.x), static_cast<f64>(e->pos.y),
                static_cast<f64>(e->pos.z));
}

void DevServer::enterDungeon(Peer& p) {
    DevEntity* e = findEntity(p.netId);
    if (!e) return;
    p.zoneId = m_cfg.dungeonZoneId;
    p.instanceId = p.peerId;
    p.dungeonCleared = false;
    e->zoneId = p.zoneId;
    e->instanceId = p.instanceId;
    e->hp = e->hpMax;
    e->pos = snapGround(m_cfg.dungeonSpawnPos, p.zoneId);
    e->yaw = m_cfg.dungeonSpawnYaw;
    e->target = e->pos;
    e->speed = 0.0f;
    e->anim = 0;
    m_grid.update(e->netId, e->pos);
    // boss phia truoc diem spawn (yaw: huong = (-sin, 0, -cos)), quay mat ve nguoi choi
    const float3 fwd(-std::sin(e->yaw), 0.0f, -std::cos(e->yaw));
    const float3 bpos = snapGround(m_cfg.dungeonSpawnPos + fwd * m_cfg.bossOffset, p.zoneId);
    DevEntity& b = createEntity(static_cast<u8>(proto::EntityKind::Boss), m_cfg.bossTemplateId,
                                m_cfg.bossName ? m_cfg.bossName : "boss", bpos, e->yaw + kPi, 0);
    b.zoneId = p.zoneId;
    b.instanceId = p.instanceId;
    b.hp = b.hpMax = m_cfg.bossHp;
    b.attackLeft = m_cfg.bossAttackSec;
    b.target = b.pos;
    ++m_stats.dungeons;
    ++m_stats.zoneChanges;
    TE_LOG_INFO("framework", "devserver: peer %u vao pho ban (zone %u, instance %u): boss '%s' #%u hp %d tai (%.1f %.1f %.1f)",
                p.peerId, p.zoneId, p.instanceId, b.name, b.netId, b.hp, static_cast<f64>(bpos.x), static_cast<f64>(bpos.y),
                static_cast<f64>(bpos.z));
}

void DevServer::leaveDungeon(Peer& p, bool toTown) {
    // huy moi entity khong phai nguoi choi cua instance nay (boss)
    m_scratch.clear();
    m_entities.forEach([&](const u32& id, DevEntity*& e) {
        if (e->instanceId == p.peerId && e->peerId == 0) m_scratch.pushBack(id);
    });
    for (const u32 id : m_scratch) destroyEntity(id);
    if (p.instanceId) --m_stats.dungeons;
    p.instanceId = 0;
    p.dungeonCleared = false;
    if (!toTown) return;
    DevEntity* e = findEntity(p.netId);
    if (!e) return;
    p.zoneId = m_cfg.zoneId;
    e->zoneId = p.zoneId;
    e->instanceId = 0;
    e->hp = e->hpMax;
    e->pos = randomAround(m_cfg.spawnPos, m_cfg.spawnSpread);
    e->yaw = m_cfg.spawnYaw;
    e->target = e->pos;
    e->speed = 0.0f;
    e->anim = 0;
    m_grid.update(e->netId, e->pos);
    ++m_stats.zoneChanges;
    TE_LOG_INFO("framework", "devserver: peer %u ve thanh (zone %u)", p.peerId, p.zoneId);
}

void DevServer::onBossKilled(DevEntity& boss, Peer* killer) {
    ++m_stats.bossKills;
    proto::S2C_Chat msg;
    msg.channel = 2; // he thong
    msg.from.set("Hệ thống");
    char text[160];
    std::snprintf(text, sizeof(text), "Phó bản hoàn thành: đã hạ %s", boss.name);
    msg.text.set(text);
    // moi peer trong instance (chu pho ban)
    m_peers.forEach([&](const u32&, Peer*& q) {
        if (q->netId && q->zoneId == boss.zoneId && q->instanceId == boss.instanceId) {
            q->dungeonCleared = true;
            sendTo(q->peerId, msg);
        }
    });
    TE_LOG_INFO("framework", "devserver: boss '%s' #%u bi ha boi peer %u (instance %u)", boss.name, boss.netId,
                killer ? killer->peerId : 0u, boss.instanceId);
    destroyEntity(boss.netId); // snapshot sau: removed -> client despawn
}

void DevServer::onMoveInput(Peer& p, Span<const u8> payload, u64 nowMs) {
    proto::C2S_MoveInput in;
    if (!net::decodeMessage(payload, in)) {
        ++m_stats.decodeErrors;
        return;
    }
    DevEntity* e = p.netId ? findEntity(p.netId) : nullptr;
    if (!e) return;
    if (in.tick <= p.lastInputTick) return; // cu/lap
    ++m_stats.inputs;
    const f32 tickSec = 1.0f / static_cast<f32>(m_cfg.tickHz);
    f32 dt = p.lastInputMs ? static_cast<f32>(nowMs - p.lastInputMs) * 0.001f : tickSec;
    // theo so tick input neu client gui deu, kep [1 tick, 1 s]
    const f32 byTicks = static_cast<f32>(in.tick - p.lastInputTick) * tickSec;
    if (byTicks > dt) dt = byTicks;
    dt = clamp(dt, tickSec, 1.0f);
    p.lastInputTick = in.tick;
    p.lastInputMs = nowMs;
    float3 want(in.pos.x, in.pos.y, in.pos.z);
    // kep toc do theo mat phang XZ: y do dia hinh client quyet (server dev khong co dia hinh; co world thi bam lai)
    const float3 delta = want - e->pos;
    const f32 dist = std::sqrt(delta.x * delta.x + delta.z * delta.z);
    const f32 maxDist = m_cfg.playerMaxSpeed * dt * 1.25f;
    if (dist > maxDist && dist > 0.0f) {
        const f32 k = maxDist / dist;
        want = float3(e->pos.x + delta.x * k, want.y, e->pos.z + delta.z * k);
        ++m_stats.clampedInputs;
    }
    want = snapGround(want, e->zoneId);
    const float3 moved = want - e->pos;
    const f32 speed = std::sqrt(moved.x * moved.x + moved.z * moved.z) / dt;
    e->pos = want;
    e->yaw = in.yaw;
    e->flags = in.flags;
    e->speed = speed;
    e->anim = speed < 0.3f ? 0 : (speed < 3.0f ? 1 : 2);
    m_grid.update(e->netId, e->pos);
}

void DevServer::onCastSkill(Peer& p, Span<const u8> payload, u64 nowMs) {
    proto::C2S_CastSkill in;
    if (!net::decodeMessage(payload, in)) {
        ++m_stats.decodeErrors;
        return;
    }
    DevEntity* caster = p.netId ? findEntity(p.netId) : nullptr;
    if (!caster) return;
    ++m_stats.skills;
    proto::S2C_SkillResult out;
    out.tick = m_tick;
    out.casterNetId = caster->netId;
    out.skillId = in.skillId;
    const SkillDef* def = m_skills.find(in.skillId);
    const f32 range = def ? def->range : m_cfg.skillRange;
    const u32 cooldownMs = def ? def->cooldownMs : 0u;
    // cooldown phia server (authoritative): client gui som -> result 2
    usize cdSlot = 8;
    for (usize i = 0; i < 8; ++i) {
        if (caster->cdSkill[i] == in.skillId) {
            cdSlot = i;
            break;
        }
    }
    if (cdSlot == 8) { // slot trong hoac het han cu nhat
        u64 oldest = ~0ull;
        for (usize i = 0; i < 8; ++i) {
            if (caster->cdSkill[i] == 0 || caster->cdUntilMs[i] <= nowMs) {
                if (caster->cdUntilMs[i] < oldest) {
                    oldest = caster->cdUntilMs[i];
                    cdSlot = i;
                }
            }
        }
        if (cdSlot == 8) cdSlot = 0;
        caster->cdSkill[cdSlot] = in.skillId;
        caster->cdUntilMs[cdSlot] = 0;
    }
    DevEntity* target = in.targetNetId ? findEntity(in.targetNetId) : nullptr;
    if (cooldownMs && caster->cdUntilMs[cdSlot] > nowMs + 50) { // 50 ms du sai cho jitter
        out.result = 2; // cooldown
        ++m_stats.skillsRejected;
    } else if (range > 0.0f && (!target || target == caster || distance(target->pos, caster->pos) > range)) {
        out.result = 1; // ngoai tam / khong co muc tieu
        ++m_stats.skillsRejected;
    } else {
        out.result = 0;
        caster->cdUntilMs[cdSlot] = nowMs + cooldownMs;
        const i32 base = def ? def->baseDamage : m_cfg.skillDamage;
        const i32 dmg = base + static_cast<i32>(in.skillId % 7u);
        if (!target || target == caster) {
            sendToInterested(caster->netId, out); // ky nang khong muc tieu (range 0): chi bao cast
            return;
        }
        target->hp -= dmg;
        out.hitNetIds.pushBack(target->netId);
        out.damage.pushBack(dmg);
        if (target->hp <= 0) {
            ++caster->kills;
            if (target->kind == static_cast<u8>(proto::EntityKind::Boss)) {
                sendToInterested(caster->netId, out); // ket qua don cuoi truoc khi boss bien mat
                onBossKilled(*target, &p);
                return;
            }
            respawn(*target);
        }
    }
    sendToInterested(caster->netId, out);
}

void DevServer::respawn(DevEntity& e) {
    ++e.deaths;
    e.hp = e.hpMax;
    const bool dungeon = m_cfg.dungeonZoneId && e.zoneId == m_cfg.dungeonZoneId;
    e.pos = randomAround(dungeon ? m_cfg.dungeonSpawnPos : m_cfg.spawnPos, e.peerId ? m_cfg.spawnSpread : m_cfg.botRadius,
                         e.zoneId);
    e.target = e.pos;
    e.idleLeft = m_cfg.botIdleSec;
    e.speed = 0.0f;
    e.anim = 0;
    m_grid.update(e.netId, e.pos);
}

void DevServer::onChat(Peer& p, Span<const u8> payload) {
    proto::C2S_Chat in;
    if (!net::decodeMessage(payload, in)) {
        ++m_stats.decodeErrors;
        return;
    }
    if (!p.loggedIn) return;
    ++m_stats.chats;
    proto::S2C_Chat out;
    out.channel = in.channel;
    out.from.set(p.account);
    out.text.set(in.text.c_str());
    if (in.channel == 0 && p.netId) {
        sendToInterested(p.netId, out); // kenh 0: nguoi gan (AOI)
    } else {
        m_buf.clear();
        net::ByteWriter w(m_buf);
        out.write(w);
        m_peers.forEach([&](const u32&, Peer*& q) {
            if (q->loggedIn) m_server.send(q->peerId, proto::S2C_Chat::kId, m_buf.span());
        });
    }
}

void DevServer::handleEvent(const net::ServerEvent& ev, u64 nowMs) {
    switch (ev.type) {
    case net::ServerEventType::Connected: {
        Peer* p = new Peer();
        p->peerId = ev.peerId;
        m_peers.insert(ev.peerId, p);
        m_stats.peers = m_peers.size();
        return;
    }
    case net::ServerEventType::Disconnected:
        removePeer(ev.peerId);
        return;
    case net::ServerEventType::Message: {
        Peer* p = findPeer(ev.peerId);
        if (!p) return;
        switch (ev.msgId) {
        case proto::C2S_Login::kId: onLogin(*p, ev.payload.span()); break;
        case proto::C2S_EnterZone::kId: onEnterZone(*p, ev.payload.span()); break;
        case proto::C2S_MoveInput::kId: onMoveInput(*p, ev.payload.span(), nowMs); break;
        case proto::C2S_CastSkill::kId: onCastSkill(*p, ev.payload.span(), nowMs); break;
        case proto::C2S_Chat::kId: onChat(*p, ev.payload.span()); break;
        default: break;
        }
        return;
    }
    }
}

void DevServer::updateBoss(DevEntity& b, f32 dt) {
    // muc tieu: nguoi choi cua instance (chu pho ban); ngoai tam aggro thi dung yen
    Peer* owner = findPeer(b.instanceId);
    DevEntity* t = owner && owner->netId ? findEntity(owner->netId) : nullptr;
    if (!t || t->zoneId != b.zoneId || t->instanceId != b.instanceId) {
        b.speed = 0.0f;
        b.anim = 0;
        return;
    }
    const float3 d = t->pos - b.pos;
    const f32 dist = std::sqrt(d.x * d.x + d.z * d.z);
    if (dist > m_cfg.bossAggroRadius) {
        b.speed = 0.0f;
        b.anim = 0;
        return;
    }
    b.yaw = std::atan2(-d.x, -d.z);
    if (dist > m_cfg.bossAttackRange) {
        f32 step = m_cfg.bossSpeed * dt;
        if (step > dist - m_cfg.bossAttackRange * 0.8f) step = dist - m_cfg.bossAttackRange * 0.8f;
        if (step > 0.0f) b.pos = snapGround(b.pos + float3(d.x, 0.0f, d.z) * (step / dist), b.zoneId);
        b.speed = m_cfg.bossSpeed;
        b.anim = m_cfg.bossSpeed < 3.0f ? 1 : 2;
        m_grid.update(b.netId, b.pos);
        if (b.attackLeft < m_cfg.bossAttackSec * 0.5f) b.attackLeft = m_cfg.bossAttackSec * 0.5f;
        return;
    }
    b.speed = 0.0f;
    b.anim = 0;
    b.attackLeft -= dt;
    if (b.attackLeft > 0.0f) return;
    b.attackLeft = m_cfg.bossAttackSec;
    t->hp -= m_cfg.bossDamage;
    ++m_stats.bossHits;
    proto::S2C_SkillResult out; // don can cua boss: skill 0, caster = boss
    out.tick = m_tick;
    out.casterNetId = b.netId;
    out.skillId = 0;
    out.result = 0;
    out.hitNetIds.pushBack(t->netId);
    out.damage.pushBack(m_cfg.bossDamage);
    sendToInterested(b.netId, out);
    if (t->hp <= 0) {
        ++b.kills;
        respawn(*t);
    }
}

void DevServer::updateBots(f32 dt) {
    m_entities.forEach([&](const u32&, DevEntity*& ep) {
        DevEntity& e = *ep;
        if (e.peerId) return;
        if (e.kind == static_cast<u8>(proto::EntityKind::Boss)) {
            updateBoss(e, dt);
            return;
        }
        if (e.idleLeft > 0.0f) {
            e.idleLeft -= dt;
            e.speed = 0.0f;
            e.anim = 0;
            if (e.idleLeft <= 0.0f) e.target = randomAround(m_cfg.spawnPos, m_cfg.botRadius, e.zoneId);
            return;
        }
        const float3 d = e.target - e.pos;
        const f32 dist = length(d);
        const f32 step = m_cfg.botSpeed * dt;
        if (dist <= step || dist < 0.01f) {
            e.pos = e.target;
            e.idleLeft = m_cfg.botIdleSec * (0.5f + rng01());
            e.speed = 0.0f;
            e.anim = 0;
        } else {
            e.pos = snapGround(e.pos + d * (step / dist), e.zoneId);
            e.yaw = std::atan2(-d.x, -d.z);
            e.speed = m_cfg.botSpeed;
            e.anim = m_cfg.botSpeed < 3.0f ? 1 : 2;
        }
        m_grid.update(e.netId, e.pos);
    });
}

void DevServer::sendInterest(Peer& p) {
    DevEntity* self = findEntity(p.netId);
    if (!self) return;
    // AOI theo mat XZ: server dev khong co dia hinh, y cua nguoi choi (client bam nen) khac y bot
    const f32 leaveR2 = m_cfg.aoiRadius * m_cfg.aoiLeaveFactor * m_cfg.aoiRadius * m_cfg.aoiLeaveFactor;
    m_grid.queryRadiusXZ(self->pos, m_cfg.aoiRadius, m_query);
    // moi vao
    proto::S2C_EntitySpawn spawnMsg;
    spawnMsg.tick = m_tick;
    for (const u32 id : m_query) {
        if (p.interest.contains(id)) continue;
        const DevEntity* e = findEntity(id);
        if (!e || e->zoneId != self->zoneId || e->instanceId != self->instanceId) continue; // khac zone/pho ban
        p.interest.insert(id, u8{1});
        ++m_stats.aoiEnter;
        proto::EntitySpawn& s = spawnMsg.entities.emplaceBack();
        s.netId = e->netId;
        s.kind = e->kind;
        s.templateId = e->templateId;
        s.name.set(e->name);
        s.pos = {e->pos.x, e->pos.y, e->pos.z};
        s.yaw = e->yaw;
        s.hp = e->hp;
        s.hpMax = e->hpMax;
        if (spawnMsg.entities.size() >= m_cfg.maxSpawnPerMessage) {
            sendTo(p.peerId, spawnMsg);
            ++m_stats.spawnMessages;
            spawnMsg.entities.clear();
        }
    }
    if (!spawnMsg.entities.empty()) {
        sendTo(p.peerId, spawnMsg);
        ++m_stats.spawnMessages;
    }
    // snapshot: entity con trong AOI (hysteresis), removed = ra xa / bi huy
    proto::S2C_Snapshot snap;
    snap.tick = m_tick;
    snap.ackInputTick = p.lastInputTick;
    m_scratch.clear();
    p.interest.forEach([&](const u32& id, u8&) {
        const DevEntity* e = findEntity(id);
        const f32 dx = e ? e->pos.x - self->pos.x : 0.0f, dz = e ? e->pos.z - self->pos.z : 0.0f;
        if (!e || (id != p.netId && (dx * dx + dz * dz > leaveR2 || e->zoneId != self->zoneId ||
                                     e->instanceId != self->instanceId))) {
            m_scratch.pushBack(id);
            return;
        }
        proto::EntityState& st = snap.entities.emplaceBack();
        st.netId = e->netId;
        st.pos = {e->pos.x, e->pos.y, e->pos.z};
        st.yaw = e->yaw;
        st.anim = e->anim;
        st.flags = e->flags;
        st.hp = e->hp;
    });
    for (const u32 id : m_scratch) {
        p.interest.erase(id);
        snap.removed.pushBack(id);
        ++m_stats.aoiLeave;
    }
    sendTo(p.peerId, snap);
    ++m_stats.snapshotsSent;
}

void DevServer::runTick(u64 nowMs) {
    TE_UNUSED(nowMs);
    const u64 t0 = nowNs();
    ++m_tick;
    ++m_stats.ticks;
    updateBots(1.0f / static_cast<f32>(m_cfg.tickHz));
    m_peers.forEach([&](const u32&, Peer*& p) {
        if (p->netId) sendInterest(*p);
    });
    const f32 ms = static_cast<f32>(nowNs() - t0) / 1.0e6f;
    m_stats.lastTickMs = ms;
    if (ms > m_stats.maxTickMs) m_stats.maxTickMs = ms;
    m_stats.bytesIn = m_server.stats().bytesIn;
    m_stats.bytesOut = m_server.stats().bytesOut;
}

void DevServer::tickNow(u64 nowMs) {
    if (!m_running) return;
    m_server.update(nowMs);
    net::ServerEvent ev;
    while (m_server.pollEvent(ev)) handleEvent(ev, nowMs);
    runTick(nowMs);
    m_server.update(nowMs); // day goi vua xep hang
}

void DevServer::update(u64 nowMs) {
    if (!m_running) return;
    m_server.update(nowMs);
    net::ServerEvent ev;
    while (m_server.pollEvent(ev)) handleEvent(ev, nowMs);
    const u64 tickMs = 1000u / m_cfg.tickHz;
    if (m_nextTickMs == 0) m_nextTickMs = nowMs + tickMs;
    if (nowMs + 1000 < m_nextTickMs || nowMs > m_nextTickMs + 1000) m_nextTickMs = nowMs; // dong ho nhay
    u32 ran = 0;
    while (nowMs >= m_nextTickMs && ran < 4) {
        runTick(nowMs);
        m_nextTickMs += tickMs;
        ++ran;
    }
    if (ran) m_server.update(nowMs);
}

} // namespace te::framework
