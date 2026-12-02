#pragma once
#include <cstdint>
#include <exception>
#include <type_traits>
#include <utility>
namespace EclipseRaid::Callbacks {
struct Interrupted {};
struct CleanupInterrupted {};
class Scope {
public:
    Scope():previous_(current_){current_=this;}
    virtual ~Scope(){current_=previous_;}
    virtual bool Current()const=0;
    virtual bool OwnerAlive()const{return Current();}
    virtual const void* OwnerKey()const{return nullptr;}
    virtual bool ActorCurrent(uint64_t)const=0;
    virtual bool CleanupCurrent(uint64_t actor)const{return ActorCurrent(actor);}
    inline static thread_local Scope* current_{};
private:Scope* previous_{};
};
inline thread_local unsigned cleaning{};
class NoThrow {public:NoThrow(){++cleaning;}~NoThrow(){--cleaning;}};
inline bool Cleaning(){return cleaning!=0;}
inline void Interrupt(){if(!Cleaning()&&!std::uncaught_exceptions())throw Interrupted{};}
inline void Check(){if(Scope::current_){if(Cleaning()&&!Scope::current_->OwnerAlive())throw CleanupInterrupted{};if(!Scope::current_->Current())Interrupt();}}
template<class F>auto Invoke(F&& leaf)->std::invoke_result_t<F>{
    using R=std::invoke_result_t<F>;
    Check();
    if(Scope::current_&&!Scope::current_->Current()) {Interrupt();if constexpr(!std::is_void_v<R>)return R{};else return;}
    if constexpr(std::is_void_v<R>){std::forward<F>(leaf)();Check();}
    else{auto result=std::forward<F>(leaf)();Check();return result;}
}
template<class Actor,class F>auto InvokeActor(Actor actor,F&& leaf,bool checkAfter=true)->std::invoke_result_t<F>{
    using R=std::invoke_result_t<F>;const auto identity=static_cast<uint64_t>(actor);
    if(Scope::current_&&!Scope::current_->ActorCurrent(identity)){Interrupt();if constexpr(!std::is_void_v<R>)return R{};else return;}
    if constexpr(std::is_void_v<R>){Invoke(std::forward<F>(leaf));if(checkAfter&&Scope::current_&&!Scope::current_->ActorCurrent(identity))Interrupt();}
    else{auto result=Invoke(std::forward<F>(leaf));if(checkAfter&&Scope::current_&&!Scope::current_->ActorCurrent(identity))Interrupt();return result;}
}
template<class Actor,class F>auto CleanupActor(Actor actor,F&& leaf)->std::invoke_result_t<F>{
    using R=std::invoke_result_t<F>;if(!Cleaning())return InvokeActor(actor,std::forward<F>(leaf));
    Check();
    if(Scope::current_&&!Scope::current_->CleanupCurrent(static_cast<uint64_t>(actor))){if constexpr(!std::is_void_v<R>)return R{};else return;}
    if constexpr(std::is_void_v<R>){std::forward<F>(leaf)();Check();}
    else{auto result=std::forward<F>(leaf)();Check();return result;}
}
}
