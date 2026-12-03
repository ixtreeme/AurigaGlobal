#include "../../SRC/Server/GameServer/dungeon/native/SourceCutover.hpp"
#include "../../SRC/Server/GameServer/dungeon/native/Program.hpp"
#include <nlohmann/json.hpp>
#include <filesystem>
#include <fstream>
#include <iostream>
namespace n=auriga::dungeon::native;
std::string Read(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Missing fixture: "+p.string());return {std::istreambuf_iterator<char>(f),{}};}
int main(){int checks=0;try{
    const auto root=std::filesystem::path(__FILE__).parent_path().parent_path().parent_path();
    const auto doc=nlohmann::json::parse(Read(root/"config/native_dungeons.json"));
    std::map<std::string,std::string> files;files["quest/quest_list"]="\xef\xbb\xbf# Retain ordinary quests\r\nQuest/normal.lua\r\n";files["quest/Quest/normal.lua"]="quest normal begin state start begin end end\n";
    for(const auto& source:n::Sources()){const auto relative="Quest/dungeon/"+std::string(source.file);files["quest/quest_list"]+="  "+relative+"\r\n";files["quest/"+relative]=Read(root/"SRC/Server/Resources/quest"/relative);}
    auto check=[&](bool ok,const char* why){++checks;if(!ok)throw std::runtime_error(why);};
    check(n::HasDungeonSources(files),"active Lua dungeon ownership was not detected");
    check(!n::HasDungeonSources({{"quest/quest_list","# Quest/dungeon/custom.lua\nQuest/normal.lua\n"}}),"ordinary quest list requires dungeon migration");
    const auto result=n::RetireLuaSources(doc,files);
    check(result.active.size()==15,"not all dungeon Lua sources retired");
    check(result.files.at("quest/quest_list")=="# Retain ordinary quests\r\nQuest/normal.lua\r\n","ordinary quests/comments changed or a dungeon remained");
    check(result.files.at("quest/Quest/dungeon/slime_dungeon.lua")==files.at("quest/Quest/dungeon/slime_dungeon.lua"),"historical source modified");
    auto reject=[&](auto action){bool failed=false;try{action();}catch(const std::exception&){failed=true;}check(failed,"unsafe source/configuration accepted");};
    auto changed=files;changed["quest/Quest/dungeon/slime_dungeon.lua"]+="-- custom\n";reject([&]{n::RetireLuaSources(doc,changed);});
    changed=files;changed.erase("quest/Quest/dungeon/slime_dungeon.lua");reject([&]{n::RetireLuaSources(doc,changed);});
    changed=files;changed["quest/quest_list"]+="Quest/dungeon/./slime_dungeon.lua\n";reject([&]{n::RetireLuaSources(doc,changed);});
    changed=files;changed["quest/quest_list"]+="Quest/dungeon/custom.lua\n";reject([&]{n::RetireLuaSources(doc,changed);});
    changed=files;changed["quest/quest_list"]="quest/Dungeon/slime_dungeon.lua\n";reject([&]{n::RetireLuaSources(doc,changed);});
    auto wrong=doc;wrong["sources"]["slime_dungeon.lua"]=std::string(64,'0');reject([&]{n::RetireLuaSources(wrong,files);});
    wrong=doc;wrong["schema"]=2;reject([&]{n::RetireLuaSources(wrong,files);});
    changed=files;changed["quest/quest_list"]="Quest/dungeon/slime_dungeon.lua\n";
    check(n::RetireLuaSources(doc,changed).active.size()==1,"inactive dungeons were activated");
    changed=files;for(auto& [key,text]:changed)if(key.ends_with(".lua")){std::string windows="\xef\xbb\xbf";for(auto c:text){if(c=='\r')continue;if(c=='\n')windows+='\r';windows+=c;}text=std::move(windows);}
    check(n::RetireLuaSources(doc,changed).active.size()==15,"line-ending/BOM identity compatibility lost");
    std::cout<<"NATIVE_DUNGEON_CUTOVER_OK checks="<<checks<<" retired=15\n";return 0;
}catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}}
