#include "stdafx.h"
#include <common/stl.h>
#include "constants.h"
#include "packet_info.h"
#include <Core/server_config.h>
#include <item/NativeMoneyWire.hpp>
#include <item/PrivateShopWire.hpp>
#include "../item/TypedWikiSources.hpp"
#include "../social/TypedChatLinks.hpp"

#include <fmt/format.h>
#include <fstream>

static_assert(HEADER_CG_MOUNT_FLIGHT == 221 && HEADER_GC_MOUNT_FLIGHT == 221,
    "Mount flight uses header 221 in both directions");
static_assert(HEADER_CG_TYPED_ITEM_MOVE == 225 && HEADER_GC_TYPED_INVENTORY == 225,
    "Header 225 is reserved for typed inventory traffic");

CPacketInfo::CPacketInfo()
	: m_pCurrentPacket(nullptr), m_dwStartTime(0)
{
}

CPacketInfo::~CPacketInfo()
{
	auto it = m_pPacketMap.begin();
	for ( ; it != m_pPacketMap.end(); ++it) {
		delete it->second;
	}
}

void CPacketInfo::Set(int header, int iSize, const char* c_pszName, bool bSeq)
{
	if (m_pPacketMap.find(header) != m_pPacketMap.end())
		return;

	TPacketElement * element = new TPacketElement;

	element->iSize = iSize;
	element->stName.assign(c_pszName);
	element->iCalled = 0;
	element->dwLoad = 0;

	m_pPacketMap.insert(std::map<int, TPacketElement *>::value_type(header, element));
}

bool CPacketInfo::Get(int header, int * size, const char ** c_ppszName)
{
	std::map<int, TPacketElement *>::iterator it = m_pPacketMap.find(header);

	if (it == m_pPacketMap.end())
		return false;

	*size = it->second->iSize;
	*c_ppszName = it->second->stName.c_str();

	m_pCurrentPacket = it->second;
	return true;
}

TPacketElement * CPacketInfo::GetElement(int header)
{
	std::map<int, TPacketElement *>::iterator it = m_pPacketMap.find(header);

	if (it == m_pPacketMap.end())
		return nullptr;

	return it->second;
}

void CPacketInfo::Start()
{
	assert(m_pCurrentPacket != NULL);
	m_dwStartTime = get_dword_time();
}

void CPacketInfo::End()
{
	++m_pCurrentPacket->iCalled;
	m_pCurrentPacket->dwLoad += get_dword_time() - m_dwStartTime;
}

void CPacketInfo::Log(const char * c_pszFileName)
{
	std::ofstream file(c_pszFileName);

	if (!file)
		return;

	file << "Name             Called     Load       Ratio\n";

	for (const auto& [id, p] : m_pPacketMap)
	{
		const double ratio = p->iCalled != 0 ? static_cast<double>(p->dwLoad) / p->iCalled : 0.0;
		file << fmt::format("{:<16} {:<10} {:<10} {:.2f}\n", p->stName, p->iCalled, p->dwLoad, ratio);
	}
}
///---------------------------------------------------------

