#pragma once
#include "../../SRC/Server/GameServer/dungeon/native/Program.hpp"
#include <algorithm>
#include <iostream>
#include <map>
#include <set>
namespace n=auriga::dungeon::native;
namespace {
int checks=0;
void Require(bool ok,const char* message){++checks;if(!ok)throw std::runtime_error(message);}
struct World:n::Host {
    int map=0,target=0,channel=1,now=1000,exits=0,nextVid=100;
    std::map<std::string,n::Value> flags,characterFlags;
    std::map<std::string,int> timers;
    std::map<int,int> mobs;
    std::map<int,bool> protectedMobs;
    std::vector<int> completions;
    std::vector<n::Operation> operations;
    std::vector<std::string> effects;
    int choice=1; bool accepted=true,rollLow=false;std::string refusal="materials";
    n::Value Call(n::Context& context,n::Operation operation,std::span<const n::Value> a)override {
        using enum n::Operation;
        operations.push_back(operation);
        auto serialize=[](auto&& self,const n::Value& value)->std::string{
            if(value.table){std::vector<std::string> rows;for(const auto& [key,item]:value.table->entries)rows.push_back(self(self,key)+":"+self(self,item));std::sort(rows.begin(),rows.end());std::string out="{";for(const auto& row:rows)out+=row+",";return out+"}";}
            return std::to_string(static_cast<int>(value.kind))+":"+n::String(value);
        };
        bool read=false;
        switch(operation){case pc_get_map_index:case pc_get_channel_id:case pc_in_dungeon:case pc_get_name:case pc_get_language:case pc_get_player_id:case pc_getf:case get_global_time:case get_server_timer_arg:case d_find:case d_getf:case d_count_monster:case npc_get_vid:case npc_get_race:case number:case math_random:case game_get_event_flag:case party_is_party:case party_is_leader:case pc_can_drop:case party_get_leader_name:case d_typed_ticket_name:case mob_name:case guild_get_id:read=true;break;default:break;}
        if(!read){std::string effect=std::to_string(static_cast<int>(operation));for(const auto& arg:a)effect+="|"+serialize(serialize,arg);effects.push_back(std::move(effect));}

        auto num=[&](std::size_t i){return static_cast<int>(n::Number(a[i]));};
        auto str=[&](std::size_t i){return n::String(a[i]);};
        switch(operation){
        case pc_get_map_index:return n::Value(map);
        case pc_get_channel_id:return n::Value(channel);
        case pc_in_dungeon:return n::Value(map>=10000);
        case pc_get_name:return n::Value("native-test");
        case pc_get_language:return n::Value("hu");
        case pc_get_player_id:return n::Value(static_cast<std::int64_t>(context.character));
        case pc_getf:{auto key=str(0)+"."+str(1);return characterFlags.contains(key)?characterFlags[key]:n::Value(0);}
        case pc_setf:characterFlags[str(0)+"."+str(1)]=a[2];return {};
        case get_global_time:return n::Value(now);
        case get_server_timer_arg:return n::Value(context.timerMap);
        case d_find:return n::Value(num(0)==map);
        case d_getf:{const auto found=flags.find(str(1));return found==flags.end()?n::Value(0):found->second;}
        case d_setf:Require(num(0)==map,"flag applied to another dungeon");flags[str(1)]=a[2];return {};
        case server_timer:case server_loop_timer:Require(num(2)==map,"timer scheduled for another dungeon");timers[str(0)]=num(1);return {};
        case clear_server_timer:timers.erase(str(0));return {};
        case d_spawn_mob:{auto vid=++nextVid;mobs[vid]=num(1);return n::Value(vid);}
        case d_set_vid_invincible:{auto found=mobs.find(num(0));if(found==mobs.end())return n::Value(false);protectedMobs[num(0)]=n::Truth(a[1]);return n::Value(true);}
        case d_count_monster:{int count=0;for(auto [vid,race]:mobs)if((a.size()<2||race==num(1))&&race!=30111)++count;return n::Value(count);}
        case d_kill_all:case d_kill_all_monsters:mobs.clear();return {};
        case d_exit_all_lobby:++exits;return {};
        case d_complete:completions.push_back(num(2));return {};
        case npc_get_vid:return n::Value(target);
        case npc_get_race:return n::Value(mobs[target]);
        case number:case math_random:return a[rollLow?0:1];
        case game_get_event_flag:return n::Value(-100);
        case party_is_party:case party_is_leader:return n::Value(false);
        case pc_can_drop:return n::Value(true);
        case party_get_leader_name:return n::Value("native-party");
        case d_typed_ticket_name:return n::Value("native-ticket");
        case mob_name:return n::Value(str(0));
        case guild_get_id:return n::Value(7);
        case d_typed_check_entrance:return n::Tuple({n::Value(1),n::Value(0),n::Value("native-test")});
        case d_typed_item_target:return n::Value(100);
        case select:return n::Value(choice);
        case d_typed_enter:return n::Value(accepted);
        case pc_typed_dungeon_item_exchange:case pc_typed_dungeon_item_redeem:return n::Tuple({n::Value(accepted),n::Value(accepted?"committed":refusal)});

        default:return {};
        }
    }
    n::Value Locale(n::Context&,std::string_view)override{return n::Value("text");}
    std::optional<n::Value> Immediate(n::Context& c,n::Operation op,std::span<const n::Value> a)override{return Call(c,op,a);}
    void Begin(n::Context&,n::Operation,n::Arguments,std::function<void(n::Value)>)override{throw std::runtime_error("unexpected asynchronous host action");}
    bool Current(const n::Context&)const override{return true;}
    void Fire(std::string_view script,n::Event event,std::string_view targetName={}){
        auto context=std::make_shared<n::Context>(*this);context->script=script;context->character=1;context->map=map;context->timerMap=map;
        for(const auto& h:n::Programs())if(h.script==script&&h.event==event&&h.target==targetName&&h.condition(*context)){
            auto task=h.execute(*context);task.Start();Require(task.Done(),"synchronous event unexpectedly suspended");task.Check();return;
        }
        throw std::runtime_error("missing native handler "+std::string(script)+":"+std::string(targetName));
    }
};
}
