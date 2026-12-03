#include "TimerTestHarness.hpp"
#include "../../SRC/Server/GameServer/ecs/services/MapLocationService.hpp"
// Exercise the actual inline production motion callback. Only native leaves
// (terrain, actor access, transport and Sync) are controlled by this fixture.
#include "../../SRC/Server/GameServer/warrior/WarriorMobility.hpp"
#include <functional>
#include <iostream>
#include <stdexcept>

entt::registry g_registry;
int passes_per_sec = 25;

namespace {
timer_test::Harness scheduler;
int checks{}, syncs{}, rotations{}, packets{};
uint32_t now = 1200;
bool syncResult = true, terrainClear = true;
struct Actor { int32_t x=1000,y=1000,map=1; };
std::unique_ptr<DESC> transport;
std::function<void(entt::entity)> onSync, onRotation;
ecs::timers::Handle successor;
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
void Live(entt::entity actor) { Check(g_registry.valid(actor), "motion continued after actor retirement"); }
entt::entity Character() { const auto actor=g_registry.create();g_registry.emplace<Actor>(actor);return actor; }
ecs::timers::Handle Arm(entt::entity actor, uint32_t began = 1000) {
    const auto position=g_registry.get<Actor>(actor);
    auto& state = g_registry.get_or_emplace<WarriorMobility::State>(actor);
    state = {}; state.began = began; state.duration = 1000; state.map = position.map;
    state.sx = state.lastX = position.x; state.sy = state.lastY = position.y;
    state.ex = position.x+200; state.ey = position.y; state.kind = 1; state.rotation = 2; state.moving = true;
    auto data = ecs::timers::MakeData<WarriorMobility::MotionEvent>();
    data->actor = actor; data->serial = began;
    return ecs::timers::Schedule(WarriorMobility::Tick, std::move(data), 1);
}
void Reset() {
    onSync = {}; onRotation = {}; scheduler.Clear(); g_registry.clear();
    now = 1200; syncs = rotations = packets = 0; syncResult = terrainClear = true; successor = {};
}
void OrdinaryMotion() {
    Reset(); const auto actor = Character(); const auto original = Arm(actor);
    Check(scheduler.Invoke(original) == 1, "ordinary motion lost its one-pulse cadence");
    const auto& state = g_registry.get<WarriorMobility::State>(actor);
    Check(syncs == 1 && rotations == 1 && state.lastX > state.sx && state.moving, "ordinary motion failed to commit interpolation");
    now = 2000;
    Check(scheduler.Invoke(original) == 0 && !g_registry.get<WarriorMobility::State>(actor).moving,
        "completed motion did not stop");
    Check(syncs==2&&g_registry.get<Actor>(actor).x==1200,"ordinary motion did not reach its endpoint");
}
void RetireDuringSync(bool success) {
    Reset(); syncResult = success; const auto actor = Character(); const auto original = Arm(actor);
    onSync = [](entt::entity value) { g_registry.destroy(value); };
    Check(scheduler.Invoke(original) == 0, "retired motion repeated after Sync");
    Check(syncs == 1 && rotations == 0 && packets == 0, "retired motion reached rotation or cancel packet");
}
void StopDuringSync(bool success) {
    Reset(); syncResult = success; const auto actor = Character(); const auto original = Arm(actor);
    onSync = [](entt::entity value) { g_registry.get<WarriorMobility::State>(value).moving = false; };
    Check(scheduler.Invoke(original) == 0 && rotations == 0 && packets == 0,
        "stopped motion continued after Sync");
    Check(g_registry.get<WarriorMobility::State>(actor).lastX == 1000, "stopped motion was overwritten");
}
void ReplaceDuringSync(bool success) {
    Reset(); syncResult = success; const auto actor = Character(); const auto original = Arm(actor);
    onSync = [&](entt::entity value) {
        g_registry.remove<WarriorMobility::State>(value);
        successor = Arm(value, 1100);
    };
    Check(scheduler.Invoke(original) == 0 && rotations == 0 && packets == 0,
        "old motion continued into its successor after Sync");
    const auto& replacement = g_registry.get<WarriorMobility::State>(actor);
    Check(successor && ecs::timers::Valid(successor) && replacement.began == 1100 && replacement.moving && replacement.lastX == replacement.sx,
        "old motion erased or moved its successor");
    Check(scheduler.Invoke(original) == 0 && syncs == 1, "stale motion callback entered its successor");
    onSync = {}; syncResult = true;
    Check(scheduler.Invoke(successor) == 1 && syncs == 2, "successor motion could not run");
}
void RetireDuringRotation() {
    Reset(); const auto actor = Character(); const auto original = Arm(actor);
    onRotation = [](entt::entity value) { g_registry.destroy(value); };
    Check(scheduler.Invoke(original) == 0 && syncs == 1 && rotations == 1,
        "motion used its State after outward rotation");
}
void WarpDuringSync(bool success) {
    Reset();syncResult=success;const auto actor=Character();const auto original=Arm(actor);
    onSync=[](entt::entity value){g_registry.get<Actor>(value).map=2;};
    Check(scheduler.Invoke(original)==0&&rotations==0&&packets==0,"warped motion continued in its previous map");
    Check(!g_registry.get<WarriorMobility::State>(actor).moving,"warped original motion remained active");
    Check(scheduler.Invoke(original)==0&&syncs==1,"stale motion synced again after warp");
}
void OrdinarySyncFailure() {
    Reset();syncResult=false;const auto actor=Character();const auto original=Arm(actor);
    Check(scheduler.Invoke(original)==0&&!g_registry.get<WarriorMobility::State>(actor).moving,"ordinary failed Sync did not cancel motion");
    Check(rotations==1&&packets==2,"ordinary failed Sync lost its owner/broadcast cancellation packet");
}
[[noreturn]] void Unexpected(){throw std::runtime_error("unexpected native transport operation");}
}

