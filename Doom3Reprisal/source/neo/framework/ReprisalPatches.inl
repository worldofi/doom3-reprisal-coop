#include "ReprisalPatchFormat.h"
// Read each selected PK4 independently. Even identical virtual filenames in
// different add-ons participate. Only the winning values survive startup.
namespace {
struct ReprisalValue {
    int layer;
    std::string value;
};
typedef std::map<std::string, ReprisalValue> ReprisalFields;
std::map<std::string, ReprisalFields> reprisalEdits;
bool ReadReprisalPatch(const std::string &bytes, int layer) {
    reprisal_patch::Fields pending;
    if (!reprisal_patch::parse(bytes,pending)) return false;
    for (const auto &block:pending) {
        ReprisalFields &dest=reprisalEdits[block.first];
        for (const auto &field:block.second) dest[field.first]=ReprisalValue{layer,field.second};
    }
    return true;
}
}

void FS_ApplyReprisalPatches(const char *name, const char *path, idDict &dict) {
    if (reprisalEdits.empty()) return;
    auto match=reprisalEdits.find(reprisal_order::fold(name));
    if (match==reprisalEdits.end()) return;
    int base=FS_AddonFilePriority(path);
    for (const auto &field:match->second) {
        if (field.second.layer>=base) dict.Set(field.first.c_str(), field.second.value.c_str());
    }
}

void idFileSystemLocal::IndexReprisalPatches(pack_t *pack) {
    std::vector<fileInPack_t *> files;
    for (int i=0;i<pack->numfiles;++i) {
        const idStr &name=pack->buildBuffer[i].name;
        if (!name.IcmpPrefix("reprisal/patches/") && idStr::CheckExtension(name,".rpatch"))
            files.push_back(&pack->buildBuffer[i]);
    }
    std::stable_sort(files.begin(),files.end(),[](const fileInPack_t *a,const fileInPack_t *b){
        return idStr::Icmp(a->name,b->name)<0;
    });
    int budget=1024*1024;
    for (auto *src:files) {
        idFile_InZip *f=ReadFileFromZip(pack,src,src->name);
        const int len=f ? f->Length() : 0;
        bool ok=false;
        if (len>0 && len<=256*1024 && len<=budget) {
            budget-=len;
            std::string bytes(len,'\0');
            ok=f->Read(&bytes[0],len)==len && ReadReprisalPatch(bytes,addonLayerCount);
        }
        if (f) CloseFile(f);
        if (!ok) common->Warning("Skipping invalid or oversized patch %s in %s",src->name.c_str(),pack->pakFilename.c_str());
        else common->Printf("Reprisal patch: %s\n",src->name.c_str());
    }
}

static void ReprisalInspect_f(const idCmdArgs &args) {
    if (args.Argc()!=2) { common->Printf("usage: reprisalInspect <entityDef>\n"); return; }
    const idDecl *decl=declManager->FindType(DECL_ENTITYDEF,args.Argv(1),false);
    if (!decl) { common->Printf("Unknown entityDef '%s'\n",args.Argv(1)); return; }
    common->Printf("Resolved %s (%s)\n",decl->GetName(),decl->GetFileName());
    decl->Print();
}
