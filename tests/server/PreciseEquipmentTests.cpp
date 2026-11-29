#include "PersistentItemFixture.hpp"
#include <item/EquipmentStats.hpp>
#include <item/PreciseBonusMath.hpp>
#include <StaticAttributeExclusions.hpp>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace auriga::item;
void Check(bool value,const char* why) { if(!value)throw std::runtime_error(why); }
int main(int argc,char** argv)
{
    try {
        {
            auto source=persistent_item_fixture::Catalog();const auto key=item_catalog_fixture::Sword();
            auto& base=*std::ranges::find(source.items,key,&ItemBaseRow::key);base.baseBonusProfile=99001;
            const auto fine=static_cast<BonusId>(PreciseBonusId(static_cast<unsigned>(BonusId::HumanDamage)));
            source.bonuses.push_back({99001,"bonus.precision_base",BonusSource::ItemBase,{{BonusId::HumanDamage,100},{fine,1667}}});
            source.bonuses.push_back({99002,"bonus.precision_removed",BonusSource::Refinement,{{BonusId::HumanDamage,-100},{fine,-1667}}});
            auto& profile=*std::ranges::find(source.refinements,base.refinementProfile,&RefinementProfile::id);
            profile.levels[1].extraBonusProfile=99002;const auto catalog=BuildItemCatalog(source).value();
            Check(StaticAttributeExclusions(*catalog,key,0).contains(BonusId::HumanDamage),"coarse and precise static identity share an exclusion");
            Check(!StaticAttributeExclusions(*catalog,key,1).contains(BonusId::HumanDamage),"a cancelled earlier static bonus does not block a new instance roll");
        }
        EquipmentStats stats;
        stats.bonuses[static_cast<unsigned>(BonusId::HumanDamage)]=150; // existing +1.5%
        stats.bonuses[PreciseBonusId(static_cast<unsigned>(BonusId::HumanDamage))]=1667;
        Check(stats.BonusMilli(BonusId::HumanDamage)==3167,"old and precise percentages add before rounding");
        stats.bonuses[PreciseBonusId(static_cast<unsigned>(BonusId::AttackSpeedFlat))]=27200;
        stats.bonuses[PreciseBonusId(static_cast<unsigned>(BonusId::Strength))]=3334;
        Check(stats.BonusMilli(BonusId::AttackSpeedFlat)==27200,"attack speed preserves .2");
        Check(stats.BonusMilli(BonusId::Strength)==3334,"base attribute preserves .334");
        Check(PreciseChanceThreshold(1.667)==16670000 && PreciseChanceThreshold(.00025)==2500,"source and derived chance precision");
        std::array<std::int64_t,13> points{},milli{};
        points[0]=7;milli[0]=7334;points[8]=127;milli[8]=127200;
        const auto wire=EncodeEquipmentStats(&stats,9,1,1,points,milli);
        Check(std::to_integer<unsigned>(wire[5])==7 && std::to_integer<unsigned>(wire[6])==1,"v7 frames existing feature variant");
        if(argc==2) {
            std::ofstream out(argv[1]);
            for(auto byte:wire)out<<std::hex<<std::setfill('0')<<std::setw(2)<<std::to_integer<unsigned>(byte);
            out<<'\n';Check(bool(out),"wire fixture written");
        }
        std::cout<<"PRECISE_EQUIPMENT=SUCCESS exact percentages speed attributes and GC231 v7\n";
    } catch(const std::exception& error) {std::cerr<<error.what()<<'\n';return 1;}
}
