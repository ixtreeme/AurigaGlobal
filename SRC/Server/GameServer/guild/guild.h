#ifndef __INC_GUILD_H
#include "../ecs/services/TimerService.hpp"
#define __INC_GUILD_H

#include "skill.h"
#include <string_view>
#include <unordered_set>
#include <entt/entt.hpp>

typedef struct _SQLMsg SQLMsg;

namespace ecs { struct GuildMemberRow; }

enum
{
	GUILD_GRADE_NAME_MAX_LEN = 8,
	GUILD_GRADE_COUNT = 15,
	GUILD_COMMENT_MAX_COUNT = 12,
	GUILD_COMMENT_MAX_LEN = 50,
	GUILD_LEADER_GRADE = 1,
	GUILD_BASE_POWER = 400,
	GUILD_POWER_PER_SKILL_LEVEL = 200,
	GUILD_POWER_PER_LEVEL = 100,
	GUILD_MINIMUM_LEADERSHIP = 40,
	GUILD_WAR_MIN_MEMBER_COUNT = 8,
	GUILD_LADDER_POINT_PER_LEVEL = 1000,
};

struct SGuildMaster
{
	uint32_t pid;
};


#pragma pack(1)
typedef struct SGuildMemberPacketData
{
	uint32_t pid;
	uint8_t grade;
	uint8_t is_general;
	uint8_t job;
	uint8_t level;
	uint32_t offer;
	uint8_t name_flag;
	char name[CHARACTER_NAME_MAX_LEN+1];
} TGuildMemberPacketData;

typedef struct packet_guild_sub_info
{
	uint16_t member_count;
	uint16_t max_member_count;
	uint32_t guild_id;
	uint32_t master_pid;
	uint32_t exp;
	uint8_t level;
	char name[GUILD_NAME_MAX_LEN+1];
	uint32_t gold;
	uint8_t has_land;
#ifdef ADVANCED_GUILD_INFO
	int trophies;
	int win;
	int loss;
	int draw;
#endif
} TPacketGCGuildInfo;

typedef struct SGuildGrade
{
	char grade_name[GUILD_GRADE_NAME_MAX_LEN+1];
	uint8_t auth_flag;
} TGuildGrade;

struct TOneGradeNamePacket
{
	uint8_t grade;
	char grade_name[GUILD_GRADE_NAME_MAX_LEN+1];
};

struct TOneGradeAuthPacket
{
	uint8_t grade;
	uint8_t auth;
};
#pragma pack()

enum
{
	GUILD_AUTH_ADD_MEMBER	= (1 << 0),
	GUILD_AUTH_REMOVE_MEMBER	= (1 << 1),
	GUILD_AUTH_NOTICE		= (1 << 2),
	GUILD_AUTH_USE_SKILL	= (1 << 3),
};

typedef struct SGuildData
{
	uint32_t	guild_id;
	uint32_t	master_pid;
	uint32_t	exp;
	uint8_t	level;
	char	name[GUILD_NAME_MAX_LEN+1];

	TGuildGrade	grade_array[GUILD_GRADE_COUNT];

	uint8_t	skill_point;
	uint8_t	abySkill[GUILD_SKILL_COUNT];

	int		power;
	int		max_power;

	int		ladder_point;

	uint32_t	win;
	uint32_t	draw;
	uint32_t	loss;

	int64_t	gold;
#ifdef ADVANCED_GUILD_INFO
	int		trophies;
#endif
	
} TGuildData;

struct TGuildCreateParameter
{
	entt::entity master { entt::null };
	char name[GUILD_NAME_MAX_LEN+1];
};

typedef struct SGuildWar
{
	uint32_t war_start_time;
	uint32_t score;
	uint32_t state;
	uint8_t type;
	uint32_t map_index;

	SGuildWar(uint8_t type)
		: war_start_time(0),
	score(0),
	state(GUILD_WAR_RECV_DECLARE),
	type(type),
	map_index(0)
	{
	}
	bool IsWarBegin() const
	{
		return state == GUILD_WAR_ON_WAR;
	}
} TGuildWar;

