#include "../../core/stdafx.h"
#include "WarpTriggerService.hpp"
#include "MapActivityService.hpp"
#include "MapWorld.hpp"
#include "../Registry.hpp"
#include "../CharacterAccessors.hpp"
#include "../EventDispatcher.hpp"
#include "../events.hpp"
#include "../map/SectorQueries.hpp"
#include "../components/identity_components.hpp"
#include "../components/transform_components.hpp"
#include "../components/spatial_components.hpp"
#include "../components/movement_components.hpp"
#include "../systems/MovementSystem.hpp"
#include "../systems/PlayerRuntimeSystem.hpp"
#include "../systems/PlayerItemActions.hpp"
#include "../../core/config.h"
#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdlib>
#include <string>
#include <string_view>
#include <utility>

namespace ecs::warp_trigger {
namespace {
void Owner() { if(auto* world=MapWorld::instance_ptr())world->MapRuntime().RequireOwner(); }
void Mutable() { Owner();map::queries::RequireMutable(); }
State* Raw(entt::entity actor) { return g_registry.valid(actor)?g_registry.try_get<State>(actor):nullptr; }
bool Basic(entt::entity actor) {
    if(!ecs::IsCharacter(actor)||!g_registry.all_of<CharacterType,MapIndex,Position>(actor)||g_registry.all_of<SpatialRetiring>(actor))return false;
    const auto type=g_registry.get<CharacterType>(actor).value;
    return type==CHAR_TYPE_WARP||type==CHAR_TYPE_GOTO;
}
bool SourceMap(map::MapHandle source,int32_t index) {
    auto* world=MapWorld::instance_ptr();
    return world&&source&&world->MapRuntime().Valid(source)&&!world->MapRuntime().IsDraining(source)&&world->MapRuntime().Find(index)==source;
}
map::MapHandle ActorMap(entt::entity actor) {
    auto* world=MapWorld::instance_ptr();if(!world||!g_registry.valid(actor))return {};
    return world->MapRuntime().ReadSector(map::queries::Owner(world->MapRuntime(),g_registry,actor)).map;
}
bool Matches(entt::entity actor,activity::Handle task,map::MapHandle source) {
    const auto* state=Raw(actor);return state&&!state->closing&&state->task==task&&state->source==source;
}
void Finish(activity::Handle task,const activity::Payload& payload) {
    if(!Matches(payload.owner,task,payload.map))return;
    auto* state=Raw(payload.owner);state->closing=true;state->task={};
    g_registry.remove<State>(payload.owner);
}
void Removed(entt::registry&,entt::entity actor) {
    auto* state=Raw(actor);if(!state||state->closing)return;
    const auto task=state->task;state->closing=true;state->task={};
    if(auto* world=MapWorld::instance_ptr())world->Activities().Cancel(task);
}
void Connect() {
    static entt::scoped_connection connection{g_registry.on_destroy<State>().connect<&Removed>()};
}
void CancelExpected(entt::entity actor,activity::Handle task,map::MapHandle source) {
    // Detach only this slot. Cancel's finish callback must not remove a successor.
    if(Matches(actor,task,source)) {
        Raw(actor)->closing=true;Raw(actor)->task={};
        if(auto* world=MapWorld::instance_ptr())world->Activities().Cancel(task);
        const auto* current=Raw(actor);
        if(current&&current->closing&&!current->task&&current->source==source)g_registry.remove<State>(actor);
    } else if(auto* world=MapWorld::instance_ptr())world->Activities().Cancel(task);
}
uint8_t Empire(entt::entity actor) {
    const auto* empire=g_registry.try_get<EmpireComponent>(actor);return empire?empire->value:0;
}
std::string Name(entt::entity actor) {
    const auto* name=g_registry.try_get<PlayerName>(actor);
    return name&&name->value.size()<=255?name->value:std::string{};
}
std::optional<std::string_view> Token(std::string_view& text) {
    while(!text.empty()&&std::isspace(static_cast<unsigned char>(text.front())))text.remove_prefix(1);
    if(text.empty())return {};
    size_t size=0;while(size<text.size()&&!std::isspace(static_cast<unsigned char>(text[size])))++size;
    const auto token=text.substr(0,size);text.remove_prefix(size);return token;
}
bool Coordinate(std::string_view text,int32_t& result) {
    if(!text.empty()&&text.front()=='+') {
        text.remove_prefix(1);
        if(text.empty()||text.front()=='-'||text.front()=='+')return false;
    }
    if(text.empty())return false;
    const auto parsed=std::from_chars(text.data(),text.data()+text.size(),result);
    return parsed.ec==std::errc{}&&parsed.ptr==text.data()+text.size();
}
struct Frame {
    Snapshot snapshot;
    std::string name;
    int32_t x{},y{},targetX{},targetY{};
    uint8_t empire{},type{};
};
std::optional<Frame> Capture(const Snapshot& snapshot) {
    if(!Current(snapshot))return {};
    Frame result;result.snapshot=snapshot;result.name=Name(snapshot.actor);
    const auto position=g_registry.get<Position>(snapshot.actor);result.x=position.x;result.y=position.y;
    result.empire=Empire(snapshot.actor);result.type=g_registry.get<CharacterType>(snapshot.actor).value;
    std::string_view text=result.name;
    const auto label=Token(text),x=Token(text),y=Token(text);int32_t tileX{},tileY{};
    if(!label||label->size()>63||!x||!y||!Coordinate(*x,tileX)||!Coordinate(*y,tileY))return {};
    int64_t targetX=int64_t(tileX)*100,targetY=int64_t(tileY)*100;
    if(result.type==CHAR_TYPE_GOTO) {
        const auto* geometry=MapWorld::instance().MapRuntime().GeometryOf(snapshot.source);if(!geometry)return {};
        targetX+=geometry->baseX;targetY+=geometry->baseY;
    }
    if(!std::in_range<int32_t>(targetX)||!std::in_range<int32_t>(targetY))return {};
    result.targetX=int32_t(targetX);result.targetY=int32_t(targetY);return result;
}
bool SameFrame(const Frame& frame) {
    if(!Current(frame.snapshot)||ActorMap(frame.snapshot.actor)!=frame.snapshot.source)return false;
    const auto position=g_registry.get<Position>(frame.snapshot.actor);
    return position.x==frame.x&&position.y==frame.y&&Empire(frame.snapshot.actor)==frame.empire&&
        g_registry.get<CharacterType>(frame.snapshot.actor).value==frame.type&&Name(frame.snapshot.actor)==frame.name;
}
bool BasicPlayer(entt::entity actor,int32_t index,map::MapHandle source) {
    return ecs::IsCharacter(actor)&&g_registry.all_of<TagPC,MapIndex,Position>(actor)&&!g_registry.all_of<SpatialRetiring>(actor)&&
        g_registry.get<MapIndex>(actor).value==index&&ActorMap(actor)==source;
}
bool Eligible(const Frame& frame,const map::queries::Member& player) {
    if(!BasicPlayer(player.entity,frame.snapshot.mapIndex,frame.snapshot.source))return false;
    auto& runtime=MapWorld::instance().MapRuntime();
    if(!map::queries::Contains(runtime,g_registry,player.Owner(),player.entity))return false;
    const auto where=g_registry.get<Position>(player.entity);
    int64_t dx=std::abs(int64_t(where.x)-frame.x),dy=std::abs(int64_t(where.y)-frame.y);
    if(dx<dy)std::swap(dx,dy);
    if((246*dx+102*dy)/256>300)return false;
    const auto empire=Empire(player.entity);
    return !frame.empire||!empire||frame.empire==empire;
}
uint64_t MovementRevision(entt::entity actor) {
    const auto* state=g_registry.try_get<MovementState>(actor);return state?state->commandRevision:0;
}
bool ShowWasLastCommand(entt::entity actor,uint64_t expectedRevision) {
    const auto* state=g_registry.try_get<MovementState>(actor);
    return state&&state->commandRevision==expectedRevision&&!state->moveStartTime&&!state->moveDuration&&state->moveSpeed==0.0f&&
        !g_registry.all_of<MovementDestination>(actor);
}
int64_t Continue(const Snapshot& snapshot) {
    // A changed gate configuration aborts this scan; the next poll captures it afresh.
    return Current(snapshot)&&ActorMap(snapshot.actor)==snapshot.source?std::max(1,passes_per_sec/2):0;
}
int64_t Tick(activity::Handle task,const activity::Payload& payload) {
    const auto value=Read(payload.owner);
    if(!value||value->task!=task||value->source!=payload.map)return 0;
    const auto warp=MovementSystem::GetWarpLocation(value->actor);
    if(!Current(*value))return 0;
    g_dispatcher.trigger(EvWarpBegin{value->actor,static_cast<uint32_t>(value->mapIndex),warp.x,warp.y});
    if(!Current(*value)||ActorMap(value->actor)!=value->source)return 0;
    const auto frame=Capture(*value);
    const auto repeat=std::max(1,passes_per_sec/2);
    if(!frame)return repeat; // Invalid destination names retain the legacy polling behavior.
    auto& runtime=MapWorld::instance().MapRuntime();
    const auto sector=map::queries::Owner(runtime,g_registry,value->actor);
    const auto players=map::queries::Around(runtime,g_registry,sector);
    for(const auto& player:players.values) {
        if(!SameFrame(*frame))return Continue(*value);
        if(!Eligible(*frame,player))continue;
        const bool hack=PlayerRuntime::IsHack(player.entity);
        if(!SameFrame(*frame))return Continue(*value);
        if(hack||!Eligible(*frame,player))continue;
        const bool permitted=PlayerItemActions::CanHandleItems(player.entity,false,true);
        if(!SameFrame(*frame))return Continue(*value);
        if(!permitted||!Eligible(*frame,player))continue;
        if(frame->type==CHAR_TYPE_WARP) {
            MovementSystem::WarpSet(player.entity,frame->targetX,frame->targetY);
        } else {
            const auto expectedRevision=MovementRevision(player.entity)+1;
            const bool shown=MovementSystem::Show(player.entity,value->mapIndex,frame->targetX,frame->targetY);
            if(!SameFrame(*frame))return Continue(*value);
            if(shown&&BasicPlayer(player.entity,value->mapIndex,value->source)&&
                g_registry.get<Position>(player.entity).x==frame->targetX&&g_registry.get<Position>(player.entity).y==frame->targetY&&
                ShowWasLastCommand(player.entity,expectedRevision))MovementSystem::Stop(player.entity);
        }
        if(!SameFrame(*frame))return Continue(*value);
    }
    return repeat;
}
}

bool Current(const Snapshot& snapshot) {
    Owner();auto* world=MapWorld::instance_ptr();
    return Basic(snapshot.actor)&&Matches(snapshot.actor,snapshot.task,snapshot.source)&&
        g_registry.get<MapIndex>(snapshot.actor).value==snapshot.mapIndex&&SourceMap(snapshot.source,snapshot.mapIndex)&&
        world&&world->Activities().Valid(snapshot.task);
}
std::optional<Snapshot> Read(entt::entity actor) {
    Owner();const auto* state=Raw(actor);if(!state||!Basic(actor))return {};
    Snapshot value{actor,state->task,state->source,g_registry.get<MapIndex>(actor).value};
    return Current(value)?std::optional<Snapshot>{value}:std::nullopt;
}
void Stop(entt::entity actor) {
    Mutable();const auto* state=Raw(actor);if(!state||state->closing)return;
    const auto task=state->task;const auto source=state->source;CancelExpected(actor,task,source);
}
bool Start(entt::entity actor) {
    Mutable();if(!Basic(actor))return false;
    auto* world=MapWorld::instance_ptr();if(!world)return false;
    const int32_t index=g_registry.get<MapIndex>(actor).value;
    const auto source=world->MapRuntime().Find(index);if(!SourceMap(source,index))return false;
    if(Read(actor))return true;
    if(const auto* state=Raw(actor);state&&state->closing)return false;
    Stop(actor);
    if(Raw(actor))return bool(Read(actor));
    if(!Basic(actor)||g_registry.get<MapIndex>(actor).value!=index||!SourceMap(source,index))return false;
    Connect();
    activity::Payload payload;payload.owner=actor;payload.map=source;
    const auto task=world->Activities().Schedule(payload,MapActivityDeadline(std::max(1,passes_per_sec/2)),Tick,Finish);
    try {
        const State state{task,source,false};g_registry.storage<State>().push(actor,&state);
        const Snapshot value{actor,task,source,index};
        if(!Current(value)){CancelExpected(actor,task,source);return false;}
        return true;
    } catch(...) {CancelExpected(actor,task,source);throw;}
}
}
