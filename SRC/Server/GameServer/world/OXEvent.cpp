#include "stdafx.h"
#include "../ecs/systems/ViewSystem.hpp"
#include "../ecs/systems/AffectSystem.hpp"
#include "../ecs/systems/ChatSystem.hpp"
#include "../item/ItemStore.hpp"
#include "../item/ItemCatalogRuntime.hpp"
#include <NativeAwardsSql.hpp>
#include <openssl/rand.h>
#include <sstream>
#include <Core/Logging.hpp>
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../ecs/systems/MovementSystem.hpp"
#include "../ecs/systems/NetworkSyncSystem.hpp"
#include "../ecs/Registry.hpp"
#include "constants.h"
#include "config.h"
#include "questmanager.h"
#include "start_position.h"
#include "packet.h"
#include "buffer_manager.h"
#include "log.h"
#include "char_interface.hpp"
#include "OXEvent.h"
#include "../ecs/services/MapWorld.hpp"
#include "../ecs/services/MapActivityService.hpp"
#include "desc.h"
#include <charconv>
#include <limits>
#include <utility>

namespace {
bool IsOXPlayer(entt::entity e)
{
    return ecs::PlayerRuntime::IsPC(e) && ecs::PlayerRuntime::GetMapIndex(e) == OXEVENT_MAP_INDEX;
}
bool CurrentOX(entt::entity owner, uint64_t revision) {
    const auto* state = g_registry.valid(owner) ? g_registry.try_get<ecs::OXState>(owner) : nullptr;
    return state && state->roundRevision == revision;
}
struct ScopedOXFlag {
    entt::entity owner; bool ecs::OXState::* field;
    ScopedOXFlag(entt::entity value, bool ecs::OXState::* member) : owner(value), field(member) {
        g_registry.get<ecs::OXState>(owner).*field = true;
    }
    ~ScopedOXFlag() {
        if (g_registry.valid(owner)) if (auto* state = g_registry.try_get<ecs::OXState>(owner)) state->*field = false;
    }
};
void CancelOX(ecs::activity::Handle& handle) {
    const auto previous = std::exchange(handle, {});
    if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().Cancel(previous);
}
}
ecs::OXState& COXEventManager::State() {
    if (!g_registry.valid(state_) || !g_registry.all_of<ecs::OXState>(state_)) {
        state_ = g_registry.create(); g_registry.emplace<ecs::OXState>(state_);
    }
    return g_registry.get<ecs::OXState>(state_);
}
COXEventManager::~COXEventManager() {
    if (g_registry.valid(state_) && g_registry.all_of<ecs::OXState>(state_)) {
        if (auto* world = ecs::MapWorld::instance_ptr()) world->Activities().CancelOwner(state_);
        g_registry.destroy(state_);
    }
}

bool COXEventManager::Initialize()
{
	CancelOX(State().timedEvent);
    CancelOX(State().delayedClose);
    ++State().roundRevision;
    State().missed.clear();
	State().participants.clear();
	State().attenders.clear();
	State().quiz.clear();

	SetStatus(OXEVENT_FINISH);

	return true;
}

void COXEventManager::Destroy()
{
	CloseEvent();

	State().participants.clear();
	State().attenders.clear();
	State().quiz.clear();

	SetStatus(OXEVENT_FINISH);
}

OXEventStatus COXEventManager::GetStatus()
{
	uint8_t ret = quest::CQuestManager::instance().GetEventFlag("oxevent_status");

	switch (ret)
	{
		case 0 :
			return OXEVENT_FINISH;

		case 1 :
			return OXEVENT_OPEN;

		case 2 :
			return OXEVENT_CLOSE;

		case 3 :
			return OXEVENT_QUIZ;

		default :
			return OXEVENT_ERR;
	}

	return OXEVENT_ERR;
}

void COXEventManager::SetStatus(OXEventStatus status)
{
    if (status == OXEVENT_OPEN) CancelOX(State().delayedClose);
	uint8_t val = 0;

	switch (status)
	{
		case OXEVENT_OPEN :
			val = 1;
			break;

		case OXEVENT_CLOSE :
			val = 2;
			break;

		case OXEVENT_QUIZ :
			val = 3;
			break;

		case OXEVENT_FINISH :
		case OXEVENT_ERR :
		default :
			val = 0;
			break;
	}
	quest::CQuestManager::instance().RequestSetEventFlag("oxevent_status", val);
}

