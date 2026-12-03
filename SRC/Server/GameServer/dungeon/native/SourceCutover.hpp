#pragma once
#include <map>
#include <set>
#include <string>
#include <nlohmann/json_fwd.hpp>
namespace auriga::dungeon::native {
struct SourceCutover {std::map<std::string,std::string> files;std::set<std::string,std::less<>> active;};
bool HasDungeonSources(const std::map<std::string,std::string>&);
SourceCutover RetireLuaSources(const nlohmann::json&,const std::map<std::string,std::string>&);
}
