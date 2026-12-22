// The mod manager without the game: the layout reader, the pause menu built from the game's own layout, and the file work.
// modman_test.exe <pause_menu_main.rbf> <empty scratch folder>
#include <windows.h>

#include <cstdio>
#include <fstream>
#include <iterator>

#include "../../src/modman.h"
#include "../../src/pause_menu.h"
#include "../../src/rbf.h"

namespace pm = modsdk::pause_menu;
namespace rbf = modsdk::rbf;
static int bad = 0;
static void check(bool ok, const char* what) {
    printf("%s  %s\n", ok ? "ok  " : "FAIL", what);
    bad += !ok;
}
static void touch(const std::wstring& p, const char* text = "x") {
    FILE* f = _wfopen(p.c_str(), L"wb");
    if (f) fputs(text, f), fclose(f);
}
static bool there(const std::wstring& p) { return GetFileAttributesW(p.c_str()) != INVALID_FILE_ATTRIBUTES; }

int wmain(int, wchar_t** av) {
    std::ifstream in(av[1], std::ios::binary);
    std::vector<uint8_t> raw((std::istreambuf_iterator<char>(in)), {});
    rbf::Document doc;
    std::vector<uint8_t> out;
    std::string why;
    check(rbf::parse(raw.data(), raw.size(), doc, &why), ("the game's layout reads " + why).c_str());
    check(rbf::write(doc, out, &why) && out == raw, "and writes back byte for byte");
    bool safe = true;
    for (size_t n = 0; n < raw.size(); n += 997) safe &= !rbf::parse(raw.data(), n, doc, &why);
    check(safe, "a cut layout is refused");

    std::vector<pm::Page> pages;
    for (int i = 0; i < 7; ++i) {
        pm::Entry on, sure, del;
        on.kind = sure.kind = pm::Entry::Kind::Choice;
        on.label = "Enabled", on.choices = {"Off", "On"}, on.index = i & 1;
        sure.label = "Allow Delete", sure.choices = {"No", "Yes"};
        del.label = "Delete This Mod";
        pages.push_back({"Mod " + std::to_string(i), {on, sure, del}});
    }
    check(pm::build(raw.data(), raw.size(), pages, out, &why), ("seven mods build into it " + why).c_str());
    check(rbf::parse(out.data(), out.size(), doc, &why), "the built menu reads");
    check(rbf::find_named(doc.root, "PREFAB_List_Item_Modsdk") && rbf::find_named(doc.root, "SS_Modsdk_Page_6") &&
              rbf::find_named(doc.root, "PREFAB_List_Item_Settings"), "Mods, the seventh page and Settings are in it");
    const uint32_t step[3] = {0xBB5C7348, 1, pm::name_hash(pm::event_name(3, 0))};
    pm::Event e = pm::decode(pm::kChannel, step, pages);
    check(e.kind == pm::Event::Kind::Adjust && e.page == 3 && e.entry == 0, "a step on Enabled is understood");
    const uint32_t pick[3] = {0xB841988C, 0, pm::name_hash(pm::event_name(6, 2))};
    e = pm::decode(pm::kChannel, pick, pages);
    check(e.kind == pm::Event::Kind::Select && e.page == 6 && e.entry == 2, "Delete is understood");
    const uint32_t other[3] = {0xB841988C, 0, 1234};
    check(pm::decode(pm::kChannel, other, pages).kind == pm::Event::Kind::None, "the game's own events are left alone");

    const std::wstring d = std::wstring(av[2]) + L"\\";
    for (const wchar_t* f : {L"Riptide.asi", L"ViceHook.dll", L"A.asi", L"B.dll.disabled", L"notes.txt", L"C.asi.old"}) touch(d + f);
    CreateDirectoryW((d + L"A").c_str(), nullptr);
    touch(d + L"A\\mod.txt", "name = Super Car\r\nversion=1.2\r\ndescription=Fast = fun\r\n");
    auto mods = modman::scan(d);
    const modman::Mod* a = nullptr;
    const modman::Mod* b = nullptr;
    for (auto& m : mods) (m.stem == L"A" ? a : b) = &m;
    check(mods.size() == 2 && a && b && a->on && !b->on, "only the mods are listed, on and off");
    check(a && a->name == "Super Car" && a->version == "1.2" && a->desc == "Fast = fun", "mod.txt is read");
    check(modman::setOn(d, L"A", L".asi", false).empty() && there(d + L"A.asi.disabled") && !there(d + L"A.asi"), "off");
    check(modman::setOn(d, L"A", L".asi", true).empty() && there(d + L"A.asi"), "on again");
    touch(d + L"A.asi.disabled");
    check(!modman::setOn(d, L"A", L".asi", false).empty() && there(d + L"A.asi"), "two copies: refused, nothing overwritten");
    check(modman::remove(d, L"A", L".asi").empty() && !there(d + L"A.asi") && !there(d + L"A") && there(d + L"Deleted Mods"), "delete moves the file and folder");
    check(!modman::remove(d, L"Riptide", L".asi").empty() && !modman::remove(d, L"vicehook", L".dll").empty() &&
              !modman::remove(d, L"..\\x", L".asi").empty() && there(d + L"Riptide.asi") && there(d + L"ViceHook.dll"), "Riptide, ViceHook and paths are refused");
    check(modman::scan(d).size() == 1, "deleted mods are gone from the list");
    printf("%s\n", bad ? "FAILED" : "ALL PASS");
    return bad != 0;
}
