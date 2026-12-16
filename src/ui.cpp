// Kerosene - menu engine: theme, drawing, navigation, input, text entry.
//
// Input comes from ViceHook's keyboard handler, not GetAsyncKeyState: while a plugin blocks the game's
// input, ViceHook's GetAsyncKeyState hook answers "nothing pressed" to every caller except ViceHook
// itself (vicehook/src/input.cpp), plugins included. The handler is fed from the real key state, only
// while the game window has focus, once per game frame.
#include "kerosene.h"
#include <sstream>

#include <deque>
#include <fstream>
#include <map>

namespace ui {

Settings settings;

// ---------------------------------------------------------------------------------------------
//  Theme
// ---------------------------------------------------------------------------------------------
namespace {
constexpr uint32_t WithA(uint32_t c, uint32_t a) { return (c & 0xFFFFFF00u) | (a & 0xFFu); }

uint32_t LerpColor(uint32_t a, uint32_t b, float t) {
    uint32_t out = 0;
    for (int sh = 0; sh <= 24; sh += 8) {
        float ca = float((a >> sh) & 0xFF), cb = float((b >> sh) & 0xFF);
        out |= uint32_t(ca + (cb - ca) * t + 0.5f) << sh;
    }
    return out;
}

struct Accent { const char* name; uint32_t primary, secondary; };
const Accent kAccents[] = {
    {"Riptide", 0x22E6D2FF, 0xFF7A59FF},          // Riptide's own: sea-foam aqua and sunset coral
    {"Sunset Coral", 0xFF7A59FF, 0xFFC857FF},
    {"Neon Vice", 0xFF3EA5FF, 0x2EE6FFFF},
    {"Violet Night", 0xA66BFFFF, 0xFF5FA8FF},
    {"Leonida Mint", 0x3CF5BEFF, 0x2EB8FFFF},
    {"Christmas (Limited)", 0xFF3B4EFF, 0x34D67AFF},  // holiday edition: red-green banner, snow, candy-cane title bar
};

// Everything a theme file (Kerosene\themes\*.ini) can set. X(variable, default, key in the theme file).
// The built-in themes use these defaults; a custom theme starts from them and overrides what it lists.
#define KEROSENE_THEME_COLORS(X)     X(BannerTop, 0x0B2A4AFF, "banner_top") X(BannerBottom, 0x071A2EFF, "banner_bottom")     X(TitleBar, 0x07131FF2, "title_bar") X(CrumbBar, 0x07131FF2, "breadcrumb") X(Panel, 0x07131FE8, "panel")     X(RowStripe, 0x00000000, "row_stripe") X(DescBg, 0x0A1A29F2, "description") X(FooterBg, 0x050E18F8, "footer")     X(Track, 0xBFEFFF18, "scrollbar") X(Text, 0xE3F1F8FF, "text") X(TextSel, 0xFFFFFFFF, "text_selected")     X(TextDim, 0xA9C2D1FF, "text_dim") X(TextMuted, 0x7A95A7FF, "text_muted") X(Shadow, 0x000000B0, "text_shadow")     X(On, 0x22E6D2FF, "toggle_on") X(Off, 0x7890A0FF, "toggle_off") X(TrackOff, 0x1B2B3AFF, "toggle_track")     X(Exp, 0xFFB547FF, "badge_exp") X(NA, 0x6E8394FF, "badge_na") X(Border, 0x00000000, "border_color")     X(Sel, 0x00000000, "selection_color") X(Glow, 0x00000000, "glow_color")
#define KEROSENE_THEME_SIZES(X) \
    X(BannerH, 0.088f, "banner_height") X(TitleH, 0.036f, "title_height") X(CrumbH, 0.024f, "breadcrumb_height") \
    X(RowH, 0.0350f, "row_height") X(PadX, 0.012f, "padding") X(FooterRowH, 0.021f, "footer_row_height") \
    X(TextTitle, 0.022f, "text_title") X(TextRow, 0.0180f, "text_row") X(TextDesc, 0.0150f, "text_description") \
    X(TextSmall, 0.0135f, "text_small") X(TextFooter, 0.0125f, "text_footer") X(BorderPx, 0.f, "border_width") \
    X(GlowPx, 0.f, "glow_size") X(RoundPx, 12.f, "corner_radius")
namespace th {
#define X(v, d, k) uint32_t v = d;
KEROSENE_THEME_COLORS(X)
#undef X
#define X(v, d, k) float v = d;
KEROSENE_THEME_SIZES(X)
#undef X
int MaxVisible = 11;
constexpr float SliderBoxW = 0.076f, ListBoxW = 0.104f;
constexpr float TitleAspect = 1024.0f / 128.0f;   // Kerosene\titles\*.png canvas
// Segoe UI (ViceHook's overlay font): baseline 1.079 em below the box top, cap height 0.70 em.
constexpr float CapCentre = 0.74f;
constexpr float CharW = 0.56f;  // average advance of Segoe UI Semibold, em
}  // namespace th
}  // namespace

const char* const kAccentNames[] = {"Riptide", "Sunset Coral", "Neon Vice", "Violet Night", "Leonida Mint", "Christmas (Limited)"};
const int kAccentCount = 6;
const int kChristmasAccent = 5;

// ---- custom themes: Kerosene\themes\*.ini (see themes\README.txt) ----
namespace {
struct CustomTheme { std::string file, name; };
std::vector<CustomTheme> g_custom;
int g_applied = -1;                 // settings.accent the th:: values were last built for
std::string g_appliedFile;
FILETIME g_appliedTime{};
double g_nextWatch = 0;
uint32_t g_acc = 0, g_acc2 = 0;
struct ThemeLook {
    bool snow = false, candy = false, stripes = true, bannerLines = true, site = true, version = true,
         pageTitles = true, selBar = true;
    int logo = -1, banner = -1, background = -1, selection = -1, description = -1, footer = -1;
    float logoAspect = 1.f, logoScale = 1.f, bannerAlpha = 1.f, backgroundAlpha = 1.f, selectionAlpha = 1.f;
};
ThemeLook g_look;
std::map<std::string, int> g_texCache;
std::wstring themesDir() { return util::dataDir() + L"themes\\"; }

bool parseColor(std::string v, uint32_t* out) {
    v = util::trim(v);
    if (v.empty()) return false;
    if (v[0] == '#') {
        v = v.substr(1);
        if (v.size() != 6 && v.size() != 8) return false;
        for (char c : v) if (!isxdigit(uint8_t(c))) return false;
        uint32_t x = uint32_t(strtoul(v.c_str(), nullptr, 16));
        *out = v.size() == 6 ? (x << 8 | 0xFF) : x;
        return true;
    }
    int c[4] = {0, 0, 0, 255}, n = 0;  // r, g, b[, a]
    for (const std::string& part : util::split(v, ','))
        if (n < 4) c[n++] = std::max(0, std::min(255, atoi(util::trim(part).c_str())));
    if (n < 3) return false;
    *out = uint32_t(c[0]) << 24 | uint32_t(c[1]) << 16 | uint32_t(c[2]) << 8 | uint32_t(c[3]);
    return true;
}
float pngAspect(const std::wstring& path) {
    unsigned char h[24] = {};
    FILE* f = _wfopen(path.c_str(), L"rb");
    if (!f) return 0.f;
    fread(h, 1, sizeof(h), f);
    fclose(f);
    auto be = [&](int o) { return float(uint32_t(h[o]) << 24 | uint32_t(h[o + 1]) << 16 | uint32_t(h[o + 2]) << 8 | h[o + 3]); };
    return be(20) > 0.f ? be(16) / be(20) : 0.f;
}
int themeImage(const util::Ini& ini, const char* key, float* aspect = nullptr) {
    std::string v = util::trim(ini.get(key));
    if (v.empty()) return -1;
    std::wstring path = themesDir() + util::toWide(v);
    if (aspect) *aspect = pngAspect(path);
    auto it = g_texCache.find(util::toUtf8(path));
    if (it != g_texCache.end()) return it->second;
    int t = util::fileExists(path) ? createTexture(util::toUtf8(path).c_str()) : -1;
    if (t < 0) util::log("theme: image %s not found or not a PNG", v.c_str());
    g_texCache[util::toUtf8(path)] = t;
    return t;
}
bool fileTime(const std::wstring& p, FILETIME* t) {
    WIN32_FILE_ATTRIBUTE_DATA d;
    if (!GetFileAttributesExW(p.c_str(), GetFileExInfoStandard, &d)) return false;
    *t = d.ftLastWriteTime;
    return true;
}

// Build th:: and the accents for settings.accent: a built-in theme, or a file in themes\.
void applyTheme() {
    const int idx = settings.accent;
#define X(v, d, k) th::v = d;
    KEROSENE_THEME_COLORS(X)
    KEROSENE_THEME_SIZES(X)
#undef X
    th::MaxVisible = 11;
    g_look = ThemeLook{};
    g_appliedFile.clear();
    g_applied = idx;
    if (idx < kAccentCount) {
        const Accent& a = kAccents[std::max(0, idx)];
        g_acc = a.primary;
        g_acc2 = a.secondary;
        th::On = idx == kChristmasAccent ? a.secondary : a.primary;  // switches in the theme's colour (Christmas: its green)
        return;
    }
    if (idx - kAccentCount >= int(g_custom.size())) {  // the file went away
        settings.accent = g_applied = 0;
        g_acc = kAccents[0].primary;
        g_acc2 = kAccents[0].secondary;
        return;
    }
    const CustomTheme& ct = g_custom[size_t(idx - kAccentCount)];
    const std::wstring path = themesDir() + util::toWide(ct.file);
    util::Ini ini;
    ini.load(path);
    g_appliedFile = ct.file;
    fileTime(path, &g_appliedTime);
    // base: a built-in theme to start from (its accents; Christmas also brings snow and the candy cane)
    int base = 0;
    const std::string b = util::lower(util::trim(ini.get("base")));
    for (int i = 0; i < kAccentCount; ++i)
        if (!b.empty() && util::lower(kAccents[i].name).find(b) == 0) base = i;
    g_acc = kAccents[base].primary;
    g_acc2 = kAccents[base].secondary;
    if (base == kChristmasAccent) {
        g_look.snow = g_look.candy = true;
        th::BannerTop = 0x7A1426FF;
        th::BannerBottom = 0x0D2617FF;
    }
    parseColor(ini.get("accent"), &g_acc);
    parseColor(ini.get("accent2"), &g_acc2);
#define X(v, d, k) parseColor(ini.get(k), &th::v);
    KEROSENE_THEME_COLORS(X)
#undef X
    const float textScale = std::max(0.5f, std::min(2.f, ini.getf("text_scale", 1.f)));
    const float sizeScale = std::max(0.5f, std::min(2.f, ini.getf("size_scale", 1.f)));
// (the pixel sizes were held to 0.3 like the rest until 1.7.0, so a theme's glow and border never showed at their size)
#define X(v, d, k) th::v = std::max(0.f, std::min(&th::v == &th::BorderPx || &th::v == &th::GlowPx || &th::v == &th::RoundPx ? 40.f : 0.3f, ini.getf(k, th::v)));
    KEROSENE_THEME_SIZES(X)
#undef X
    for (float* t : {&th::TextTitle, &th::TextRow, &th::TextDesc, &th::TextSmall, &th::TextFooter}) *t *= textScale;
    for (float* t : {&th::BannerH, &th::TitleH, &th::CrumbH, &th::RowH, &th::FooterRowH}) *t *= sizeScale;
    th::MaxVisible = std::max(4, std::min(20, ini.geti("rows_visible", th::MaxVisible)));
    auto flag = [&](const char* k, bool* v) { *v = ini.geti(k, *v ? 1 : 0) != 0; };
    flag("snow", &g_look.snow);
    flag("candy_cane", &g_look.candy);
    flag("row_stripes", &g_look.stripes);
    flag("banner_lines", &g_look.bannerLines);
    flag("show_site", &g_look.site);
    flag("show_version", &g_look.version);
    flag("page_title_images", &g_look.pageTitles);
    flag("selection_bar", &g_look.selBar);
    g_look.logo = themeImage(ini, "logo_image", &g_look.logoAspect);
    g_look.banner = themeImage(ini, "banner_image");
    g_look.background = themeImage(ini, "background_image");
    g_look.selection = themeImage(ini, "selection_image");
    g_look.description = themeImage(ini, "description_image");
    g_look.footer = themeImage(ini, "footer_image");
    g_look.logoScale = std::max(0.2f, std::min(1.5f, ini.getf("logo_scale", 1.f)));
    g_look.bannerAlpha = std::max(0.f, std::min(1.f, ini.getf("banner_image_opacity", 1.f)));
    g_look.backgroundAlpha = std::max(0.f, std::min(1.f, ini.getf("background_image_opacity", 1.f)));
    g_look.selectionAlpha = std::max(0.f, std::min(1.f, ini.getf("selection_image_opacity", 1.f)));
    util::log("theme: %s (%s) applied", ct.name.c_str(), ct.file.c_str());
}
void ensureTheme() {
    if (g_applied != settings.accent) applyTheme();
}
void watchTheme() {  // drawMenu only
    // Live editing: save the theme file and it's re-read within a second.
    const double now = util::now();
    if (g_appliedFile.empty() || now < g_nextWatch) return;
    g_nextWatch = now + 1.0;
    FILETIME t;
    if (fileTime(themesDir() + util::toWide(g_appliedFile), &t) && CompareFileTime(&t, &g_appliedTime) != 0) {
        g_texCache.clear();  // images may have changed too (the old textures stay with ViceHook)
        applyTheme();
    }
}
}  // namespace

std::vector<std::string> themeNames() {
    std::vector<std::string> v(kAccentNames, kAccentNames + kAccentCount);
    for (const CustomTheme& t : g_custom) v.push_back(t.name);
    return v;
}
int themeCount() { return kAccentCount + int(g_custom.size()); }
std::string themeFile(int idx) { return idx >= kAccentCount && idx < themeCount() ? g_custom[size_t(idx - kAccentCount)].file : ""; }
int themeByFile(const std::string& file) {
    for (size_t i = 0; i < g_custom.size(); ++i)
        if (util::lower(g_custom[i].file) == util::lower(file)) return kAccentCount + int(i);
    return -1;
}
static void refreshThemeLists(const std::vector<std::string>& names);
int reloadThemes() {
    const std::string keep = themeFile(settings.accent);
    std::vector<CustomTheme> found;
    WIN32_FIND_DATAW fd;
    HANDLE h = FindFirstFileW((themesDir() + L"*.ini").c_str(), &fd);
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            CustomTheme t;
            t.file = util::toUtf8(fd.cFileName);
            util::Ini ini;
            ini.load(themesDir() + fd.cFileName);
            t.name = util::trim(ini.get("name"));
            if (t.name.empty()) t.name = t.file.substr(0, t.file.size() - 4);
            found.push_back(t);
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }
    std::sort(found.begin(), found.end(), [](const CustomTheme& a, const CustomTheme& b) { return util::lower(a.name) < util::lower(b.name); });
    g_custom = found;
    // Keep the selected custom theme selected (its index can move); a deleted one falls back to Riptide.
    if (!keep.empty()) {
        const int i = themeByFile(keep);
        settings.accent = i >= 0 ? i : 0;
    }
    settings.accent = std::max(0, std::min(settings.accent, themeCount() - 1));
    g_applied = -1;  // re-read the selected file (images stay cached by path: no new textures)
    // The theme pickers (every list row bound to settings.accent) get the new names.
    refreshThemeLists(themeNames());
    return int(g_custom.size());
}
uint32_t accent() { ensureTheme(); return g_acc; }
uint32_t accent2() { ensureTheme(); return g_acc2; }

