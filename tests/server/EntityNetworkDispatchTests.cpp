#include "../../SRC/Server/GameServer/core/stdafx.h"
#include "../../SRC/Server/GameServer/network/desc.h"
#include "../../SRC/Server/GameServer/core/packet.h"
#include "../../SRC/Server/GameServer/entity/char_manager.h"
#include "../../SRC/Server/GameServer/world/sectree_manager.h"
#include "../../SRC/Server/GameServer/social/party.h"
#include "../../SRC/Server/GameServer/core/buffer_manager.h"
#include "../../SRC/Server/GameServer/ecs/Registry.hpp"
#include "../../SRC/Server/GameServer/ecs/NetworkService.hpp"
#include "../../SRC/Server/GameServer/ecs/services/EntityNetworkDispatch.hpp"
#include "../../SRC/Server/GameServer/ecs/services/SpatialService.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/NetworkSyncSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/ViewSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PlayerRuntimeSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/PointSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/SocialSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MountSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/MountFlightSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/systems/CombatSystem.hpp"
#include "../../SRC/Server/GameServer/ecs/components/identity_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/appearance_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/dirty_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/movement_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/pet_mount_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/session_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/skill_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/social_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/spatial_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/status_components.hpp"
#include "../../SRC/Server/GameServer/ecs/components/transform_components.hpp"
#include <spdlog/sinks/ringbuffer_sink.h>
#include <array>
#include <cstring>
#include <functional>
#include <iostream>
#include <map>
#include <stdexcept>

// Real packet builders and NetworkSession transport selection, terminating at
// DESC::Packet. No character shell, actual socket, cipher or client is needed.
entt::registry g_registry;
namespace {
int checks = 0;
uint32_t now = 1000;
std::map<const DESC*, std::vector<std::vector<uint8_t>>> wire;
std::map<const DESC*, std::vector<uint8_t>> bufferedWire;
std::function<void(const DESC*)> onWire;
SECTREE* updateSector = nullptr;
std::vector<entt::entity> updateMembers;
struct PacketPoints { std::array<int64_t, POINT_MAX_NUM> values {}; };
void Check(bool value, const char* message) {
    ++checks;
    if (!value) throw std::runtime_error(message);
}
[[noreturn]] void Unexpected() { throw std::runtime_error("unexpected packet-test service"); }
void Live(entt::entity e) { Check(g_registry.valid(e), "packet builder read retired entity"); }
template<class T> T Packet(const DESC& desc, size_t index, uint8_t header) {
    const auto& frames = wire.at(&desc);
    Check(index < frames.size(), "missing wire frame");
    const auto& bytes = frames[index];
    Check(bytes.size() == sizeof(T) && bytes.front() == header, "wrong wire header or byte length");
    T result {};
    std::memcpy(&result, bytes.data(), sizeof(result));
    return result;
}
struct UpdateWorld {
    ecs::map::MapHandle map;
    ecs::map::SectorHandle sector;
    explicit UpdateWorld(SECTREE& tree) {
        updateSector=&tree;
        auto& world=SECTREE_MANAGER::instance().MapRuntime();
        ecs::map::SectorBinding binding{0,&tree};
        map=world.Publish(3,3,{},reinterpret_cast<SECTREE_MAP*>(16),std::span(&binding,1));
        sector=world.Sector(map,0);
        Check(bool(sector),"packet fixture failed ECS publication");
    }
    void Link() {
        auto& members=SECTREE_MANAGER::instance().MapRuntime().Access(sector).members->values;
        for(auto e:updateMembers) {
            g_registry.get<ecs::SectorPlacement>(e).owner=sector;
            members.emplace(e,false);
        }
    }
    ~UpdateWorld() {
        auto& world=SECTREE_MANAGER::instance().MapRuntime();
        world.BeginDrain(map);
        world.Retire(map);
    }
};
entt::entity Character(uint32_t vid, bool pc, DESC* desc = nullptr) {
    const auto e = g_registry.create();
    g_registry.emplace<ecs::TagCharacter>(e);
    g_registry.emplace<ecs::SpatialEntity>(e);
    g_registry.emplace<ecs::SpatialKindTag>(e, ecs::SpatialKind::Character);
    g_registry.emplace<ecs::VIDComponent>(e, vid);
    g_registry.emplace<ecs::CharacterType>(e, uint8_t(pc ? CHAR_TYPE_PC : CHAR_TYPE_NPC));
    if (pc) g_registry.emplace<ecs::TagPC>(e); else g_registry.emplace<ecs::TagNPC>(e);
    g_registry.emplace<ecs::PlayerName>(e, pc ? "rider" : "rider's Mount");
    g_registry.emplace<ecs::RaceState>(e, pc ? 0u : 20110u, 0u);
    g_registry.emplace<ecs::Position>(e, 6200, 100, 0);
    g_registry.emplace<ecs::MapIndex>(e, 3);
    g_registry.emplace<ecs::RotationComponent>(e, 90.f);
    g_registry.emplace<ecs::MovementState>(e);
    g_registry.emplace<ecs::StatusFlags>(e).isMount = !pc;
    g_registry.emplace<ecs::MountState>(e);
    if (desc) {
        g_registry.emplace<ecs::NetworkSession>(e, desc);
        desc->SetEntity(e);
    }
    return e;
}
entt::entity WorldObject(ecs::SpatialKind kind, uint32_t vid) {
    const auto e = g_registry.create();
    g_registry.emplace<ecs::SpatialKindTag>(e, kind);
    g_registry.emplace<ecs::VIDComponent>(e, vid);
    g_registry.emplace<ecs::Position>(e, 12500, 678, 22);
    return e;
}
void NativeBuildingPackets() {
    DESC desc;
    const auto viewer = Character(2000, true, &desc);
    const auto building = WorldObject(ecs::SpatialKind::Building, 2001);
    ecs::BuildingState state {};
    state.vnum = 14061; state.landId = 33; state.guildId = 44;
    state.rotationX = 10; state.rotationY = 20; state.rotationZ = 90;
    g_registry.emplace<ecs::BuildingState>(building, state);
    ecs::EntityNetworkDispatch::SendInsert(g_registry, building, viewer);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, building, viewer);
    Check(wire.at(&desc).size() == 2, "building emitted extra character/mount frames");
    const auto add = Packet<TPacketGCCharacterAdd>(desc, 0, HEADER_GC_CHARACTER_ADD);
    const auto del = Packet<TPacketGCCharacterDelete>(desc, 1, HEADER_GC_CHARACTER_DEL);
    Check(add.dwVID == 2001 && del.id == 2001 && add.bType == CHAR_TYPE_BUILDING && add.wRaceNum == 14061,
        "building ADD/DEL identity or type mismatch");
    Check(add.x == 12500 && add.y == 678 && add.z == 22 && add.angle == 90 &&
        add.dwAffectFlag[0] == 10 && add.dwAffectFlag[1] == 20,
        "building lost position or its three protocol rotation fields");
#ifdef ENABLE_MULTI_NAMES
    Check(add.transname, "building lost translated-name marker");
#endif
    wire.clear();
    g_registry.remove<ecs::BuildingState>(building);
    ecs::EntityNetworkDispatch::SendInsert(g_registry, building, viewer);
    Check(wire.empty(), "building without state emitted ADD");
    g_registry.emplace<ecs::BuildingState>(building, state);
    g_registry.remove<ecs::VIDComponent>(building);
    ecs::EntityNetworkDispatch::SendInsert(g_registry, building, viewer);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, building, viewer);
    Check(wire.empty(), "building without identity emitted packets");
    g_registry.destroy(building);
    const auto replacement = WorldObject(ecs::SpatialKind::Building, 2002);
    g_registry.emplace<ecs::BuildingState>(replacement, state);
    Check(replacement != building, "building generation did not advance");
    ecs::EntityNetworkDispatch::SendInsert(g_registry, building, viewer);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, building, viewer);
    Check(wire.empty(), "retired building emitted replacement generation packets");
    ecs::EntityNetworkDispatch::SendInsert(g_registry, replacement, viewer);
    Check(Packet<TPacketGCCharacterAdd>(desc, 0, HEADER_GC_CHARACTER_ADD).dwVID == 2002,
        "replacement building reused retired wire identity");
    wire.clear(); g_registry.get<ecs::NetworkSession>(viewer).desc = nullptr;
    ecs::EntityNetworkDispatch::SendInsert(g_registry, replacement, viewer);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, replacement, viewer);
    Check(wire.empty(), "building sent to missing viewer session");
    g_registry.clear();
}

