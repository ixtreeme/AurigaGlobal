#pragma once
#include "EclipseRaidCallbacks.hpp"
#include <cstdint>
#include <string>
#include <functional>
#include <optional>
namespace EclipseRaid {
template<class Entity>struct EncounterSource {
    virtual ~EncounterSource()=default;
    void Bind(const void* owner,std::function<bool(uint64_t)> cleanup={}){owner_=owner;cleanup_=std::move(cleanup);}
    void UpdateCleanup(std::function<bool(uint64_t)> cleanup){cleanup_=std::move(cleanup);}
    void Retire(const void* owner=nullptr){
        if(detached_||(owner_&&owner_!=owner))return;
        detached_=true;
        class CleanupScope final:public Callbacks::Scope {
            std::function<bool(uint64_t)> policy_;
        public:explicit CleanupScope(std::function<bool(uint64_t)> policy):policy_(std::move(policy)){}
            bool Current()const override{return false;}bool OwnerAlive()const override{return true;}
            bool ActorCurrent(uint64_t)const override{return false;}
            bool CleanupCurrent(uint64_t actor)const override{return policy_&&policy_(actor);}
        };
        // Raw component removal may happen outside a run call (or from another
        // controller). Its captured cleanup policy still rejects foreign actors.
        std::optional<CleanupScope> fallback;
        if(owner_&&(!Callbacks::Scope::current_||Callbacks::Scope::current_->OwnerKey()!=owner_))fallback.emplace(cleanup_);
        Callbacks::NoThrow cleanup;try{Detach();}catch(const Callbacks::CleanupInterrupted&){}
    }
    virtual void Detach(){}
    virtual void Skill(Entity,uint32_t){}
    virtual bool Action(Entity,const std::string&,uint32_t){return false;}
    virtual bool Update(uint32_t)=0;
    virtual void Attacked(Entity,int64_t)=0;
    virtual void Died(Entity)=0;
    virtual void Status(Entity){}
    virtual int64_t Outgoing(Entity,int64_t amount){return amount;}
    virtual int64_t Healing(Entity,int64_t amount){return amount;}
    virtual bool Dispel(Entity){return false;}
    virtual int64_t TargetDamage(Entity,Entity,int64_t amount){return amount;}
private:const void* owner_{};bool detached_{};std::function<bool(uint64_t)> cleanup_;
};
}