bool COXEventManager::Enter(entt::entity pkChar)
{
    if (State().closing || !IsOXPlayer(pkChar)) return false;
	if (GetStatus() == OXEVENT_FINISH)
	{
		LOG_INFO("OXEVENT : map finished. but char enter. {}", ecs::PlayerRuntime::GetName(pkChar).data());
		return false;
	}

	PIXEL_POSITION pos;
	pos.x = ecs::PlayerRuntime::GetX(pkChar);
	pos.y = ecs::PlayerRuntime::GetY(pkChar);
	pos.z = ecs::PlayerRuntime::GetZ(pkChar);

	if (pos.x == 896500 && pos.y == 24600)
	{
		return EnterAttender(pkChar);
	}
	else if (pos.x == 896300 && pos.y == 28900)
	{
		return EnterAudience(pkChar);
	}
	else
	{
		LOG_INFO("OXEVENT : wrong pos enter {} {}", pos.x, pos.y);
		return false;
	}

	return false;
}

bool COXEventManager::EnterAttender(entt::entity character)
{
    if (State().closing || !IsOXPlayer(character)) return false;
    State().participants.insert(character);
    State().attenders.insert(character);
    State().missed.erase(character);
    return true;
}

bool COXEventManager::EnterAudience(entt::entity character)
{
    if (State().closing || !IsOXPlayer(character)) return false;
    State().participants.insert(character);
    return true;
}

bool COXEventManager::AddQuiz(unsigned char level, const char* pszQuestion, bool answer)
{
	if (State().quiz.size() < (size_t) level + 1)
		State().quiz.resize(level + 1);

	struct tag_Quiz tmpQuiz;

	tmpQuiz.level = level;
	strlcpy(tmpQuiz.Quiz, pszQuestion, sizeof(tmpQuiz.Quiz));
	tmpQuiz.answer = answer;

	State().quiz[level].push_back(tmpQuiz);
	return true;
}

bool COXEventManager::ShowQuizList(entt::entity character)
{
    if (!ecs::PlayerRuntime::IsPC(character)) return false;
#ifdef TEXTS_IMPROVEMENT
    const auto quizzes = State().quiz;
    int count = 0;
    for (const auto& level : quizzes) for (const auto& quiz : level) {
        if (!ecs::PlayerRuntime::IsPC(character)) return false;
        ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, quiz.answer ? 608 : 609, "%s", quiz.Quiz);
        ++count;
    }
    if (!ecs::PlayerRuntime::IsPC(character)) return false;
    ecs::ChatSystem::SendNew(character, CHAT_TYPE_INFO, 610, "%d", count);
#endif
    return true;
}

void COXEventManager::ClearQuiz()
{
	for (unsigned int i = 0; i < State().quiz.size(); ++i)
	{
		State().quiz[i].clear();
	}

	State().quiz.clear();
}

int64_t oxevent_timer(ecs::activity::Handle token, const ecs::activity::Payload& payload) {
    const auto* state = g_registry.valid(payload.owner) ? g_registry.try_get<ecs::OXState>(payload.owner) : nullptr;
    if (!state || state->timedEvent != token) return 0;
    const auto revision = state->roundRevision;
    const auto current = [&] {
        const auto& maps=ecs::MapWorld::instance().MapRuntime();
        return CurrentOX(payload.owner, revision) && maps.Valid(payload.map) && !maps.IsDraining(payload.map) &&
            maps.Find(OXEVENT_MAP_INDEX)==payload.map && ecs::MapWorld::instance().Activities().Valid(token);
    };
    if(!current())return 0;
    auto values = payload.values;
    switch (values[0]) {
    case 0:
#ifdef TEXTS_IMPROVEMENT
        SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, 579, "");
#endif
        if (!current()) return 0;
        values[0] = 1; ecs::MapWorld::instance().Activities().SetValues(token, values);
        return PASSES_PER_SEC(10);
    case 1:
        COXEventManager::instance().CheckAnswer(values[1] != 0);
        if (!current()) return 0;
#ifdef TEXTS_IMPROVEMENT
        SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, values[1] ? 580 : 581, "");
        if (!current()) return 0;
        SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, 582, "");
