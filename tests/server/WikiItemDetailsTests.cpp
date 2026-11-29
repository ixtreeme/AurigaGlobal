#include "PersistentItemFixture.hpp"
#include <item/WikiItemDetails.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

using namespace auriga::item;
namespace f = item_catalog_fixture;
void Check(bool ok, const char* why) { if (!ok) throw std::runtime_error(why); }
int main(int argc, char** argv)
{
    try
    {
        auto source = persistent_item_fixture::Catalog();
        ItemDefinitionRules unavailable{f::Sword()}; unavailable.level = 3; unavailable.available = false;
        source.definitionRules.push_back(unavailable);
        source.refinements[1].levels[9].minimumLevel = 75;
        source.refinements[1].levels[9].sellAmount = 12345;
        const auto built = BuildItemCatalog(source);
        if (!built) throw std::runtime_error("fixture: " + built.error().field);
        const auto catalog = *built;
        const auto encoded = EncodeWikiItemDetails(*catalog, f::Sword());
        Check(encoded.has_value(), "all configured levels encode");
        const auto& bytes = *encoded;
        const auto u16 = [&](size_t at) { return std::to_integer<unsigned>(bytes.at(at)) | std::to_integer<unsigned>(bytes.at(at+1)) << 8; };
        Check(u16(0) == 30, "available levels include beyond +9 and exclude unavailable +3");
        std::vector<ItemGrant> expected;
        for (unsigned i = 0; i < u16(0); ++i)
        {
            const auto level = u16(8 + i * 10);
            Check(level != 3 && u16(10 + i * 10) == level, "native/display levels are explicit");
            expected.push_back({f::Sword(), static_cast<std::uint16_t>(level), 1});
        }
        const auto canonical = EncodeTypedItemDetails(*catalog, {}, false, expected).value();
        Check(std::vector<std::byte>(bytes.begin() + 6 + 10 * u16(0), bytes.end()) == canonical,
            "Wiki uses inventory's exact authoritative stats, bonuses, recipes and level policies");
        Check(!EncodeWikiItemDetails(*catalog, ItemKey::Create(1,99999).value()), "unknown item rejected");
        ItemDefinitionRules offset{f::Sword()}; offset.displayRefinementOffset = 4;
        source.definitionRules.push_back(offset);
        const auto shifted = EncodeWikiItemDetails(*BuildItemCatalog(source).value(), f::Sword()).value();
        Check(std::to_integer<unsigned>(shifted[10]) == 4, "display offset preserved without changing native level");

        auto split = f::Catalog();
        const auto upgraded = ItemKey::Create(1,2).value();
        auto base = split.items.front(); base.key = upgraded; base.contentCode = "weapon.upgraded"; base.refinementProfile = 99;
        split.items.push_back(base); auto weapon = split.weapons.front(); weapon.key = upgraded; split.weapons.push_back(weapon);
        split.refinements.push_back({99,"refine.exact_ten",RefinementKind::ExactState,10,{{10,{},{}}}});
        split.refinementRecipes.push_back({99,"refine.next_native_key",f::Sword(),9,upgraded,10,100,10000,RefinementFailure::Keep,{},{}});
        auto splitCatalog = BuildItemCatalog(split).value();
        Check(WikiItemFamilies(*splitCatalog).at(upgraded) == f::Sword(), "distinct exact-state keys join through their native recipe");
        const auto splitBytes = EncodeWikiItemDetails(*splitCatalog, upgraded).value();
        Check(std::to_integer<unsigned>(splitBytes[0]) == 11, "opening any family member includes every level");
        const auto third = ItemKey::Create(1,3).value(); base.key=third; base.contentCode="weapon.transform"; base.refinementProfile=2;
        split.items.push_back(base); weapon.key=third; split.weapons.push_back(weapon);
        split.refinementRecipes.push_back({100,"refine.transformation",f::Sword(),9,third,0,100,10000,RefinementFailure::Keep,{},{}});
        splitCatalog=BuildItemCatalog(split).value();
        Check(WikiItemFamilies(*splitCatalog).at(third) == third, "transformation to another +0 stays a distinct item family");

        // Cross-language golden: GC205 v2 with zero outer recipes and the real GC227 suffix.
        std::vector<std::byte> packet;
        const auto put = [&](std::uint64_t value, unsigned width) {
            for (unsigned i=0;i<width;++i) packet.push_back(std::byte((value>>(8*i))&255));
        };
        put(205,1); put(19+bytes.size(),4); put(2,1); put(90,4); put(0,1); put(1,2); put(1,4); put(0,2);
        packet.insert(packet.end(),bytes.begin(),bytes.end());
        std::string hex; constexpr char digits[]="0123456789abcdef";
        for (auto byte:packet) { auto n=std::to_integer<unsigned>(byte); hex+=digits[n>>4]; hex+=digits[n&15]; }
        const auto path=std::filesystem::path(__FILE__).parent_path().parent_path()/"fixtures/item_combat/wiki_item_details_v2.hex";
        if (argc==2 && std::string_view(argv[1])=="--write-golden") { std::ofstream out(path); out<<hex<<'\n'; }
        std::ifstream in(path); std::string golden; in>>golden;
        Check(golden==hex,"GC205 v2 golden matches native metadata");
        std::cout<<"WIKI_ITEM_DETAILS=SUCCESS available levels native stats bonuses prices and wire golden\n";
    }
    catch(const std::exception& e) { std::cerr<<e.what()<<'\n'; return 1; }
}
