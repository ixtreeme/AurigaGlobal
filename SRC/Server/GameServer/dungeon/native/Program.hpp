#pragma once
#include <cmath>
#include <coroutine>
#include <cstdint>
#include <exception>
#include <functional>
#include <memory>
#include <map>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace auriga::dungeon::native {
struct Table;
struct Value {
    enum class Kind { Nil, Number, Boolean, String, Table, Tuple } kind=Kind::Nil;
    double numeric=0;
    std::string text;
    std::shared_ptr<Table> table;
    Value()=default;
    Value(bool v):kind(Kind::Boolean),numeric(v?1:0){}
    Value(int v):kind(Kind::Number),numeric(v){}
    Value(std::int64_t v):kind(Kind::Number),numeric(static_cast<double>(v)){}
    Value(double v):kind(Kind::Number),numeric(v){}
    Value(const char* v):kind(Kind::String),text(v){}
    Value(std::string v):kind(Kind::String),text(std::move(v)){}
};
struct Table { std::vector<std::pair<Value,Value>> entries; };
const Value& First(const Value&);
bool Truth(const Value&);
double Number(const Value&);
std::string String(const Value&);
bool Equal(const Value&,const Value&);
Value At(const Value&,const Value&);
void Put(Value&,const Value&,Value);
Value MakeTable(std::initializer_list<std::pair<Value,Value>>);
Value Tuple(std::vector<Value>);
std::vector<Value> Unpack(std::initializer_list<Value>,std::size_t);
std::vector<std::pair<Value,Value>> IPairs(const Value&);
std::vector<Value> Range(Value,Value,Value);
Value Format(std::initializer_list<Value>);
Value Length(const Value&);
template<class L,class R> Value And(L&& left,R&& right){auto v=left();return Truth(v)?right():v;}
template<class L,class R> Value Or(L&& left,R&& right){auto v=left();return Truth(v)?v:right();}

// This list is the complete native boundary of the reviewed content. No source
// evaluation, string-named function lookup, bytecode or Lua state is involved.
enum class Operation {
    addimage, clear_server_timer, d_attack_meley, d_clear_regen, d_complete,
    d_count_monster, d_exit_all_lobby, d_find, d_getf, d_jump_all, d_kill_all,
    d_kill_all_monsters, d_kill_meley, d_notice, d_regen_file,
    d_set_meley_last_statue, d_set_regen_file, d_set_vid_invincible, d_setf,
    d_spawn_mob, d_typed_check_entrance, d_typed_enter, d_typed_item_cleanup,
    d_typed_item_target, d_typed_ticket_name, game_drop_typed_item,
    game_get_event_flag, get_global_time, get_server_timer_arg, guild_get_id,
    math_random, mob_name, notice_all, npc_get_race, npc_get_vid, npc_kill,
    npc_npc_decrease_hp_by_percent_razor93, npc_purge, npc_set_vid_attack_mul,
    npc_set_vid_damage_mul, number, party_get_leader_name, party_give_blacksmith,
    party_is_leader, party_is_party, pc_can_drop, pc_get_channel_id,
    pc_get_language, pc_get_map_index, pc_get_name, pc_get_player_id, pc_getf,
    pc_in_dungeon, pc_set_warp_location, pc_setf, pc_typed_dungeon_item_exchange,
    pc_typed_dungeon_item_redeem, pc_typed_item_grant, pc_warp, say, say_reward,
    say_title, select, server_loop_timer, server_timer, setskin, syschat, wait
};
using Arguments=std::vector<Value>;
struct Context;
struct Host {
    virtual ~Host()=default;
    virtual Value Call(Context&,Operation,std::span<const Value>)=0;
    virtual Value Locale(Context&,std::string_view)=0;
    virtual std::optional<Value> Immediate(Context&,Operation,std::span<const Value>)=0;
    // Completion must be queued, never invoked inline by Begin.
    virtual void Begin(Context&,Operation,Arguments,std::function<void(Value)>)=0;
    virtual bool Current(const Context&)const=0;
};
struct Context : std::enable_shared_from_this<Context> {
    explicit Context(Host& h):host(h){}
    Host& host;
    std::string script;
    std::uint32_t character=0,target=0;
    std::uint64_t session=0;
    int map=0,timerMap=0;
    bool cancelled=false;
    std::map<std::string,Value,std::less<>> globals;
    Value& Global(std::string_view);
    Value Call(Operation op,std::initializer_list<Value> args){return host.Call(*this,op,args);}
    Value Locale(std::string_view key){return host.Locale(*this,key);}
    struct Awaiter {
        struct Result {Value value;bool alive=true;};
        std::shared_ptr<Context> context;
        Operation operation;
        Arguments arguments;
        std::shared_ptr<Result> result=std::make_shared<Result>();
        ~Awaiter(){result->alive=false;}
        bool await_ready();
        void await_suspend(std::coroutine_handle<>);
        Value await_resume(){return result->value;}
    };
    Awaiter Async(Operation op,std::initializer_list<Value> args){return {shared_from_this(),op,Arguments(args)};}
};
class Task {
public:
    struct promise_type {
        std::exception_ptr failure;
        Task get_return_object(){return Task{std::coroutine_handle<promise_type>::from_promise(*this)};}
        std::suspend_always initial_suspend()noexcept{return {};}
        std::suspend_always final_suspend()noexcept{return {};}
        void return_void()noexcept{}
        void unhandled_exception()noexcept{failure=std::current_exception();}
    };
    using Handle=std::coroutine_handle<promise_type>;
    explicit Task(Handle h):handle(h){}
    Task(Task&& other)noexcept:handle(std::exchange(other.handle,{})){}
    Task& operator=(Task&& other)noexcept{if(this!=&other){if(handle)handle.destroy();handle=std::exchange(other.handle,{});}return *this;}
    Task(const Task&)=delete;
    ~Task(){if(handle)handle.destroy();}
    void Start(){handle.resume();}
    bool Done()const{return !handle||handle.done();}
    void Check()const{if(handle&&handle.promise().failure)std::rethrow_exception(handle.promise().failure);}
private:
    Handle handle;
};
enum class Event { Login,Logout,Kill,Chat,Click,Timer,ItemUse };
struct Handler {
    std::string_view script;
    int map;
    Event event;
    std::string_view target,argument;
    unsigned line;
    bool (*condition)(Context&);
    Task (*execute)(Context&);
};
std::span<const Handler> Programs();
std::vector<const Handler*> EligibleHandlers(Context&,Event,std::string_view target);
struct SourceIdentity {std::string_view file,script,sha256;int map;};
std::span<const SourceIdentity> Sources();
}
