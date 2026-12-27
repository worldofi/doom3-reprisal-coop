// Read-only compatibility with the player's installed Classic Resurrection of Evil.
// Shared by the launcher (preflight) and the engine (filtered archive index).
#pragma once
#include <string>
namespace reprisal_roe {
struct Entry { const char *path; const char *alias; };
static const Entry files[] = {
    {"def/weapon_shotgun_double.def"},
    {"script/weapon_shotgun_double.script"},
    {"materials/d3xp.mtr", "materials/remake_double_shotgun.mtr"},
    {"skins/skins_mp.skin", "skins/remake_double_shotgun.skin"},
    {"sound/weapon_ssg.sndshd"},
    {"guis/assets/hud/icons/doublebarrelw.tga"},
    {"models/md5/weapons/doublebarrel_view/new/dbviewmesh.md5mesh"},
    {"models/md5/weapons/doublebarrel_view/new/idle.md5anim"},
    {"models/md5/weapons/doublebarrel_view/new/raise.md5anim"},
    {"models/md5/weapons/doublebarrel_view/new/lower.md5anim"},
    {"models/md5/weapons/doublebarrel_view/new/fire1.md5anim"},
    {"models/md5/weapons/doublebarrel_view/new/fire2.md5anim"},
    {"models/md5/weapons/doublebarrel_view/new/reload.md5anim"},
    {"models/md5/weapons/doublebarrel_view/new/noammo.md5anim"},
    {"models/md5/weapons/shotgun_double_world/worlddbshotgun.md5mesh"},
    {"models/md5/weapons/shotgun_double_world/dbshotgun_idle.md5anim"},
    {"models/md5/weapons/shotgun_double_world/dbshotgun_fire1.md5anim"},
    {"models/md5/weapons/shotgun_double_world/dbshotgun_reload.md5anim"},
    {"models/weapons/doublebarrel/doublebarrel.tga"},
    {"models/weapons/doublebarrel/doublebarrel_bmp.tga"},
    {"models/weapons/doublebarrel/doublebarrel_local.tga"},
    {"models/weapons/doublebarrel/doublebarrel_s.tga"},
    {"models/weapons/doublebarrel/doublebarrel_w.lwo"},
    {"sound/weapons/ssg/fire_04.wav"},
    {"sound/weapons/ssg/click_01.wav"},
    {"sound/weapons/ssg/clack_01.wav"},
    {"sound/weapons/ssg/insert_01.wav"},
    {"sound/weapons/ssg/insert_02.wav"},
    {"sound/weapons/ssg/insert_03.wav"}
};
constexpr int count = sizeof(files) / sizeof(files[0]);
inline const char *name(int i) { return files[i].alias ? files[i].alias : files[i].path; }

// Only expose the selected declaration, never the expansion-wide material/skin files.
inline std::string decl(const std::string &text, const std::string &key) {
    size_t pos = text.find(key);
    while (pos != text.npos) {
        size_t open = text.find_first_not_of(" \n\t", pos + key.size());
        if (open != text.npos && text[open] == '{') {
            int depth = 1;
            for (size_t j = open + 1; j < text.size(); ++j) {
                if (text[j] == '{') ++depth;
                if (text[j] == '}' && --depth == 0) return text.substr(pos, j + 1 - pos) + "\n";
            }
            break;
        }
        pos = text.find(key, pos+key.size());
    }
    return {};
}

// Match the existing BFG adapter's script layout, including savegame statement indices.
// No expansion file is written to the game, profile, or distribution.
inline bool adapt(int index, std::string &text) {
    size_t out = 0;
    for (char c : text) if (c != '\r') text[out++] = c;
    text.resize(out);
    auto replace = [&](const char *oldText, const char *newText) {
        size_t at = text.find(oldText);
        if (at == text.npos) return false;
        text.replace(at, std::char_traits<char>::length(oldText), newText);
        return true;
    };
    if (index == 0) {
        auto first = text.find("model worldmodel_shotgun_double");
        if (first == text.npos) return false;
        text.erase(0, first);
        return replace("\"def_projectile\"", "\"num_projectiles\" \"26\"\n\t\"spread\" \"10\"\n\t\"def_projectile\"")
            && replace("\"weapon_scriptobject\"", "\"weapon_scriptfile\" \"script/weapon_shotgun_double.script\"\n\t\"weapon_scriptobject\"")
            && replace("\"Double Barrel Shotgun\"", "\"Doomstick\"")
            && replace("#str_00100191", "Doomstick")
            && replace("guis/assets/hud/items/shotgun_ammo.tga", "guis/assets/hud/icons/doublebarrelw.tga")
            && replace("\"guis/assets/hud/wpn_2\"", "\"guis/assets/hud/icons/doublebarrelw\"");
    }
    if (index == 1) {
        auto first = text.find("#define SHOTGUN_DOUBLE_FIRERATE\t\t2.2");
        auto constants = text.find("//Shotgun Projectile Information", first);
        auto object = text.find("object weapon_shotgun_double", constants);
        auto volley = text.find("\tlaunchProjectilesEllipse(", object);
        if (volley == text.npos) return false;
        auto last = text.find('\n', text.find("\tlaunchProjectilesEllipse(", volley+1));
        if (last == text.npos) return false;
        text = "#include \"script/doom_defs.script\"\nscriptEvent void ejectBrass();\n" +
            text.substr(first, constants-first) + text.substr(object, volley-object) +
            "\tlaunchProjectiles( getFloatKey( \"num_projectiles\" ), getFloatKey( \"spread\" ), 0, 1.0, 1.0 );\n\tuseAmmo( 1 );" + text.substr(last);
        return replace("WEAPON_NETFIRING || ammoClip > 0", "WEAPON_NETFIRING || ( ammoClip >= SHOTGUN_DOUBLE_REQUIRED && ammoAvail >= SHOTGUN_DOUBLE_REQUIRED )")
            && replace("if ( WEAPON_ATTACK ) {", "if ( WEAPON_ATTACK && ammoInClip() >= SHOTGUN_DOUBLE_REQUIRED ) {");
    }
    if (index == 2) {
        auto visible = decl(text, "models/weapons/doublebarrel/doublebarrel");
        auto hidden = decl(text, "models/weapons/doublebarrel/doublebarrel_invis");
        if (visible.empty() || hidden.empty()) return false;
        text = visible + hidden;
    }
    if (index == 3) text = decl(text, "skin skins/shotgun_double_invis");
    return !text.empty();
}
} // namespace reprisal_roe
