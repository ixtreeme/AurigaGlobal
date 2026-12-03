#pragma once
#include <entt/entity/fwd.hpp>
#include <item/PersistentItems.hpp>
#include <map>
#include "../../quest/quest_source.h"
#include <string>
#include <string_view>
#include <nlohmann/json_fwd.hpp>

namespace NativeDungeon {
// Activated by a reviewed native_dungeons.json in data_path. A changed source
// is a boot/reload error, never an implicit second implementation of a run.
std::map<std::string,std::string> PrepareQuestFiles(const std::map<std::string,std::string>&);
bool Enabled();
void ValidateLuaOwners(const quest::source::Catalog&);
const nlohmann::json& Catalog();
void OnLogin(entt::entity);
void OnLogout(entt::entity);
void OnKill(entt::entity,entt::entity);
bool OnNpcClick(entt::entity,entt::entity);
bool OnItemUse(entt::entity,const auriga::item::PersistentItem&,const auriga::item::ItemCatalog&);
bool Answer(entt::entity,std::string_view nonce,std::string_view choice);
void Tick();
}
