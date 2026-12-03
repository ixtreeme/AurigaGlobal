#include "NativeDungeonTestWorld.hpp"
int main(){try{
    Require(n::Sources().size()==15,"missing native dungeon controller");
    std::set<int> maps;
    for(const auto& source:n::Sources()){
        Require(maps.insert(source.map).second,"duplicate map ownership");
        World world;world.map=source.map*10000+1;
        world.Fire(source.script,n::Event::Login);
        Require(world.flags.contains("floor")&&n::Number(world.flags["floor"])>0,"first member did not initialize dungeon");
        Require(world.timers.size()==1,"login did not schedule exactly one preparation");
        const auto preparation=world.timers.begin()->first;
        world.Fire(source.script,n::Event::Login);
        Require(world.timers.size()==1,"second member duplicated preparation");
        world.Fire(source.script,n::Event::Timer,preparation);
        Require(world.exits==0,"preparation exited the dungeon");
    }
    for(const auto& [name,map,race]:{std::tuple{"slime_dungeon",27,"768"},std::tuple{"nemere_zone",352,"6191"},std::tuple{"razador_zone",351,"6091"}}){
        World world;world.map=map*10000+1;world.Fire(name,n::Event::Login);
        world.Fire(name,n::Event::Kill,race);Require(world.completions.size()==1&&world.completions[0]==map,"normal boss completion missing");
        world.Fire(name,n::Event::Kill,race);Require(world.completions.size()==1,"completion duplicated");
    }
    {
        World host;host.map=260001;auto context=std::make_shared<n::Context>(host);context->script="christmas_zone1";context->map=host.map;
        auto topics=n::EligibleHandlers(*context,n::Event::Chat,"9293");
        Require(topics.size()==1&&topics[0]->argument=="Hei!","private NPC crafting topic was shadowed by the entrance topic");
        host.map=219;context->map=219;topics=n::EligibleHandlers(*context,n::Event::Chat,"9293");Require(topics.size()==1&&topics[0]->argument=="A new territory?!?","lobby entrance topic was shadowed by private crafting");
        host.map=250001;context->map=host.map;Require(n::EligibleHandlers(*context,n::Event::Chat,"9293").empty(),"topic from another dungeon was exposed");
    }
    struct DeferredWorld:World {
        bool current=true;std::function<void(n::Value)> completion;
        std::optional<n::Value> Immediate(n::Context&,n::Operation,std::span<const n::Value>)override{return std::nullopt;}
        void Begin(n::Context&,n::Operation,n::Arguments,std::function<void(n::Value)> done)override{completion=std::move(done);}
        bool Current(const n::Context&)const override{return current;}
    };
    const auto chat=std::ranges::find_if(n::Programs(),[](const auto& h){return h.script=="slime_dungeon"&&h.event==n::Event::Chat;});
    Require(chat!=n::Programs().end(),"missing coroutine test handler");
    for(int mode=0;mode<3;++mode){
        DeferredWorld host;host.map=219;
        auto context=std::make_shared<n::Context>(host);context->script="slime_dungeon";context->map=host.map;context->character=1;
        auto task=std::make_optional<n::Task>(chat->execute(*context));task->Start();task->Check();
        Require(!task->Done()&&bool(host.completion),"dialog did not suspend");
        auto late=host.completion;const auto before=host.effects.size();
        if(mode==0){context->cancelled=true;task.reset();late(n::Value(1));Require(host.effects.size()==before,"destroyed coroutine resumed");}
        if(mode==1){host.current=false;late(n::Value(1));Require(!task->Done()&&host.effects.size()==before,"old session resumed");task.reset();}
        if(mode==2){late(n::Value(2));task->Check();Require(task->Done(),"cancel selection did not finish");const auto after=host.effects.size();late(n::Value(2));Require(host.effects.size()==after,"duplicate async completion resumed task");}
    }
    std::cout<<"NATIVE_DUNGEON_PROGRAMS_OK checks="<<checks<<" sources="<<n::Sources().size()<<" handlers="<<n::Programs().size()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