class CGuild
{
	public:
		CGuild(TGuildCreateParameter& cp);
		explicit CGuild(uint32_t guild_id) { Load(guild_id); }
		~CGuild();

		uint32_t		GetID() const	{ return m_data.guild_id; }
		const char*	GetName() const	{ return m_data.name; }
		int		GetSP() const		{ return m_data.power; }
		int		GetMaxSP() { return m_data.max_power; }
		uint32_t		GetMasterPID() const	{ return m_data.master_pid; }
		entt::entity	GetMasterCharacter();
		uint8_t		GetLevel() const		{ return m_data.level; }

		

#ifdef ENABLE_GUILD_RENEWAL_BY_RAZOR93
			bool		RenewalSetLevel(uint8_t level, bool persisted = false);
			void		RenewalSetLevelP2P(uint8_t level);
			template <typename Func>
			void ForEachOnlineMember(Func f)
			{
				for (auto it = m_memberOnline.begin(); it != m_memberOnline.end(); ++it)
					f(*it);
			}

#endif
void		Reset() { m_data.power = m_data.max_power; }

		void		RequestDisband(uint32_t pid);
        void RequestDisbandAuthorized(uint32_t pid);
		void		Disband();

		void		RequestAddMember(entt::entity character, int grade = 15);
		void		AddMember(TPacketDGGuildMember * p);

		bool		RequestRemoveMember(uint32_t pid);
		bool		RemoveMember(uint32_t pid);

		void		LoginMember(entt::entity character);
		void		P2PLoginMember(uint32_t pid);

		void		LogoutMember(entt::entity character);
		void		P2PLogoutMember(uint32_t pid);

		void		ChangeMemberGrade(uint32_t pid, uint8_t grade);
		bool		OfferExp(entt::entity character, int amount);
		void		LevelChange(uint32_t pid, uint8_t level);
		void		ChangeMemberData(uint32_t pid, uint32_t offer, uint8_t level, uint8_t grade);

		void		ChangeGradeName(uint8_t grade, const char* grade_name);
		void		ChangeGradeAuth(uint8_t grade, uint8_t auth);
		void		P2PChangeGrade(uint8_t grade);

		bool		ChangeMemberGeneral(uint32_t pid, uint8_t is_general);

		bool		ChangeMasterTo(uint32_t dwPID);

		void		Packet(const void* buf, int size);

		void		SendOnlineRemoveOnePacket(uint32_t pid);
		void		SendAllGradePacket(entt::entity character);
		void		SendListPacket(entt::entity character);
		void		SendListOneToAll(uint32_t pid);
		void		SendListOneToAll(entt::entity character);
		void		SendLoginPacket(entt::entity character, entt::entity loginCharacter);
		void		SendLogoutPacket(entt::entity character, entt::entity logoutCharacter);
		void		SendLoginPacket(entt::entity character, uint32_t pid);
		void		SendLogoutPacket(entt::entity character, uint32_t pid);
		void		SendGuildInfoPacket(entt::entity character);
		void		SendGuildDataUpdateToAllMember(SQLMsg* pmsg);

		void		Load(uint32_t guild_id);
		void		SaveLevel();
		void		SaveSkill();
		void		SaveMember(uint32_t pid);

		int		GetMaxMemberCount();
		int		GetMemberCount() { return m_member.size(); }
		int		GetTotalLevel() const;

		// GUILD_MEMBER_COUNT_BONUS
		void		SetMemberCountBonus(int iBonus);
		void		BroadcastMemberCountBonus();
		// END_OF_GUILD_MEMBER_COUNT_BONUS

		int		GetMaxGeneralCount() const	{ return 1 /*+ GetSkillLevel(GUILD_SKILL_DEUNGYONG)/3*/;}
		int		GetGeneralCount() const;