// Typed ground loot (F4 C7c): its own add bytes, then the legacy VID packets
// for the claim label and the delete.
void TypedLootPackets() {
    DESC desc;
    const auto viewer = Character(2100, true, &desc);
    const auto loot = WorldObject(ecs::SpatialKind::TypedLoot, 2101);
    const std::vector<std::byte> insert {std::byte {226}, std::byte {7}, std::byte {0}, std::byte {0}, std::byte {0},
        std::byte {1}, std::byte {42}};
    g_registry.emplace<ecs::TypedLootView>(loot, 2101u, insert, std::string("rider"));
    ecs::EntityNetworkDispatch::SendInsert(g_registry, loot, viewer);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, loot, viewer);
    const auto& frames = wire.at(&desc);
    Check(frames.size() == 3, "typed loot: add, claim label and delete");
    Check(frames[0].size() == insert.size() && std::memcmp(frames[0].data(), insert.data(), insert.size()) == 0,
        "typed loot add bytes changed on the way");
    const auto owner = Packet<TPacketGCItemOwnership>(desc, 1, HEADER_GC_ITEM_OWNERSHIP);
    Check(owner.dwVID == 2101 && std::string(owner.szName) == "rider", "typed loot claim label");
    Check(Packet<TPacketGCItemGroundDel>(desc, 2, HEADER_GC_ITEM_GROUND_DEL).dwVID == 2101, "typed loot delete by VID");
    wire.clear();
    g_registry.get<ecs::TypedLootView>(loot).claimName.clear();
    ecs::EntityNetworkDispatch::SendInsert(g_registry, loot, viewer);
    Check(wire.at(&desc).size() == 1, "unclaimed typed loot sent a claim label");
    wire.clear();
    g_registry.remove<ecs::TypedLootView>(loot);
    ecs::EntityNetworkDispatch::SendInsert(g_registry, loot, viewer);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, loot, viewer);
    Check(wire.empty(), "typed loot without a view sent packets");
    g_registry.clear();
}
void MountWireRoundTrip() {
    DESC ownerDesc, observerDesc;
    const auto owner = Character(500, true, &ownerDesc);
    const auto observer = Character(501, true, &observerDesc);
    entt::entity oldFollower = entt::null;
    for (uint32_t cycle = 0; cycle != 2; ++cycle) {
        const auto follower = Character(600 + cycle, false);
        Check(oldFollower == entt::null || follower != oldFollower, "mount generation did not advance");
        auto& movement = g_registry.get<ecs::MovementState>(follower);
        movement.moveStartTime = now;
        movement.moveDuration = 900;
        g_registry.emplace<ecs::MovementDestination>(follower, 6800, 100);
        wire.clear();
        for (const auto viewer : {owner, observer}) {
            ecs::EntityNetworkDispatch::SendInsert(g_registry, follower, viewer);
            ecs::EntityNetworkDispatch::SendRemove(g_registry, follower, viewer);
        }
        for (const auto* desc : {&ownerDesc, &observerDesc}) {
            Check(wire.at(desc).size() == 5, "mount wire sequence has missing/extra frames");
            const auto add = Packet<TPacketGCCharacterAdd>(*desc, 0, HEADER_GC_CHARACTER_ADD);
            const auto info = Packet<TPacketGCCharacterAdditionalInfo>(*desc, 1, HEADER_GC_CHAR_ADDITIONAL_INFO);
            const auto move = Packet<TPacketGCMove>(*desc, 2, HEADER_GC_MOVE);
            const auto walk = Packet<TPacketGCWalkMode>(*desc, 3, HEADER_GC_WALK_MODE);
            const auto del = Packet<TPacketGCCharacterDelete>(*desc, 4, HEADER_GC_CHARACTER_DEL);
            Check(add.dwVID == 600 + cycle && info.dwVID == add.dwVID && move.dwVID == add.dwVID &&
                walk.vid == add.dwVID && del.id == add.dwVID, "mount ADD/info/MOVE/DEL VID mismatch");
            Check(add.bType == CHAR_TYPE_NPC && add.wRaceNum == 20110 && add.x == 6200 && add.y == 100,
                "mount insert lost type/race/current position");
            Check(std::string(info.name) == "rider's Mount" && info.dwMountVnum == 0,
                "follower additional info accidentally encoded rider state");
            Check(move.bFunc == FUNC_MOVE && move.lX == 6800 && move.lY == 100 && move.dwDuration == 900 &&
                move.dwTime == now && move.bRot == 18 && walk.mode == WALKMODE_RUN,
                "mount follow-up movement bytes differ from ECS state");
        }
        g_registry.destroy(follower);
        wire.clear();
        ecs::EntityNetworkDispatch::SendRemove(g_registry, follower, owner);
        Check(wire.empty(), "retired follower sent replacement-generation removal");
        oldFollower = follower;
    }
    // The ridden creature is a PC mount field, not the retired follower VID.
    g_registry.get<ecs::MountState>(owner).mountVnum = 20110;
    wire.clear();
    ecs::EntityNetworkDispatch::SendInsert(g_registry, owner, observer);
    const auto add = Packet<TPacketGCCharacterAdd>(observerDesc, 0, HEADER_GC_CHARACTER_ADD);
    const auto info = Packet<TPacketGCCharacterAdditionalInfo>(observerDesc, 1, HEADER_GC_CHAR_ADDITIONAL_INFO);
    Check(add.dwVID == 500 && info.dwVID == 500 && info.dwMountVnum == 20110 && add.bType == CHAR_TYPE_PC,
        "ridden PC reused follower VID or lost mount appearance");
    Check(wire.at(&observerDesc).size() == 2, "stationary rider emitted movement");
    for (const uint32_t mountVnum : {20110u, 0u, 20110u}) {
        g_registry.get<ecs::MountState>(owner).mountVnum = mountVnum;
        TPacketGCCharacterUpdate update {};
        Check(NetworkSyncSystem::BuildCharacterUpdatePacket(g_registry, owner, update), "rider update builder rejected PC");
        wire.clear();
        Check(ecs::NetworkService::Send(observer, &update, sizeof(update)), "rider update transport rejected session");
        const auto bytes = Packet<TPacketGCCharacterUpdate>(observerDesc, 0, HEADER_GC_CHARACTER_UPDATE);
        Check(bytes.dwVID == 500 && bytes.dwMountVnum == mountVnum,
            "mount/dismount update lost rider VID or mount state");
    }
    const auto growth = Character(650, false);
    g_registry.emplace<ecs::TypedPetLevel>(growth, uint16_t{47});
    wire.clear();
    ecs::EntityNetworkDispatch::SendInsert(g_registry, growth, observer);
    const auto growthInfo = Packet<TPacketGCCharacterAdditionalInfo>(observerDesc, 1, HEADER_GC_CHAR_ADDITIONAL_INFO);
    Check(growthInfo.dwVID == 650 && growthInfo.dwLevel == 47,
        "typed growth follower insert lost its persistent level");
    g_registry.get<ecs::TypedPetLevel>(growth).value = 48;
    TPacketGCCharacterAdditionalInfo growthUpdate {};
    Check(NetworkSyncSystem::BuildCharAdditionalInfo(g_registry, growth, growthUpdate) &&
        growthUpdate.dwLevel == 48, "typed growth reinsert lost its persistent level");
    g_registry.clear(); wire.clear();
}
void ExpiredAndMissingSession() {
    DESC desc;
    const auto owner = Character(700, true, &desc), follower = Character(701, false);
    auto& movement = g_registry.get<ecs::MovementState>(follower);
    movement.moveStartTime = now - 100;
    movement.moveDuration = 50;
    g_registry.emplace<ecs::MovementDestination>(follower, 6500, 300);
    ecs::EntityNetworkDispatch::SendInsert(g_registry, follower, owner);
    Check(wire.at(&desc).size() == 2, "expired move emitted unsigned huge duration");
    const auto add = Packet<TPacketGCCharacterAdd>(desc, 0, HEADER_GC_CHARACTER_ADD);
    Check(add.x == 6500 && add.y == 300, "expired move did not snap insert to destination");
    wire.clear();
    g_registry.get<ecs::NetworkSession>(owner).desc = nullptr;
    const TPacketGCCharacterDelete probe {HEADER_GC_CHARACTER_DEL, 701};
    Check(!ecs::NetworkService::Send(owner, &probe, sizeof(probe)), "null session reported successful send");
    ecs::EntityNetworkDispatch::SendInsert(g_registry, follower, owner);
    ecs::EntityNetworkDispatch::SendRemove(g_registry, follower, owner);
    Check(wire.empty(), "null session wrote packets");
    g_registry.clear();
}
void UpdateAfterVisibilityRemoval() {
    DESC ownerDesc, observerDesc;
    SECTREE tree;
    UpdateWorld world(tree);
    const auto owner = Character(800, true, &ownerDesc);
    const auto observer = Character(801, true, &observerDesc);
    const auto follower = Character(802, false);
    updateMembers = {owner, observer, follower};
    for (const auto entity : updateMembers) {
        g_registry.emplace<ecs::SectorPlacement>(entity, 3, 6200u, 100u);
        g_registry.emplace<ecs::ViewActiveTag>(entity);
    }
    world.Link();
    // Actual insert packets precede actual UpdatePacket, not a replacement
    // implementation of either production builder or transport selection.
    for (const auto viewer : {owner, observer})
        ecs::EntityNetworkDispatch::SendInsert(g_registry, follower, viewer);
    wire.clear();
    NetworkSyncSystem::UpdatePacket(follower);
    size_t activeAdditional = 0;
    for (const auto* desc : {&ownerDesc, &observerDesc}) {
        const auto update = Packet<TPacketGCCharacterUpdate>(*desc, 0, HEADER_GC_CHARACTER_UPDATE);
        Check(update.dwVID == 802, "active update lost follower identity");
        for (const auto& bytes : wire.at(desc))
            activeAdditional += bytes.front() == HEADER_GC_CHAR_ADDITIONAL_INFO;
    }
    // Fixture boundary: this is the precise state left by real ViewCleanup
    // (separately exercised by SpatialLifecycleTests) before DestroyStatePre
    // calls ClearAffect: REMOVE sent, SpatialEntity/ViewActiveTag gone, but
    // the entity, VID index and SectorPlacement still exist until StatePost.
    for (const auto viewer : {owner, observer})
        ecs::EntityNetworkDispatch::SendRemove(g_registry, follower, viewer);
    g_registry.remove<ecs::SpatialEntity, ecs::ViewActiveTag>(follower);
    Check(g_registry.valid(follower) && g_registry.all_of<ecs::VIDComponent, ecs::SectorPlacement>(follower),
        "post-removal fixture prematurely retired identity or sector placement");
    wire.clear();
    NetworkSyncSystem::UpdatePacket(follower);
    size_t afterRemoval = 0;
    for (const auto& [desc, frames] : wire) {
        afterRemoval += frames.size();
        for (const auto& bytes : frames)
            std::cerr << "post-REMOVE wire header=" << unsigned(bytes.front()) << " bytes=" << bytes.size() << '\n';
    }
    std::cerr << "active standalone AdditionalInfo=" << activeAdditional
        << ", packets after visibility removal=" << afterRemoval << '\n';
    updateMembers.clear(); updateSector = nullptr; g_registry.clear(); wire.clear();
    Check(afterRemoval == 0, "UpdatePacket emitted packets after visibility removal (ghost mount resurrection)");
    Check(activeAdditional == 0, "active UPDATE emitted append-only AdditionalInfo without ADD");
}
// DestroyCharacter runs ViewCleanup before state teardown, and the teardown
// still broadcasts (ClearSync's ownership packet for every character). Clients
// have dropped the VID by then. The 2026-10-30 shutdown sent each of those
// broadcasts over the range scan and logged a BROADCAST_DRIFT line for each of
// ~72k NPCs. A live source must keep both its range recipients and the check.
size_t DriftLines(spdlog::sinks::ringbuffer_sink_mt& sink) {
    size_t lines = 0;
    for (const auto& line : sink.last_formatted())
        lines += line.find("[BROADCAST_DRIFT]") != std::string::npos;
    return lines;
}
void RetiredSourceBroadcasts() {
    DESC viewerDesc, sourceDesc;
    SECTREE tree;
    UpdateWorld world(tree);
    const auto viewer = Character(1100, true, &viewerDesc);
    const auto source = Character(1101, true, &sourceDesc);
    const auto npc = Character(1102, false);
    updateMembers = {viewer, source, npc};
    for (const auto entity : updateMembers) {
        g_registry.emplace<ecs::SectorPlacement>(entity, 3, 6200u, 100u);
        g_registry.emplace<ecs::ViewActiveTag>(entity);
    }
    world.Link();
    auto sink = std::make_shared<spdlog::sinks::ringbuffer_sink_mt>(16);
    logging::GetLogger()->sinks().push_back(sink);
    struct SinkGuard {
        std::shared_ptr<spdlog::sinks::ringbuffer_sink_mt> sink;
        ~SinkGuard() { std::erase(logging::GetLogger()->sinks(), sink); }
    } guard {sink};

    // Live source without a native ViewerMap mirror: range recipients get the
    // packet, the source included, and the mismatch is still reported.
    wire.clear();
    NetworkSyncSystem::BroadcastEffect(g_registry, source, 7);
    Check(wire.size() == 2 && wire.at(&viewerDesc).size() == 1 && wire.at(&sourceDesc).size() == 1,
        "live broadcast missed a range recipient");
#ifndef NDEBUG
    Check(DriftLines(*sink) == 1, "live view drift was not reported");
#endif

    // The precise state ViewCleanup leaves behind (see UpdateAfterVisibilityRemoval).
    g_registry.remove<ecs::SpatialEntity, ecs::ViewActiveTag>(source);
    g_registry.remove<ecs::SpatialEntity, ecs::ViewActiveTag>(npc);
    const size_t liveDrift = DriftLines(*sink);
    wire.clear();
    NetworkSyncSystem::BroadcastEffect(g_registry, source, 7);
    Check(wire.size() == 1 && wire.at(&sourceDesc).size() == 1,
        "retired source reached a viewer, or lost its own non-excluded copy");
    wire.clear();
    ecs::NetworkService::BroadcastToView(g_registry, source, &now, sizeof(now), true);
    ecs::NetworkService::BroadcastToView(g_registry, npc, &now, sizeof(now), false);
    Check(wire.empty(), "retired source broadcast reached the wire");
    Check(DriftLines(*sink) == liveDrift, "retired source was reported as view drift");
    // entity.cpp's PacketView is the other view broadcast; same rule.
    ecs::ViewSystem::PacketView(source, &now, sizeof(now), source);
    ecs::ViewSystem::PacketView(npc, &now, sizeof(now));
    Check(wire.empty(), "retired PacketView reached the wire");
    ecs::ViewSystem::PacketView(source, &now, sizeof(now));
    Check(wire.size() == 1 && wire.at(&sourceDesc).size() == 1, "retired PacketView reached a viewer or skipped itself");
    g_registry.emplace<ecs::SpatialEntity>(source);
    wire.clear();
    ecs::ViewSystem::PacketView(source, &now, sizeof(now));
    Check(wire.size() == 2 && wire.at(&viewerDesc).size() == 1, "restored source lost its range viewers");
    Check(g_registry.valid(viewer) && g_registry.all_of<ecs::SpatialEntity>(viewer), "fixture retired the viewer");
    updateMembers.clear(); updateSector = nullptr; g_registry.clear(); wire.clear();
}
void NativeMoveBroadcastRouting() {
    DESC ownerDesc, observerDesc, sourceDesc;
    SECTREE tree;
    UpdateWorld world(tree);
    const auto owner = Character(900, true, &ownerDesc);
    const auto observer = Character(901, true, &observerDesc);
    const auto follower = Character(902, false);
    updateMembers = {owner, observer, follower};
    for (const auto entity : updateMembers) {
        g_registry.emplace<ecs::SectorPlacement>(entity, 3, 6200u, 100u);
        g_registry.emplace<ecs::ViewActiveTag>(entity);
        g_registry.emplace<ecs::SpatialRevision>(entity, 1u);
    }
    world.Link();
    // Exercise entity.cpp's real PacketView and visibility recipient selection.
    // This is a transport/routing fixture; MovementSystem's actual MOVE encoder
    // is exercised separately by SpatialLifecycleTests.
    TPacketGCMove move {};
    move.bHeader = HEADER_GC_MOVE;
    move.bFunc = FUNC_MOVE;
    move.bRot = 18;
    move.dwVID = 902;
    move.lX = 6800;
    move.lY = 100;
    move.dwTime = now;
    move.dwDuration = 900;
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move), follower);
    Check(wire.size() == 2, "native NPC MOVE missed owner or observer");
    for (const auto* desc : {&ownerDesc, &observerDesc}) {
        Check(wire.at(desc).size() == 1, "native NPC MOVE sent duplicate packets");
        const auto received = Packet<TPacketGCMove>(*desc, 0, HEADER_GC_MOVE);
        Check(std::memcmp(&received, &move, sizeof(move)) == 0, "PacketView altered MOVE payload bytes");
    }
    // A source session makes the exclusion assertion meaningful: no packet
    // may reach it even though the source is present in GetViewersOf.
    g_registry.emplace<ecs::NetworkSession>(follower, &sourceDesc);
    wire.clear();
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move), follower);
    Check(wire.size() == 2 && wire.count(&sourceDesc) == 0, "MOVE source exclusion was ignored");
    wire.clear();
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move));
    Check(wire.size() == 3 && wire.at(&sourceDesc).size() == 1, "non-excluded source session did not receive MOVE");
    g_registry.remove<ecs::NetworkSession>(follower);

    g_registry.get<ecs::NetworkSession>(observer).desc = nullptr;
    wire.clear();
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move), follower);
    Check(wire.size() == 1 && wire.at(&ownerDesc).size() == 1, "null observer session blocked owner or emitted MOVE");
    g_registry.get<ecs::NetworkSession>(observer).desc = &observerDesc;

    // A transport callback can remove/reposition a source. Remaining recipients
    // from the old snapshot must not receive its now-stale MOVE packet.
    wire.clear();
    const DESC* firstRecipient = nullptr;
    onWire = [follower, &ownerDesc, &observerDesc, &firstRecipient](const DESC* recipient) {
        Check(recipient == &ownerDesc || recipient == &observerDesc, "revision test reached an unrelated viewer");
        firstRecipient = recipient;
        ++g_registry.get<ecs::SpatialRevision>(follower).value;
    };
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move), follower);
    onWire = {};
    Check(wire.size() == 1 && firstRecipient && wire.at(firstRecipient).size() == 1, "spatial revision change leaked stale MOVE to later viewer");

    wire.clear();
    g_registry.remove<ecs::SectorPlacement>(follower);
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move), follower);
    Check(wire.empty(), "detached source broadcast MOVE");
    g_registry.destroy(follower);
    ecs::ViewSystem::PacketView(follower, &move, sizeof(move), follower);
    Check(wire.empty(), "retired source broadcast MOVE");
    updateMembers.clear(); updateSector = nullptr; g_registry.clear(); wire.clear();
}
void CommittedStatePublication() {
    DESC ownerDesc, observerDesc, distantDesc;
    SECTREE tree;
    UpdateWorld world(tree);
    const auto owner = Character(1000, true, &ownerDesc);
    const auto observer = Character(1001, true, &observerDesc);
    const auto distant = Character(1002, true, &distantDesc);
    g_registry.get<ecs::Position>(distant).x += VIEW_RANGE + VIEW_BONUS_RANGE + 1;
    updateMembers = {owner, observer, distant};
    for (const auto e : updateMembers) {
        g_registry.emplace<ecs::SectorPlacement>(e, 3, 6200u, 100u);
        g_registry.emplace<ecs::SpatialRevision>(e, 1u);
    }
    world.Link();
    auto& parts = g_registry.emplace<ecs::AppearancePartsComponent>(owner);
    for (size_t i = 0; i < PART_MAX_NUM; ++i) parts.parts[i] = uint16_t(100 + i);
    auto& affects = g_registry.emplace<ecs::AffectList>(owner);
    affects.flags.bits[0] = 1; affects.flags.bits[1] = 0x80000000u;
#ifdef __SKILL_COLOR_SYSTEM__
    auto& colors = g_registry.emplace<ecs::SkillColor>(owner);
    colors.data[0][0] = 0x12345678;
    colors.data[ESkillColorLength::MAX_SKILL_COUNT + ESkillColorLength::MAX_BUFF_COUNT - 1]
        [ESkillColorLength::MAX_EFFECT_COUNT - 1] = 0xabcdef01;
#endif
    auto& movement = g_registry.get<ecs::MovementState>(owner);
    movement.moveStartTime = now - 100; movement.moveDuration = 900;
    g_registry.emplace<ecs::MovementDestination>(owner, 6800, 100);
    const auto position = g_registry.get<ecs::Position>(owner);
    const auto revision = g_registry.get<ecs::SpatialRevision>(owner).value;
    g_registry.emplace<ecs::DirtyTag>(owner);
    Check(wire.empty(), "generic mutation marker emitted network packets");

    TPacketGCCharacterAdditionalInfo join{};
    Check(NetworkSyncSystem::BuildCharAdditionalInfo(g_registry, owner, join) &&
        join.awPart[CHR_EQUIPPART_ARMOR] == 0 && join.awPart[CHR_EQUIPPART_WEAPON] == 0 &&
        join.awPart[CHR_EQUIPPART_HEAD] == 0 && join.awPart[CHR_EQUIPPART_HAIR] == 100 + PART_HAIR,
        "joining observers receive character traits without retired item identities");
    NetworkSyncSystem::UpdatePacket(owner);
    Check(wire.size() == 2 && !wire.count(&distantDesc), "appearance update recipients differ from visible owner/observer");
    for (const auto* desc : {&ownerDesc, &observerDesc}) {
        Check(wire.at(desc).size() == 1, "appearance change replayed MOVE, ADD or full points");
        const auto packet = Packet<TPacketGCCharacterUpdate>(*desc, 0, HEADER_GC_CHARACTER_UPDATE);
        Check(packet.dwVID == 1000 && packet.awPart[CHR_EQUIPPART_ARMOR] == 0 &&
            packet.awPart[CHR_EQUIPPART_WEAPON] == 0 &&
            packet.awPart[CHR_EQUIPPART_HEAD] == 0 &&
            packet.awPart[CHR_EQUIPPART_HAIR] == 100 + PART_HAIR, "retired item IDs leaked or character traits were lost on UPDATE");
#ifdef ENABLE_RUNE_SYSTEM
        Check(packet.awPart[CHR_EQUIPPART_RUNE] == 0, "retired rune part leaked");
#endif
#ifdef ENABLE_ACCE_SYSTEM
        Check(packet.awPart[CHR_EQUIPPART_ACCE] == 0, "retired stole part leaked");
#endif
#ifdef ENABLE_COSTUME_EFFECT
        Check(packet.awPart[CHR_EQUIPPART_EFFECT_BODY] == 0 &&
            packet.awPart[CHR_EQUIPPART_EFFECT_WEAPON] == 0, "retired effect parts leaked");
#endif
        Check(packet.dwAffectFlag[0] == 1 && packet.dwAffectFlag[1] == 0x80000000u &&
            packet.bMovingSpeed == 150 && packet.bAttackSpeed == 150, "affect/speed UPDATE fields lost");
#ifdef __SKILL_COLOR_SYSTEM__
        Check(std::memcmp(packet.dwSkillColor, colors.data, sizeof(colors.data)) == 0, "skill colors lost on UPDATE");
#endif
    }
    Check(movement.moveStartTime == now - 100 && movement.moveDuration == 900 &&
        g_registry.get<ecs::MovementDestination>(owner).x == 6800 &&
        g_registry.get<ecs::Position>(owner).x == position.x &&
        g_registry.get<ecs::SpatialRevision>(owner).value == revision &&
        g_registry.all_of<ecs::DirtyTag>(owner), "appearance publication altered movement or consumed the mutation marker");

    // Every slot, including the final one, must survive a full owner snapshot.
    // Use large signed values so a sparse/32-bit packet cannot pass this test.
    auto& points = g_registry.emplace<PacketPoints>(owner).values;
    for (size_t i = 0; i < points.size(); ++i)
        points[i] = (i % 2 ? -1 : 1) * ((int64_t{1} << 40) + int64_t(i));
    wire.clear();
    NetworkSyncSystem::PointsPacket(owner);
    Check(wire.size() == 1 && wire.at(&ownerDesc).size() == 1, "private points leaked to observers or duplicated");
    const auto snapshot = Packet<TPacketGCPoints>(ownerDesc, 0, HEADER_GC_CHARACTER_POINTS);
    for (size_t i = 0; i < points.size(); ++i)
        Check(snapshot.points[i] == points[i], "full snapshot zeroed or truncated a point");
    Check(g_registry.all_of<ecs::DirtyTag>(owner), "points publication consumed generic mutation state");

    wire.clear();
    const DESC* firstRecipient = nullptr;
    onWire = [owner, &ownerDesc, &observerDesc, &firstRecipient](const DESC* recipient) {
        Check(recipient == &ownerDesc || recipient == &observerDesc, "appearance revision test reached an unrelated viewer");
        firstRecipient = recipient;
        ++g_registry.get<ecs::SpatialRevision>(owner).value;
    };
    NetworkSyncSystem::UpdatePacket(owner);
    onWire = {};
    Check(wire.size() == 1 && firstRecipient && wire.at(firstRecipient).size() == 1,
        "appearance update reached a later viewer after source revision changed");
    wire.clear();
    g_registry.get<ecs::NetworkSession>(owner).desc = nullptr;
    NetworkSyncSystem::PointsPacket(owner);
    Check(wire.empty(), "owner snapshot sent without a session");
    g_registry.destroy(owner);
    NetworkSyncSystem::PointsPacket(owner);
    NetworkSyncSystem::UpdatePacket(owner);
    Check(wire.empty(), "retired owner emitted state packets");
    updateMembers.clear(); updateSector = nullptr; g_registry.clear(); wire.clear();
}
}

