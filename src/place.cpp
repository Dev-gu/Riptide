// Riptide - placement adjustments (see place.h).
#include "place.h"

namespace place {

Vector3 moved(Vector3 base, float h, const Adjust& a) {
    // GTA VI headings: forward is (-sin h, cos h), right is (cos h, sin h).
    const float fx = -std::sin(h), fy = std::cos(h), rx = std::cos(h), ry = std::sin(h);
    return game::vec(base.x + rx * a.right + fx * a.fwd, base.y + ry * a.right + fy * a.fwd, base.z + a.up);
}

float heading(float baseHeading, const Adjust& a) {
    float h = baseHeading + float(a.turn) * 0.01745329252f;
    while (h > 3.14159265f) h -= 6.2831853f;
    while (h < -3.14159265f) h += 6.2831853f;
    return h;
}

void pose(const Entity& e, Vector3 pos, float baseHeading, const Adjust& a) {
    ENTITY::SET_ENTITY_COORDS_NO_OFFSET(e, pos, FALSE, FALSE, FALSE, 0.f);
    const float h = heading(baseHeading, a);
    if (!a.tilt && !a.roll) {
        ENTITY::SET_ENTITY_HEADING(e, h);
        return;
    }
    const float k = game::rotIsDegrees() ? 1.f : 0.01745329252f;  // the rotation natives' unit
    const float hd = h * 57.2957795f;
    ENTITY::SET_ENTITY_ROTATION(e, game::vec(float(a.tilt) * k, float(a.roll) * k, hd * k), 2, FALSE);
}

namespace {
int wrap(int d) {
    while (d > 180) d -= 360;
    while (d <= -180) d += 360;
    return d;
}
}  // namespace

void addRows(ui::Menu& m, Adjust* a, unsigned allow, const char* what) {
    const std::string w = what;
    if (allow & kMove) {
        m.real("Move Left / Right", &a->right, -15.f, 15.f, 0.1f, "%+.1f m", "Slide the " + w + " to your left (-) or right (+) of "
               "where it would go. Hold Left / Right to slide it further.")
            .real("Move Forward / Back", &a->fwd, -15.f, 15.f, 0.1f, "%+.1f m", "Further out (+) or nearer to you (-).")
            .real("Move Up / Down", &a->up, -5.f, 30.f, 0.1f, "%+.1f m", "Raise it (+) or sink it (-). Up in the air it stays up "
                  "only if it's frozen.");
    }
    if (allow & kTurn)
        m.integer("Turn", &a->turn, -180, 180, 15, "%+d\xC2\xB0", "Turn it round where it stands (15\xC2\xB0 a step).", [a] { a->turn = wrap(a->turn); });
    if (allow & kTilt)
        m.integer("Tilt Forward / Back", &a->tilt, -180, 180, 15, "%+d\xC2\xB0", "Tip it forward or back.", [a] { a->tilt = wrap(a->tilt); })
            .integer("Roll Side to Side", &a->roll, -180, 180, 15, "%+d\xC2\xB0", "Roll it onto its side.", [a] { a->roll = wrap(a->roll); });
    if (allow & kFlip)
        m.action("Flip Upside Down", "Turn it over (and back again).", [a] {
            a->roll = wrap(a->roll + 180);
            ui::refresh();
        });
    m.action("Reset Position & Turn", "Back to where it would go by itself, the right way up.", [a] {
        a->clear();
        ui::refresh();
    });
}

std::string describe(const Adjust& a) {
    if (!a.any()) return "";
    std::string s;
    auto add = [&s](const std::string& t) { s += (s.empty() ? "" : ", ") + t; };
    if (a.right != 0.f) add(util::fmt("%.1f m %s", std::fabs(a.right), a.right > 0 ? "right" : "left"));
    if (a.fwd != 0.f) add(util::fmt("%.1f m %s", std::fabs(a.fwd), a.fwd > 0 ? "out" : "in"));
    if (a.up != 0.f) add(util::fmt("%.1f m %s", std::fabs(a.up), a.up > 0 ? "up" : "down"));
    if (a.turn) add(util::fmt("turned %+d\xC2\xB0", a.turn));
    if (a.tilt) add(util::fmt("tilted %+d\xC2\xB0", a.tilt));
    if (std::abs(a.roll) == 180) add("upside down");
    else if (a.roll) add(util::fmt("rolled %+d\xC2\xB0", a.roll));
    return s;
}

void notePreview(const char* var, const Entity& e, uint64_t key) {
    if (!e.valid() || !game::exists(e)) { SetEnvironmentVariableA(var, nullptr); return; }
    SetEnvironmentVariableA(var, util::fmt("%llx:%llx:%llx", (unsigned long long)e.a, (unsigned long long)e.b,
                                           (unsigned long long)key).c_str());
}

void recoverPreview(const char* var) {
    char buf[96] = {};
    if (!GetEnvironmentVariableA(var, buf, sizeof buf)) return;
    SetEnvironmentVariableA(var, nullptr);
    unsigned long long a = 0, b = 0, k = 0;
    if (sscanf(buf, "%llx:%llx:%llx", &a, &b, &k) != 3) return;
    Entity e;
    e.a = a;
    e.b = b;
    if (game::exists(e) && game::modelOf(e) == k) {
        game::deleteEntity(e);
        util::log("%s: removed the preview a reloaded copy left", var);
    }
}

}  // namespace place