#endif
        if (!current()) return 0;
        values[0] = 2; ecs::MapWorld::instance().Activities().SetValues(token, values);
        return PASSES_PER_SEC(5);
    case 2:
        COXEventManager::instance().WarpToAudience();
        if (!current()) return 0;
        COXEventManager::instance().SetStatus(OXEVENT_CLOSE);
        if (!current()) return 0;
#ifdef TEXTS_IMPROVEMENT
        SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, 583, "");
#endif
        break;
    }
    if (g_registry.valid(payload.owner)) if (auto* currentState = g_registry.try_get<ecs::OXState>(payload.owner); currentState && currentState->timedEvent == token) currentState->timedEvent = {};
    return 0;
}

bool COXEventManager::Quiz(unsigned char level, int timelimit)
{
    if (State().closing || State().quiz.empty()) return false;
    if (level >= State().quiz.size()) level = static_cast<unsigned char>(State().quiz.size() - 1);
    if (State().quiz[level].empty()) return false;
    const int index = number(0, static_cast<int>(State().quiz[level].size() - 1));
    const auto quiz = State().quiz[level][index];
#ifdef TEXTS_IMPROVEMENT
    uint32_t textID = 0;
    const auto* end = quiz.Quiz + std::strlen(quiz.Quiz);
    const auto parsed = std::from_chars(quiz.Quiz, end, textID);
    if (parsed.ec != std::errc{} || parsed.ptr != end) {
        LOG_ERROR("OXEVENT: invalid quiz text ID {}", quiz.Quiz);
        return false;
    }
#endif
    if (timelimit < 0) timelimit = 30;
    const int seconds = std::clamp(timelimit, 15, std::numeric_limits<int>::max() / std::max(1, passes_per_sec)) - 15;
    CancelOX(State().timedEvent);
    CancelOX(State().delayedClose);
    ++State().roundRevision;
    auto& activities = ecs::MapWorld::instance().Activities();
    ecs::activity::Payload payload;
    payload.owner = state_; payload.map = ecs::MapWorld::instance().MapRuntime().Find(OXEVENT_MAP_INDEX);
    payload.kind = 4; payload.values[1] = quiz.answer;
    if (!payload.map || ecs::MapWorld::instance().MapRuntime().IsDraining(payload.map)) return false;
    const auto map=payload.map;
    State().timedEvent = activities.Schedule(std::move(payload), ecs::MapActivityDeadline(PASSES_PER_SEC(seconds)), oxevent_timer);
    const auto current = State().timedEvent;
    const auto owner = state_;
    State().quiz[level].erase(State().quiz[level].begin() + index);
    const auto currentQuiz=[&] {
        const auto* state=g_registry.valid(owner)?g_registry.try_get<ecs::OXState>(owner):nullptr;
        const auto& maps=ecs::MapWorld::instance().MapRuntime();
        return state&&state->timedEvent==current&&activities.Valid(current)&&maps.Valid(map)&&!maps.IsDraining(map);
    };
    SetStatus(OXEVENT_QUIZ);
#ifdef TEXTS_IMPROVEMENT
    if (!currentQuiz()) return true;
    SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, 584, "");
    if (!currentQuiz()) return true;
    SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, textID, "");
    if (!currentQuiz()) return true;
    SendNoticeNew(CHAT_TYPE_BIG_NOTICE, 0, OXEVENT_MAP_INDEX, 585, "");
#endif
    return true;
}