ecs::map::SectorHandle ecs::SpatialService::Owner(const entt::registry& reg,entt::entity e) { return ecs::map::queries::Owner(SECTREE_MANAGER::instance().MapRuntime(),reg,e); }
uint32_t get_dword_time() { return now; }
std::shared_ptr<spdlog::logger> logging::GetLogger() {
    static auto logger = std::make_shared<spdlog::logger>("entity-wire-test"); return logger;
}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger() { return logging::GetLogger(); }
DESC::DESC() { m_socketHandle = 1; m_accountTable = {}; }
DESC::~DESC() = default;
void DESC::Packet(const void* data, int size) {
    Check(data && size > 0, "invalid transport payload");
    const auto* bytes = static_cast<const uint8_t*>(data);
    auto pending = bufferedWire.find(this);
    if (pending == bufferedWire.end()) {
        wire[this].emplace_back(bytes, bytes + size);
    } else {
        pending->second.insert(pending->second.end(), bytes, bytes + size);
        wire[this].push_back(std::move(pending->second));
        bufferedWire.erase(pending);
    }
    if (onWire) onWire(this);
}
void DESC::BufferedPacket(const void* data, int size) {
    Check(data && size > 0, "invalid buffered transport payload");
    const auto* bytes = static_cast<const uint8_t*>(data);
    auto& pending = bufferedWire[this];
    pending.insert(pending.end(), bytes, bytes + size);
}
void DESC::Destroy() { Unexpected(); }
void DESC::SetPhase(int) { Unexpected(); }
void DESC::OnInput() { Unexpected(); }
void DESC::OnPeerGone() { Unexpected(); }
void DESC::OnBytesWritten(std::size_t) { Unexpected(); }
CInputProcessor::CInputProcessor() = default;
bool CInputProcessor::Process(DESC*, const void*, int, int&) { Unexpected(); }
void CInputProcessor::Handshake(DESC*, const char*) { Unexpected(); }
CInputHandshake::CInputHandshake() = default;
CInputHandshake::~CInputHandshake() = default;
int CInputHandshake::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputLogin::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputMain::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputDead::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
int CInputDB::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
bool CInputDB::Process(DESC*, const void*, int, int&) { Unexpected(); }
CInputP2P::CInputP2P() = default;
int CInputP2P::Analyze(DESC*, uint8_t, const char*) { Unexpected(); }
CPacketInfo::CPacketInfo() : m_pCurrentPacket(nullptr), m_dwStartTime(0) {}
CPacketInfo::~CPacketInfo() = default;
CPacketInfoCG::CPacketInfoCG() = default;
CPacketInfoGG::CPacketInfoGG() = default;
CPacketInfoCG::~CPacketInfoCG() = default;
CPacketInfoGG::~CPacketInfoGG() = default;
void intrusive_ptr_add_ref(EVENT* event) { ++event->ref_count; }
void intrusive_ptr_release(EVENT* event) { if (--event->ref_count == 0) delete event; }
namespace ecs::PlayerRuntime {
int32_t GetMapIndex(entt::entity e) { Live(e); return g_registry.get<ecs::MapIndex>(e).value; }
entt::entity FindByPlayerID(uint32_t pid) {
    for (auto e : g_registry.view<ecs::PlayerID>())
        if (g_registry.get<ecs::PlayerID>(e).pid == pid) return e;
    return entt::null;
}
LPDESC GetDesc(entt::entity e) { Live(e); const auto* s = g_registry.try_get<ecs::NetworkSession>(e); return s ? s->desc : nullptr; }
bool IsPC(entt::entity e) { Live(e); return g_registry.all_of<ecs::TagPC>(e); }
bool IsObserverMode(entt::entity e) { Live(e); return false; }
bool IsNPCType(entt::entity e) { Live(e); return g_registry.get<ecs::CharacterType>(e).value == CHAR_TYPE_NPC; }
uint32_t GetRaceNum(entt::entity e) { Live(e); return g_registry.get<ecs::RaceState>(e).baseRace; }
std::string_view GetName(entt::entity e) { Live(e); return g_registry.get<ecs::PlayerName>(e).value; }
uint8_t GetEmpire(entt::entity e) { Live(e); return 1; }
int GetStamina(entt::entity e) { Live(e); return 100; }
}
namespace ecs::SocialSystem {
entt::entity GetParty(entt::entity e) { Live(e); return entt::null; }
CGuild* GetGuild(entt::entity e) { Live(e); return nullptr; }
void SendGuildName(entt::entity e, CGuild*) { Live(e); }
}
namespace ecs::PointSystem {
int64_t Get(entt::entity e, uint8_t type) {
    Live(e);
    if (const auto* points = g_registry.try_get<PacketPoints>(e)) return points->values.at(type);
    Check(type == POINT_MOV_SPEED || type == POINT_ATT_SPEED, "unexpected packet point"); return 150;
}
double GetPrecise(entt::entity e, uint8_t type) { return static_cast<double>(Get(e,type)); }
void SendPrecisionPoints(entt::entity) {} // No fractional source; production also accepts retired owners.
int GetLevel(entt::entity e) { Live(e); return 30; }
}
uint32_t MountSystem::GetMountVnum(entt::entity e) { Live(e); return g_registry.get<ecs::MountState>(e).mountVnum; }
void MountSystem::UpdateMountInventoryCountOverhead(entt::entity source, entt::entity viewer) { Live(source); Live(viewer); }

