// Shared, side-effect-free grammar for loading patches and previewing overrides.
// Discard the whole output if parse() returns false.
#pragma once
#include "ReprisalOrder.h"
namespace reprisal_patch {
typedef std::map<std::string,std::map<std::string,std::string> > Fields;
struct PatchReader {
    const std::string &text;
    size_t i;
    char peek() {
        while (i < text.size()) {
            if (text[i]==' ' || text[i]=='\n' || text[i]=='\r' || text[i]=='\t') { ++i; continue; }
            if (text.compare(i,2,"//")==0) {
                while (i<text.size() && text[i]!='\n') ++i;
                continue;
            }
            return text[i];
        }
        return 0;
    }
    bool quoted(std::string &s) {
        if (peek()!='"') return false;
        size_t start=++i;
        while (i<text.size() && text[i]!='"') {
            if ((unsigned char)text[i]<32 || i-start>=1023) return false;
            ++i;
        }
        if (i==text.size()) return false;
        s=text.substr(start,i-start);
        ++i;
        return true;
    }
};
inline bool parse(const std::string &bytes, Fields &pending) {
    using reprisal_order::fold;
    if (bytes.find('\0')!=std::string::npos) return false;
    PatchReader p={bytes,0};
    if (bytes.compare(0,3,"\xef\xbb\xbf")==0) p.i=3;
    pending.clear();
    std::string target, key, value;
    while (p.peek()) {
        if (bytes.compare(p.i,9,"entityDef")) return false;
        p.i+=9;
        if (!p.quoted(target) || target.empty() || p.peek()!='{') return false;
        ++p.i;
        target=fold(target);
        while (p.peek()!='}') {
            if (!p.quoted(key) || key.empty() || !p.quoted(value)) return false;
            key=fold(key);
            if (key=="classname" || key=="spawnclass" || key.compare(0,7,"inherit")==0) return false;
            pending[target][key]=value;
        }
        ++p.i;
    }
    if (pending.empty()) return false;
    return true;
}
}