		// The member's row, or null for a player who is not a member.
		const ecs::GuildMemberRow*	GetMember(uint32_t pid) const;
		uint32_t			GetMemberPID(std::string_view strName);

		bool		HasGradeAuth(int grade, int auth_flag) const	{ return (bool)(m_data.grade_array[grade-1].auth_flag & auth_flag);}

		void		AddComment(entt::entity character, std::string_view str);
		void		DeleteComment(entt::entity character, uint32_t comment_id);

		void		RefreshComment(entt::entity character);
		void		RefreshCommentForce(uint32_t player_id);

		int			GetSkillLevel(uint32_t vnum);
		void		SkillLevelUp(uint32_t dwVnum);
		void		UseSkill(uint32_t dwVnum, entt::entity character, uint32_t pid);

		void		SendSkillInfoPacket(entt::entity character) const;
		void		ComputeGuildPoints();

		void		GuildPointChange( uint8_t type, int amount, bool save = false );

		void		UpdateSkill(uint8_t grade, uint8_t* skill_levels);
		void		SendDBSkillUpdate(int amount = 0);

		void		SkillRecharge();
		bool		ChargeSP(entt::entity character, int iSP);

		void		Chat(const char* c_pszText);
		void		P2PChat(const char* c_pszText);

		void		SkillUsableChange(uint32_t dwSkillVnum, bool bUsable);
		void		AdvanceLevel(int iLevel);

		// Guild Money
		void		RequestWithdrawMoney(entt::entity character, int64_t iGold);

		void		RecvMoneyChange(int64_t iGold);
		void		RecvWithdrawMoneyGive(int64_t iChangeGold);

		int64_t		GetGuildMoney() const	{ return m_data.gold; }

		// War general
		void		GuildWarPacket(uint32_t guild_id, uint8_t bWarType, uint8_t bWarState);
		void		SendEnemyGuild(entt::entity character);

		int		GetGuildWarState(uint32_t guild_id);
		bool		CanStartWar(uint8_t bGuildWarType);
		uint32_t		GetWarStartTime(uint32_t guild_id);
		bool		UnderWar(uint32_t guild_id);
		uint32_t		UnderAnyWar(uint8_t bType = GUILD_WAR_TYPE_MAX_NUM);

		// War map relative
		void		SetGuildWarMapIndex(uint32_t dwGuildID, int32_t lMapIndex);
		int			GetGuildWarType(uint32_t dwGuildOpponent);
		uint32_t		GetGuildWarMapIndex(uint32_t dwGuildOpponent);

		// War entry question
		void		GuildWarEntryAsk(uint32_t guild_opp);
		void		GuildWarEntryAccept(uint32_t guild_opp, entt::entity character);

		// War state relative
#ifdef TEXTS_IMPROVEMENT
		void		NotifyGuildMaster(uint8_t type, uint32_t idx, const char * format, ...);
#endif
		void		RequestDeclareWar(uint32_t guild_id, uint8_t type);
		void		RequestRefuseWar(uint32_t guild_id);

		bool		DeclareWar(uint32_t guild_id, uint8_t type, uint8_t state);
		void		RefuseWar(uint32_t guild_id);
		bool		WaitStartWar(uint32_t guild_id);
		bool		CheckStartWar(uint32_t guild_id);	// check if StartWar method fails (call it before StartWar)
		void		StartWar(uint32_t guild_id);
		void		EndWar(uint32_t guild_id);
		void		ReserveWar(uint32_t guild_id, uint8_t type);

		// War points relative
		void		SetWarScoreAgainstTo(uint32_t guild_opponent, int newpoint);
		int			GetWarScoreAgainstTo(uint32_t guild_opponent);

		int			GetLadderPoint() const	{ return m_data.ladder_point; }
		void		SetLadderPoint(int point);