// These encoding fixtures have no typed equipment or companion projection.
void SendTypedCostumeAppearance(entt::entity, entt::entity) {}
std::optional<bool> TypedMountFlightPermission(entt::entity) { return std::nullopt; }
namespace NetworkSyncSystem { void SendItemBonusCatalog(entt::entity) {} }

// These viewers have no gathering nodes or equipped tools. Keep the controlled
// service boundary current with the production character packet builder.
namespace WoodcuttingSystem {
void SendSnapshot(entt::entity source, entt::entity viewer) { Live(source); Live(viewer); }
}
namespace HerbalismSystem {
void SendSnapshot(entt::entity source, entt::entity viewer) { Live(source); Live(viewer); }
}




// Unrelated entry points in the complete production translation units remain
// linked, but must never supply behavior to these direct encoding tests.
int VIEW_RANGE = 5000, VIEW_BONUS_RANGE = 500;
void ecs::ViewSystem::ViewCleanup(entt::entity) { Unexpected(); }
SECTREE::SECTREE() = default;
SECTREE::~SECTREE() = default;
// ECS fixtures must fail if packet dispatch returns to the native fallback.
bool SECTREE::Contains(entt::entity) const { Unexpected(); }
bool SectreeMember(entt::entity, const SECTREE*, ecs::map::SectorHandle) { Unexpected(); }
FCollectEntity SECTREE::SnapshotAround(int) const { Unexpected(); }
void SECTREE::VisitAround(void (*)(void*, entt::entity), void*) const { Unexpected(); }
SECTREE_MANAGER::SECTREE_MANAGER() = default;
SECTREE_MANAGER::~SECTREE_MANAGER() = default;
SECTREE* SECTREE_MANAGER::Get(int32_t, int32_t, int32_t) { Unexpected(); }
int MINMAX(int, int, int) { Unexpected(); }
float get_float_time() { Unexpected(); }
namespace ecs::PlayerRuntime {
uint32_t GetPlayerID(entt::entity) { Unexpected(); }
uint32_t GetPacketVID(entt::entity e) { Live(e); return g_registry.get<ecs::VIDComponent>(e).value; }
uint32_t GetAIFlag(entt::entity) { Unexpected(); }
void SetLastSyncTime(entt::entity, const timeval&) { Unexpected(); }
int32_t GetX(entt::entity) { Unexpected(); }
int32_t GetY(entt::entity) { Unexpected(); }

bool IsNPC(entt::entity) { Unexpected(); }
bool IsStone(entt::entity) { Unexpected(); }
bool IsMonster(entt::entity) { Unexpected(); }
}
void CombatSystem::SendDamagePacket(entt::entity, entt::entity, int, uint8_t) { Unexpected(); }
bool CombatSystem::IsDead(entt::entity e) { Live(e); return false; }
bool AffectSystem::IsLoaded(entt::entity e) { Live(e); return true; }
CHARACTER_MANAGER::CHARACTER_MANAGER() = default;
CHARACTER_MANAGER::~CHARACTER_MANAGER() = default;
entt::entity CHARACTER_MANAGER::FindEntity(uint32_t vid) {
    for (const auto e : g_registry.view<ecs::VIDComponent>())
        if (g_registry.get<ecs::VIDComponent>(e).value == vid) return e;
    return entt::null;
}
entt::entity PartySystem::GetLeader(entt::entity) { Unexpected(); }

