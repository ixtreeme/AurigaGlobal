#include "SourceCutover.hpp"
#include "Program.hpp"
#include <nlohmann/json.hpp>
#include <openssl/sha.h>
#include <filesystem>
#include <sstream>
#include <algorithm>
#include <cctype>

namespace auriga::dungeon::native {
namespace {
std::string Fold(std::string value){std::transform(value.begin(),value.end(),value.begin(),[](unsigned char c){return static_cast<char>(std::tolower(c));});return value;}
std::string Digest(std::string text){
    std::erase(text,'\r');if(text.starts_with("\xef\xbb\xbf"))text.erase(0,3);
    unsigned char bytes[SHA256_DIGEST_LENGTH];SHA256(reinterpret_cast<const unsigned char*>(text.data()),text.size(),bytes);
    static constexpr char digits[]="0123456789abcdef";std::string out;
    for(auto c:bytes){out+=digits[c>>4];out+=digits[c&15];}return out;
}
}
bool HasDungeonSources(const std::map<std::string,std::string>& files){
    const auto found=files.find("quest/quest_list");if(found==files.end())return false;
    auto text=found->second;if(text.starts_with("\xef\xbb\xbf"))text.erase(0,3);
    std::istringstream rows(text);std::string row;
    while(std::getline(rows,row)){
        const auto first=row.find_first_not_of(" \t\r");if(first==std::string::npos||row[first]=='#')continue;
        const auto value=row.substr(first,row.find_last_not_of(" \t\r")-first+1);
        if(Fold(std::filesystem::path(value).lexically_normal().generic_string()).starts_with("quest/dungeon/"))return true;
    }return false;
}
SourceCutover RetireLuaSources(const nlohmann::json& doc,const std::map<std::string,std::string>& files){
    if(doc.at("schema")!=1||!doc.at("catalog").is_array()||!doc.at("locales").at("hu").is_object()||doc.at("sources").size()!=Sources().size())throw std::runtime_error("Invalid native dungeon configuration");
    for(const auto& source:Sources())if(doc.at("sources").at(source.file).get<std::string>()!=source.sha256)throw std::runtime_error("Native dungeon binary/configuration source identity mismatch");
    SourceCutover result{files,{}};auto& list=result.files.at("quest/quest_list");
    auto bytes=list;if(bytes.starts_with("\xef\xbb\xbf"))bytes.erase(0,3);
    std::istringstream rows(bytes);std::ostringstream filtered;std::string row;std::set<std::string> seen;
    while(std::getline(rows,row)){
        const auto first=row.find_first_not_of(" \t\r");
        if(first==std::string::npos||row[first]=='#'){filtered<<row<<'\n';continue;}
        const auto value=row.substr(first,row.find_last_not_of(" \t\r")-first+1);
        const auto path=std::filesystem::path(value).lexically_normal();const auto relative=path.generic_string();
        const bool dungeon=Fold(relative).starts_with("quest/dungeon/");
        const SourceIdentity* identity=nullptr;
        for(const auto& source:Sources())if(relative=="Quest/dungeon/"+std::string(source.file)){identity=&source;break;}
        if(!identity){if(dungeon)throw std::runtime_error("Active dungeon has no reviewed native controller: "+value);filtered<<row<<'\n';continue;}
        if(!seen.insert(relative).second)throw std::runtime_error("Duplicate native dungeon source in quest_list");
        const auto original=files.find("quest/"+relative);
        if(original==files.end()||Digest(original->second)!=identity->sha256)throw std::runtime_error("Custom dungeon differs from reviewed native controller: "+value);
        result.active.emplace(identity->script);
    }
    list=filtered.str();return result;
}
}
