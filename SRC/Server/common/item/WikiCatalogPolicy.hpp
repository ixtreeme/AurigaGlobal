#pragma once
#include <string_view>

namespace auriga::item
{
// Local acceptance fixtures use cNN[a-z]_*, local_* or *_probe namespaces.
// They remain valid typed definitions for their test inventories, but are not
// published as game content. Imported, reviewed catalog.* definitions are public.
inline bool IsWikiPublishedCode(std::string_view code) noexcept
{
    if (code.empty()) return false;
    if (code.starts_with("catalog.")) return true;
    if (code.starts_with("qa.") || code.starts_with("test.") || code.starts_with("fixture.") ||
        code.starts_with("costume_probe.")) return false;
    for (std::size_t begin = 0; begin < code.size();)
    {
        const auto end = code.find('.', begin);
        const auto part = code.substr(begin, end == code.npos ? code.size() - begin : end - begin);
        if (part.starts_with("local_")) return false;
        if (part.starts_with("new_item_") && part.size() > 9 &&
            part.find_first_not_of("0123456789", 9) == part.npos) return false;
        if (part.size() > 2 && part[0] == 'c' && part[1] >= '0' && part[1] <= '9')
        {
            std::size_t i = 2;
            while (i < part.size() && part[i] >= '0' && part[i] <= '9') ++i;
            while (i < part.size() && part[i] >= 'a' && part[i] <= 'z') ++i;
            if (i < part.size() && part[i] == '_') return false;
        }
        if (end == code.npos) break;
        begin = end + 1;
    }
    return true;
}
}