// ---------------------------------------------------------------------------------------------
//  Menu model
// ---------------------------------------------------------------------------------------------
namespace {
std::deque<Menu> g_menus;  // deque: references stay valid while menus are created during building
struct Frame { int menu; int sel; int top; };
std::vector<Frame> g_nav;
bool g_open = false, g_blockLinger = false;
float g_fade = 0.f, g_hl = 0.f;
float g_descH = -1.f, g_descT = 0.f;  // help box height on screen and the height it is easing toward
bool g_snap = true;

void clampScroll(Frame& f, int n) {
    int vis = std::min(n, th::MaxVisible);
    if (n <= 0) { f.sel = f.top = 0; return; }
    f.sel = std::max(0, std::min(f.sel, n - 1));
    if (f.sel < f.top) f.top = f.sel;
    if (f.sel >= f.top + vis) f.top = f.sel - vis + 1;
    f.top = std::max(0, std::min(f.top, n - vis));
}
}  // namespace

int create(const char* title, const char* image) {
    g_menus.emplace_back();
    g_menus.back().title = title ? title : "";
    g_menus.back().image = image ? image : "";
    return int(g_menus.size() - 1);
}
Menu& get(int id) { return g_menus[size_t(id)]; }
static void refreshThemeLists(const std::vector<std::string>& names) {
    for (Menu& m : g_menus)
        for (Item& it : m.items)
            if (it.i == &settings.accent) it.opts = names;
}
int currentMenu() { return g_nav.empty() ? -1 : g_nav.back().menu; }
const Item* currentItem() {
    if (!g_open || g_nav.empty()) return nullptr;
    const Frame& f = g_nav.back();
    const Menu& m = g_menus[size_t(f.menu)];
    return f.sel >= 0 && f.sel < int(m.items.size()) ? &m.items[size_t(f.sel)] : nullptr;
}

static Item& addItem(Menu& m, Type t, std::string label, std::string desc) {
    m.items.emplace_back();
    Item& it = m.items.back();
    it.type = t;
    it.label = std::move(label);
    it.desc = std::move(desc);
    return it;
}
Menu& Menu::action(std::string l, std::string d, std::function<void()> fn) {
    addItem(*this, Type::Action, std::move(l), std::move(d)).fn = std::move(fn);
    return *this;
}
Menu& Menu::toggle(std::string l, bool* v, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::Toggle, std::move(l), std::move(d));
    it.b = v; it.fn = std::move(c);
    return *this;
}
Menu& Menu::integer(std::string l, int* v, int mn, int mx, int step, const char* f, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::Int, std::move(l), std::move(d));
    it.i = v; it.imin = mn; it.imax = mx; it.istep = step; it.fmt = f; it.fn = std::move(c);
    return *this;
}
Menu& Menu::real(std::string l, float* v, float mn, float mx, float step, const char* f, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::Float, std::move(l), std::move(d));
    it.f = v; it.fmin = mn; it.fmax = mx; it.fstep = step; it.fmt = f; it.fn = std::move(c);
    return *this;
}
Menu& Menu::list(std::string l, int* idx, std::vector<std::string> o, std::string d, std::function<void()> c) {
    Item& it = addItem(*this, Type::List, std::move(l), std::move(d));
    it.i = idx; it.opts = std::move(o); it.fn = std::move(c);
    return *this;
}
Menu& Menu::link(std::string l, int target, std::string d, std::function<void()> before) {
    Item& it = addItem(*this, Type::Link, std::move(l), std::move(d));
    it.target = target; it.fn = std::move(before);
    return *this;
}
Menu& Menu::info(std::string l, std::string d, std::function<std::string()> v) {
    addItem(*this, Type::Info, std::move(l), std::move(d)).value = std::move(v);
    return *this;
}
Menu& Menu::exp() { if (!items.empty()) items.back().badge = Badge::Exp; return *this; }
Menu& Menu::na() { if (!items.empty()) items.back().badge = Badge::NA; return *this; }
Menu& Menu::val(std::function<std::string()> v) { if (!items.empty()) items.back().value = std::move(v); return *this; }
Menu& Menu::star(std::function<bool()> is, std::function<void()> flip) {
    if (!items.empty()) items.back().starred = std::move(is), items.back().flipStar = std::move(flip);
    return *this;
}
Menu& Menu::tag(uint64_t t) { if (!items.empty()) items.back().tag = t; return *this; }

Menu& Menu::right(std::function<void()> fn, std::string hint) {
    if (!items.empty()) items.back().onRight = std::move(fn), items.back().rightHint = std::move(hint);
    return *this;
}

static void runRebuild(int id) {
    Menu& m = get(id);
    if (m.rebuild) {
        m.items.clear();
        m.rebuild(m);
    }
}
void rebuildClosed(int id) {
    if (id >= 0 && id < int(g_menus.size()) && !inPath(id)) runRebuild(id);
}

void push(int id) {
    if (id < 0 || id >= int(g_menus.size())) return;
    runRebuild(id);
    g_nav.push_back({id, 0, 0});
    g_snap = true;
}
void pop() {
    if (g_nav.size() > 1) {
        g_nav.pop_back();
        runRebuild(g_nav.back().menu);
        clampScroll(g_nav.back(), int(get(g_nav.back().menu).items.size()));
        g_snap = true;
    } else {
        close();
    }
}
void refresh() {
    if (g_nav.empty()) return;
    runRebuild(g_nav.back().menu);
    clampScroll(g_nav.back(), int(get(g_nav.back().menu).items.size()));
}
void open() {
    if (g_nav.empty()) push(0);
    else refresh();
    g_open = true;
    reloadThemes();  // pick up theme files added while the menu was closed
    g_snap = true;
}
void close() { g_open = false; g_blockLinger = true; }
void openAt(const std::vector<int>& path) {
    g_nav.clear();
    for (int id : path) push(id);
    open();
}
bool inPath(int id) {
    for (const Frame& f : g_nav) if (f.menu == id) return true;
    return false;
}
bool isOpen() { return g_open; }
bool hidden() { return settings.cleanMode && !g_open; }

// ---------------------------------------------------------------------------------------------
//  Input
// ---------------------------------------------------------------------------------------------
namespace {
bool g_down[256];
int g_presses[256];       // presses since last frame (a tap shorter than a frame still counts)
bool g_pressedNow[256];   // this frame's view
bool g_usingPad = false;

enum Btn { B_UP, B_DOWN, B_LEFT, B_RIGHT, B_SELECT, B_BACK, B_TOGGLE, B_COUNT };
struct BtnState { bool down = false, pressed = false, fired = false; double downAt = 0, nextAt = 0; };
BtnState g_btn[B_COUNT];
constexpr double kRepeatDelay = 0.32, kRepeatRate = 0.075, kRepeatFast = 0.030, kFastAfter = 1.2;

bool isPadKey(int vk) { return vk >= VK_GAMEPAD_A && vk <= VK_GAMEPAD_RIGHT_THUMBSTICK_LEFT; }
}  // namespace

