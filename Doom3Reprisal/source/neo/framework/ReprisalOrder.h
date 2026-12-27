// Shared by the game and native launcher. The order file never supplies paths.
// IDs only rank files already enumerated in one of the allowed directories.
#pragma once
#include <algorithm>
#include <map>
#include <string>
#include <vector>

namespace reprisal_order {
inline std::string fold(std::string s) {
    for (char &ch : s) if (ch >= 'A' && ch <= 'Z') ch += 'a' - 'A';
    return s;
}
struct Order {
    struct Slot { size_t position; bool on; };
    static const int limit = 1024 * 1024;
    std::map<std::string, Slot> slots;
    void read(const std::string &text) {
        slots.clear();
        if (text.size() > limit) return;
        for (size_t i = 0, end; i < text.size(); i = end + 1) {
            end = text.find('\n', i);
            if (end == std::string::npos) end = text.size();
            if (end-i < 3 || text[i+1] != ' ' || (text[i] != '+' && text[i] != '-')) continue;
            size_t tail = text[end-1]=='\r' ? end-1 : end;
            if (tail-i > 2048) continue;
            slots.emplace(fold(text.substr(i+2,tail-i-2)), Slot{slots.size(),text[i]=='+'});
        }
    }
    Slot get(const std::string &id) const {
        auto slot = slots.find(fold(id));
        return slot==slots.end() ? Slot{slots.size(),true} : slot->second;
    }
    // D3HDP supplies stock skeletons, while Reanimated supplies a set of
    // mutually dependent models and clips. Keep the animation group after
    // all HD packs, including for old, partial and hand-edited order files.
    // The positions of all other packs relative to one another stay intact.
    template<class Row> static bool protectAnimations(std::vector<Row>& rows) {
        size_t first=rows.size(), lastHD=0;
        for (size_t i=0;i<rows.size();++i) {
            if (rows[i].id=="reanimated" && first==rows.size()) first=i;
            if (rows[i].id=="d3hdp") lastHD=i;
        }
        if (first>=lastHD) return false;
        size_t after=first+1;
        while (after<lastHD && rows[after].id=="reanimated") ++after;
        std::rotate(rows.begin()+first,rows.begin()+after,rows.begin()+lastHD+1);
        return true;
    }
    template<class Row> void apply(std::vector<Row>& rows, bool paired=true) const {
        if (slots.empty()) return;
        std::stable_sort(rows.begin(),rows.end(),[this](const Row& a,const Row& b) {
            return get(a.id).position < get(b.id).position;
        });
        if (paired) protectAnimations(rows);
    }
};
}
