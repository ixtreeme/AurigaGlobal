#include "stdafx.h"
#include "TypedItemOps.hpp"
#include "ItemCatalogRuntime.hpp"
#include "ItemStore.hpp"
#include "../command/cmd.h"
#include "../core/packet.h"
#include "../core/buffer_manager.h"
#include "../ecs/systems/PlayerRuntimeSystem.hpp"
#include "../entity/char_manager.h"
#include "../network/desc.h"
#include <Core/Logging.hpp>
#include <nlohmann/json.hpp>
#include <item/WikiItemFamilies.hpp>
#include <charconv>
#include <chrono>
#include <sstream>

namespace
{
namespace items = auriga::item;
using Json = nlohmann::json;
struct GmItemSession
{
    std::chrono::steady_clock::time_point nextRead{};
    std::uint32_t lastGrant = 0;
    std::string lastPayload, lastStatus;
};

// Reuse the reliable command-chat envelope, with a bounded JSON payload. The
// ordinary 512-byte chat formatter would silently truncate catalog metadata.
void Reply(entt::entity character, std::string_view op, std::uint32_t request, std::string_view status, Json body = Json::object())
{
    auto* desc = ecs::PlayerRuntime::GetDesc(character);
    if (!desc) return;
    body["op"] = op; body["id"] = request; body["status"] = status; body["version"] = 1;
    std::string text = "gm_items " + body.dump();
    if (text.size() > 60000) { Reply(character, op, request, "too_large"); return; }
    packet_chat header{};
    header.header = HEADER_GC_CHAT;
    header.size = static_cast<std::uint16_t>(sizeof(header) + text.size());
    header.type = CHAT_TYPE_COMMAND; header.bEmpire = desc->GetEmpire();
    TEMP_BUFFER buffer;
    buffer.write(&header, sizeof(header)); buffer.write(text.data(), text.size());
    desc->Packet(buffer.read_peek(), buffer.size());
}
template<class T> bool Number(std::string_view text, T& out)
{
    const auto parsed = std::from_chars(text.data(), text.data() + text.size(), out);
    return !text.empty() && parsed.ec == std::errc{} && parsed.ptr == text.data() + text.size();
}
std::vector<std::string> Split(std::string_view text, char delimiter)
{
    std::vector<std::string> result;
    std::istringstream input{std::string(text)}; std::string token;
    while (std::getline(input, token, delimiter)) result.push_back(token);
    return result;
}
std::vector<std::uint16_t> Levels(const items::ItemCatalog& c, const items::ItemCatalogEntry& entry)
{
    std::vector<std::uint16_t> levels;
    const auto* profile = c.FindRefinement(entry.base.refinementProfile);
    if (profile) for (const auto& level : profile->Data().levels)
        if (const auto* rule = c.FindDefinitionRules(entry.base.key, level.level); !rule || rule->available) levels.push_back(level.level);
    return levels;
}
bool Grantable(const items::ItemCatalog& c, const items::ItemCatalogEntry& entry)
{
    if (entry.base.retired || !items::SupportsPersistentGrant(c, entry) ||
        c.CurrencyMode(entry.base.key) == items::CurrencyTokenMode::DynamicGold) return false;
    // These are completed by dedicated pet lifecycle operations, not issuance.
    const auto* quest = std::get_if<items::ItemQuestRow>(&entry.category);
    return !(quest && quest->groupCode == items::PetChoiceGroup) && !entry.base.contentCode.starts_with(items::WornTimePetPrefix) && !Levels(c, entry).empty();
}
void Catalog(entt::entity character, std::uint32_t id, const items::ItemCatalog& catalog,
    std::uint16_t category, std::uint32_t local)
{
    Json rows = Json::array(); bool more = false;
    // Share the Wiki's explicit recipe-based identity, including imported x10-x13 states.
    const auto families = items::WikiItemFamilies(catalog);
    auto cursor = items::ItemKey::Create(category, local);
    auto it = cursor ? catalog.Entries().upper_bound(*cursor) : catalog.Entries().begin();
    for (; it != catalog.Entries().end(); ++it)
    {
        const auto& [key, entry] = *it;
        if (!Grantable(catalog, entry)) continue;
        if (rows.size() == 64) { more = true; break; }
        rows.push_back({{"category", static_cast<unsigned>(key.Category())}, {"local", key.LocalId()},
            {"code", entry.base.contentCode}, {"name", entry.base.nameKey}, {"icon", entry.base.iconAsset},
            {"stack", entry.base.maxStack}, {"levels", Levels(catalog, entry)},
            {"familyCategory", static_cast<unsigned>(families.at(key).Category())}, {"familyLocal", families.at(key).LocalId()}});
    }
    Reply(character, "list", id, "ready", {{"revision", std::to_string(catalog.Revision())}, {"more", more}, {"items", std::move(rows)}});
}
void Profile(entt::entity character, std::uint32_t id, const items::ItemCatalog& catalog, items::ItemKey key)
{
    const auto* entry = catalog.Find(key);
    if (!entry || !Grantable(catalog, *entry)) { Reply(character, "profile", id, "invalid"); return; }
    Json choices = Json::array(); std::array<unsigned,3> capacities{};
    if (entry->base.maxStack == 1) if (const auto* profile = catalog.FindItemAttributes(key))
    {
        for (const auto& group : profile->groups) capacities[static_cast<unsigned>(group.pool) - 1] = group.capacity;
        for (const auto& candidate : profile->candidates)
        {
            const auto* definition = items::FindBonusDefinition(candidate.bonus);
            if (!definition) continue;
            Json values = Json::array();
            for (const auto& value : candidate.values)
                if (std::ranges::none_of(values, [&](const Json& old) { return old == std::to_string(value.value); })) values.push_back(std::to_string(value.value));
            choices.push_back({{"pool", static_cast<unsigned>(candidate.pool)}, {"bonus", static_cast<unsigned>(candidate.bonus)},
                {"name", definition->displayKey}, {"unit", static_cast<unsigned>(definition->unit)}, {"values", std::move(values)}});
        }
    }
    std::string sockets = "none"; unsigned capacity = 0; Json stones = Json::array();
    if (entry->base.maxStack == 1 && items::ValidateEquipmentStoneSockets(catalog, key, {}))
    {
        sockets = "stone"; capacity = 3;
        const auto mask = std::holds_alternative<items::ItemWeaponRow>(entry->category) ? 1 : 2;
        for (const auto& [stoneKey, stoneEntry] : catalog.Entries())
            if (const auto* stone = std::get_if<items::ItemSocketStoneRow>(&stoneEntry.category);
                stone && stone->kind == items::SocketStoneKind::Insertable && (stone->allowedTargets & mask) && Grantable(catalog, stoneEntry))
                stones.push_back({{"category", static_cast<unsigned>(stoneKey.Category())}, {"local", stoneKey.LocalId()},
                    {"code", stoneEntry.base.contentCode}, {"name", stoneEntry.base.nameKey}, {"levels", Levels(catalog, stoneEntry)}});
    }
    else if (const auto* accessory = std::get_if<items::ItemAccessoryRow>(&entry->category); accessory && accessory->socketProfile)
    {
        sockets = "accessory"; capacity = catalog.FindAccessorySocket(*accessory->socketProfile)->Data().maxGrade;
    }
    Reply(character, "profile", id, "ready", {{"revision", std::to_string(catalog.Revision())},
        {"category", static_cast<unsigned>(key.Category())}, {"local", key.LocalId()}, {"capacities", capacities},
        {"choices", std::move(choices)}, {"sockets", sockets}, {"capacity", capacity}, {"stones", std::move(stones)}});
}
bool Options(const items::ItemCatalog& c, items::ItemKey key, const std::vector<std::string>& tokens, items::GmItemCustomization& options)
{
    // grant id revision category local count level overrideAttributes + 8 slots
    // + socket mode + 3 socket tokens. Fixed arity rejects partial requests.
    if (tokens.size() != 21 || (tokens[8] != "0" && tokens[8] != "1")) return false;
    if (tokens[8] == "1") options.attributes = items::InstanceAttributes{};
    for (unsigned slot = 0; slot < 8; ++slot)
    {
        if (tokens[9 + slot] == "-") continue;
        if (!options.attributes) return false;
        const auto pair = Split(tokens[9 + slot], ':'); std::uint32_t bonus = 0; std::int64_t value = 0;
        if (pair.size() != 2 || !Number(pair[0], bonus) || !Number(pair[1], value)) return false;
        options.attributes->slots[slot] = items::BonusEntry{static_cast<items::BonusId>(bonus), value};
    }
    const auto& mode = tokens[17];
    if (mode == "0") return tokens[18] == "-" && tokens[19] == "-" && tokens[20] == "-";
    if (mode == "1")
    {
        options.stones = std::array<items::StoneSocketSlot,3>{};
        for (unsigned slot = 0; slot < 3; ++slot)
        {
            const auto& text = tokens[18 + slot]; auto& state = (*options.stones)[slot];
            if (text == "0") continue;
            if (text == "1" || text == "2") { state = {items::StoneSocketState::Empty, static_cast<std::uint8_t>(text == "1" ? 1 : 2)}; continue; }
            if (text == "b") { state = {items::StoneSocketState::Broken, 1}; continue; }
            const auto parts = Split(text, ':'); std::uint16_t category = 0, level = 0; std::uint32_t local = 0;
            if (parts.size() != 3 || !Number(parts[0], category) || !Number(parts[1], local) || !Number(parts[2], level)) return false;
            const auto stone = items::ItemKey::Create(category, local); if (!stone) return false;
            state = {items::StoneSocketState::Occupied, 2, *stone, level};
        }
    }
    else if (mode == "2")
    {
        std::uint8_t capacity = 0, grade = 0;
        if (!Number(tokens[18], capacity) || !Number(tokens[19], grade) || tokens[20] != "-") return false;
        const auto* entry = c.Find(key); const auto* row = entry ? std::get_if<items::ItemAccessoryRow>(&entry->category) : nullptr;
        const auto* profile = row && row->socketProfile ? c.FindAccessorySocket(*row->socketProfile) : nullptr;
        const auto* rules = profile ? profile->FindGrade(grade) : nullptr; if (!rules) return false;
        options.accessory = items::AccessorySocketState{capacity, grade, grade ? rules->durationMs : 0};
    }
    else return false;
    return items::ValidateGmItemCustomization(c, key, options);
}
}