// ---- hotkeys ----------------------------------------------------------------------------------
namespace {
struct KeyName { int vk; const char* name; };
// Keys that can be hotkeys: none the menu navigates with (arrows, Enter, Backspace, numpad 0-8), none ViceHook
// uses (` console, Insert reload), no letters or digits the game is played with.
const KeyName kKeyNames[] = {
    {VK_F1, "F1"}, {VK_F2, "F2"}, {VK_F3, "F3"}, {VK_F4, "F4"}, {VK_F5, "F5"}, {VK_F6, "F6"}, {VK_F7, "F7"},
    {VK_F8, "F8"}, {VK_F9, "F9"}, {VK_F10, "F10"}, {VK_F11, "F11"}, {VK_F12, "F12"}, {VK_HOME, "Home"},
    {VK_END, "End"}, {VK_PRIOR, "Page Up"}, {VK_NEXT, "Page Down"}, {VK_DELETE, "Delete"}, {VK_MULTIPLY, "Num *"},
    {VK_DIVIDE, "Num /"}, {VK_SUBTRACT, "Num -"}, {VK_ADD, "Num +"}, {VK_SCROLL, "Scroll Lock"}, {VK_PAUSE, "Pause"},
};
const char* const kHotkeyLabels[] = {"Open / Close Menu", "Clean Recording Mode", "Ghost Observer", "No Clip", "First Person", "Free Cam", "Teleport to Waypoint", "Teleport to Where You Look", "Builder Mode", "Telekinesis: Grab / Throw", "Auto Drive"};
const char* const kHotkeyIni[] = {"menu_key", "clean_key", "ghost_key", "noclip_key", "first_person_key", "freecam_key", "waypoint_key", "look_teleport_key", "builder_key", "telekinesis_key", "auto_drive_key"};
// Riptide under darner: F4 opens the menu (where ChronoSense / Kerosene had it on the owner's PC) and F10 is the free
// cam (as the Free Cam mod had it; Shift+F10 no clip, Ctrl+F10 moves you to the camera), so clean recording moves to F12.
const int kAutoVictory[] = {VK_F7, VK_F8, VK_F9, VK_F11, VK_F5, VK_F10, VK_END, VK_HOME, VK_PRIOR, VK_NEXT, VK_DELETE};
const int kAutoDarner[] = {VK_F4, VK_F12, VK_F6, VK_F11, VK_F5, VK_F10, VK_END, VK_HOME, VK_PRIOR, VK_NEXT, VK_DELETE};  // darner: F1-F3, F7-F9
static_assert(sizeof(kHotkeyLabels) / sizeof(kHotkeyLabels[0]) == size_t(Hotkey::Count), "a label per hotkey");
// larp (LarpCity) uses F5 (force on-foot), F6 (mouse), F7 (first person), F8 (car camera auto-center), F9 (performance
// panel) and F10 (settings), so Riptide stays on F1-F4, F11, F12 and the keys above the arrows there.
const int kAutoLarp[] = {VK_F4, VK_F3, VK_F2, VK_F11, VK_F12, VK_F1, VK_END, VK_HOME, VK_PRIOR, VK_NEXT, VK_DELETE};
// VODKA (skuza's fork of larp) keeps F5 (force on-foot), F6 (cursor lock), F7 (first person), F8 (car camera
// auto-center), F9 (performance HUD), F10 (its settings), [ and ] (aim sensitivity) and the letters in its
// bindings.ini (H headlights, G quick throw, X shoulder, N horn, Q E C V F R Tab, I J K L look). Read in vodka.exe's
// stock bindings and Kerosene 0.12's notes, 2026-12-14.
const int kAutoVodka[] = {VK_F4, VK_F1, VK_F2, VK_F11, VK_F12, VK_F3, VK_END, VK_HOME, VK_PRIOR, VK_NEXT, VK_DELETE};

std::function<void(int)> g_captureDone;
bool g_capturing = false;
int g_captured = -1;        // set by the keyboard handler, handed to g_captureDone on the UI fiber
double g_captureSince = 0;
int g_swallowUp = 0;        // the captured key: its release is not a press for the menu
}  // namespace

// The layer, by the name of the program the game runs in: vodka*.exe (VODKA), darner*.exe, larp*.exe (listed as CNF;
// a larp*.exe with vodka-launcher.exe beside it is an older VODKA), minixs / bandaid (larp forks), else VIctory.
Layer layer() {
    static int cached = -1;
    if (cached < 0) {
        wchar_t path[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, path, MAX_PATH);
        const wchar_t* name = wcsrchr(path, L'\\');
        name = name ? name + 1 : path;
        Layer l = Layer::Victory;
        if (_wcsnicmp(name, L"vodka", 5) == 0) l = Layer::Vodka;
        else if (_wcsnicmp(name, L"darner", 6) == 0) l = Layer::Darner;
        else if (_wcsnicmp(name, L"minixs", 6) == 0 || _wcsnicmp(name, L"bandaid", 7) == 0) l = Layer::Larp;
        else if (_wcsnicmp(name, L"larp", 4) == 0) {
            std::wstring folder(path, size_t(name - path));
            const DWORD a = GetFileAttributesW((folder + L"vodka-launcher.exe").c_str());
            l = a != INVALID_FILE_ATTRIBUTES && !(a & FILE_ATTRIBUTE_DIRECTORY) ? Layer::Vodka : Layer::Larp;
        }
        cached = int(l);
    }
    return Layer(cached);
}
bool underDarner() { return layer() == Layer::Darner; }
bool larpFamily() { return layer() == Layer::Larp || layer() == Layer::Vodka; }
const char* layerName() {
    switch (layer()) {
        case Layer::Darner: return "darner";
        case Layer::Larp: return "larp (CNF)";
        case Layer::Vodka: return "Vodka";
        default: return "VIctory";
    }
}
std::string keyName(int vk) {
    for (const KeyName& k : kKeyNames) if (k.vk == vk) return k.name;
    return "";
}
int keyFromName(const std::string& name) {
    const std::string n = util::lower(util::trim(name));
    if (n.size() > 2 && n[0] == '0' && n[1] == 'x') {
        const int vk = int(strtol(n.c_str(), nullptr, 16));
        return keyName(vk).empty() ? 0 : vk;
    }
    for (const KeyName& k : kKeyNames) if (util::lower(k.name) == n) return k.vk;
    return 0;
}
bool reservedKey(int vk, std::string* who) {
    if (underDarner() && (vk == VK_F1 || vk == VK_F2 || vk == VK_F3 || vk == VK_F7 || vk == VK_F8 || vk == VK_F9)) {
        if (who) *who = vk == VK_F1 ? "darner's settings menu" : vk == VK_F2 ? "darner's what-limits-fps line"
                      : vk == VK_F3 ? "darner's stats panel" : vk == VK_F7 ? "darner's hard GPU flush"
                      : vk == VK_F8 ? "darner's car camera auto-center" : "darner's mouse aiming on / off";
        return true;
    }
    if (larpFamily() && vk >= VK_F5 && vk <= VK_F10) {
        static const char* const larp[] = {"force on-foot", "the mouse release", "first-person view",
                                           "car camera auto-center", "performance panel", "settings menu"};
        static std::string text;
        text = std::string(layer() == Layer::Vodka ? "Vodka's " : "larp's ") + larp[vk - VK_F5];
        if (who) *who = text;
        return true;
    }
    return false;
}
int autoHotkey(Hotkey h) {
    const Layer l = layer();
    return (l == Layer::Darner ? kAutoDarner : l == Layer::Larp ? kAutoLarp : l == Layer::Vodka ? kAutoVodka : kAutoVictory)[int(h)];
}
// The key in effect: the one you picked (unless the emulator has it: it would do both), else the automatic one,
// else, when another hotkey already has that, the first spare key nobody has. Two hotkeys never share a key.
int hotkey(Hotkey h) {
    const auto picked = [](int k) { return k > 0 && !keyName(k).empty() && !reservedKey(k, nullptr); };
    const int i = int(h);
    if (picked(settings.keys[i])) return settings.keys[i];
    int used[int(Hotkey::Count)] = {}, n = 0;
    for (int j = 0; j < int(Hotkey::Count); ++j)
        if (j != i && picked(settings.keys[j])) used[n++] = settings.keys[j];
    for (int j = 0; j < i; ++j)
        if (!picked(settings.keys[j])) used[n++] = hotkey(Hotkey(j));
    const auto taken = [&](int vk) {
        for (int k = 0; k < n; ++k) if (used[k] == vk) return true;
        return reservedKey(vk, nullptr);
    };
    const int a = autoHotkey(h);
    if (!taken(a)) return a;
    static const int kSpare[] = {VK_F12, VK_F11, VK_F3, VK_F2, VK_F1, VK_F4, VK_HOME, VK_END, VK_PRIOR, VK_NEXT,
                                 VK_DELETE, VK_DIVIDE, VK_MULTIPLY, VK_PAUSE, VK_SCROLL};
    for (int vk : kSpare) if (!taken(vk)) return vk;
    return 0;
}
const char* hotkeyLabel(Hotkey h) { return kHotkeyLabels[int(h)]; }
const char* hotkeyIniKey(Hotkey h) { return kHotkeyIni[int(h)]; }
static bool g_captureAny = false;  // captureAnyKey: letters, mouse buttons and pad buttons too
void captureKey(std::function<void(int)> done) {
    g_captureAny = false;
    g_captureDone = std::move(done);
    g_captured = -1;
    g_captureSince = util::now();
    g_capturing = true;
}
bool capturingKey() { return g_capturing; }
void captureAnyKey(std::function<void(int)> done) {
    captureKey(std::move(done));
    g_captureAny = true;
}
void finishCapture(int vk) {
    if (g_capturing && g_captured < 0) g_captured = vk;
}

// Keyboard handler (script thread). While a key is being captured, key presses go to the capture, not the menu.
void onKeyboard(DWORD key, WORD, BYTE, BOOL, BOOL, BOOL wasDown, BOOL isUp) {
    if (key >= 256) return;
    if (g_capturing && !isUp && g_captureAny) {
        if (wasDown) return;
        g_captured = key == VK_ESCAPE ? 0 : int(key);
        if (key != VK_ESCAPE) g_swallowUp = int(key);
        return;
    }
    if (g_capturing && !isUp) {
        if (wasDown || isPadKey(int(key))) return;  // auto-repeat (the Enter that started it), pad buttons
        if (key == VK_ESCAPE) g_captured = 0;
        else if (!keyName(int(key)).empty()) g_captured = int(key), g_swallowUp = int(key);
        return;  // a key that can't be a hotkey: keep waiting, and don't let it move the menu
    }
    if (isUp && int(key) == g_swallowUp) {
        g_swallowUp = 0;
        g_down[key] = false;
        return;
    }
    g_down[key] = !isUp;
    if (!isUp) {
        ++g_presses[key];
        g_usingPad = isPadKey(int(key));
    }
}

// UI fiber, each frame: finish a capture.
static void captureTick(double now) {
    if (!g_capturing) return;
    int got = g_captured;
    if (got < 0 && now - g_captureSince > 10.0) got = 0;  // nothing pressed: give up
    if (got < 0) return;
    g_capturing = false;
    g_captured = -1;
    auto done = std::move(g_captureDone);
    g_captureDone = nullptr;
    if (done) done(got);
}

static double g_padToggleAt = 0;
double padToggleAt() { return g_padToggleAt; }
static uint32_t g_paddleNow = 0, g_paddlePrev = 0;
static bool g_rbRight = false;  // RB + d-pad right went down this frame
bool paddlePressed(int n) {
    if (n < 1 || n > 4) return false;
    const uint32_t bit = 1u << (n - 1);
    return (g_paddleNow & bit) && !(g_paddlePrev & bit);
}
bool padAttackPressed() {
    const int a = settings.padAttack;
    return a == 1 ? g_rbRight : a >= 2 && a <= 5 && paddlePressed(a - 1);
}
const char* padMenuName() {
    static const char* const kNames[] = {"RB+Left", "P1", "P2", "P3", "P4"};
    return kNames[std::clamp(settings.padMenu, 0, 4)];
}
bool keyDown(int vk) { return vk > 0 && vk < 256 && g_down[vk]; }
bool usingPad() { return g_usingPad; }
bool keyPressed(int vk) { return vk > 0 && vk < 256 && g_pressedNow[vk]; }

