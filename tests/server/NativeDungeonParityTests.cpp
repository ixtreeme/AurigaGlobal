#include "NativeDungeonTestWorld.hpp"
#include "../../SRC/Server/GameServer/quest/quest_source.h"
#include "../../SRC/Server/GameServer/core/lua_incl.h"
#include <fstream>
#include <sstream>

namespace {
const std::pair<n::Operation,const char*> names[]={
#include "NativeDungeonOperationNames.inc"
};
void Execute(lua_State* state,const std::string& code){
    if(luaL_loadbuffer(state,code.data(),code.size(),"@native-dungeon-parity")!=LUA_OK||lua_pcall(state,0,0,0)!=LUA_OK){const std::string error=lua_tostring(state,-1);lua_pop(state,1);throw std::runtime_error(error);}
}
n::Value ReadValue(lua_State* state,int index,int depth=0){
    if(depth>8)throw std::runtime_error("oracle value nesting");index=lua_absindex(state,index);
    switch(lua_type(state,index)){
    case LUA_TNIL:return {};
    case LUA_TBOOLEAN:return n::Value(bool(lua_toboolean(state,index)));
    case LUA_TNUMBER:return n::Value(double(lua_tonumber(state,index)));
    case LUA_TSTRING:{size_t size=0;const auto* data=lua_tolstring(state,index,&size);return n::Value(std::string(data,size));}
    case LUA_TTABLE:{auto out=n::MakeTable({});lua_pushnil(state);while(lua_next(state,index)){n::Put(out,ReadValue(state,-2,depth+1),ReadValue(state,-1,depth+1));lua_pop(state,1);}return out;}
    default:throw std::runtime_error("unexpected oracle value");
    }
}
int Push(lua_State* state,const n::Value& v){
    if(v.kind==n::Value::Kind::Tuple){int count=0;for(const auto& [k,item]:v.table->entries)count+=Push(state,item);return count;}
    switch(v.kind){
    case n::Value::Kind::Nil:lua_pushnil(state);break;
    case n::Value::Kind::Boolean:lua_pushboolean(state,n::Truth(v));break;
    case n::Value::Kind::Number:{const auto value=n::Number(v);if(std::floor(value)==value)lua_pushinteger(state,static_cast<lua_Integer>(value));else lua_pushnumber(state,value);break;}
    case n::Value::Kind::String:lua_pushlstring(state,v.text.data(),v.text.size());break;
    case n::Value::Kind::Table:lua_newtable(state);for(const auto& [key,item]:v.table->entries){Push(state,key);Push(state,item);lua_settable(state,-3);}break;
    default:throw std::runtime_error("unexpected native oracle value");
    }return 1;
}
int CallBridge(lua_State* state){
    auto& context=*static_cast<n::Context*>(lua_touserdata(state,lua_upvalueindex(1)));
    const auto op=static_cast<n::Operation>(lua_tointeger(state,lua_upvalueindex(2)));
    std::string error;
    try{n::Arguments args;for(int i=1;i<=lua_gettop(state);++i)args.push_back(ReadValue(state,i));return Push(state,context.host.Call(context,op,args));}
    catch(const std::exception& e){error=e.what();}
    return luaL_error(state,"%s",error.c_str());
}
struct Lua {lua_State* state=luaL_newstate();Lua(){luaL_openlibs(state);}~Lua(){lua_close(state);}};
std::string Event(n::Event e){switch(e){case n::Event::Login:return "login";case n::Event::Logout:return "logout";case n::Event::Kill:return "kill";case n::Event::Chat:return "chat";case n::Event::Click:return "click";case n::Event::Timer:return "server_timer";case n::Event::ItemUse:return "typed_use";}throw std::runtime_error("event");}
std::string Read(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Missing reviewed source "+p.string());return {std::istreambuf_iterator<char>(f),{}};}
}
int main(){try{
    std::map<std::string,quest::source::Definition> definitions;
    const auto directory=std::filesystem::path(__FILE__).parent_path().parent_path().parent_path()/"SRC/Server/Resources/quest/Quest/dungeon";
    for(const auto& source:n::Sources())definitions.emplace(source.script,quest::source::ParseLegacy(Read(directory/source.file),std::string(source.file)));
    std::size_t scenarios=0,matched=0;std::map<std::string,std::size_t> indices;
    for(const auto& handler:n::Programs()){
        const auto& definition=definitions.at(std::string(handler.script));
        const auto index=indices[std::string(handler.script)]++;
        Require(index<definition.handlers.size(),"native handler count exceeds the independent source parser");
        const auto* original=&definition.handlers[index];
        std::string argument=original->argument;if(argument.size()>=2&&(argument[0]=='\''||argument[0]=='"'))argument=argument.substr(1,argument.size()-2);
        Require(original->event==Event(handler.event)&&original->target==(handler.target.empty()?"notarget":handler.target)&&argument==handler.argument,"native metadata/order differs from the independent source parser");
        for(int floor=0;floor<=22;++floor)for(int step=0;step<10;++step)for(int variant=0;variant<6;++variant){
            World expected;expected.map=handler.map*10000+1;expected.flags["floor"]=n::Value(floor);expected.flags["step"]=n::Value(step);expected.flags["can"]=n::Value(variant%2);expected.flags["gift"]=n::Value(1);expected.flags["statue_hits"]=n::Value(4);expected.flags["count"]=n::Value(variant%2);expected.flags["was_completed"]=n::Value(variant>=3?1:0);expected.flags["boss"]=n::Value(100);expected.flags["unique_vid"]=n::Value(100);expected.flags["boss_vid"]=n::Value(100);expected.flags["boss_vid_monkey"]=n::Value(100);expected.flags["floor1_vid1"]=n::Value(100);expected.mobs[100]=handler.target.empty()?1:std::atoi(std::string(handler.target).c_str());expected.target=100;
            for(int i=1;i<=4;++i){expected.flags["statue_vid"+std::to_string(i)]=n::Value(100+i);expected.mobs[100+i]=6118;}
            expected.choice=variant>=4?1:variant%2+1;expected.accepted=variant!=2&&variant!=5;expected.refusal=variant==2?"materials":"inventory_full";expected.rollLow=variant%2==0;
            World actual=expected;
            auto a=std::make_shared<n::Context>(actual),e=std::make_shared<n::Context>(expected);
            for(auto* c:{a.get(),e.get()}){c->script=handler.script;c->character=1;c->map=expected.map;c->target=100;c->timerMap=expected.map;}
            Lua lua;auto* state=lua.state;
            Execute(state,"NOWINDOW=0;table.getn=function(t)return #t end;gameforge=setmetatable({},{__index=function()return setmetatable({},{__index=function()return setmetatable({},{__index=function()return 'text' end})end})end})");
            for(const auto& [op,name]:names){
                const std::string text=name;const auto dot=text.find('.');
                if(dot!=std::string::npos){const auto group=text.substr(0,dot);lua_getglobal(state,group.c_str());if(!lua_istable(state,-1)){lua_pop(state,1);lua_newtable(state);lua_pushvalue(state,-1);lua_setglobal(state,group.c_str());}}
                lua_pushlightuserdata(state,e.get());lua_pushinteger(state,static_cast<int>(op));lua_pushcclosure(state,CallBridge,2);
                if(dot==std::string::npos)lua_setglobal(state,name);else{lua_setfield(state,-2,text.substr(dot+1).c_str());lua_pop(state,1);}
            }
            Execute(state,definition.stateCode);
            std::string nativeError,luaError;
            bool applies=false;
            try{applies=handler.condition(*a);if(applies){auto task=handler.execute(*a);task.Start();task.Check();Require(task.Done(),"parity handler unexpectedly suspended");}}
            catch(const std::exception& err){nativeError=err.what();}
            try{Execute(state,quest::source::HandlerCode(*original));}catch(const std::exception& err){luaError=err.what();}
            ++scenarios;if(applies)++matched;
            if(!nativeError.empty()||!luaError.empty()||actual.effects!=expected.effects){
                std::ostringstream why;why<<handler.script<<':'<<handler.line<<" floor="<<floor<<" step="<<step<<" variant="<<variant<<" native="<<nativeError<<" lua="<<luaError<<'\n';
                const auto size=std::max(actual.effects.size(),expected.effects.size());for(std::size_t i=0;i<size;++i){const auto x=i<actual.effects.size()?actual.effects[i]:"<missing>",y=i<expected.effects.size()?expected.effects[i]:"<missing>";if(x!=y){why<<"effect "<<i<<" C++ "<<x<<" LUA "<<y;break;}}
                throw std::runtime_error(why.str());
            }
        }
    }
    std::cout<<"NATIVE_DUNGEON_PARITY_OK scenarios="<<scenarios<<" eligible="<<matched<<" sources="<<definitions.size()<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