bool COXEventManager::CheckAnswer(bool answer)
{
    if (State().checkingAnswer || State().closing || State().attenders.empty()) return true;
    ScopedOXFlag checking(state_, &ecs::OXState::checkingAnswer);
    const auto revision = State().roundRevision;
    const auto owner = state_;
    const auto attenders = State().attenders;
    State().missed.clear();
    const int left = answer ? 896600 : 892600;
    const int right = answer ? 900300 : 896300;
    for (const auto character : attenders) {
        if (!CurrentOX(owner, revision)) break;
        if (!State().attenders.contains(character)) continue;
        if (!IsOXPlayer(character)) {
            State().attenders.erase(character);
            State().participants.erase(character);
            State().missed.erase(character);
            continue;
        }
        const auto x = ecs::PlayerRuntime::GetX(character), y = ecs::PlayerRuntime::GetY(character);
        if (x < left || x > right || y < 22900 || y > 26400) {
            // Commit elimination before publishing a callback-capable effect.
            State().attenders.erase(character);
            State().missed.insert(character);
            NetworkSyncSystem::BroadcastEffect(g_registry, character, SE_FAIL);
            continue;
        }

        char chat[256];
        int length = snprintf(chat, sizeof(chat), "%s %u %u",
            number(0, 1) == 1 ? "cheer1" : "cheer2", ecs::PlayerRuntime::GetPacketVID(character), 0u);
        if (length < 0 || length >= static_cast<int>(sizeof(chat))) length = sizeof(chat) - 1;
        ++length;
        TPacketGCChat packet {};
        packet.header = HEADER_GC_CHAT;
        packet.size = sizeof(packet) + length;
        packet.type = CHAT_TYPE_COMMAND;
        TEMP_BUFFER buffer;
        buffer.write(&packet, sizeof(packet));
        buffer.write(chat, length);
        ecs::ViewSystem::PacketView(character, buffer.read_peek(), buffer.size());
        if (CurrentOX(owner, revision) && State().attenders.contains(character) && IsOXPlayer(character))
            NetworkSyncSystem::BroadcastEffect(g_registry, character, SE_SUCCESS);
    }
    return true;
}

void COXEventManager::WarpToAudience()
{
    const auto revision = State().roundRevision;
    const auto owner = state_;
    const auto missed = std::exchange(State().missed, {});
    constexpr int32_t positions[4][2] = {{896300,28900},{890900,28100},{896600,20500},{902500,28100}};
    for (const auto character : missed) {
        if (!CurrentOX(owner, revision)) break;
        if (!State().participants.contains(character) || !IsOXPlayer(character)) continue;
        const auto& position = positions[number(0, 3)];
        ecs::MovementSystem::Show(character, OXEVENT_MAP_INDEX, position[0], position[1]);
    }
}

bool COXEventManager::ScheduleClose(int64_t delay)
{
    const auto map = ecs::MapWorld::instance().MapRuntime().Find(OXEVENT_MAP_INDEX);
    if (!map || ecs::MapWorld::instance().MapRuntime().IsDraining(map)) return false;
    CancelOX(State().delayedClose);
    ecs::activity::Payload payload;
    payload.map = map; payload.owner = state_; payload.kind = 0x2101;
    payload.values[0] = static_cast<int64_t>(State().roundRevision);
    State().delayedClose = ecs::MapWorld::instance().Activities().Schedule(
        payload, ecs::MapActivityDeadline(delay),
        [](ecs::activity::Handle token, const ecs::activity::Payload& task) -> int64_t {
            const auto* state = g_registry.valid(task.owner) ? g_registry.try_get<ecs::OXState>(task.owner) : nullptr;
            const auto& maps = ecs::MapWorld::instance().MapRuntime();
            if (!state || state->delayedClose != token || !CurrentOX(task.owner, static_cast<uint64_t>(task.values[0])) ||
                !maps.Valid(task.map) || maps.IsDraining(task.map) || maps.Find(OXEVENT_MAP_INDEX) != task.map ||
                COXEventManager::instance().StateEntity() != task.owner) return 0;
            COXEventManager::instance().CloseEvent();
            return 0;
        },
        [](ecs::activity::Handle token, const ecs::activity::Payload& task) {
            if (g_registry.valid(task.owner)) if (auto* state = g_registry.try_get<ecs::OXState>(task.owner);
                state && state->delayedClose == token) state->delayedClose = {};
        });
    return bool(State().delayedClose);
}

bool COXEventManager::CloseEvent()
{
    if (State().closing) return true;
    ScopedOXFlag closing(state_, &ecs::OXState::closing);
    CancelOX(State().timedEvent);
    CancelOX(State().delayedClose);
    ++State().roundRevision;
    const auto owner = state_; const auto revision = State().roundRevision;
    const auto participants = std::exchange(State().participants, {});
    State().attenders.clear();
    State().missed.clear();
    for (const auto character : participants) {
        if (!CurrentOX(owner, revision)) break;
        if (!IsOXPlayer(character)) continue;
        const auto empire = ecs::PlayerRuntime::GetEmpire(character);
        ecs::MovementSystem::WarpSet(character, EMPIRE_START_X(empire), EMPIRE_START_Y(empire));
    }
    return true;
}