namespace ecs::timers {
Handle Schedule(Callback callback, std::unique_ptr<Data> data, int64_t delay) { return scheduler.Schedule(callback, std::move(data), delay); }
bool Valid(Handle value) { return scheduler.Valid(value); }
}
uint32_t get_dword_time() { return now; }
ecs::MapWorld::MapWorld() = default;
ecs::MapWorld::~MapWorld() = default;
bool ecs::map_location::IsMovable(int32_t, int32_t, int32_t) { return terrainClear; }
bool ecs::PlayerRuntime::IsPC(entt::entity actor) { return g_registry.valid(actor); }
uint32_t ecs::PlayerRuntime::GetRaceNum(entt::entity actor) { Live(actor); return 0; }
LPDESC ecs::PlayerRuntime::GetDesc(entt::entity actor) { Live(actor); return transport.get(); }
bool ecs::PlayerRuntime::IsObserverMode(entt::entity actor) { Live(actor); return false; }
int32_t ecs::PlayerRuntime::GetMapIndex(entt::entity actor) { Live(actor); return g_registry.get<Actor>(actor).map; }
int32_t ecs::PlayerRuntime::GetX(entt::entity actor) { Live(actor); return g_registry.get<Actor>(actor).x; }
int32_t ecs::PlayerRuntime::GetY(entt::entity actor) { Live(actor); return g_registry.get<Actor>(actor).y; }
uint32_t ecs::PlayerRuntime::GetPacketVID(entt::entity actor) { Live(actor); return 10; }
bool CombatSystem::IsDead(entt::entity actor) { Live(actor); return false; }
bool ecs::MovementSystem::CanMove(entt::entity actor) { Live(actor); return true; }
bool MountSystem::IsRiding(entt::entity actor) { Live(actor); return false; }
bool AffectSystem::IsPolymorphed(entt::entity actor) { Live(actor); return false; }
bool WarriorExpansion::IsCasting(entt::entity actor) { Live(actor); return false; }
bool ecs::MovementSystem::Sync(entt::entity actor, int32_t x, int32_t y) {
    Live(actor); ++syncs;
    auto& position=g_registry.get<Actor>(actor);position.x=x;position.y=y;
    if (onSync) onSync(actor); return syncResult;
}
#ifdef ENABLE_ANCIENT_PYRAMID
void ecs::MovementSystem::SetRotation(entt::entity actor, float, bool) {
#else
void ecs::MovementSystem::SetRotation(entt::entity actor, float) {
#endif
    Live(actor); ++rotations; if (onRotation) onRotation(actor);
}
void ecs::ViewSystem::PacketView(entt::entity actor, const void*, int, entt::entity) { Live(actor); ++packets; }
void DESC::Packet(const void*, int) { ++packets; }
DESC::DESC(){m_accountTable={};}
DESC::~DESC()=default;
void DESC::Destroy(){Unexpected();}
void DESC::SetPhase(int){Unexpected();}
void DESC::OnInput(){Unexpected();}
void DESC::OnPeerGone(){Unexpected();}
void DESC::OnBytesWritten(std::size_t){Unexpected();}
CInputProcessor::CInputProcessor()=default;
bool CInputProcessor::Process(DESC*,const void*,int,int&){Unexpected();}
void CInputProcessor::Handshake(DESC*,const char*){Unexpected();}
CInputHandshake::CInputHandshake()=default;
CInputHandshake::~CInputHandshake()=default;
int CInputHandshake::Analyze(DESC*,uint8_t,const char*){Unexpected();}
int CInputLogin::Analyze(DESC*,uint8_t,const char*){Unexpected();}
int CInputMain::Analyze(DESC*,uint8_t,const char*){Unexpected();}
int CInputDead::Analyze(DESC*,uint8_t,const char*){Unexpected();}
CPacketInfo::CPacketInfo():m_pCurrentPacket(nullptr),m_dwStartTime(0){}
CPacketInfo::~CPacketInfo()=default;
CPacketInfoCG::CPacketInfoCG()=default;
CPacketInfoCG::~CPacketInfoCG()=default;
std::shared_ptr<spdlog::logger> logging::GetLogger(){static auto value=std::make_shared<spdlog::logger>("warrior-motion-test");return value;}
std::shared_ptr<spdlog::logger> logging::GetErrorLogger(){return logging::GetLogger();}

int main() {
    try {
        ecs::MapWorld world; transport=std::make_unique<DESC>();
        OrdinaryMotion();OrdinarySyncFailure();
        for (bool success : {false, true}) { RetireDuringSync(success); StopDuringSync(success); ReplaceDuringSync(success); WarpDuringSync(success); }
        RetireDuringRotation(); Reset();transport.reset();
        std::cout << "Warrior mobility checks passed: " << checks << '\n'; return 0;
    } catch (const std::exception& exception) {
        std::cerr << exception.what() << '\n'; Reset(); return 1;
    }
}