ACMD(do_gm_items)
{
    std::vector<std::string> tokens; std::istringstream input(argument); std::string token;
    while (input >> token) tokens.push_back(token);
    std::uint32_t id = 0;
    if (tokens.size() < 3 || tokens[0] != "1" || !Number(tokens[2], id) || !id) return;
    const auto& op = tokens[1];
    // Always use the actual privilege level, including on test servers where
    // IsGM() intentionally permits ordinary players for unrelated commands.
    if (ecs::PlayerRuntime::GetGMLevel(character) < GM_HIGH_WIZARD) { Reply(character, op, id, "denied"); return; }
    if (op == "access") { Reply(character, op, id, "ready"); return; }
    auto& session = g_registry.get_or_emplace<GmItemSession>(character);
    const auto catalog = items::runtime::CurrentCatalog();
    if (!catalog) { Reply(character, op, id, "unavailable"); return; }
    std::uint64_t revision = 0; std::uint16_t category = 0; std::uint32_t local = 0;
    if (tokens.size() < 6 || !Number(tokens[3], revision) || !Number(tokens[4], category) || !Number(tokens[5], local)) { Reply(character, op, id, "invalid"); return; }
    if ((revision && revision != catalog->Revision()) || (op != "list" && !revision)) { Reply(character, op, id, "changed"); return; }
    if (op == "list" || op == "profile")
    {
        const auto now = std::chrono::steady_clock::now();
        if (now < session.nextRead) { Reply(character, op, id, "busy"); return; }
        session.nextRead = now + std::chrono::milliseconds(25);
        if (tokens.size() != 6 || ((category == 0) != (local == 0))) { Reply(character, op, id, "invalid"); return; }
        if (op == "list") Catalog(character, id, *catalog, category, local);
        else if (const auto key = items::ItemKey::Create(category, local)) Profile(character, id, *catalog, *key);
        else Reply(character, op, id, "invalid");
        return;
    }
    if (op != "grant") { Reply(character, op, id, "invalid"); return; }
    if (id <= session.lastGrant)
    {
        Reply(character, op, id, id == session.lastGrant && session.lastPayload == argument ? session.lastStatus : "stale"); return;
    }
    if (session.lastStatus == "pending") { Reply(character, op, id, "busy"); return; }
    const auto key = items::ItemKey::Create(category, local); std::uint32_t count = 0; std::uint16_t level = 0;
    items::GmItemCustomization options;
    if (!key || tokens.size() != 21 || !Number(tokens[6], count) || !Number(tokens[7], level) || !count || count > 10000 ||
        !catalog->Find(*key) || !Grantable(*catalog, *catalog->Find(*key)) || !Options(*catalog, *key, tokens, options))
    { Reply(character, op, id, "invalid"); return; }
    session.lastGrant = id; session.lastPayload = argument; session.lastStatus = "pending";
    const auto pid = ecs::PlayerRuntime::GetPlayerID(character);
    const auto* login = g_registry.try_get<ecs::TypedItemLogin>(character); const auto loginToken = login ? login->token : 0;
    const auto result = RequestTypedGmItemGrant(character, items::ItemGrant{*key, level, count}, options,
        [pid, loginToken, id](bool written) {
            const auto entity = CHARACTER_MANAGER::instance().FindEntityByPID(pid);
            const auto* current = g_registry.valid(entity) ? g_registry.try_get<ecs::TypedItemLogin>(entity) : nullptr;
            if (!current || current->token != loginToken) return;
            auto* state = g_registry.try_get<GmItemSession>(entity); if (!state || state->lastGrant != id) return;
            state->lastStatus = written ? "success" : "failed";
            Reply(entity, "grant", id, state->lastStatus);
        });
    if (!result)
    {
        session.lastStatus = result.error() == TypedGrantRefusal::NoRoom ? "no_room" : result.error() == TypedGrantRefusal::Busy ? "busy" :
            result.error() == TypedGrantRefusal::NotEnabled ? "unavailable" : result.error() == TypedGrantRefusal::NoIds ? "no_ids" : "invalid";
        Reply(character, op, id, session.lastStatus); return;
    }
    LOG_INFO("GM_ITEM_GRANT pid {} request {} item {}:{} count {} level {} attributes {} stones {} accessory {}", pid, id,
        category, local, count, level, options.attributes.has_value(), options.stones.has_value(), options.accessory.has_value());
    Reply(character, op, id, "pending");
}