static void updateInput(double now) {
    for (int k = 0; k < 256; ++k) {
        g_pressedNow[k] = g_presses[k] > 0;
        g_presses[k] = 0;
    }
    const bool rb = g_down[VK_GAMEPAD_RIGHT_SHOULDER];
    g_paddlePrev = g_paddleNow;
    g_paddleNow = util::paddles();
    // RB + d-pad right: Bodyguards Attack (Dev-gu, 2026-12-08). RB is the game's cover button too: noted for player.cpp.
    g_rbRight = rb && g_pressedNow[VK_GAMEPAD_DPAD_RIGHT];
    if (g_rbRight && settings.padAttack == 1) g_padToggleAt = now;
    auto raw = [&](int b) -> std::pair<bool, bool> {  // {held, pressed this frame}
        auto any = [&](std::initializer_list<int> vks) {
            bool h = false, p = false;
            for (int vk : vks) { h = h || g_down[vk]; p = p || g_pressedNow[vk]; }
            return std::make_pair(h, p);
        };
        switch (b) {
        case B_UP:     return any({VK_UP, VK_NUMPAD8, VK_GAMEPAD_DPAD_UP});
        case B_DOWN:   return any({VK_DOWN, VK_NUMPAD2, VK_GAMEPAD_DPAD_DOWN});
        case B_LEFT: {
            auto r = any({VK_LEFT, VK_NUMPAD4});
            if (!rb) { r.first = r.first || g_down[VK_GAMEPAD_DPAD_LEFT]; r.second = r.second || g_pressedNow[VK_GAMEPAD_DPAD_LEFT]; }
            return r;
        }
        case B_RIGHT: {  // with RB held, d-pad right is the Bodyguards Attack shortcut, not a menu move
            auto r = any({VK_RIGHT, VK_NUMPAD6});
            if (!rb) { r.first = r.first || g_down[VK_GAMEPAD_DPAD_RIGHT]; r.second = r.second || g_pressedNow[VK_GAMEPAD_DPAD_RIGHT]; }
            return r;
        }
        case B_SELECT: return any({VK_RETURN, VK_NUMPAD5, VK_GAMEPAD_A});
        case B_BACK:   return any({VK_BACK, VK_NUMPAD0, VK_GAMEPAD_B});
        case B_TOGGLE: {
            // The menu hotkey, or RB + d-pad LEFT on a pad (RB + d-pad right is Bodyguards Attack).
            bool pad = rb && g_down[VK_GAMEPAD_DPAD_LEFT];
            bool padP = rb && g_pressedNow[VK_GAMEPAD_DPAD_LEFT];
            if (padP) g_padToggleAt = now;
            // Or the paddle chosen in Menu Settings > Hotkeys (the owner's build: P1). No RB, so no cover.
            const int pm = settings.padMenu;
            const bool paddle = pm >= 1 && pm <= 4 && (g_paddleNow & (1u << (pm - 1)));
            const int key = hotkey(Hotkey::Menu);
            return {g_down[key] || pad || paddle, g_pressedNow[key] || padP || paddlePressed(pm)};
        }
        }
        return {false, false};
    };
    for (int b = 0; b < B_COUNT; ++b) {
        auto [held, pressed] = raw(b);
        BtnState& s = g_btn[b];
        s.pressed = pressed;
        s.fired = false;
        if (pressed) {
            s.downAt = now;
            s.nextAt = now + kRepeatDelay;
            s.fired = true;
        } else if (held && s.down && now >= s.nextAt) {
            s.nextAt = now + ((now - s.downAt) > kFastAfter ? kRepeatFast : kRepeatRate);
            s.fired = true;  // one step per frame at most: holding never skips a row
        }
        s.down = held;
    }
}

static bool anyMenuKeyHeld() {
    for (const BtnState& s : g_btn)
        if (s.down) return true;
    return false;
}

// ---------------------------------------------------------------------------------------------
//  Text entry
// ---------------------------------------------------------------------------------------------
namespace {
struct TextEntry {
    bool active = false;
    std::string prompt, value;
    std::function<void(const std::string&)> done;
} g_text;

char charFor(int vk, bool shift) {
    if (vk >= 'A' && vk <= 'Z') return shift ? char(vk) : char(vk + 32);
    if (vk >= '0' && vk <= '9' && !shift) return char(vk);
    if (vk >= VK_NUMPAD0 && vk <= VK_NUMPAD9) return char('0' + vk - VK_NUMPAD0);
    switch (vk) {
    case VK_SPACE: return ' ';
    case VK_OEM_MINUS: return shift ? '_' : '-';
    case VK_SUBTRACT: return '-';
    case VK_OEM_PERIOD: case VK_DECIMAL: return '.';
    case VK_OEM_COMMA: return ',';
    case '1': return '!';
    case '9': return '(';
    case '0': return ')';
    case '3': return '#';
    }
    return 0;
}

void textInputFrame() {
    if (!g_text.active) return;
    const bool shift = g_down[VK_SHIFT] || g_down[VK_LSHIFT] || g_down[VK_RSHIFT];
    for (int vk = 1; vk < 256; ++vk) {
        if (!g_pressedNow[vk]) continue;
        if (vk == VK_RETURN || vk == VK_GAMEPAD_A) {
            g_text.active = false;
            std::string v = util::trim(g_text.value);
            auto cb = std::move(g_text.done);
            if (cb) cb(v);
            return;
        }
        if (vk == VK_ESCAPE || vk == VK_GAMEPAD_B) {
            g_text.active = false;
            return;
        }
        if (vk == VK_BACK) {
            if (!g_text.value.empty()) g_text.value.pop_back();
            continue;
        }
        char c = charFor(vk, shift);
        if (c && g_text.value.size() < 40) g_text.value += c;
    }
}
}  // namespace

void textInput(const std::string& prompt, const std::string& initial, std::function<void(const std::string&)> done) {
    g_text.active = true;
    g_text.prompt = prompt;
    g_text.value = initial;
    g_text.done = std::move(done);
}
bool textInputActive() { return g_text.active; }

// ---------------------------------------------------------------------------------------------
//  Drawing primitives
// ---------------------------------------------------------------------------------------------
namespace {
float g_winW = 1920.f, g_winH = 1080.f, g_alpha = 1.f;

void updateWindowMetrics() {
    HWND fg = GetForegroundWindow();
    DWORD pid = 0;
    if (fg) GetWindowThreadProcessId(fg, &pid);
    if (!fg || pid != GetCurrentProcessId()) return;
    RECT rc;
    if (GetClientRect(fg, &rc)) {
        float w = float(rc.right - rc.left), h = float(rc.bottom - rc.top);
        if (w > 64.f && h > 64.f) { g_winW = w; g_winH = h; }
    }
}
uint32_t Faded(uint32_t c) {
    uint32_t a = uint32_t(float(c & 0xFFu) * g_alpha + 0.5f);
    return (c & 0xFFFFFF00u) | std::min(a, 255u);
}
float SnapX(float x) { return std::round(x * g_winW) / g_winW; }
float SnapY(float y) { return std::round(y * g_winH) / g_winH; }
}  // namespace

float PX(float px) { return px / g_winW; }
float PY(float py) { return py / g_winH; }
float winAspect() { return g_winW / g_winH; }

void rect(float x, float y, float w, float h, uint32_t c) {
    c = Faded(c);
    if ((c & 0xFFu) == 0) return;
    float x0 = SnapX(x), y0 = SnapY(y), x1 = SnapX(x + w), y1 = SnapY(y + h);
    if (x1 <= x0) x1 = x0 + PX(1);
    if (y1 <= y0) y1 = y0 + PY(1);
    drawRect(x0, y0, x1 - x0, y1 - y0, c);
}

// Liang-Barsky clip of a segment (pixels) to the window; false when nothing is left.
static bool clipSeg(float& x0, float& y0, float& x1, float& y1, float w, float h) {
    float t0 = 0.f, t1 = 1.f;
    const float dx = x1 - x0, dy = y1 - y0;
    const float p[4] = {-dx, dx, -dy, dy}, q[4] = {x0, w - x0, y0, h - y0};
    for (int i = 0; i < 4; ++i) {
        if (p[i] == 0.f) { if (q[i] < 0.f) return false; continue; }
        const float r = q[i] / p[i];
        if (p[i] < 0.f) { if (r > t1) return false; t0 = std::max(t0, r); }
        else { if (r < t0) return false; t1 = std::min(t1, r); }
    }
    const float ax = x0 + dx * t0, ay = y0 + dy * t0, bx = x0 + dx * t1, by = y0 + dy * t1;
    x0 = ax, y0 = ay, x1 = bx, y1 = by;
    return true;
}

void line(float x0, float y0, float x1, float y1, float thickPx, uint32_t c) {
    c = Faded(c);
    if ((c & 0xFFu) == 0) return;
    float ax = x0 * g_winW, ay = y0 * g_winH, bx = x1 * g_winW, by = y1 * g_winH;
    if (!std::isfinite(ax) || !std::isfinite(ay) || !std::isfinite(bx) || !std::isfinite(by)) return;
    if (!clipSeg(ax, ay, bx, by, g_winW, g_winH)) return;
    const float t = std::max(1.f, thickPx);
    const float dx = bx - ax, dy = by - ay, adx = std::fabs(dx), ady = std::fabs(dy);
    // Thick lines get one bar per third of the thickness: thick diagonal lines come out smooth instead of stair-stepped. Bars abut
    // exactly (rounded ends) so see-through colours don't show seams.
    constexpr int kMaxRuns = 220;
    const float step = t >= 4.f ? t / 3.f : t;  // thin lines: one bar per thickness, as cheap as before
    if (adx >= ady) {  // mostly across: horizontal bars
        const int n = std::max(1, std::min(kMaxRuns, int(std::ceil(ady / step))));
        for (int i = 0; i < n; ++i) {
            const float u0 = float(i) / float(n), u1 = float(i + 1) / float(n);
            const float xa = ax + dx * u0, xb = ax + dx * u1, ym = ay + dy * (u0 + u1) * 0.5f;
            const float l = std::round(std::min(xa, xb)), r = std::round(std::max(xa, xb));
            drawRect(l / g_winW, (std::round(ym - t * 0.5f)) / g_winH, std::max(1.f, r - l) / g_winW, t / g_winH, c);
        }
    } else {  // mostly up and down: vertical bars
        const int n = std::max(1, std::min(kMaxRuns, int(std::ceil(adx / step))));
        for (int i = 0; i < n; ++i) {
            const float u0 = float(i) / float(n), u1 = float(i + 1) / float(n);
            const float ya = ay + dy * u0, yb = ay + dy * u1, xm = ax + dx * (u0 + u1) * 0.5f;
            const float tp = std::round(std::min(ya, yb)), bt = std::round(std::max(ya, yb));
            drawRect((std::round(xm - t * 0.5f)) / g_winW, tp / g_winH, t / g_winW, std::max(1.f, bt - tp) / g_winH, c);
        }
    }
}

void text(const std::string& s, float x, float cy, float size, uint32_t c, int align) {
    c = Faded(c);
    if ((c & 0xFFu) == 0 || s.empty()) return;
    drawText(s.c_str(), x, cy - size * (th::CapCentre - settings.textNudge), size, c, align);
}

