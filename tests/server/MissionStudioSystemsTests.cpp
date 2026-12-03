#include "../../SRC/Server/GameServer/mission/MissionPackage.hpp"
#include "../../SRC/Server/GameServer/mission/MissionCheckpointCodec.hpp"
#include "../../SRC/Server/GameServer/mission/MissionValidator.hpp"
#include <fstream>
#include <iostream>
#include <nlohmann/json.hpp>
#include <stdexcept>

using namespace auriga::mission;
namespace
{
size_t checks = 0;
void Check(bool ok, const char *message) { ++checks; if (!ok) throw std::runtime_error(message); }
bool Applied(const OperationResult &r) { return r.code == ResultCode::Applied || r.code == ResultCode::NoChange; }

void RunStateRegression()
{
    Definition d;
    d.id = "systems.wake"; d.version = 1; d.root = "root"; d.repeatable = true;
    Node root; root.id = "root"; root.kind = NodeKind::Parallel; root.children = {"goal", "wait"};
    Node goal; goal.id = "goal"; goal.kind = NodeKind::Objective; goal.objective = {EventKind::MobKilled, "mob.101", 1, false};
    Node wait; wait.id = "wait"; wait.kind = NodeKind::Condition;
    wait.condition.kind = ConditionKind::NodeCompleted; wait.condition.key = "goal";
    d.nodes = {root, goal, wait};
    DefinitionRegistry registry;
    Check(registry.Publish(d).status == Publication::Status::Published, "publish run-state waiting graph");
    auto other = d; other.id = "systems.other";
    other.nodes[1].objective.subject = "mob.102";
    Check(registry.Publish(other).status == Publication::Status::Published, "publish another mission with same local node IDs");
    MissionRuntime r(registry, {1, 1});
    Check(Applied(r.Start(d.id, 1, 1, 0)) && Applied(r.Start(other.id, 1, 2, 0)), "start independent missions");
    Check(Applied(r.Dispatch({{1,1},{1,1},1,EventKind::MobKilled,"mob.101",1,{}}, 1)), "complete first objective");
    Check(r.Inspect(1)->status == MissionStatus::Completed, "node completion wakes the subscribed condition");
    Check(r.Inspect(2)->status == MissionStatus::Active, "same node ID in another instance remains incomplete");
    Check(Applied(r.Start(d.id, 1, 3, 2)) && r.Inspect(3)->status == MissionStatus::Active, "repeat starts with fresh node state");
    auto invalid = d; invalid.prerequisite = wait.condition;
    Check(!CompileDefinition(invalid), "reject run-local prerequisite before instance exists");
    invalid.prerequisite = {}; invalid.nodes[2].condition.key = "missing";
    Check(!CompileDefinition(invalid), "reject missing local node reference");
    invalid = d; invalid.predicates["nested"] = wait.condition;
    invalid.prerequisite.kind = ConditionKind::Subgraph; invalid.prerequisite.key = "nested";
    Check(!CompileDefinition(invalid), "reject indirect run-local admission condition");
}
}