CPacketInfoCG::CPacketInfoCG()
{
	//Set(HEADER_CG_TEXT, sizeof(TPacketCGText), "Text", false);
	Set(HEADER_CG_HANDSHAKE, sizeof(TPacketCGHandshake), "Handshake", false);
	Set(HEADER_CG_TIME_SYNC, sizeof(TPacketCGHandshake), "TimeSync", true);
	Set(HEADER_CG_MARK_LOGIN, sizeof(TPacketCGMarkLogin), "MarkLogin", false);
	Set(HEADER_CG_MARK_IDXLIST, sizeof(TPacketCGMarkIDXList), "MarkIdxList", false);
	Set(HEADER_CG_MARK_CRCLIST, sizeof(TPacketCGMarkCRCList), "MarkCrcList", false);
	Set(HEADER_CG_MARK_UPLOAD, sizeof(TPacketCGMarkUpload), "MarkUpload", false);

	Set(HEADER_CG_GUILD_SYMBOL_UPLOAD, sizeof(TPacketCGGuildSymbolUpload), "SymbolUpload", false);
	Set(HEADER_CG_SYMBOL_CRC, sizeof(TPacketCGSymbolCRC), "SymbolCRC", false);
	Set(HEADER_CG_LOGIN, sizeof(TPacketCGLogin), "Login", true);
	Set(HEADER_CG_LOGIN2, sizeof(TPacketCGLogin2), "Login2", true);
	Set(HEADER_CG_LOGIN3, sizeof(TPacketCGLogin3), "Login3", true);

	Set(HEADER_CG_ATTACK, sizeof(TPacketCGAttack), "Attack", true);
	Set(HEADER_CG_CHAT, sizeof(TPacketCGChat), "Chat", true);
	Set(HEADER_CG_WHISPER, sizeof(TPacketCGWhisper), "Whisper", true);

	Set(HEADER_CG_CHARACTER_SELECT, sizeof(TPacketCGPlayerSelect), "Select", true);
	Set(HEADER_CG_CHARACTER_CREATE, sizeof(TPacketCGPlayerCreate), "Create", true);
	Set(HEADER_CG_CHARACTER_DELETE, sizeof(TPacketCGPlayerDelete), "Delete", true);
	Set(HEADER_CG_ENTERGAME, sizeof(TPacketCGEnterGame), "EnterGame", true);

	Set(HEADER_CG_ITEM_USE, sizeof(TPacketCGItemUse), "ItemUse", true);
	Set(HEADER_CG_ITEM_DROP, sizeof(TPacketCGItemDrop), "ItemDrop", true);
	Set(HEADER_CG_ITEM_DROP2, sizeof(TPacketCGItemDrop2), "ItemDrop2", true);
	Set(HEADER_CG_ITEM_DESTROY, sizeof(TPacketCGItemDestroy), "ItemDestroy", true);
	Set(HEADER_CG_ITEM_DIVISION, sizeof(TPacketCGItemDivision), "ItemDivision", true);
	Set(HEADER_CG_ITEM_MOVE, sizeof(TPacketCGItemMove), "ItemMove", true);
#ifdef __ENABLE_EXTEND_INVEN_SYSTEM__
	Set(ENVANTER_BLACK, sizeof(TPacketCGEnvanter), "RetiredInventoryExpansion", true);
#endif
	Set(HEADER_CG_ITEM_PICKUP, sizeof(TPacketCGItemPickup), "ItemPickup", true);

	Set(HEADER_CG_QUICKSLOT_ADD, sizeof(TPacketCGQuickslotAdd), "QuickslotAdd", true);
	Set(HEADER_CG_QUICKSLOT_DEL, sizeof(TPacketCGQuickslotDel), "QuickslotDel", true);
	Set(HEADER_CG_QUICKSLOT_SWAP, sizeof(TPacketCGQuickslotSwap), "QuickslotSwap", true);

	Set(HEADER_CG_SHOP, sizeof(TPacketCGShop), "Shop", true);

	Set(HEADER_CG_ON_CLICK, sizeof(TPacketCGOnClick), "OnClick", true);
	Set(HEADER_CG_EXCHANGE, sizeof(TPacketCGExchange), "Exchange", true);
	Set(HEADER_CG_CHARACTER_POSITION, sizeof(TPacketCGPosition), "Position", true);
	Set(HEADER_CG_SCRIPT_ANSWER, sizeof(TPacketCGScriptAnswer), "ScriptAnswer", true);
	Set(HEADER_CG_SCRIPT_BUTTON, sizeof(TPacketCGScriptButton), "ScriptButton", true);
	Set(HEADER_CG_QUEST_INPUT_STRING, sizeof(TPacketCGQuestInputString), "QuestInputString", true);
	Set(HEADER_CG_QUEST_CONFIRM, sizeof(TPacketCGQuestConfirm), "QuestConfirm", true);

	Set(HEADER_CG_MOVE, sizeof(TPacketCGMove), "Move", true);
    Set(HEADER_CG_MOUNT_FLIGHT, sizeof(TPacketCGMountFlight), "MountFlight", true);
	Set(HEADER_CG_SYNC_POSITION, sizeof(TPacketCGSyncPosition), "SyncPosition", true);

	Set(HEADER_CG_FLY_TARGETING, sizeof(TPacketCGFlyTargeting), "FlyTarget", true);
	Set(HEADER_CG_ADD_FLY_TARGETING, sizeof(TPacketCGFlyTargeting), "AddFlyTarget", true);
	Set(HEADER_CG_SHOOT, sizeof(TPacketCGShoot), "Shoot", true);

	Set(HEADER_CG_USE_SKILL, sizeof(TPacketCGUseSkill), "UseSkill", true);

	Set(HEADER_CG_ITEM_USE_TO_ITEM, sizeof(TPacketCGItemUseToItem), "UseItemToItem", true);
	Set(HEADER_CG_TARGET, sizeof(TPacketCGTarget), "Target", true);
	Set(HEADER_CG_WARP, sizeof(TPacketCGWarp), "Warp", true);
	Set(HEADER_CG_MESSENGER, sizeof(TPacketCGMessenger), "Messenger", true);

	Set(HEADER_CG_PARTY_REMOVE, sizeof(TPacketCGPartyRemove), "PartyRemove", true);
	Set(HEADER_CG_PARTY_INVITE, sizeof(TPacketCGPartyInvite), "PartyInvite", true);
	Set(HEADER_CG_PARTY_INVITE_ANSWER, sizeof(TPacketCGPartyInviteAnswer), "PartyInviteAnswer", true);
	Set(HEADER_CG_PARTY_SET_STATE, sizeof(TPacketCGPartySetState), "PartySetState", true);
	Set(HEADER_CG_PARTY_USE_SKILL, sizeof(TPacketCGPartyUseSkill), "PartyUseSkill", true);
	Set(HEADER_CG_PARTY_PARAMETER, sizeof(TPacketCGPartyParameter), "PartyParam", true);

	Set(HEADER_CG_EMPIRE, sizeof(TPacketCGEmpire), "Empire", true);
	Set(HEADER_CG_SAFEBOX_CHECKOUT, sizeof(TPacketCGSafeboxCheckout), "SafeboxCheckout", true);
	Set(HEADER_CG_SAFEBOX_CHECKIN, sizeof(TPacketCGSafeboxCheckin), "SafeboxCheckin", true);

	Set(HEADER_CG_SAFEBOX_ITEM_MOVE, sizeof(TPacketCGItemMove), "SafeboxItemMove", true);

	Set(HEADER_CG_MOUNT_INVENTORY_CHECKOUT, sizeof(TPacketCGMountInventoryCheckout), "MountInventoryCheckout", true);

	Set(HEADER_CG_MOUNT_INVENTORY_CHECKIN, sizeof(TPacketCGMountInventoryCheckin), "MountInventoryCheckin", true);

	Set(HEADER_CG_MOUNT_INVENTORY_ITEM_MOVE, sizeof(TPacketCGMountInventoryItemMove), "MountInventoryItemMove", true);
	Set(HEADER_CG_TYPED_ITEM_MOVE, sizeof(TPacketCGTypedItemMove), "TypedItemMove", true);
	Set(HEADER_CG_TYPED_STACK_SPLIT, sizeof(TPacketCGTypedStackSplit), "TypedStackSplit", true);
	Set(HEADER_CG_TYPED_ITEM_USE, sizeof(TPacketCGTypedItemUse), "TypedItemUse", true);
	Set(HEADER_CG_TYPED_ITEM_REFINE, sizeof(TPacketCGTypedItemRefine), "TypedItemRefine", true);
    static_assert(HEADER_CG_TYPED_MONEY==auriga::item::NativeMoneyRequestHeader);
    Set(HEADER_CG_TYPED_MONEY,auriga::item::NativeMoneyRequestBodySize,"TypedMoney",true);
    static_assert(HEADER_CG_TYPED_PRIVATE_SHOP==auriga::item::PrivateShopRequestHeader);
    Set(HEADER_CG_TYPED_PRIVATE_SHOP,auriga::item::PrivateShopRequestMin,"TypedPrivateShop",true);
	Set(HEADER_CG_TYPED_ITEM_DROP, sizeof(TPacketCGTypedItemDrop), "TypedItemDrop", true);
	Set(HEADER_CG_TYPED_SHOP, sizeof(TPacketCGTypedShop), "TypedShop", true);
	Set(HEADER_CG_TYPED_TRADE, sizeof(TPacketCGTypedTrade), "TypedTrade", true);
	Set(HEADER_CG_TYPED_CRAFT, sizeof(TPacketCGTypedCraft), "TypedCraft", true);
    Set(HEADER_CG_TYPED_STONE_EXCHANGE, sizeof(TPacketCGTypedStoneExchange), "TypedStoneExchange", true);
    Set(HEADER_CG_TYPED_ITEM_MISSION, sizeof(TPacketCGTypedItemMission), "TypedItemMission", true);
    Set(HEADER_CG_TYPED_CONTAINER_OPENING, sizeof(TPacketCGTypedContainerOpening), "TypedContainerOpening", true);
    Set(HEADER_CG_TYPED_TOKEN_REDEMPTION, sizeof(TPacketCGTypedTokenRedemption), "TypedTokenRedemption", true);
    Set(HEADER_CG_TYPED_SOCKET_MAINTENANCE, sizeof(TPacketCGTypedSocketMaintenance), "TypedSocketMaintenance", true);
    Set(HEADER_CG_TYPED_SPECIAL_BONUSES, 28, "TypedSpecialBonuses", true);
    Set(HEADER_CG_TYPED_STORAGE,57,"TypedStorage",true);
    Set(HEADER_CG_TYPED_MISSION, 216, "TypedMission", true);
    Set(HEADER_CG_TYPED_FORGE,58,"TypedForge",true);
    Set(HEADER_CG_TYPED_WIKI_SOURCES, TypedWikiSourcesRequestSize, "TypedWikiSources", true);
    Set(HEADER_CG_TYPED_WIKI_LOOT, TypedWikiLootRequestSize, "TypedWikiLoot", true);
    Set(HEADER_CG_TYPED_WIKI_REFINES, TypedWikiRefinesRequestSize, "TypedWikiRefines", true);
    Set(HEADER_CG_TYPED_WIKI_CATALOG, TypedWikiCatalogRequestSize, "TypedWikiCatalog", true);
    Set(HEADER_CG_TYPED_CHAT_ITEM, TypedChatItemRequestSize, "TypedChatItem", true);
    Set(HEADER_CG_TYPED_WIKI_PREVIEW, TypedWikiPreviewRequestSize, "TypedWikiPreview", true);
    Set(HEADER_CG_TYPED_SOUL, 28, "TypedSpecialBonuses", true);
    Set(HEADER_CG_TYPED_ATTRIBUTES, sizeof(TPacketCGTypedAttributes), "TypedAttributes", true);
    Set(HEADER_CG_TYPED_EFFECTS,sizeof(TPacketCGTypedRecovery),"TypedEffects",true);
    Set(HEADER_CG_TYPED_POLYMORPH, sizeof(TPacketCGTypedRecovery), "TypedPolymorph", true);
    Set(HEADER_CG_TYPED_COMPANION, sizeof(TPacketCGTypedCompanion), "TypedCompanion", true);
    Set(HEADER_CG_TYPED_PET_HATCH, sizeof(TPacketCGTypedPetHatch), "TypedPetHatch", true);
    Set(HEADER_CG_TYPED_FISH, sizeof(TPacketCGTypedRecovery), "TypedFishProcessing", true);
    Set(HEADER_CG_TYPED_BOOKS, sizeof(TPacketCGTypedRecovery), "TypedBooks", true);
    Set(HEADER_CG_TYPED_RECOVERY, sizeof(TPacketCGTypedRecovery), "TypedRecovery", true);


	Set(HEADER_CG_WIKI_RETIRED, 14, "RetiredWiki", true);
	Set(HEADER_CG_GUILD, sizeof(TPacketCGGuild), "Guild", true);
	Set(HEADER_CG_ANSWER_MAKE_GUILD, sizeof(TPacketCGAnswerMakeGuild), "AnswerMakeGuild", true);

	Set(HEADER_CG_FISHING, sizeof(TPacketCGFishing), "Fishing", true);
	Set(HEADER_CG_ITEM_GIVE, sizeof(TPacketCGGiveItem), "ItemGive", true);
	Set(HEADER_CG_HACK, sizeof(TPacketCGHack), "Hack", true);

#ifdef __NEWPET_SYSTEM__
	// Frame the retired packet so the legacy item boundary can reject it.
	Set(HEADER_CG_PetSetName, sizeof(TPacketCGRequestPetName), "RetiredPetHatch", true);
#endif

	Set(HEADER_CG_MYSHOP, sizeof(TPacketCGMyShop), "MyShop", true);
	Set(HEADER_CG_REFINE, sizeof(TPacketCGRefine), "Refine", true);
	Set(HEADER_CG_CHANGE_NAME, sizeof(TPacketCGChangeName), "ChangeName", true);

	Set(HEADER_CG_CLIENT_VERSION, sizeof(TPacketCGClientVersion), "Version", true);
	Set(HEADER_CG_CLIENT_VERSION2, sizeof(TPacketCGClientVersion2), "Version", true);
	Set(HEADER_CG_PONG, sizeof(uint8_t), "Pong", true);
	Set(HEADER_CG_MALL_CHECKOUT, sizeof(TPacketCGSafeboxCheckout), "MallCheckout", true);

	Set(HEADER_CG_SCRIPT_SELECT_ITEM, sizeof(TPacketCGScriptSelectItem), "ScriptSelectItem", true);

	Set(HEADER_CG_STATE_CHECKER, sizeof(uint8_t), "ServerStateCheck", false);

#if defined(__SLOT_MACHINE_SYSTEM__)
	Set(HEADER_CG_SLOT_MACHINE, sizeof(TPacketCGSlotMachine), "SlotMachine", true);
#endif


#ifdef __SKILL_COLOR_SYSTEM__
	Set(HEADER_CG_SKILL_COLOR, sizeof(TPacketCGSkillColor), "ChangeSkillColor", true);
#endif
#ifdef ENABLE_OPENSHOP_PACKET
	Set(HEADER_CG_OPENSHOP, sizeof(TPacketOpenShop), "OpenShop", true);
#endif


#ifdef ENABLE_ACCE_SYSTEM
	Set(HEADER_CG_ACCE, sizeof(TPacketAcce), "Acce", true);
#endif

#ifdef ENABLE_SWITCHBOT
	Set(HEADER_CG_SWITCHBOT, sizeof(TPacketGCSwitchbot), "Switchbot", true);
#endif

#ifdef __SEND_TARGET_INFO__
	Set(HEADER_CG_TARGET_INFO_LOAD, sizeof(TPacketCGTargetInfoLoad), "TargetInfoLoad", true);
#endif

#ifdef ENABLE_MULTI_LANGUAGE
	Set(HEADER_CG_CHANGE_LANGUAGE,	sizeof(TPacketChangeLanguage),	"ChangeLanguage",	false);
	Set(HEADER_CG_REQUEST_LANGUAGE,	sizeof(TPacketRequestLang), "RequestLang", false);
#endif

#ifdef ENABLE_MAP_TELEPORTER
	Set(HEADER_CG_MAP_TELEPORTER, sizeof(TPacketCGMapTeleporter), "MapTeleporter", true);
#endif

#ifdef ENABLE_CUBE_RENEWAL_WORLDARD
	Set(HEADER_CG_CUBE_RENEWAL, sizeof(TPacketCGCubeRenewalSend), "RetiredCubeRenewal", true);
#endif
#ifdef ENABLE_WHISPER_ADMIN_SYSTEM
	Set(HEADER_CG_WHISPER_ADMIN, sizeof(TPacketCGWhisperAdmin), "TPacketCGWhisperAdmin", true);
#endif
#ifdef ENABLE_NEW_FISHING_SYSTEM
	Set(HEADER_CG_FISHING_NEW, sizeof(TPacketFishingNew), "PacketFishingNew", true);
#endif
#if defined(ENABLE_CHRISTMAS_WHEEL_OF_DESTINY)
		Set(HEADER_CG_WHEEL_DESTINY, sizeof(TPacketCGWheelDestiny), "WheelDestiny", true);
#endif

}