namespace {
void textShadow(const std::string& s, float x, float cy, float size, uint32_t c, int align) {
    text(s, x + PX(1), cy + PY(1), size, th::Shadow, align);
    text(s, x, cy, size, c, align);
}
// Bands a gradient needs: one per ~3 levels of the largest channel change (a flat colour is one rect).
int gradSteps(uint32_t a, uint32_t b, int px, int cap) {
    int d = 0;
    for (int sh = 0; sh < 32; sh += 8) d = std::max(d, std::abs(int((a >> sh) & 0xFF) - int((b >> sh) & 0xFF)));
    return std::max(1, std::min({px, cap, (d + 2) / 3}));
}
void vgrad(float x, float y, float w, float h, uint32_t top, uint32_t bot) {
    int p0 = int(std::round(y * g_winH)), p1 = int(std::round((y + h) * g_winH));
    int rows = std::max(1, p1 - p0), steps = gradSteps(top, bot, rows, 32);
    for (int i = 0; i < steps; ++i) {
        int a = p0 + rows * i / steps, b = p0 + rows * (i + 1) / steps;
        rect(x, a / g_winH, w, (b - a) / g_winH, LerpColor(top, bot, (i + 0.5f) / steps));
    }
}
void hgrad(float x, float y, float w, float h, uint32_t l, uint32_t r) {
    int p0 = int(std::round(x * g_winW)), p1 = int(std::round((x + w) * g_winW));
    int cols = std::max(1, p1 - p0), steps = gradSteps(l, r, cols, 40);
    for (int i = 0; i < steps; ++i) {
        int a = p0 + cols * i / steps, b = p0 + cols * (i + 1) / steps;
        rect(a / g_winW, y, (b - a) / g_winW, h, LerpColor(l, r, (i + 0.5f) / steps));
    }
}
// A box with rounded corners (rPx pixels; corners: 1 top left, 2 top right, 4 bottom left, 8 bottom right), top to
// bottom gradient. Corner rows are one pixel high with a soft edge pixel; nothing overlaps, so see-through colours stay even.
enum { kTop = 3, kBottom = 12, kAll = 15 };
void rbox(float x, float y, float w, float h, float rPx, uint32_t top, uint32_t bot, int corners = kAll) {
    const int x0 = int(std::round(x * g_winW)), x1 = int(std::round((x + w) * g_winW));
    const int y0 = int(std::round(y * g_winH)), y1 = int(std::round((y + h) * g_winH));
    const int W = x1 - x0, H = y1 - y0;
    if (W <= 0 || H <= 0) return;
    const int r = std::max(0, std::min({int(std::round(rPx * g_winH / 1080.f)), W / 2, H / 2}));
    const int rt = corners & kTop ? r : 0, rb = corners & kBottom ? r : 0;
    auto row = [&](int k, int fromEdge, bool left, bool right) {
        const float q = float(r) - float(fromEdge) - 0.5f, d = float(r) - std::sqrt(std::max(0.f, float(r * r) - q * q));
        const int in = int(std::ceil(d));
        const uint32_t c = LerpColor(top, bot, (float(k) + 0.5f) / float(H));
        const uint32_t soft = WithA(c, uint32_t(float(c & 0xFF) * (float(in) - d)));
        const int a = left ? x0 + in : x0, b = right ? x1 - in : x1;
        const float ry = float(y0 + k) / g_winH, rh = 1.f / g_winH;
        if (b > a) rect(float(a) / g_winW, ry, float(b - a) / g_winW, rh, c);
        if (left && in > 0) rect(float(a - 1) / g_winW, ry, 1.f / g_winW, rh, soft);
        if (right && in > 0) rect(float(b) / g_winW, ry, 1.f / g_winW, rh, soft);
    };
    for (int k = 0; k < rt; ++k) row(k, k, (corners & 1) != 0, (corners & 2) != 0);
    if (H - rt - rb > 0)
        vgrad(float(x0) / g_winW, float(y0 + rt) / g_winH, float(W) / g_winW, float(H - rt - rb) / g_winH,
              LerpColor(top, bot, float(rt) / float(H)), LerpColor(top, bot, float(H - rb) / float(H)));
    for (int k = H - rb; k < H; ++k) row(k, H - 1 - k, (corners & 4) != 0, (corners & 8) != 0);
}
void rbox(float x, float y, float w, float h, float rPx, uint32_t c) { rbox(x, y, w, h, rPx, c, c); }
float U(float px) { return px * g_winH / 1080.f; }          // design pixels (at 1080p) to this window's
float UX(float px) { return PX(U(px)); }
float UY(float px) { return PY(U(px)); }
// The banner's water: three still swells, each a little brighter than the one behind it.
void waves(float x, float y, float w, float h, uint32_t a, uint32_t b) {
    const int W = int(std::round(w * g_winW)), step = std::max(3, int(U(5.f)));
    const int x0 = int(std::round(x * g_winW));
    const float bottom = y + h;
    for (int j = 0; j < 3; ++j) {
        const float level = 0.40f - 0.11f * float(j), amp = U(6.f - float(j)), len = U(230.f - 45.f * float(j)), ph = 1.7f * float(j);
        const uint32_t c = WithA(j == 1 ? b : a, 0x16);
        for (int px = 0; px < W; px += step) {
            const float t = float(px) / len * 6.2832f + ph;
            const float hh = h * level + PY(amp * (std::sin(t) + 0.35f * std::sin(t * 2.1f)));
            rect(float(x0 + px) / g_winW, bottom - hh, float(std::min(step, W - px)) / g_winW, hh, c);
        }
    }
}
float estW(const std::string& s, float size) { return float(util::utf8Len(s)) * size * th::CharW * (g_winH / g_winW); }
std::string fit(const std::string& s, float maxW, float size) {
    if (estW(s, size) <= maxW) return s;
    float cw = size * th::CharW * (g_winH / g_winW);
    int n = int(maxW / cw) - 2;
    return n > 0 ? util::utf8Prefix(s, size_t(n)) + "..." : std::string("...");
}
std::vector<std::string> wrap(const std::string& s, float maxW, float size, size_t maxLines) {
    std::vector<std::string> lines;
    std::string cur;
    bool overflow = false;
    for (const std::string& w : util::split(s, ' ')) {
        if (w.empty()) continue;
        std::string trial = cur.empty() ? w : cur + " " + w;
        if (cur.empty() || estW(trial, size) <= maxW) { cur = trial; continue; }
        lines.push_back(cur);
        cur = w;
        if (lines.size() == maxLines) { overflow = true; break; }
    }
    if (!overflow && !cur.empty()) lines.push_back(cur);
    if (overflow && !lines.empty()) lines.back() = fit(lines.back() + " ...", maxW, size);
    for (auto& l : lines) l = fit(l, maxW, size);
    return lines;
}

// ---- textures ----
int loadTexture(const std::string& rel) {
    std::wstring w = util::dataDir() + util::toWide(rel);
    if (util::fileExists(w)) {
        int t = createTexture(util::toUtf8(w).c_str());
        if (t >= 0) return t;
    }
    return -1;
}
int g_logo = -2;
float g_logoAspect = 1.f;
int logoTex() {
    if (g_logo == -2) {
        // riptide-logo.png: the neon wordmark (1.4.0); banner.png: the older one, if a copy has no logo.png.
        // (ViceHook keeps a texture's file open while the game runs, so a new look ships under a new name.)
        const bool neon = GetFileAttributesW((util::dataDir() + L"riptide-logo.png").c_str()) != INVALID_FILE_ATTRIBUTES;
        const char* file = neon ? "riptide-logo.png" : "banner.png";
        g_logo = loadTexture(file);
        unsigned char hdr[24] = {};
        if (FILE* f = _wfopen((util::dataDir() + (neon ? L"riptide-logo.png" : L"banner.png")).c_str(), L"rb")) {
            fread(hdr, 1, sizeof(hdr), f);
            fclose(f);
        }
        auto be32 = [&](int o) { return float(uint32_t(hdr[o]) << 24 | uint32_t(hdr[o + 1]) << 16 | uint32_t(hdr[o + 2]) << 8 | hdr[o + 3]); };
        const float pw = be32(16), ph = be32(20);  // PNG IHDR
        if (pw > 0.f && ph > 0.f) g_logoAspect = pw / ph;
        else g_logo = -1;
        util::log(g_logo >= 0 ? "%s loaded" : "Riptide\\%s not found: drawing the wordmark", file);
    }
    return g_logo;
}
int titleTex(Menu& m) {
    if (m.tex == -2) m.tex = m.image.empty() ? -1 : loadTexture("titles\\" + m.image + ".png");
    return m.tex;
}

// ---- Pricedown headings: one PNG per character from Kerosene\pricedown (tools\make_pricedown_glyphs.py) ----
namespace pd {
enum Set { White, Gold };
struct Glyph { float adv = 0.f, width = 0.f; int tex[2] = {-1, -1}; };
Glyph g_glyphs[128];
std::map<int, float> g_kern;  // (a << 8 | b) -> adjust
float g_cap = 1.f, g_pad = 0.f, g_height = 1.f, g_baseline = 0.f;
int g_state = 0;  // 0 not loaded, 1 ready, -1 missing

bool ready() {
    if (!settings.pricedown) return false;
    if (g_state) return g_state > 0;
    g_state = -1;
    std::string text;  // util::readLines, not ifstream(wstring): that constructor is MSVC-only and breaks the simulator
    for (const std::string& l : util::readLines(util::dataDir() + L"pricedown\\metrics.txt")) text += l + "\n";
    std::istringstream in(text);
    std::string kind;
    int glyphs = 0;
    while (in >> kind) {
        if (kind == "font") {
            in >> g_cap >> g_pad >> g_height >> g_baseline;
        } else if (kind == "c") {
            int code; float adv, width;
            in >> code >> adv >> width;
            if (code < 32 || code > 126) continue;
            Glyph& g = g_glyphs[code];
            g.adv = adv; g.width = width;
            if (code == 32) continue;
            for (int s = 0; s < 2; ++s)
                g.tex[s] = loadTexture(util::fmt("pricedown\\%c_%03d.png", s ? 'g' : 'w', code));
            if (g.tex[0] >= 0 && g.tex[1] >= 0) ++glyphs;
        } else if (kind == "k") {
            int a, b; float k;
            in >> a >> b >> k;
            g_kern[a << 8 | b] = k;
        } else {
            std::getline(in, kind);
        }
    }
    if (glyphs >= 90) g_state = 1;
    else util::log("Riptide\\pricedown\\ letters missing: headings use the overlay font");
    return g_state > 0;
}

float kern(unsigned char a, unsigned char b) {
    auto it = g_kern.find(int(a) << 8 | int(b));
    return it == g_kern.end() ? 0.f : it->second;
}

// Width of s in screen units when its capitals are capH (screen-height units) tall.
float width(const std::string& s, float capH) {
    const float sx = capH / g_cap * (g_winH / g_winW);
    float px = 0.f;
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c >= 32 && c <= 126) px += g_glyphs[c].adv + (i + 1 < s.size() ? kern(c, (unsigned char)s[i + 1]) : 0.f);
    }
    return px * sx;
}

// Draws s with its capitals centred on cy; align 0 left, 1 centre, 2 right.
void draw(const std::string& s, float x, float cy, float capH, Set set, float opacity, int align) {
    const float sy = capH / g_cap, sx = sy * (g_winH / g_winW);
    float pen = x - (align == 1 ? width(s, capH) * 0.5f : align == 2 ? width(s, capH) : 0.f);
    const float top = SnapY(cy - (g_baseline - g_cap * 0.5f) * sy);
    for (size_t i = 0; i < s.size(); ++i) {
        const unsigned char c = (unsigned char)s[i];
        if (c < 32 || c > 126) continue;
        const Glyph& g = g_glyphs[c];
        if (g.tex[set] >= 0) drawImage(g.tex[set], pen - g_pad * sx, top, g.width * sx, g_height * sy, opacity * g_alpha);
        pen += (g.adv + (i + 1 < s.size() ? kern(c, (unsigned char)s[i + 1]) : 0.f)) * sx;
    }
}
}  // namespace pd
}  // namespace

// ---------------------------------------------------------------------------------------------
//  Item behaviour
// ---------------------------------------------------------------------------------------------
namespace {
bool gateExperimental(const Item& it) {
    if (it.badge == Badge::NA) {
        util::notify("%s: not available in this game build", it.label.c_str());
        return false;
    }
    if (it.badge == Badge::Exp && !settings.experimental) {
        util::notify("Experimental options are off (Menu Settings > Experimental Options)");
        return false;
    }
    return true;
}

void adjust(Item& it, int dir) {
    if (!gateExperimental(it)) return;
    bool changed = false;
    switch (it.type) {
    case Type::Toggle: *it.b = !*it.b; changed = true; break;
    case Type::Int: {
        int v = std::max(it.imin, std::min(it.imax, *it.i + dir * it.istep));
        changed = v != *it.i;
        *it.i = v;
        break;
    }
    case Type::Float: {
        float k = std::round((*it.f - it.fmin) / it.fstep) + float(dir);
        float v = it.fmin + k * it.fstep;
        if (v >= it.fmax - it.fstep * 0.01f) v = it.fmax;
        if (v <= it.fmin + it.fstep * 0.01f) v = it.fmin;
        if (std::fabs(v) < 1e-6f) v = 0.f;  // no "-0.00"
        changed = std::fabs(v - *it.f) > 1e-6f;
        *it.f = v;
        break;
    }
    case Type::List: {
        int n = int(it.opts.size());
        if (n > 0) { *it.i = ((*it.i + dir) % n + n) % n; changed = true; }
        break;
    }
    default: break;
    }
    if (changed && it.fn) {
        const auto fn = it.fn;  // it may rebuild the page, and this row with it
        fn();
    }
}

void activate(Item& it) {
    switch (it.type) {
    case Type::Action:
        if (gateExperimental(it) && it.fn) {
            const auto fn = it.fn;  // it may rebuild the page, and this row with it
            fn();
        }
        break;
    case Type::Toggle: adjust(it, +1); break;
    case Type::Link:
        if (it.badge == Badge::NA) { gateExperimental(it); break; }
        {
            const auto fn = it.fn;
            const int target = it.target;
            if (fn) fn();
            push(target);
        }
        break;
    case Type::Info:
        if (it.badge == Badge::NA) gateExperimental(it);
        break;
    default: break;
    }
}

}  // namespace

