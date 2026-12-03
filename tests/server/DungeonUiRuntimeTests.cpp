#include "../../SRC/Server/GameServer/dungeon/DungeonUiState.hpp"
#include <iostream>
#include <stdexcept>

namespace {
using namespace DungeonUi;
int checks{};
void Check(bool good, const char* message) { ++checks; if (!good) throw std::runtime_error(message); }
ecs::map::MapHandle Map(uint64_t generation) { return {entt::entity{1},generation}; }
RunState Run(char id = 'a') {
    RunState run; run.id.assign(16,id); run.base=41; run.started=100;
    MemberState member;member.pid=7;member.name="player";member.damage=25;run.members.emplace(7,member);
    return run;
}
size_t RunCount(entt::registry& actors){size_t count{};for(auto entity:actors.view<RunState>()){(void)entity;++count;}return count;}
void ScopeArchiveAndLateLoot() {
    entt::registry actors; RunDirectory directory;
    auto old=directory.Create(actors,Map(1),410000,Run());
    Check(old!=entt::null&&directory.Find(actors,Map(1),410000)==old,"run publication missing");
    auto& run=actors.get<RunState>(old);run.finished=1000;run.due=3000;
    Check(directory.Reset(actors,Map(1),410000)&&actors.valid(old)&&!actors.get<RunState>(old).active,
        "unfinished persistence lost archived completed run");
    auto fresh=directory.Create(actors,Map(2),410000,Run('b'));
    Check(fresh!=old&&!directory.Reset(actors,Map(1),410000)&&directory.Find(actors,Map(2),410000)==fresh,
        "late old-generation reset removed successor run");
    const auto revision=actors.get<RunState>(old).revision;
    Check(CreditRunLoot(actors,std::string(16,'a'),7,10,2,4,5000),"archived run rejected confirmed late loot");
    const auto& archived=actors.get<RunState>(old);
    Check(archived.members.at(7).loot.at({10,2})==4&&archived.revision>revision&&!archived.saved&&archived.due==5500,
        "late loot did not reopen archived persistence");
    Check(actors.get<RunState>(fresh).members.at(7).loot.empty(),"late loot attributed to same-index successor");
    actors.get<RunState>(old).saved=true;actors.destroy(old);
    Check(!CreditRunLoot(actors,std::string(16,'a'),7,10,2,1,6000),"persisted retired run did not request durable SQL fallback");
    actors.get<RunState>(fresh).finished=2000;actors.get<RunState>(fresh).saved=true;
    Check(directory.Reset(actors,Map(2),410000)&&!actors.valid(fresh),"saved completed run retained unnecessary owner");
}
struct ConstructAction {
    RunDirectory& directory;
    bool entered{};
    int mode{};
    entt::entity replacement{entt::null},observed{entt::null};
    void Created(entt::registry& actors,entt::entity entity){
        if(entered)return;entered=true;observed=entity;
        if(mode==0)actors.remove<RunState>(entity);
        else if(mode==1){auto value=actors.get<RunState>(entity);value.id.assign(16,'b');value.members.at(7).damage=99;actors.replace<RunState>(entity,std::move(value));}
        else if(mode==2)replacement=directory.Create(actors,Map(1),410000,Run('b'));
        else{actors.destroy(entity);replacement=directory.Create(actors,Map(1),410000,Run('b'));}
    }
};
void ConstructionReentry() {
    for(int mode=0;mode<4;++mode){
        entt::registry actors;RunDirectory directory;ConstructAction action{directory,false,mode};
        entt::scoped_connection observer{actors.on_construct<RunState>().connect<&ConstructAction::Created>(action)};
        const auto result=directory.Create(actors,Map(1),410000,Run());
        if(mode==0)Check(result==entt::null&&actors.storage<entt::entity>().free_list()==0,
            "removed run component left stale directory or empty owner");
        else if(mode==1)Check(result==action.observed&&directory.Find(actors,Map(1),410000)==result&&
            actors.get<RunState>(result).id==std::string(16,'b')&&actors.get<RunState>(result).members.at(7).damage==99,
            "component replacement was destroyed or overwritten by publication");
        else Check(result==action.replacement&&directory.Find(actors,Map(1),410000)==action.replacement&&
            RunCount(actors)==1&&actors.get<RunState>(result).id==std::string(16,'b'),
            "construction callback winner left orphan candidate or stale directory");
    }
}
struct ResetAction {
    RunDirectory& directory;
    entt::entity expected{entt::null},winner{entt::null};
    void Removed(entt::registry& actors,entt::entity entity){
        if(entity!=expected)return;expected=entt::null;
        winner=directory.Create(actors,Map(2),410000,Run('b'));
    }
};
void ResetObserverWins() {
    entt::registry actors;RunDirectory directory;
    const auto old=directory.Create(actors,Map(1),410000,Run());
    auto& state=actors.get<RunState>(old);state.finished=1000;state.saved=true;
    ResetAction action{directory,old};
    entt::scoped_connection observer{actors.on_destroy<RunState>().connect<&ResetAction::Removed>(action)};
    const auto created=directory.Create(actors,Map(2),410000,Run('c'));
    Check(created==action.winner&&directory.Find(actors,Map(2),410000)==created&&
        actors.get<RunState>(created).id==std::string(16,'b')&&RunCount(actors)==1,
        "reset observer's successor was replaced by outer create");
    Check(!directory.Reset(actors,Map(1),410000)&&actors.valid(created),"late reset destroyed observer-created successor");
}
void RecruitGenerationAndStaleDirectory() {
    entt::registry actors;RunDirectory directory;
    const auto pc=actors.create();actors.emplace<RecruitState>(pc,41u,uint64_t{300000});
    actors.destroy(pc);const auto reconnect=actors.create();
    Check(reconnect!=pc&&!actors.all_of<RecruitState>(reconnect),"reconnect inherited retired PC recruitment");
    const auto old=directory.Create(actors,Map(1),410000,Run());actors.destroy(old);
    const auto fresh=directory.Create(actors,Map(2),410000,Run('b'));
    Check(fresh!=old&&directory.Find(actors,Map(2),410000)==fresh&&directory.Find(actors,Map(1),410000)==entt::null,
        "stale directory revived old map generation");
    actors.get<RunState>(fresh).finished=500;actors.get<RunState>(fresh).saved=false;
    directory.Reset(actors,Map(2),410000);
    const auto next=directory.Create(actors,Map(3),410000,Run('c'));
    Check(actors.get<RunState>(fresh).members.at(7).damage==25&&actors.get<RunState>(next).source==Map(3),
        "archived statistics changed after another map generation entered");
}
void MissionCompletionParticipants() {
    const entt::entity party{4}, otherParty{5};
    using Present = std::map<unsigned, entt::entity>;
    auto present = [](const Present& onMap) {
        return [&onMap](unsigned pid) -> std::optional<entt::entity> {
            const auto at = onMap.find(pid);
            if (at == onMap.end()) return std::nullopt;
            return at->second;
        };
    };
    auto invite = [](std::set<unsigned>& roster) { roster = {1, 2, 3, 5}; };
    MissionRoster solo;
    Check(solo.Finish(present({})).empty(), "empty instance counted");
    Check(solo.Arrive(1, entt::null, invite) && !solo.Arrive(1, party, invite),
          "repeated Show changed initial party");
    Check(solo.Finish(present({{1,entt::null}})).at(1) == MissionMode::Solo, "single arrival did not receive solo");
    Check(solo.Finish(present({})).empty() && solo.Finish(present({{1,party}})).empty(),
          "absent or regrouped solo player credited");
    solo.Arrive(2, entt::null, invite);
    Check(solo.Finish(present({{1,entt::null}})).empty(), "leaving before completion converted a duo to solo");

    MissionRoster group;
    group.Arrive(1, party, invite);
    Check(group.Finish(present({{1,party},{2,party}})).empty(), "unadmitted teammate counted");
    group.Arrive(2, party, invite);
    group.Arrive(3, otherParty, invite);
    group.Arrive(4, party, invite); // added to the party after the instance began
    Check(!group.Arrive(3, party, invite), "repeat arrival admitted a late party change");
    const auto both = group.Finish(present({{1,party},{2,party},{3,party},{4,party},{5,party}}));
    Check(both.size()==2 && both.at(1)==MissionMode::Group && both.at(2)==MissionMode::Group,
          "group credit leaked to a changed party, late invite or outside player");
    Check(group.Finish(present({{1,party},{2,otherParty}})).empty(), "split party or solo fallback credited");
    Check(group.Finish(present({{1,party}})).empty(), "one present party member counted");
}
}
int main(){
    try{ScopeArchiveAndLateLoot();ConstructionReentry();ResetObserverWins();RecruitGenerationAndStaleDirectory();MissionCompletionParticipants();
        std::cout<<"DUNGEON_UI_RUNTIME_PASSED checks="<<checks<<'\n';return 0;
    }catch(const std::exception& error){std::cerr<<"DUNGEON_UI_RUNTIME_FAILED "<<error.what()<<'\n';return 1;}
}