int main(int argc, char **argv)
{
    try
    {
        Check(argc == 3, "usage: MissionStudioSystemsTests PACKAGE SNAPSHOTS_JSON");
        RunStateRegression();
        auto loaded = LoadPackageFile(argv[1]);
        Check(bool(loaded), "load authored modules with production codec");
        std::vector<Definition> definitions;
        for (const auto &g : loaded.package->Graphs()) definitions.push_back(g->Source());
        DefinitionRegistry registry;
        Check(registry.Activate(definitions).status == Publication::Status::Published, "activate authored system");
        Check(definitions.size() == 1, "one repeatable authored mission");
        const auto &d = definitions.front();
        const auto graph = registry.Get(d.id, d.version);
        CharacterSession owner{9001, 1};
        auto runtime = std::make_unique<MissionRuntime>(registry, owner);
        Timestamp now = 100;
        uint64_t event = 0;
        nlohmann::json snapshots = nlohmann::json::array();
        for (InstanceId run : {1, 2})
        {
            const auto progress = [&](std::string_view id) { return runtime->Inspect(run)->nodes[graph->Find(id)]; };
            const auto active = [&](NodeKind kind) -> const Node & {
                for (NodeIndex i = 0; i < graph->Nodes().size(); ++i)
                    if (graph->Nodes()[i].value.kind == kind && runtime->Inspect(run)->nodes[i].status == NodeStatus::Active)
                        return graph->Nodes()[i].value;
                throw std::runtime_error("expected active module step missing");
            };
            const auto record = [&](const char *stage) {
                nlohmann::json nodes = nlohmann::json::array();
                for (NodeIndex i = 0; i < graph->Nodes().size(); ++i)
                {
                    const auto &n = graph->Nodes()[i].value; const auto &p = runtime->Inspect(run)->nodes[i];
                    if (p.status == NodeStatus::Dormant || (n.kind != NodeKind::Objective && n.kind != NodeKind::Timer && n.kind != NodeKind::Reward)) continue;
                    nodes.push_back({{"id",n.id},{"kind",uint8_t(n.kind)},{"state",uint8_t(p.status)},
                        {"counter",p.counter},{"goal",n.objective.goal},{"deadline",p.deadline}});
                }
                uint64_t gold=0, cost=0;
                auto actions = runtime->PendingActions();
                if (!actions.empty()) { const auto &b = d.rewards.at(actions.front().reward); gold=b.gold; cost=b.typedConsumeItems.begin()->second; }
                snapshots.push_back({{"stage",stage},{"mission",d.id},{"version",d.version},{"run",run},
                    {"state",actions.empty()?1:2},{"gold",gold},{"cost",cost},{"observedAt",now},{"nodes",nodes}});
            };
            const auto send = [&](const char *npc) {
                ++now; ++event;
                Check(Applied(runtime->Dispatch({owner,{77,event},now,EventKind::NpcInteracted,npc,1,{}},now)), "authoritative NPC event accepted");
            };
            Check(Applied(runtime->Start(d.id,d.version,run,++now)), "start a new system run");
            Check(progress("bad").status == NodeStatus::Dormant && progress("first").status == NodeStatus::Dormant,
                "previous run completion cannot select the stale branch");
            Check(active(NodeKind::Objective).objective.subject == "npc.20011", "first module uses its own NPC parameter");
            record("contact");
            send("npc.20012");
            Check(active(NodeKind::Objective).objective.subject == "npc.20011", "second module cannot receive early NPC credit");
            send("npc.20011");
            const auto timer = active(NodeKind::Timer).id;
            const auto deadline = progress(timer).deadline;
            Check(deadline == now + 1000 && runtime->PendingActions().empty(), "first module delay gates exchange");
            auto encoded = EncodeCheckpoint(runtime->Save(),registry);
            Check(bool(encoded), "encode timer and module progress checkpoint");
            auto decoded = DecodeCheckpoint(encoded.bytes,registry);
            Check(bool(decoded), "decode timer checkpoint");
            ++owner.session;
            runtime = std::make_unique<MissionRuntime>(registry,owner);
            now = deadline-500;
            Check(Applied(runtime->Restore(*decoded.checkpoint,now)), "restore while timer still pending");
            Check(progress(timer).deadline == deadline && runtime->PendingActions().empty(), "reconnect retains exact deadline");
            record("timer_restored");
            Check(Applied(runtime->AdvanceTime(deadline-1)) && runtime->PendingActions().empty(), "exchange remains gated immediately before deadline");
            now = deadline;
            Check(Applied(runtime->AdvanceTime(now)), "server deadline activates first exchange");
            auto first = runtime->PendingActions();
            Check(first.size()==1, "one exchange action after timer");
            const auto &firstBundle = d.rewards.at(first.front().reward);
            Check(firstBundle.gold==1000 && firstBundle.typedConsumeItems.begin()->second==5, "first module atomic contract is five items for 1000 Yang");
            record("first_exchange");
            Check(Applied(runtime->Acknowledge(first.front(),++now)), "trusted first exchange receipt");
            Check(progress("first").status == NodeStatus::Completed && progress("second").status == NodeStatus::Dormant,
                "module completion marker belongs to the current instance");
            Check(active(NodeKind::Objective).objective.subject=="npc.20012", "second module has an independent NPC");
            send("npc.20012");
            const auto secondDeadline = progress(active(NodeKind::Timer).id).deadline;
            Check(secondDeadline==now+2000, "second module has independent duration");
            now = secondDeadline;
            Check(Applied(runtime->AdvanceTime(now)), "second module deadline");
            auto second = runtime->PendingActions();
            Check(second.size()==1 && second.front().node!=first.front().node && second.front().reward!=first.front().reward,
                "module reward actions cannot share identity");
            const auto &secondBundle = d.rewards.at(second.front().reward);
            Check(secondBundle.gold==700 && secondBundle.typedConsumeItems.begin()->second==2, "second module independent cost and reward");
            record("second_exchange");
            runtime->Acknowledge(first.front(),now);
            Check(runtime->PendingActions()==second, "old receipt cannot complete the second exchange");
            Check(Applied(runtime->Acknowledge(second.front(),++now)), "trusted second exchange receipt");
            Check(runtime->Facts().flags.contains("story.service_unlocked"), "character milestone remains durable");
            Check(progress("report").status==NodeStatus::Active, "both current-run modules and milestone unlock continuation");
            record("report");
            send("npc.20013");
            Check(runtime->Inspect(run)->status==MissionStatus::Completed && runtime->PendingActions().empty(), "system completes cleanly");
        }
        std::ofstream out(argv[2]); out << nlohmann::json{{"checks",checks},{"snapshots",snapshots}}.dump(2);
        Check(bool(out), "write native evidence for Unity");
        std::cout << "Mission Studio systems runtime: " << checks << " checks passed\n";
        return 0;
    }
    catch (const std::exception &error) { std::cerr << "FAILED: " << error.what() << '\n'; return 1; }
}