// Lab (play-testing): drive the menu by row labels, as a player would with the keys.
bool labNav(const std::vector<std::string>& path, std::string* err) {
    if (g_menus.empty()) { if (err) *err = "no menus"; return false; }
    g_nav.clear();
    push(0);
    g_open = true;
    g_snap = true;
    for (size_t i = 0; i < path.size(); ++i) {
        Frame& f = g_nav.back();
        std::vector<Item>& items = get(f.menu).items;
        int found = -1;
        for (size_t k = 0; k < items.size(); ++k)
            if (util::lower(items[k].label) == util::lower(path[i])) { found = int(k); break; }
        if (found < 0) {
            if (err) *err = "no row \"" + path[i] + "\" in " + get(f.menu).title;
            return false;
        }
        f.sel = found;
        clampScroll(f, int(items.size()));
        if (i + 1 < path.size()) {
            Item& it = items[size_t(found)];
            if (it.type != Type::Link) { if (err) *err = path[i] + " is not a page"; return false; }
            if (it.fn) it.fn();
            push(it.target);
        }
    }
    return true;
}
bool labPress() {
    if (g_nav.empty() || !g_open) return false;
    Frame& f = g_nav.back();
    std::vector<Item>& items = get(f.menu).items;
    if (f.sel < 0 || f.sel >= int(items.size())) return false;
    activate(items[size_t(f.sel)]);
    return true;
}
bool labStar() {
    const Item* it = currentItem();
    if (!it) return false;
    if (it->flipStar) {
        const auto flip = it->flipStar;
        flip();
    } else if (quick::canPin(currentMenu(), *it)) {
        quick::flipPin(currentMenu(), *it);
    } else {
        return false;
    }
    refresh();
    return true;
}

bool labAdjust(int dir) {
    if (g_nav.empty() || !g_open) return false;
    Frame& f = g_nav.back();
    std::vector<Item>& items = get(f.menu).items;
    if (f.sel < 0 || f.sel >= int(items.size()) || !items[size_t(f.sel)].adjustable()) return false;
    adjust(items[size_t(f.sel)], dir);
    return true;
}
bool labMove(int rows) {
    if (g_nav.empty() || !g_open) return false;
    Frame& f = g_nav.back();
    const int n = int(get(f.menu).items.size());
    if (n == 0) return false;
    f.sel = std::clamp(f.sel + rows, 0, n - 1);
    clampScroll(f, n);
    return true;
}
std::string labRows() {
    if (g_nav.empty()) return "(closed)";
    const Frame& f = g_nav.back();
    const Menu& m = get(f.menu);
    std::string out = m.title + ":";
    for (size_t k = 0; k < m.items.size(); ++k) {
        const Item& it = m.items[k];
        out += (int(k) == f.sel ? " [*" : " [") + it.label;
        if (it.type == Type::Toggle && it.b) out += *it.b ? "=on" : "=off";
        else if ((it.type == Type::Int) && it.i) out += "=" + std::to_string(*it.i);
        else if (it.type == Type::List && it.i && *it.i >= 0 && *it.i < int(it.opts.size())) out += "=" + it.opts[size_t(*it.i)];
        else if (it.value) out += "=" + it.value();
        out += "]";
    }
    return out;
}

// Lab smoke test: every page, and every setting on it flipped and put back.
int labMenuCount() { return int(g_menus.size()); }
std::string labPage(int id) {
    if (id < 0 || id >= int(g_menus.size())) return "";
    runRebuild(id);
    const Menu& m = get(id);
    return util::fmt("%s (%d rows)", m.title.c_str(), int(m.items.size()));
}
int labItemCount(int id) { return id >= 0 && id < int(g_menus.size()) ? int(get(id).items.size()) : 0; }
std::string labItemLabel(int id, int k) {
    if (k < 0 || k >= labItemCount(id)) return "";
    return get(id).items[size_t(k)].label;
}
bool labItemAdjustable(int id, int k) {
    if (k < 0 || k >= labItemCount(id)) return false;
    const Item& it = get(id).items[size_t(k)];
    return it.adjustable() && it.badge == Badge::None;
}
std::string labItemValue(int id, int k) {
    if (k < 0 || k >= labItemCount(id)) return "";
    const Item& it = get(id).items[size_t(k)];
    if (it.type == Type::Toggle && it.b) return *it.b ? "on" : "off";
    if (it.type == Type::Int && it.i) return std::to_string(*it.i);
    if (it.type == Type::Float && it.f) return util::fmt("%.4f", *it.f);
    if (it.type == Type::List && it.i) return std::to_string(*it.i);
    return "";
}
bool labItemPoke(int id, int k, int dir) {
    if (!labItemAdjustable(id, k)) return false;
    adjust(get(id).items[size_t(k)], dir);
    return true;
}