bool COXEventManager::LogWinner()
{
    const auto revision = State().roundRevision;
    const auto owner = state_;
    const auto attenders = State().attenders;
    for (const auto character : attenders) {
        if (!CurrentOX(owner, revision)) break;
        if (State().attenders.contains(character) && IsOXPlayer(character))
            LogManager::instance().CharLog(character, 0, "OXEVENT", "LastManStanding");
    }
    return true;
}

uint32_t COXEventManager::GetAttenderCount()
{
    std::erase_if(State().attenders, [](entt::entity character) { return !IsOXPlayer(character); });
    return static_cast<uint32_t>(State().attenders.size());
}

bool COXEventManager::QueueTypedReward(entt::entity issuer,std::string_view contentCode,std::uint16_t refinement,std::uint32_t count)
{
    namespace item=auriga::item;
    namespace Player=ecs::PlayerRuntime;
    if (!IsOXPlayer(issuer) || Player::GetGMLevel(issuer)<GM_IMPLEMENTOR ||
        GetStatus()!=OXEVENT_CLOSE || State().rewarding || State().closing || !count)
        return false;

    const auto catalog=item::runtime::CurrentCatalog();
    if (!catalog) return false;
    const auto& entries=catalog->Entries();
    const auto entry=std::ranges::find_if(entries,[contentCode](const auto& row){return row.second.base.contentCode==contentCode;});
    if (entry==entries.end() || entry->second.base.retired) return false;

    std::vector<std::uint32_t> recipients;
    for (const auto character:State().attenders)
    {
        if (!IsOXPlayer(character)) continue;
#ifdef ENABLE_BLOCK_MULTIFARM
        if (!AffectSystem::FindAffect(character,AFFECT_DROP_UNBLOCK,APPLY_NONE)) continue;
#endif
        if (const auto pid=Player::GetPlayerID(character)) recipients.push_back(pid);
    }
    if (recipients.empty()) return false;
    std::array<std::uint8_t,16> request{};
    if (RAND_bytes(request.data(),static_cast<int>(request.size()))!=1) return false;

    const auto key=entry->first;
    State().rewarding=true;
    const auto owner = state_;
    const bool submitted=item::runtime::ItemStore::Instance().Submit(
        [owner,issuer,key,refinement,count,request,recipients=std::move(recipients)](CAsyncSQL& sql,const item::ItemCatalog& current)
            -> item::runtime::ItemStore::Completion
        {
            const auto result=item::persistence::EnqueueCharacterNativeAwards(sql,current,recipients,request,key,refinement,count);
            return [owner,issuer,result]
            {
                auto* state = g_registry.valid(owner) ? g_registry.try_get<ecs::OXState>(owner) : nullptr;
                if (!state) return;
                state->rewarding=false;
                if (result)
                {
                    LOG_INFO("OX typed reward: {} account awards queued",*result);
                    if (Player::IsValid(issuer))
                        ecs::ChatSystem::Send(issuer,CHAT_TYPE_INFO,"OX: %u jutalom került az ajándéktárolóba.",*result);
                }
                else
                {
                    LOG_ERROR("OX typed reward failed: {}",static_cast<int>(result.error()));
                    if (Player::IsValid(issuer))
                        ecs::ChatSystem::Send(issuer,CHAT_TYPE_INFO,"Az OX-jutalom mentése nem sikerült.");
                }
            };
        });
    if (!submitted && g_registry.valid(owner)) if (auto* state = g_registry.try_get<ecs::OXState>(owner)) state->rewarding=false;
    return submitted;
}

ACMD(do_oxevent_typed_reward)
{
    std::istringstream args{argument};
    std::string code, extra;
    unsigned refinement=0, count=0;
    if (!(args>>code>>refinement>>count) || (args>>extra) || refinement>UINT16_MAX || !count)
    {
        ecs::ChatSystem::Send(character,CHAT_TYPE_INFO,"Használat: /ox_reward tárgykód fejlesztési_szint darabszám");
        return;
    }
    if (!COXEventManager::instance().QueueTypedReward(character,code,static_cast<std::uint16_t>(refinement),count))
        ecs::ChatSystem::Send(character,CHAT_TYPE_INFO,"Az OX-jutalom nem indítható. Ellenőrizd a tárgyat és az esemény állapotát.");
}