		void		SetWarData(uint32_t iWin, uint32_t iDraw, uint32_t iLoss) { m_data.win = iWin, m_data.draw = iDraw, m_data.loss = iLoss; }

		void		ChangeLadderPoint(int iChange);

	uint32_t	GetGuildWarWinCount() const { return m_data.win; }
	uint32_t	GetGuildWarDrawCount() const { return m_data.draw; }
	uint32_t	GetGuildWarLossCount() const { return m_data.loss; }

		bool		HasLand();

		// GUILD_JOIN_BUG_FIX
		void		Invite( entt::entity inviter, entt::entity invitee );

		void		InviteAccept( entt::entity invitee );

		void		InviteDeny( uint32_t dwPID );
        bool IsInviteTimer(uint32_t pid, ecs::timers::Handle value) const;
#ifdef ADVANCED_GUILD_INFO
		void	WarReward(bool bWinner, bool bDraw);
		void	ChangeTrophies(bool bWinner, bool bDraw);
		int		GetTrophies() const {return m_data.trophies;}
		void	SaveTrophies();
		void	ResetAllStats();
#endif
		// END_OF_GUILD_JOIN_BUG_FIX

	private:
		void		Initialize();

		TGuildData	m_data;

		// GUILD_MEMBER_COUNT_BONUS
		int		m_iMemberCountBonus;
		// END_OF_GUILD_MEMBER_COUNT_BONUS

		// The member rows are entities (ecs::GuildMemberRow); the index is the
		// player id to the row, and the rows go with the guild.
		typedef std::map<uint32_t, entt::entity> TGuildMemberContainer;
		TGuildMemberContainer m_member;
		ecs::GuildMemberRow* MemberRow(uint32_t pid);

		// Online members are held as ECS entities: nothing in the guild code
		// needs the legacy pointer, it only ever asked for the handle.
		typedef std::unordered_set<entt::entity> TGuildMemberOnlineContainer;
		TGuildMemberOnlineContainer m_memberOnline;

		typedef std::set<uint32_t>	TGuildMemberP2POnlineContainer;
		TGuildMemberP2POnlineContainer m_memberP2POnline;

		void LoadGuildData(SQLMsg* pmsg);
		void LoadGuildGradeData(SQLMsg* pmsg);
		void LoadGuildMemberData(SQLMsg* pmsg);

		void __P2PUpdateGrade(SQLMsg* pmsg);

		typedef std::map<uint32_t, TGuildWar> TEnemyGuildContainer;
		TEnemyGuildContainer m_EnemyGuild;

		std::map<uint32_t, uint32_t> m_mapGuildWarEndTime;

		bool	abSkillUsable[GUILD_SKILL_COUNT];

		// GUILD_JOIN_BUG_FIX
		enum GuildJoinErrCode {
			GERR_NONE			= 0,
			GERR_WITHDRAWPENALTY,
			GERR_COMMISSIONPENALTY,
			GERR_ALREADYJOIN,
			GERR_GUILDISFULL,
			GERR_GUILD_IS_IN_WAR,
			GERR_INVITE_LIMIT,
			GERR_MAX
		};

		GuildJoinErrCode	VerifyGuildJoinableCondition( entt::entity invitee );

		typedef std::map< uint32_t, ecs::timers::Handle >	EventMap;
		EventMap	m_GuildInviteEventMap;
		// END_OF_GUILD_JOIN_BUG_FIX
#ifdef ENABLE_GUILD_ATTRIBUTE
	public:
		void GiveGuildBuff(entt::entity character);
		void RemoveGuildBuff(entt::entity character);
#endif
#ifdef ENABLE_NEWSTUFF
	public:
		void SetSkillLevel(uint32_t dwVnum, uint8_t level, uint8_t point = 0);
		uint32_t GetSkillPoint();
		void SetSkillPoint(uint8_t point);
#endif
};


#define ENABLE_NEWGUILDMAKE

#endif