namespace {
void navigate() {
    if (g_nav.empty()) return;
    Frame& f = g_nav.back();
    std::vector<Item>& items = get(f.menu).items;
    const int n = int(items.size());
    if (n > 0) {
        if (g_btn[B_UP].fired) {
            if (f.sel > 0) f.sel--;
            else if (g_btn[B_UP].pressed) { f.sel = n - 1; g_snap = true; }
        }
        if (g_btn[B_DOWN].fired) {
            if (f.sel < n - 1) f.sel++;
            else if (g_btn[B_DOWN].pressed) { f.sel = 0; g_snap = true; }
        }
        clampScroll(f, n);
        Item& it = items[size_t(f.sel)];
        if (it.adjustable()) {
            if (g_btn[B_LEFT].fired) adjust(it, -1);
            if (g_btn[B_RIGHT].fired) adjust(it, +1);
        } else if (it.onRight && g_btn[B_RIGHT].pressed) {
            const auto fn = it.onRight;
            fn();
            return;
        } else if (n > th::MaxVisible) {
            // Long lists: Left / Right jump a page.
            int page = th::MaxVisible - 1;
            if (g_btn[B_LEFT].fired) { f.sel = std::max(0, f.sel - page); g_snap = true; }
            if (g_btn[B_RIGHT].fired) { f.sel = std::min(n - 1, f.sel + page); g_snap = true; }
            clampScroll(f, n);
        }
        Item& cur = items[size_t(f.sel)];
        const bool pin = !cur.flipStar && quick::canPin(f.menu, cur);
        if (cur.flipStar || pin) {
            // A row that can be a favorite or pinned: F marks it. On a controller A does both: a tap selects (as it's let go),
            // holding it marks. (X and the rest still reach the game while the menu is open; A doesn't.)
            static int heldSel = -1, heldMenu = -1;
            static double heldAt = 0;
            const double now = util::now();
            bool flip = g_pressedNow['F'];
            if (g_pressedNow[VK_GAMEPAD_A]) heldSel = f.sel, heldMenu = f.menu, heldAt = now;
            if (heldSel == f.sel && heldMenu == f.menu) {
                if (!g_down[VK_GAMEPAD_A]) {
                    heldSel = -1;
                    activate(cur);
                    return;
                }
                if (now - heldAt > 0.45) heldSel = -1, flip = true;
            } else {
                heldSel = -1;
            }
            if (flip) {
                if (pin) {
                    quick::flipPin(f.menu, cur);
                } else {
                    const auto fn = cur.flipStar;
                    fn();
                }
                refresh();
                return;
            }
            if (g_btn[B_SELECT].pressed && !g_pressedNow[VK_GAMEPAD_A]) { activate(cur); return; }
        } else if (g_btn[B_SELECT].pressed) {
            activate(cur);  // may push / pop
            return;
        }
    }
    if (g_btn[B_BACK].pressed) pop();
}

// ---------------------------------------------------------------------------------------------
//  Rendering
// ---------------------------------------------------------------------------------------------
std::string valueText(const Item& it) {
    switch (it.type) {
    case Type::Int: return util::fmt(it.fmt ? it.fmt : "%d", *it.i);
    case Type::Float: return util::fmt(it.fmt ? it.fmt : "%.2f", *it.f);
    case Type::List: return it.opts.empty() ? "-" : it.opts[size_t(*it.i) % it.opts.size()];
    default: return it.value ? it.value() : std::string();
    }
}
float fraction(const Item& it) {
    if (it.type == Type::Int && it.imax > it.imin) return float(*it.i - it.imin) / float(it.imax - it.imin);
    if (it.type == Type::Float && it.fmax > it.fmin) return (*it.f - it.fmin) / (it.fmax - it.fmin);
    return 0.f;
}

void badge(const char* txt, float right, float cy, uint32_t col) {
    const float w = estW(txt, th::TextSmall) + UX(12), h = UY(18);
    rbox(right - w, cy - h * 0.5f, w, h, 9.f, WithA(col, 0x34));
    text(txt, right - w * 0.5f, cy, th::TextSmall - 0.001f, col, 1);
}

// Draws the right side of a row; returns where the label must end. labelEnd: where the label's text would end, so a
// long list or info value can use the free space left of its box instead of being cut short.
float drawValue(const Item& it, float right, float rowY, float cy, bool sel, float labelEnd) {
    const uint32_t acc = accent();
    float end = right;
    if (it.badge == Badge::NA) {
        badge("N/A", right, cy, th::NA);
        return right - PX(52);
    }
    switch (it.type) {
    case Type::Toggle: {  // a switch: filled with its knob on the right when on
        const bool on = *it.b;
        const float tw = UX(36), tht = UY(19), tx = right - tw, kd = U(13.f);
        rbox(tx, cy - tht * 0.5f, tw, tht, 9.5f, on ? th::On : th::TrackOff);
        rbox(on ? right - PX(kd) - UX(3) : tx + UX(3), cy - PY(kd) * 0.5f, PX(kd), PY(kd), 6.5f, on ? 0x06202AFF : th::Off);
        end = tx - UX(10);
        break;
    }
    case Type::Int:
    case Type::Float: {  // a bar with a knob, the value on its right
        const std::string v = valueText(it);
        const float t = std::max(0.f, std::min(1.f, fraction(it)));
        const float vw = std::max(UX(58), estW(v, th::TextRow) + UX(4)), barW = UX(84), bx = right - vw - UX(8) - barW, bh = UY(4);
        text(v, right, cy, th::TextRow, sel ? th::TextSel : th::TextDim, 2);
        rbox(bx, cy - bh * 0.5f, barW, bh, 2.f, th::Track | 0x18);
        if (t > 0.f) rbox(bx, cy - bh * 0.5f, std::max(UX(4), barW * t), bh, 2.f, sel ? acc : WithA(acc, 0xA0));
        const float kd = U(sel ? 12.f : 8.f);
        rbox(bx + barW * t - PX(kd) * 0.5f, cy - PY(kd) * 0.5f, PX(kd), PY(kd), 6.f, sel ? 0xFFFFFFFF : acc);
        end = bx - UX(12);
        break;
    }
    case Type::List: {  // the choice on the right, with arrows on the selected row only
        const std::string full = valueText(it);
        const float arrows = UX(16), room = right - labelEnd - UX(16) - arrows * 2.f;
        const std::string v = fit(full, std::max(th::ListBoxW - arrows * 2.f, room), th::TextRow);
        const float vw = estW(v, th::TextRow);
        if (sel) {
            text("\xE2\x80\xBA", right, cy, th::TextRow * 1.2f, acc, 2);
            text(v, right - arrows, cy, th::TextRow, th::TextSel, 2);
            text("\xE2\x80\xB9", right - arrows - vw - UX(6), cy, th::TextRow * 1.2f, acc, 2);
        } else {
            text(v, right, cy, th::TextRow, th::TextDim, 2);
        }
        end = right - vw - arrows * 2.f - UX(6);
        break;
    }
    case Type::Link: {
        text("\xE2\x80\xBA", right, cy, th::TextRow * 1.2f, sel ? acc : th::TextMuted, 2);
        end = right - PX(18);
        std::string v = it.value ? it.value() : std::string();
        if (!v.empty()) {
            text(v, end, cy, th::TextSmall, th::TextMuted, 2);
            end -= estW(v, th::TextSmall) + PX(8);
        }
        break;
    }
    case Type::Action:
    case Type::Info: {
        std::string v = it.value ? it.value() : std::string();
        if (!v.empty()) {
            v = fit(v, std::max(th::ListBoxW + PX(20), right - labelEnd - PX(12)), th::TextSmall);
            text(v, right, cy, th::TextSmall, it.type == Type::Info ? th::TextDim : th::TextMuted, 2);
            end = right - estW(v, th::TextSmall) - PX(8);
        }
        break;
    }
    }
    if (it.badge == Badge::Exp) {
        badge("EXP", end, cy, th::Exp);
        end -= PX(44);
    }
    return end;
}

std::string breadcrumb(float maxW) {
    std::vector<std::string> parts;
    for (size_t i = 0; i < g_nav.size(); ++i) parts.push_back(i == 0 ? std::string("HOME") : util::upper(get(g_nav[i].menu).title));
    auto join = [&](size_t from) {
        std::string s = from > 0 ? "...  \xE2\x80\xBA  " : "";
        for (size_t i = from; i < parts.size(); ++i) s += (i > from ? "  \xE2\x80\xBA  " : "") + parts[i];
        return s;
    };
    size_t first = 0;
    std::string s = join(first);
    while (first + 1 < parts.size() && estW(s, th::TextSmall) > maxW) s = join(++first);
    return fit(s, maxW, th::TextSmall);
}

// Footer: key caps with what they do, spread over the width. What doesn't fit is left out from the end.
struct Hint { std::string key, what; };
void hints(const std::vector<Hint>& all, float x, float w, float cy) {
    const float gap = UX(6), pad = UX(7), capH = UY(19), room = w - UX(24);
    auto wid = [](const std::string& t) { return estW(t, th::TextFooter) * 0.92f; };  // short words in this size run narrower than the average
    std::vector<float> cap, wide;
    float sum = 0.f;
    for (const Hint& h : all) {
        const float c = std::max(UX(20), wid(h.key) + pad * 2.f), t = c + gap + wid(h.what);
        if (sum + t + UX(8) * float(wide.size()) > room) break;
        cap.push_back(c), wide.push_back(t);
        sum += t;
    }
    const float space = wide.size() > 1 ? std::min(UX(26), (room - sum) / float(wide.size() - 1)) : 0.f;
    float at = x + (w - sum - space * float(wide.size() > 0 ? wide.size() - 1 : 0)) * 0.5f;
    for (size_t i = 0; i < wide.size(); ++i) {
        rbox(at, cy - capH * 0.5f, cap[i], capH, 5.f, WithA(th::TextDim, 0x2A));
        text(all[i].key, at + cap[i] * 0.5f, cy, th::TextFooter, th::Text, 1);
        text(all[i].what, at + cap[i] + gap, cy, th::TextFooter, th::TextDim, 0);
        at += wide[i] + space;
    }
}

// ---- Christmas (Limited) -------------------------------------------------------------------
namespace xmas {
constexpr uint32_t BannerTop = 0x7A1426FF, BannerBottom = 0x0D2617FF, Gold = 0xFFD36BFF;

float frac(float v) { return v - std::floor(v); }
float hash(int i) { return frac(std::sin(float(i) * 12.9898f) * 43758.5453f); }

// Snowflakes drifting down inside a box. The overlay repaints the whole screen-sized layer whenever the draw
// list changes, so the snow moves on a 20 Hz clock, not every frame: at most 20 repaints a second for it,
// and flakes this slow (12-30 px/s) still move about a pixel a step.
constexpr double kSnowHz = 20.0;
void snow(float x, float y, float w, float h, int count, uint32_t alpha) {
    const float t = float(std::floor(util::now() * kSnowHz) / kSnowHz);
    for (int i = 0; i < count; ++i) {
        const float speed = 0.10f + hash(i * 3 + 1) * 0.16f;
        const float fy = frac(hash(i) + t * speed);
        const float fx = frac(hash(i * 7 + 2) + 0.025f * std::sin(t * (0.8f + hash(i) * 0.9f) + float(i)));
        const float s = hash(i * 5 + 3) > 0.75f ? 3.f : 2.f;
        const uint32_t a = uint32_t(float(alpha) * (fy < 0.15f ? fy / 0.15f : fy > 0.85f ? (1.f - fy) / 0.15f : 1.f));
        rect(x + fx * w, y + fy * (h - PY(s)), PX(s), PY(s), WithA(0xFFFFFFFF, a));
    }
}

// Snow lying on the banner's top edge, with a few uneven drifts.
void snowCap(float x, float y, float w) {
    rect(x, y, w, PY(3), 0xF4F8FFF0);
    const int n = std::max(6, int(w / PX(26)));
    for (int i = 0; i < n; ++i) {
        const float bw = PX(10.f + hash(i + 40) * 22.f), bh = PY(1.f + hash(i + 80) * 3.f);
        const float bx = x + (w - bw) * float(i) / float(n - 1);
        rect(bx, y + PY(3), bw, bh, 0xE8F0FFD8);
        rect(bx + bw * 0.2f, y + PY(3) + bh, bw * 0.6f, PY(1), 0xE8F0FF70);
    }
}

}  // namespace xmas

void drawMenu() {
    if (g_nav.empty()) return;
    ensureTheme();
    watchTheme();
    const uint32_t acc = accent(), acc2 = accent2();
    const uint32_t selc = th::Sel ? th::Sel : acc;
    const float ease = 1.f - (1.f - g_fade) * (1.f - g_fade);
    g_alpha = ease;
    const float x = settings.x - (1.f - ease) * 0.015f, w = settings.width;
    float y = settings.y;
    Frame& f = g_nav.back();
    Menu& m = get(f.menu);
    const int n = int(m.items.size());

    // 1. Banner
    const float menuTop = y;
    const bool builtinXmas = settings.accent == kChristmasAccent;
    const bool snowOn = (builtinXmas || g_look.snow) && settings.snow;
    // Glow and border around the whole menu: drawn first, under everything (its height is known from last frame).
    static float s_lastH = 0.3f;
    if (th::GlowPx > 0.f && (th::Glow & 0xFF)) {
        const uint32_t ga = th::Glow & 0xFF;
        for (int k = 4; k >= 1; --k) {
            const float g = PX(th::GlowPx * float(k) / 4.f), gy = PY(th::GlowPx * float(k) / 4.f);
            rect(x - g, y - gy, w + g * 2.f, s_lastH + gy * 2.f, WithA(th::Glow, uint32_t(ga * g_alpha / 5.f)));
        }
    }
    // Pictures and frames from a custom theme are square, so the corners are too then.
    const float round = g_look.banner >= 0 || g_look.footer >= 0 || th::BorderPx > 0.f ? 0.f : th::RoundPx;
    for (int k = 8; k >= 1; --k)  // a soft shadow lifts the menu off the game
        rbox(x - UX(1.5f * k), menuTop - UY(1.f * k), w + UX(3.f * k), s_lastH + UY(3.f * k), round + 1.5f * k, 0x00000009);
    rbox(x, y, w, th::BannerH, round, builtinXmas ? xmas::BannerTop : th::BannerTop, builtinXmas ? xmas::BannerBottom : th::BannerBottom, kTop);
    if (g_look.banner >= 0) drawImage(g_look.banner, x, y, w, th::BannerH, g_alpha * g_look.bannerAlpha);
    if (snowOn) xmas::snow(x, y, w, th::BannerH, 34, 0xC8);
    if (g_look.bannerLines && g_look.banner < 0) waves(x, y, w, th::BannerH, acc, acc2);
    int logo = settings.showLogo ? (g_look.logo >= 0 ? g_look.logo : logoTex()) : -1;
    const float logoAspect = g_look.logo >= 0 && g_look.logoAspect > 0.f ? g_look.logoAspect : g_logoAspect;
    if (logo >= 0) {
        float lh = th::BannerH * 0.74f * g_look.logoScale, lw = lh * logoAspect * (g_winH / g_winW);
        if (lw > w * 0.80f) { lw = w * 0.80f; lh = lw / (logoAspect * (g_winH / g_winW)); }
        drawImage(logo, SnapX(x + (w - lw) * 0.5f), SnapY(y + (th::BannerH - lh) * 0.5f), lw, lh, g_alpha);
    } else {
        float cx = x + w * 0.5f, cy = y + th::BannerH * 0.46f;
        text("RIPTIDE", cx + PX(3), cy + PY(3), 0.044f, WithA(acc2, 0xB0), 1);
        text("RIPTIDE", cx, cy, 0.044f, acc, 1);
    }
    if (g_look.version)
        text("v" KEROSENE_VERSION_STRING, x + w - UX(10), y + th::BannerH - UY(13), th::TextFooter - 0.001f, WithA(th::TextDim, 0xC0), 2);
    if (g_look.site) text("Story Mode", x + UX(10), y + th::BannerH - UY(13), th::TextFooter - 0.001f, WithA(th::TextDim, 0xC0), 0);
    if (snowOn) xmas::snowCap(x, y, w);
    hgrad(x, y + th::BannerH - PY(2), w, PY(2), acc, acc2);
    y += th::BannerH;

    // 2. Title bar
    rect(x, y, w, th::TitleH, th::TitleBar);
    if (builtinXmas || g_look.candy) {  // candy cane
        const float bh = th::TitleH - PY(16), seg = PY(4);
        for (int k = 0; float(k) * seg < bh; ++k)
            rect(x, y + PY(8) + float(k) * seg, PX(3), std::min(seg, bh - float(k) * seg), (k & 1) ? 0xFFFFFFFF : acc);
    } else {
        rbox(x + th::PadX, y + UY(9), UX(4), th::TitleH - UY(16), 2.f, acc2);
    }
    const float titleX = x + th::PadX + (builtinXmas || g_look.candy ? 0.f : UX(12));
    float tcy = y + th::TitleH * 0.5f;
    int tt = g_look.pageTitles ? titleTex(m) : -1;
    if (tt >= 0) {
        float h = th::TitleH * 0.66f, tw = h * th::TitleAspect * (g_winH / g_winW);
        drawImage(tt, SnapX(titleX), SnapY(tcy - h * 0.5f), tw, h, g_alpha);
    } else {
        std::string title = g_nav.size() == 1 ? std::string("MAIN MENU") : util::upper(m.title);
        if (pd::ready()) {
            float cap = th::TitleH * 0.50f;
            const float tw = pd::width(title, cap), room = w * 0.68f;
            if (tw > room) cap *= room / tw;
            pd::draw(title, titleX, tcy, cap, pd::White, 1.f, 0);
        } else {
            textShadow(fit(title, w * 0.68f, th::TextTitle), titleX, tcy, th::TextTitle, th::TextSel, 0);
        }
    }
    {
        const std::string count = util::fmt("%d / %d", n > 0 ? f.sel + 1 : 0, n);
        const float cw = estW(count, th::TextSmall) + UX(14), ch = UY(20);
        rbox(x + w - th::PadX - cw, tcy - ch * 0.5f, cw, ch, 10.f, WithA(th::TextDim, 0x1E));
        text(count, x + w - th::PadX - cw * 0.5f, tcy, th::TextSmall, th::TextDim, 1);
    }
    y += th::TitleH;

    // 3. Breadcrumb (+ search filter); the main page has nowhere to go back to, so it goes without
    if (g_nav.size() > 1 || !m.filter.empty()) {
        rect(x, y, w, th::CrumbH, th::CrumbBar);
        std::string crumb = breadcrumb(w - th::PadX * 2.f - (m.filter.empty() ? 0.f : 0.08f));
        text(crumb, x + th::PadX, y + th::CrumbH * 0.5f, th::TextSmall, th::TextDim, 0);
        if (!m.filter.empty())
            text("\"" + fit(m.filter, 0.07f, th::TextSmall) + "\"", x + w - th::PadX, y + th::CrumbH * 0.5f, th::TextSmall, acc2, 2);
        y += th::CrumbH;
    }

    // 4. Rows
    const int vis = std::min(n, th::MaxVisible);
    const float listH = float(std::max(vis, 1)) * th::RowH;
    const bool scroll = n > th::MaxVisible;
    rect(x, y, w, listH, th::Panel);
    if (g_look.background >= 0) drawImage(g_look.background, x, y, w, listH, g_alpha * g_look.backgroundAlpha);
    if (n == 0) {
        text(m.filter.empty() ? "(empty)" : "(no matches)", x + w * 0.5f, y + th::RowH * 0.5f, th::TextRow, th::TextMuted, 1);
    } else {
        float hy = y + g_hl * th::RowH;
        if (g_look.selection >= 0) drawImage(g_look.selection, x, hy, w, th::RowH, g_alpha * g_look.selectionAlpha);
        else rbox(x + UX(6), hy + UY(1), w - UX(scroll ? 18.f : 12.f), th::RowH - UY(2), 8.f, WithA(selc, 0x46), WithA(selc, 0x2C));
        if (g_look.selBar) rbox(x + UX(6), hy + UY(8), UX(4), th::RowH - UY(16), 2.f, selc);
        const float right = x + w - th::PadX - (scroll ? PX(8) : 0.f);
        for (int i = 0; i < vis; ++i) {
            int idx = f.top + i;
            const Item& it = m.items[size_t(idx)];
            bool sel = idx == f.sel;
            float rowY = y + float(i) * th::RowH, cy = rowY + th::RowH * 0.5f;
            if (!sel && (idx & 1) && g_look.stripes && (th::RowStripe & 0xFF)) rect(x, rowY, w, th::RowH, th::RowStripe);
            float lx = x + th::PadX + (sel ? PX(4) : 0.f);
            float end = drawValue(it, right, rowY, cy, sel, lx + estW(it.label, th::TextRow));
            if (it.starred ? it.starred() : quick::pinned(f.menu, it)) {
                text("\xE2\x98\x85", end, cy, th::TextRow, 0xFFD15CFF, 2);
                end -= UX(20);
            }
            uint32_t col = it.badge == Badge::NA ? th::TextMuted : sel ? th::TextSel : th::Text;
            if (it.type == Type::Info && !sel) col = th::TextDim;
            text(fit(it.label, end - lx, th::TextRow), lx, cy, th::TextRow, col, 0);
        }
        if (scroll) {
            const float tx = x + w - UX(8), ty = y + UY(4), tH = listH - UY(8);
            const float thumbH = std::max(UY(18), tH * float(vis) / float(n));
            rbox(tx, ty, UX(4), tH, 2.f, th::Track);
            rbox(tx, ty + (tH - thumbH) * float(f.top) / float(n - vis), UX(4), thumbH, 2.f, acc);
        }
    }
    y += listH;

    // 5. Description
    const Item* cur = n > 0 ? &m.items[size_t(f.sel)] : nullptr;
    std::string desc = cur ? cur->desc : std::string("Nothing here yet.");
    if (cur && cur->badge == Badge::Exp)
        desc += settings.experimental ? "  [EXP: built on natives not yet checked in game]" : "  [EXP: locked, see Menu Settings]";
    if (jobs::busy()) desc = std::string("Working: ") + jobs::current() + "...   " + desc;
    // Wrapped once per text and width, not every frame.
    static std::string s_descKey;
    static float s_descW = -1.f;
    static std::vector<std::string> s_lines;
    const float descW = (w - th::PadX * 2.f) * 1.18f;  // sentences run narrower than estW's average
    if (desc != s_descKey || descW != s_descW) {
        s_lines = wrap(desc, descW, th::TextDesc, 4);
        s_descKey = desc;
        s_descW = descW;
    }
    const std::vector<std::string>& lines = s_lines;
    // The box eases to its new height (see tick) instead of jumping, so the footer glides as help texts change length;
    // a line only shows once the box is tall enough for it.
    float lineH = th::TextDesc * 1.38f;
    g_descT = PY(12) + lineH * float(std::max<size_t>(lines.size(), 1));
    float descH = g_descH < 0.f ? g_descT : g_descH;
    rect(x, y, w, descH, th::DescBg);
    if (g_look.description >= 0) drawImage(g_look.description, x, y, w, descH, g_alpha);
    hgrad(x, y, w, PY(1), WithA(acc, 0x90), WithA(acc2, 0x60));
    for (size_t i = 0; i < lines.size(); ++i)
        if (PY(6) + lineH * float(i + 1) <= descH + PY(3))
            text(lines[i], x + th::PadX, y + PY(6) + lineH * (float(i) + 0.5f), th::TextDesc, th::TextDim, 0);
    y += descH;

    // 6. Footer
    if (settings.showHints) {
        bool adj = cur && cur->adjustable();
        bool page = !adj && n > th::MaxVisible;
        const float fh = th::FooterRowH * 1.6f;
        rbox(x, y, w, fh, round, th::FooterBg, th::FooterBg, kBottom);
        if (g_look.footer >= 0) drawImage(g_look.footer, x, y, w, fh, g_alpha);
        std::vector<Hint> h;
        h.push_back({g_usingPad ? "D-Pad" : "\xE2\x86\x91 \xE2\x86\x93", "Move"});
        if (adj || page) h.push_back({"\xE2\x86\x90 \xE2\x86\x92", page ? "Page" : "Adjust"});
        h.push_back({g_usingPad ? "A" : "Enter", "Select"});
        if (cur && cur->flipStar) h.push_back({g_usingPad ? "Hold A" : "F", !quick::owns(f.menu) ? "Favorite" : cur->starred && cur->starred() ? "Unpin" : "Pin"});
        else if (cur && quick::canPin(f.menu, *cur)) h.push_back({g_usingPad ? "Hold A" : "F", quick::pinned(f.menu, *cur) ? "Unpin" : "Pin"});
        if (cur && cur->onRight) h.push_back({"\xE2\x86\x92", cur->rightHint});
        h.push_back({g_usingPad ? "B" : "Bksp", "Back"});
        h.push_back({g_usingPad ? std::string(padMenuName()) : keyName(hotkey(Hotkey::Menu)), "Close"});
        hints(h, x, w, y + fh * 0.5f);
        y += fh;
    } else {
        rbox(x, y, w, UY(12), round, th::DescBg, th::DescBg, kBottom);
        y += UY(12);
    }
    s_lastH = y - menuTop;
    if (th::BorderPx > 0.f && (th::Border & 0xFF)) {  // frame around the whole menu
        const float bx = PX(th::BorderPx), by = PY(th::BorderPx), h = y - menuTop;
        const uint32_t bc = WithA(th::Border, uint32_t(float(th::Border & 0xFF) * g_alpha));
        rect(x - bx, menuTop - by, w + bx * 2.f, by, bc);
        rect(x - bx, y, w + bx * 2.f, by, bc);
        rect(x - bx, menuTop, bx, h, bc);
        rect(x + w, menuTop, bx, h, bc);
    }

    // 7. Text entry box over the list
    if (g_text.active) {
        float bw = w - PX(24), bh = PY(84), bx = x + PX(12), by = settings.y + th::BannerH + th::TitleH + PY(40);
        rbox(bx - PX(2), by - PY(2), bw + PX(4), bh + PY(4), 10.f, acc);
        rbox(bx, by, bw, bh, 9.f, 0x07131FFF);
        text(g_text.prompt, bx + PX(12), by + PY(18), th::TextSmall, th::TextDim, 0);
        rbox(bx + PX(12), by + PY(32), bw - PX(24), PY(28), 6.f, 0x12283BFF);
        bool caret = std::fmod(util::now(), 1.0) < 0.55;
        text(fit(g_text.value, bw - PX(48), th::TextRow) + (caret ? "|" : " "), bx + PX(20), by + PY(46), th::TextRow, th::TextSel, 0);
        text("Type, Enter to save, Esc to cancel", bx + bw - PX(12), by + PY(74), th::TextFooter, th::TextMuted, 2);
    }
    g_alpha = 1.f;
}
}  // namespace

