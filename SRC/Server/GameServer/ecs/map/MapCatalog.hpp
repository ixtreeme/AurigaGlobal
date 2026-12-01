#pragma once
#include "MapMetadata.hpp"
#include <entt/entt.hpp>
#include <thread>
#include <unordered_map>

namespace ecs::map {
// Definitions include remote/unhosted maps. Simulation instances live in Runtime.
// All live access is owner-thread-only; consumers borrow stable immutable rows.
class Catalog {
public:
    Catalog() : owner_(std::this_thread::get_id()) {}
    Catalog(const Catalog&) = delete;
    Catalog& operator=(const Catalog&) = delete;
    bool Define(Definition definition);
    const Definition* Region(int32_t index) const;
    const Definition* FindExact(const std::string& name) const;
    const Definition* FindPartial(const std::string& name) const;
    const Definition* At(int32_t x, int32_t y) const;
    int32_t IndexAt(int32_t x, int32_t y) const;
    size_t DefinitionCount() const;
    size_t RecordCount() const;
    bool AddArea(int32_t index, std::string name, Area area);
    const std::map<std::string, Area>& Areas(int32_t index) const;
    void AddNpc(int32_t index, uint8_t type, uint32_t name, int32_t x, int32_t y);
    void AddNpc(int32_t index, uint8_t type, const char* name, int32_t x, int32_t y);
    void AddBoss(int32_t index, uint8_t type, uint32_t name, int32_t x, int32_t y, int32_t time);
    void AddBoss(int32_t index, uint8_t type, const char* name, int32_t x, int32_t y, int32_t time);
    const std::vector<AtlasMarker>& Npcs(int32_t index) const;
    const std::vector<AtlasMarker>& Bosses(int32_t index) const;
    bool SetRestart(int32_t index, int empire, Point cells);
    bool RetireInstance(int32_t index);
    uint8_t Empire(int32_t index) const;

    template<class P> bool Spawn(int32_t index, P& out) const {
        const auto* region = Region(TemplateIndex(index));
        if (!region) return false;
        Write(out, {region->geometry.spawnX, region->geometry.spawnY, region->geometry.spawnZ}); return true;
    }
    template<class P> bool SpawnAt(int32_t x, int32_t y, P& out) const {
        const auto* region = At(x, y); return region && Spawn(region->index, out);
    }
    template<class P> bool Recall(int32_t index, uint8_t empire, P& out) const {
        Owner(); index = TemplateIndex(index);
        if (const auto* restart = Get<Restart>(index); restart && restart->empire == empire &&
            (restart->cells.x || restart->cells.y || restart->cells.z)) {
            Point position;
            if (Scale(restart->cells, position)) { Write(out, position); return true; }
        }
        const auto* region = Region(index);
        if (!region) return false;
        if (region->separateEmpireSpawns && empire >= 1 && empire <= 3) Write(out, region->empireSpawns[empire - 1]);
        else Write(out, {region->geometry.spawnX, region->geometry.spawnY, region->geometry.spawnZ});
        return true;
    }
    template<class P> bool Base(int32_t index, P& out) const {
        const auto* region = Region(TemplateIndex(index));
        if (!region) return false;
        Write(out, {region->MinX(), region->MinY(), 0}); return true;
    }
    template<class P> bool BaseAt(int32_t x, int32_t y, P& out) const {
        const auto* region = At(x, y); return region && Base(region->index, out);
    }
    template<class P> bool Center(int32_t index, P& out) const {
        const auto* region = Region(index); if (!region) return false;
        Write(out, {int32_t(int64_t(region->MinX()) + region->geometry.width / 2),
            int32_t(int64_t(region->MinY()) + region->geometry.height / 2), 0}); return true;
    }
    static int32_t TemplateIndex(int32_t index) { return index >= 10000 ? index / 10000 : index; }
    static bool ValidGeometry(const Geometry& geometry);
private:
    void Owner() const;
    entt::entity Ensure(int32_t index);
    template<class T> const T* Get(int32_t index) const {
        const auto it = index_.find(index);
        return it == index_.end() ? nullptr : registry_.try_get<T>(it->second);
    }
    template<class P> static void Write(P& out, Point point) { out.x = point.x; out.y = point.y; out.z = point.z; }
    static bool Scale(Point cells, Point& world);
    entt::registry registry_;
    std::unordered_map<int32_t, entt::entity> index_;
    std::vector<entt::entity> order_;
    std::thread::id owner_;
};
}
