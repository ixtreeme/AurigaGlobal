#include "../../SRC/Server/GameServer/mission/MissionPackage.hpp"
#include "../../SRC/Server/GameServer/mission/MissionCheckpointCodec.hpp"
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>

using namespace auriga::mission;
namespace
{
size_t checks = 0;
void Check(bool ok, const char *message)
{
    ++checks;
    if (!ok) throw std::runtime_error(message);
}
bool Applied(const OperationResult &r) { return r.code == ResultCode::Applied || r.code == ResultCode::NoChange; }
}

int main(int argc, char **argv)
{
    try
    {
        Check(argc == 3, "usage: MissionStudioRuntimeTests PACKAGE SNAPSHOTS_JSON");
        auto loaded = LoadPackageFile(argv[1]);
        Check(bool(loaded), "Studio package must load with the production codec");
        std::vector<Definition> definitions;
        for (const auto &graph : loaded.package->Graphs()) definitions.push_back(graph->Source());
        DefinitionRegistry registry;
        Check(registry.Activate(definitions).status == Publication::Status::Published, "activate generated package");
        Check(definitions.size() == 1, "one authored test mission");
        const auto &d = definitions.front();
        auto graph = registry.Get(d.id, d.version);
        nlohmann::json snapshots = nlohmann::json::array();
        for (bool bossFirst : {false, true})
        {
            CharacterSession owner{9001, 1};
            auto runtime = std::make_unique<MissionRuntime>(registry, owner);
            Timestamp time = 100;
            uint64_t event = 0;
            auto state = [&](const char *id) { return runtime->Inspect(1)->nodes[graph->Find(id)]; };
            auto record = [&](const char *stage)
            {
                nlohmann::json nodes = nlohmann::json::array();
                const auto instance = runtime->Inspect(1);
                for (size_t i = 0; i < graph->Nodes().size(); ++i)
                {
                    const auto &n = graph->Nodes()[i].value;
                    const auto &p = instance->nodes[i];
                    if (p.status == NodeStatus::Dormant || (n.kind != NodeKind::Objective && n.kind != NodeKind::Reward)) continue;
                    nodes.push_back({{"id", n.id}, {"kind", uint8_t(n.kind)}, {"state", uint8_t(p.status)},
                                     {"counter", p.counter}, {"goal", n.objective.goal}});
                }
                snapshots.push_back({{"order", bossFirst ? "boss_first" : "hunt_first"}, {"stage", stage},
                                     {"mission", d.id}, {"version", d.version},
                                     {"state", instance->status == MissionStatus::Completed ? 3 : runtime->PendingActions().empty() ? 1 : 2},
                                     {"nodes", nodes}});
            };
            auto send = [&](EventKind kind, const char *subject, uint64_t amount)
            {
                ++time;
                ++event;
                auto result = runtime->Dispatch({owner, {77, event}, time, kind, subject, amount, {}}, time);
                Check(Applied(result), "server event accepted");
            };
            Check(Applied(runtime->Start(d.id, d.version, 1, time)), "start generated mission");
            Check(state("hunt").status == NodeStatus::Active && state("boss").status == NodeStatus::Active, "both tasks immediately active");
            Check(state("report").status == NodeStatus::Dormant && runtime->PendingActions().empty(), "NPC and reward gated");
            record("both_active");
            send(EventKind::NpcInteracted, "npc.20011", 1);
            Check(state("report").status == NodeStatus::Dormant, "early NPC click cannot complete dormant objective");
            send(EventKind::MobKilled, "mob.636", 2);
            Check(state("hunt").counter == 2 && state("boss").counter == 0, "independent partial counters");
            record("partial");
            auto encoded = EncodeCheckpoint(runtime->Save(), registry);
            Check(bool(encoded), "serialize partial parallel checkpoint");
            auto decoded = DecodeCheckpoint(encoded.bytes, registry);
            Check(bool(decoded), "decode exact version-pinned checkpoint");
            owner.session = 2;
            runtime = std::make_unique<MissionRuntime>(registry, owner);
            Check(Applied(runtime->Restore(*decoded.checkpoint, time)), "restore on a new session");
            Check(state("hunt").counter == 2 && state("boss").status == NodeStatus::Active, "both tasks and partial progress survive reconnect");
            const auto replay = runtime->Dispatch({owner, {77, event}, time, EventKind::MobKilled, "mob.636", 2, {}}, time);
            Check(replay.code == ResultCode::Duplicate && state("hunt").counter == 2, "reconnect replay cannot double count");
            record("restored");
            if (bossFirst) send(EventKind::BossDefeated, "mob.1091", 1);
            else send(EventKind::MobKilled, "mob.636", 3);
            Check(state("report").status == NodeStatus::Dormant && runtime->PendingActions().empty(), "one completed branch cannot open NPC or reward");
            record("one_done");
            if (bossFirst) send(EventKind::MobKilled, "mob.636", 3);
            else send(EventKind::BossDefeated, "mob.1091", 1);
            Check(state("hunt").counter == 5 && state("boss").counter == 1, "both counters complete");
            for (const auto &extra : d.nodes)
            {
                if (extra.kind != NodeKind::Objective || extra.id == "hunt" || extra.id == "boss" || extra.id == "report") continue;
                const auto progress = state(extra.id.c_str());
                if (progress.status == NodeStatus::Completed) continue;
                Check(state("report").status == NodeStatus::Dormant && runtime->PendingActions().empty(),
                      "every additional parallel task gates NPC and reward");
                send(extra.objective.event, extra.objective.subject.c_str(), extra.objective.goal - progress.counter);
                Check(state(extra.id.c_str()).status == NodeStatus::Completed, "additional parallel branch completes");
            }
            Check(state("report").status == NodeStatus::Active && runtime->PendingActions().empty(), "NPC opens exactly after both branches");
            record("joined");
            send(EventKind::NpcInteracted, "npc.20011", 1);
            auto actions = runtime->PendingActions();
            Check(actions.size() == 1 && d.rewards.at(actions[0].reward).gold == 1000, "one 1000 Yang action after NPC");
            record("reward");
            Check(Applied(runtime->Acknowledge(actions.front(), ++time)), "trusted reward receipt completes mission");
            Check(runtime->Inspect(1)->status == MissionStatus::Completed && runtime->PendingActions().empty(), "mission completed with no pending reward");
            const auto revision = runtime->Revision();
            runtime->Acknowledge(actions.front(), time);
            Check(runtime->Revision() == revision && runtime->PendingActions().empty(), "duplicate receipt cannot grant a second reward action");
            record("completed");
        }
        std::ofstream out(argv[2]);
        out << nlohmann::json{{"checks", checks}, {"snapshots", snapshots}}.dump(2);
        Check(bool(out), "write native runtime evidence for Unity validation");
        std::cout << "Mission Studio parallel runtime: " << checks << " checks passed\n";
        return 0;
    }
    catch (const std::exception &e) { std::cerr << "FAILED: " << e.what() << '\n'; return 1; }
}