// ---------------------------------------------------------------------------------------------
//  Frame
// ---------------------------------------------------------------------------------------------
// ---- Hide From Capture -------------------------------------------------------------------------
namespace {
bool g_capWant = false;
int g_capState = 0;
double g_capNext = 0;
#ifdef _WIN32
HWND findOverlay() {
    HWND found = nullptr;
    EnumWindows([](HWND h, LPARAM p) -> BOOL {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid != GetCurrentProcessId()) return TRUE;
        wchar_t cls[64] = {};
        GetClassNameW(h, cls, 64);
        if (wcscmp(cls, L"ViceHookOverlay") != 0) return TRUE;
        *reinterpret_cast<HWND*>(p) = h;
        return FALSE;
    }, reinterpret_cast<LPARAM>(&found));
    return found;
}
#endif
void displayCaptureTick(double now) {
    if (now < g_capNext) return;
    g_capNext = now + 2.0;
#ifdef _WIN32
    const DWORD kExclude = 0x00000011;  // WDA_EXCLUDEFROMCAPTURE (Windows 10 2004+)
    HWND w = findOverlay();
    if (!w) { g_capState = 0; return; }
    DWORD cur = 0;
    GetWindowDisplayAffinity(w, &cur);
    const DWORD want = g_capWant ? kExclude : 0;  // 0: WDA_NONE
    if (cur == want) { g_capState = g_capWant ? 1 : 0; return; }
    if (SetWindowDisplayAffinity(w, want)) {
        g_capState = g_capWant ? 1 : 0;
        util::log("capture: overlay %s screen capture", g_capWant ? "hidden from" : "visible to");
    } else if (g_capWant) {
        if (g_capState != -1) util::log("capture: Windows refused to hide the overlay from capture (error %lu)", GetLastError());
        g_capState = -1;
    }
#else
    g_capState = 0;
#endif
}
}  // namespace

// ---- Keep the overlay on top -------------------------------------------------------------------
// larp's borderless window makes itself HWND_TOPMOST every time it's activated (WM_ACTIVATE in larp-gpu host.rs),
// which puts it above ViceHook's overlay: ESP, the speedometer and the rest vanished after the menu (or larp's own
// F10 menu) closed (Dev-gu, 2026-12-08). Every quarter second, if a visible window of the game's own process sits
// above the overlay, the overlay is lifted back to the top without taking focus.
namespace {
double g_zNext = 0;
int g_zLogs = 0;
void overlayZTick(double now) {
#ifdef _WIN32
    if (now < g_zNext) return;
    g_zNext = now + 0.25;
    HWND w = findOverlay();
    if (!w || !IsWindowVisible(w)) return;
    bool covered = false;
    for (HWND h = GetWindow(w, GW_HWNDPREV); h; h = GetWindow(h, GW_HWNDPREV)) {
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid == GetCurrentProcessId() && IsWindowVisible(h)) { covered = true; break; }
    }
    if (!covered) return;
    SetWindowPos(w, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_NOOWNERZORDER);
    if (g_zLogs < 8) { ++g_zLogs; util::log("overlay: the game's window covered it; lifted back on top"); }
#else
    (void)now;
#endif
}
}  // namespace

void hideFromCapture(bool on) {
    g_capWant = on;
    g_capNext = 0;
    displayCaptureTick(util::now());
}
int captureState() { return g_capState; }

void tick(double now, float dt) {
    displayCaptureTick(now);
    overlayZTick(now);
    updateInput(now);
    captureTick(now);

    if (g_text.active) {
        textInputFrame();
        blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
    } else {
        if (g_btn[B_TOGGLE].pressed) { if (g_open) close(); else open(); }
        else if (g_open) navigate();
        if (g_open || (g_blockLinger && anyMenuKeyHeld())) blockGameInput(VH_BLOCK_KEYBOARD | VH_BLOCK_PAD_NAV);
        else g_blockLinger = false;
    }

    // Animation
    float target = g_open ? 1.f : 0.f, step = dt / 0.14f;
    g_fade = g_fade < target ? std::min(target, g_fade + step) : std::max(target, g_fade - step);
    if (!g_nav.empty()) {
        Frame& f = g_nav.back();
        clampScroll(f, int(get(f.menu).items.size()));
        float hlT = float(f.sel - f.top);
        if (g_snap) { g_hl = hlT; g_snap = false; }
        else g_hl += (hlT - g_hl) * (1.f - std::exp(-dt * 24.f));
        if (std::fabs(hlT - g_hl) < 0.002f) g_hl = hlT;
    }
    if (g_descH < 0.f || g_fade < 0.01f) g_descH = g_descT;  // opening: start at the right size
    else g_descH += (g_descT - g_descH) * (1.f - std::exp(-dt * 22.f));
    if (std::fabs(g_descT - g_descH) < 0.0005f) g_descH = g_descT;
    static double nextMetrics = 0;
    if (now >= nextMetrics) { updateWindowMetrics(); nextMetrics = now + 0.5; }
}
void box(float x, float y, float w, float h, float radiusPx, uint32_t c) { rbox(x, y, w, h, radiusPx, c); }
void keyHints(const std::vector<std::pair<std::string, std::string>>& list, float x, float w, float cy) {
    std::vector<Hint> h;
    for (const auto& p : list) if (!p.first.empty()) h.push_back({p.first, p.second});
    hints(h, x, w, cy);
}
// After everything else has drawn, so ESP lines and hitboxes stay behind the menu.
void draw() {
    if (g_fade > 0.001f) drawMenu();
}

}  // namespace ui
