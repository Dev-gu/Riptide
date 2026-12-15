// Riptide - scene files (scenes.h). One line per piece:
//   KIND|model key|x|y|z|rotation x|y|z|flags|name      KIND O object, V vehicle, P ped; flags f frozen, s stands still
#include "scenes.h"

#include <cmath>

namespace scenes {
namespace {
constexpr char kKind[] = {'O', 'V', 'P'};
constexpr size_t kMaxPieces = 2000;  // a broken or hostile file never floods the game

std::wstring dir() {
    const std::wstring d = util::dataDir() + L"scenes\\";
    CreateDirectoryW(d.c_str(), nullptr);
    return d;
}

bool sane(const Vector3& v, float most) {
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z) && std::fabs(v.x) < most && std::fabs(v.y) < most &&
           std::fabs(v.z) < most;
}

std::string oneLine(std::string s) {
    for (char& c : s) if (c == '|' || c == '\n' || c == '\r') c = ' ';
    return util::trim(s);
}

// A file name for a scene: what Windows allows, and never one of its device names (CON, NUL...).
std::wstring freePath(const std::string& name) {
    std::string f = "Scene ";
    for (char c : name) f += (isalnum((unsigned char)c) || c == ' ' || c == '-' || c == '_') ? c : '_';
    f = util::trim(f);
    for (int i = 1;; ++i) {
        const std::wstring p = dir() + util::toWide(i == 1 ? f : util::fmt("%s (%d)", f.c_str(), i)) + L".txt";
        if (!util::fileExists(p)) return p;
    }
}

bool read(const std::wstring& path, Scene* out) {
    Scene s;
    s.path = path;
    for (const std::string& raw : util::readLines(path)) {
        const std::string line = util::trim(raw);
        if (line.empty() || line[0] == '#') continue;
        if (line.rfind("name=", 0) == 0) { s.name = util::trim(line.substr(5)); continue; }
        if (line.rfind("base=", 0) == 0) {
            sscanf(line.c_str() + 5, "%f|%f|%f|%f", &s.base.x, &s.base.y, &s.base.z, &s.radius);
            continue;
        }
        const std::vector<std::string> f = util::split(line, '|');
        if (f.size() < 9 || f[0].size() != 1 || s.pieces.size() >= kMaxPieces) continue;
        Piece p;
        p.mode = f[0][0] == 'O' ? 0 : f[0][0] == 'V' ? 1 : f[0][0] == 'P' ? 2 : -1;
        p.key = strtoull(f[1].c_str(), nullptr, 16);
        p.pos = game::vec(float(atof(f[2].c_str())), float(atof(f[3].c_str())), float(atof(f[4].c_str())));
        p.rot = game::vec(float(atof(f[5].c_str())), float(atof(f[6].c_str())), float(atof(f[7].c_str())));
        p.frozen = f[8].find('f') != std::string::npos;
        p.still = f[8].find('s') != std::string::npos;
        p.name = f.size() > 9 ? util::trim(f[9]) : std::string();
        if (p.mode < 0 || !p.key || !sane(p.pos, 50000.f) || !sane(p.rot, 100000.f)) continue;
        s.pieces.push_back(p);
    }
    if (s.name.empty() || s.pieces.empty() || !sane(s.base, 50000.f) || !std::isfinite(s.radius)) return false;
    *out = std::move(s);
    return true;
}
}  // namespace

std::vector<Scene> all() {
    std::vector<Scene> out;
    WIN32_FIND_DATAW d;
    const HANDLE h = FindFirstFileW((dir() + L"*.txt").c_str(), &d);
    if (h == INVALID_HANDLE_VALUE) return out;
    do {
        if (d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        Scene s;
        if (read(dir() + d.cFileName, &s)) out.push_back(std::move(s));
        else util::log("scenes: skipped %s: no name or no pieces in it", util::toUtf8(d.cFileName).c_str());
    } while (FindNextFileW(h, &d));
    FindClose(h);
    std::sort(out.begin(), out.end(), [](const Scene& a, const Scene& b) { return util::lower(a.name) < util::lower(b.name); });
    return out;
}

bool find(const std::string& name, Scene* out) {
    for (Scene& s : all())
        if (util::lower(s.name) == util::lower(name)) { *out = std::move(s); return true; }
    return false;
}

bool save(Scene& s) {
    s.name = oneLine(s.name);
    if (s.name.empty() || s.pieces.empty()) return false;
    if (s.path.empty()) s.path = freePath(s.name);
    std::string out = "# Riptide scene: KIND|model key|x|y|z|rotation x|y|z|flags|name\nname=" + s.name + "\n";
    out += util::fmt("base=%.4f|%.4f|%.4f|%.2f\n", s.base.x, s.base.y, s.base.z, s.radius);
    for (const Piece& p : s.pieces)
        out += util::fmt("%c|0x%016llX|%.4f|%.4f|%.4f|%.3f|%.3f|%.3f|%s%s|", kKind[std::clamp(p.mode, 0, 2)], (unsigned long long)p.key,
                         p.pos.x, p.pos.y, p.pos.z, p.rot.x, p.rot.y, p.rot.z, p.frozen ? "f" : "", p.still ? "s" : p.frozen ? "" : "-") +
               oneLine(p.name) + "\n";
    const bool ok = util::writeFile(s.path, out);
    util::log("scenes: %s \"%s\", %d pieces", ok ? "saved" : "COULDN'T SAVE", s.name.c_str(), int(s.pieces.size()));
    return ok;
}

bool rename(Scene& s, const std::string& name) {
    const std::string old = s.name;
    s.name = name;
    if (!save(s)) { s.name = old; return false; }
    if (favs::has(favs::kScene, favKey(old))) {
        favs::remove(favs::kScene, favKey(old));
        favs::add(favs::kScene, favKey(s.name), s.name);
    }
    return true;
}

bool erase(const Scene& s) {
    if (s.path.empty() || !DeleteFileW(s.path.c_str())) return false;
    favs::remove(favs::kScene, favKey(s.name));
    util::log("scenes: deleted \"%s\"", s.name.c_str());
    return true;
}

uint64_t favKey(const std::string& name) { return util::modelKey(util::lower(name)); }
}  // namespace scenes