uint8_t PartySystem::GetRole(entt::entity, uint32_t) { Unexpected(); }
int PartySystem::GetPartyBonusExpPercent(entt::entity) { Unexpected(); }


bool battle_is_attackable(entt::entity, entt::entity) { Unexpected(); }

void MountFlightInsertIsolation() {
    wire.clear();
    DESC sourceDesc, modernDesc, legacyDesc;
    auto source=Character(9901,true,&sourceDesc);
    auto modern=Character(9902,true,&modernDesc);
    auto legacy=Character(9903,true,&legacyDesc);
    g_registry.emplace<ecs::MountFlightSystem::Supported>(modern);
    ecs::EntityNetworkDispatch::SendInsert(g_registry,source,modern);
    const auto& frames=wire.at(&modernDesc);
    const auto found=std::find_if(frames.begin(),frames.end(),[](const auto& p){return p.front()==HEADER_GC_MOUNT_FLIGHT;});
    Check(found!=frames.end()&&found->size()==11,"modern late viewer lost flight snapshot");
    TPacketGCMountFlight packet{};std::memcpy(&packet,found->data(),sizeof(packet));
    Check(packet.vid==9901&&packet.flags==0&&packet.axis==0,"late viewer flight identity/state mismatch");
    ecs::EntityNetworkDispatch::SendInsert(g_registry,source,legacy);
    Check(std::none_of(wire.at(&legacyDesc).begin(),wire.at(&legacyDesc).end(),[](const auto& p){return p.front()==HEADER_GC_MOUNT_FLIGHT;}),"unannounced viewer received flight extension");
    Check(HEADER_GC_TYPED_INVENTORY==225&&HEADER_GC_MOUNT_FLIGHT==221,"flight aliases typed inventory");
    g_registry.clear();wire.clear();
}

int main() {
    try {
        CHARACTER_MANAGER characters; SECTREE_MANAGER maps;
        MountFlightInsertIsolation();
        NativeBuildingPackets();
        TypedLootPackets();
        MountWireRoundTrip(); ExpiredAndMissingSession();
        UpdateAfterVisibilityRemoval();
        RetiredSourceBroadcasts();
        NativeMoveBroadcastRouting();
        CommittedStatePublication();
        std::cout << "Entity wire checks passed: " << checks << '\n'; return 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; return 1; }
}
