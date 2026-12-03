#include "MissionDungeon.hpp"
#include <nlohmann/json.hpp>
#include <stdexcept>
#include <climits>

namespace auriga::mission
{
DungeonBinding ParseDungeonBinding(const nlohmann::json &j,const CompiledDefinition &graph)
{
    if (!j.is_object() || j.size()!=6) throw std::invalid_argument("Invalid Mission dungeon binding");
    DungeonBinding b;
    auto number=[&](const nlohmann::json &v,int max) {
        if (!v.is_number_integer() || v.get<int64_t>()<0 || v.get<int64_t>()>max)
            throw std::invalid_argument("Invalid Mission dungeon number");
        return v.get<int32_t>();
    };
    b.map=number(j.at("map"),9999);b.entryX=number(j.at("entry_x"),9999);b.entryY=number(j.at("entry_y"),9999);
    b.entryNode=j.at("entry_node").get<std::string>();b.completeNode=j.at("complete_node").get<std::string>();
    const auto entry=graph.Find(b.entryNode),done=graph.Find(b.completeNode);
    const auto prefix="dungeon."+graph.Source().id+".";
    if (!b.map || entry==NoNode || done==NoNode ||
        graph.Nodes()[entry].value.kind!=NodeKind::Objective ||
        graph.Nodes()[entry].value.objective.event!=EventKind::AreaDiscovered ||
        graph.Nodes()[entry].value.objective.subject!=prefix+"entered" ||
        graph.Nodes()[done].value.kind!=NodeKind::Success)
        throw std::invalid_argument("Dungeon binding does not match the compiled Mission");
    const auto &spawns=j.at("spawns");
    if (!spawns.is_array() || spawns.empty() || spawns.size()>128) throw std::invalid_argument("Invalid dungeon spawn table");
    uint32_t total=0;
    for (const auto &s:spawns)
    {
        if (!s.is_object() || s.size()!=4) throw std::invalid_argument("Invalid dungeon spawn row");
        DungeonSpawn spawn{uint32_t(number(s.at("race"),INT32_MAX)),uint32_t(number(s.at("count"),128)),
                            number(s.at("x"),9999),number(s.at("y"),9999)};
        if (!spawn.race || !spawn.count || (total+=spawn.count)>128) throw std::invalid_argument("Dungeon spawn limit");
        b.spawns.push_back(spawn);
    }
    return b;
}

}
