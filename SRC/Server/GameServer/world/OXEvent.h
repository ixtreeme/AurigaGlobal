#pragma once

#include <set>
#include <string_view>
#include <entt/entt.hpp>
#include <vector>
#include "../ecs/map/MapActivityHandle.hpp"


#define OXEVENT_MAP_INDEX 113

struct tag_Quiz
{
	char level;
	char Quiz[256];
	bool answer;
};

enum OXEventStatus
{
	OXEVENT_FINISH = 0,
	OXEVENT_OPEN = 1,
	OXEVENT_CLOSE = 2,
	OXEVENT_QUIZ = 3,

	OXEVENT_ERR = 0xff
};

namespace ecs {
struct OXState {
    static constexpr bool in_place_delete = true;
    std::set<entt::entity> participants, attenders, missed;
    uint64_t roundRevision{};
    bool rewarding{}, checkingAnswer{}, closing{};
    std::vector<std::vector<tag_Quiz>> quiz;
    activity::Handle timedEvent{}, delayedClose{};
};
}
class COXEventManager : public singleton<COXEventManager>
{
    entt::entity state_{entt::null};
    ecs::OXState& State();

	protected :

		bool EnterAudience(entt::entity pChar);
		bool EnterAttender(entt::entity pChar);

	public :
        ~COXEventManager();
        entt::entity StateEntity() const { return state_; }
		bool Initialize();
		void Destroy();

		OXEventStatus GetStatus();
		void SetStatus(OXEventStatus status);

		bool LoadQuizScript(const char* szFileName);

		bool Enter(entt::entity pChar);

		bool CloseEvent();
        bool ScheduleClose(int64_t delay);

		void ClearQuiz();
		bool AddQuiz(unsigned char level, const char* pszQuestion, bool answer);
		bool ShowQuizList(entt::entity character);

		bool Quiz(unsigned char level, int timelimit);
		bool QueueTypedReward(entt::entity issuer,std::string_view contentCode,std::uint16_t refinement,std::uint32_t count);

		bool CheckAnswer(bool answer);
		void WarpToAudience();

		bool LogWinner();

		uint32_t GetAttenderCount();
};
