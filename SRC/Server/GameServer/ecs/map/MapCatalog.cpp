#include "MapCatalog.hpp"
#include <limits>
#include <stdexcept>

namespace ecs::map {
void Catalog::Owner() const {
    if (owner_ != std::this_thread::get_id()) throw std::logic_error("map catalog accessed outside owner thread");
}
entt::entity Catalog::Ensure(int32_t index) {
    if (index <= 0) throw std::invalid_argument("invalid map metadata index");
    auto it = index_.find(index); if (it != index_.end()) return it->second;
    auto entity = registry_.create();
    try { index_.emplace(index, entity); }
    catch (...) { registry_.destroy(entity); throw; }
    return entity;
}
bool Catalog::ValidGeometry(const Geometry& g) {
    return g.width > 0 && g.height > 0 && g.cellScale > 0 &&
        int64_t(g.baseX) + g.width <= std::numeric_limits<int32_t>::max() &&
        int64_t(g.baseY) + g.height <= std::numeric_limits<int32_t>::max();
}
bool Catalog::Define(Definition definition) {
    Owner();
    if (definition.index <= 0 || definition.index >= 10000 || definition.name.empty() ||
        !ValidGeometry(definition.geometry) || Get<Definition>(definition.index)) return false;
    order_.reserve(order_.size() + 1);
    const bool created = !index_.contains(definition.index);
    const auto index = definition.index; auto entity = Ensure(index);
    try { registry_.emplace<Definition>(entity, std::move(definition)); }
    catch (...) { if (created) { index_.erase(index); registry_.destroy(entity); } throw; }
    order_.push_back(entity); return true;
}
const Definition* Catalog::Region(int32_t index) const { Owner(); return Get<Definition>(index); }
const Definition* Catalog::FindExact(const std::string& name) const {
    Owner(); for (auto entity : order_) { const auto& d = registry_.get<Definition>(entity); if (d.name == name) return &d; }
    return nullptr;
}
const Definition* Catalog::FindPartial(const std::string& name) const {
    Owner(); if (name.empty()) return nullptr;
    for (auto entity : order_) { const auto& d = registry_.get<Definition>(entity); if (d.name.find(name) != std::string::npos) return &d; }
    return nullptr;
}
const Definition* Catalog::At(int32_t x, int32_t y) const {
    Owner(); for (auto entity : order_) {
        const auto& d = registry_.get<Definition>(entity);
        if (x >= d.MinX() && y >= d.MinY() && x < d.MaxX() && y < d.MaxY()) return &d;
    }
    return nullptr;
}
int32_t Catalog::IndexAt(int32_t x, int32_t y) const { const auto* d = At(x, y); return d ? d->index : 0; }
size_t Catalog::DefinitionCount() const { Owner(); return order_.size(); }
size_t Catalog::RecordCount() const { Owner(); return index_.size(); }
bool Catalog::AddArea(int32_t index, std::string name, Area area) {
    Owner(); auto entity = Ensure(index);
    return registry_.get_or_emplace<DungeonAreas>(entity).values.emplace(std::move(name), area).second;
}
const std::map<std::string, Area>& Catalog::Areas(int32_t index) const {
    Owner(); static const std::map<std::string, Area> empty;
    const auto* areas = Get<DungeonAreas>(index); return areas ? areas->values : empty;
}
void Catalog::AddNpc(int32_t index, uint8_t type, uint32_t name, int32_t x, int32_t y) {
    Owner(); registry_.get_or_emplace<NpcAtlas>(Ensure(index)).values.push_back({type, name, {}, x, y, 0});
}
void Catalog::AddNpc(int32_t index, uint8_t type, const char* name, int32_t x, int32_t y) {
    Owner(); registry_.get_or_emplace<NpcAtlas>(Ensure(index)).values.push_back({type, 0, name ? name : "", x, y, 0});
}
void Catalog::AddBoss(int32_t index, uint8_t type, uint32_t name, int32_t x, int32_t y, int32_t time) {
    Owner(); registry_.get_or_emplace<BossAtlas>(Ensure(index)).values.push_back({type, name, {}, x, y, time});
}
void Catalog::AddBoss(int32_t index, uint8_t type, const char* name, int32_t x, int32_t y, int32_t time) {
    Owner(); registry_.get_or_emplace<BossAtlas>(Ensure(index)).values.push_back({type, 0, name ? name : "", x, y, time});
}
const std::vector<AtlasMarker>& Catalog::Npcs(int32_t index) const {
    Owner(); static const std::vector<AtlasMarker> empty;
    const auto* rows = Get<NpcAtlas>(index); return rows ? rows->values : empty;
}
const std::vector<AtlasMarker>& Catalog::Bosses(int32_t index) const {
    Owner(); static const std::vector<AtlasMarker> empty;
    const auto* rows = Get<BossAtlas>(index); return rows ? rows->values : empty;
}
bool Catalog::SetRestart(int32_t index, int empire, Point cells) {
    Owner(); if (index <= 0 || empire < 0 || empire > 3) return false;
    auto entity = Ensure(index); if (registry_.all_of<Restart>(entity)) return false;
    registry_.emplace<Restart>(entity, uint8_t(empire), cells); return true;
}
bool Catalog::Scale(Point cells, Point& world) {
    const auto fits = [](int64_t value) { return value >= std::numeric_limits<int32_t>::min() && value <= std::numeric_limits<int32_t>::max(); };
    if (!fits(int64_t(cells.x) * 100) || !fits(int64_t(cells.y) * 100) || !fits(int64_t(cells.z) * 100)) return false;
    world = {int32_t(int64_t(cells.x) * 100), int32_t(int64_t(cells.y) * 100), int32_t(int64_t(cells.z) * 100)}; return true;
}
bool Catalog::RetireInstance(int32_t index) {
    Owner(); if (index < 10000) return false;
    auto it = index_.find(index); if (it == index_.end()) return false;
    registry_.destroy(it->second); index_.erase(it); return true;
}
uint8_t Catalog::Empire(int32_t index) const {
    Owner();
    if ((index >= 1 && index <= 20) || index == 184 || index == 185 || index == 190) return 1;
    if ((index >= 21 && index <= 40) || index == 186 || index == 187 || index == 191) return 2;
    if ((index >= 41 && index <= 60) || index == 188 || index == 189 || index == 192) return 3;
    return 0;
}
}