CPacketInfoCG::~CPacketInfoCG()
{
	Log(auriga::config::LogPath("packets").string().c_str());
}

////////////////////////////////////////////////////////////////////////////////
CPacketInfoGG::CPacketInfoGG()
{
	Set(HEADER_GG_COLLECTION_CHANGED, sizeof(TPacketGGCollectionChanged), "CollectionChanged", false);
	Set(HEADER_GG_SETUP,		sizeof(TPacketGGSetup),		"Setup", false);
	Set(HEADER_GG_LOGIN,		sizeof(TPacketGGLogin),		"Login", false);
	Set(HEADER_GG_LOGOUT,		sizeof(TPacketGGLogout),	"Logout", false);
	Set(HEADER_GG_RELAY,		sizeof(TPacketGGRelay),		"Relay", false);
	Set(HEADER_GG_NOTICE,		sizeof(TPacketGGNotice),	"Notice", false);
#ifdef ENABLE_FULL_NOTICE
	Set(HEADER_GG_BIG_NOTICE,	sizeof(TPacketGGNotice),	"BigNotice", false);
#endif
	Set(HEADER_GG_SHUTDOWN,		sizeof(TPacketGGShutdown),	"Shutdown", false);
	Set(HEADER_GG_GUILD,		sizeof(TPacketGGGuild),		"Guild", false);
	Set(HEADER_GG_SHOUT,		sizeof(TPacketGGShout),		"Shout", false);
	Set(HEADER_GG_DISCONNECT,	    	sizeof(TPacketGGDisconnect),	"Disconnect", false);
	Set(HEADER_GG_MESSENGER_ADD,	sizeof(TPacketGGMessenger),	"MessengerAdd", false);
	Set(HEADER_GG_MESSENGER_REMOVE,	sizeof(TPacketGGMessenger),	"MessengerRemove", false);
	Set(HEADER_GG_FIND_POSITION,	sizeof(TPacketGGFindPosition),	"FindPosition", false);
	Set(HEADER_GG_WARP_CHARACTER,	sizeof(TPacketGGWarpCharacter),	"WarpCharacter", false);

	Set(HEADER_GG_GUILD_WAR_ZONE_MAP_INDEX, sizeof(TPacketGGGuildWarMapIndex), "GuildWarMapIndex", false);
	Set(HEADER_GG_TRANSFER,		sizeof(TPacketGGTransfer),	"Transfer", false);
	Set(HEADER_GG_RELOAD_CRC_LIST,	sizeof(uint8_t),			"ReloadCRCList", false);
	Set(HEADER_GG_CHECK_CLIENT_VERSION, sizeof(uint8_t),			"CheckClientVersion", false);
	Set(HEADER_GG_LOGIN_PING,		sizeof(TPacketGGLoginPing),	"LoginPing", false);

	// BLOCK_CHAT
	Set(HEADER_GG_BLOCK_CHAT,		sizeof(TPacketGGBlockChat),	"BlockChat", false);
	// END_OF_BLOCK_CHAT
#ifdef ENABLE_WHISPER_ADMIN_SYSTEM
	Set(HEADER_GG_WHISPER_SYSTEM,		sizeof(TPacketGGWhisperSystem),	"TPacketGGWhisperSystem", false);
#endif
	Set(HEADER_GG_CHECK_AWAKENESS,		sizeof(TPacketGGCheckAwakeness),	"CheckAwakeness",		false);
#ifdef ENABLE_SWITCHBOT
	Set(HEADER_GG_SWITCHBOT, sizeof(TPacketGGSwitchbot), "Switchbot", false);
#endif
#ifdef TEXTS_IMPROVEMENT
	Set(HEADER_GG_CHAT_NEW, sizeof(TPacketGGChatNew), "ChatNew", false);
#endif
	Set(HEADER_GG_PING, sizeof(TPacketGGPing), "Ping", false);
	Set(HEADER_GG_PONG, sizeof(TPacketGGPong), "Pong", false);
	Set(HEADER_GG_AUTH, sizeof(TPacketGGAuth), "Auth", false);
	Set(HEADER_GG_AUTH_RESULT, sizeof(TPacketGGAuthResult), "AuthResult", false);
	Set(HEADER_GG_AUTH_CHALLENGE, sizeof(TPacketGGAuthChallenge), "AuthChallenge", false);
	Set(HEADER_GG_TYPED_ITEM_REFRESH, sizeof(TPacketGGTypedItemRefresh), "TypedItemRefresh", false);
}

CPacketInfoGG::~CPacketInfoGG()
{
	Log(auriga::config::LogPath("p2p-packets").string().c_str());
}

