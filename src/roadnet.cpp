// Riptide - the road network round you and a route through it, for Auto Drive.
//
// GET_CLOSEST_ROAD only gives the one road nearest a point. Pieces that meet share an end point exactly, so asking round an
// end point finds everything that meets there, and the network builds itself as a route is looked for. It costs about 0.1 ms
// a junction and is kept for as long as the game runs (roads don't move). The game has the roads within about 2 km loaded.
#include "roadnet.h"

#include <array>

namespace roadnet {
namespace {
struct Node { Vector3 p{}; std::vector<int> roads; double askAgain = 0; };  // askAgain: when to look for its roads (again)
std::vector<Node> g_nodes;
std::vector<Road> g_roads;
std::unordered_map<uint64_t, int> g_nodeBy, g_roadBy;
std::unordered_map<Leg, double> g_avoid;

uint64_t nodeKey(const Vector3& p) {
    const auto q = [](float v, float k) { return uint64_t(int64_t(std::lround(v * k)) & 0xFFFFFF); };
    return q(p.x, 2.f) | (q(p.y, 2.f) << 24) | (uint64_t(int(std::lround(p.z / 2.f)) & 0xFFFF) << 48);
}

int nodeFor(const Vector3& p) {
    const uint64_t k = nodeKey(p);
    const auto it = g_nodeBy.find(k);
    if (it != g_nodeBy.end()) return it->second;
    // The same point can fall on either side of a rounding step.
    for (int dx = -1; dx <= 1; ++dx)
        for (int dy = -1; dy <= 1; ++dy)
            for (int dz = -1; dz <= 1; ++dz) {
                const auto n = g_nodeBy.find(nodeKey(game::vec(p.x + dx * 0.3f, p.y + dy * 0.3f, p.z + dz * 1.1f)));
                if (n != g_nodeBy.end() && game::dist(g_nodes[n->second].p, p) < 0.6f) return n->second;
            }
    const int id = int(g_nodes.size());
    g_nodes.push_back({p, {}, 0});
    g_nodeBy[k] = id;
    return id;
}

int roadFor(const dsense::Edge& e) {
    const int a = nodeFor(e.a), b = nodeFor(e.b);
    if (a == b) return -1;
    const uint64_t k = (uint64_t(uint32_t(std::min(a, b))) << 32) | uint32_t(std::max(a, b));
    const auto it = g_roadBy.find(k);
    if (it != g_roadBy.end()) return it->second;
    Road r;
    r.a = a;
    r.b = b;
    r.ahead = e.ahead;
    r.against = e.against;
    r.len = std::max(0.5f, game::dist(e.a, e.b));
    const int id = int(g_roads.size());
    g_roads.push_back(r);
    g_roadBy[k] = id;
    g_nodes[a].roads.push_back(id);
    g_nodes[b].roads.push_back(id);
    return id;
}

int askAt(const Vector3& p) {
    dsense::Edge e;
    return dsense::closestRoad(p, &e) ? roadFor(e) : -1;
}

float turn(Leg a, Leg b) {  // radians between the two directions
    const V2 x = dir(a), y = dir(b);
    return std::fabs(std::atan2(dsense::cross(x, y), dsense::dot(x, y)));
}
}  // namespace

const Vector3& nodeAt(int n) { return g_nodes[n].p; }
int from(Leg l) { const Road& r = g_roads[l >> 1]; return l & 1 ? r.b : r.a; }
int to(Leg l) { const Road& r = g_roads[l >> 1]; return l & 1 ? r.a : r.b; }
int lanes(Leg l) { const Road& r = g_roads[l >> 1]; return l & 1 ? r.against : r.ahead; }
int oncoming(Leg l) { const Road& r = g_roads[l >> 1]; return l & 1 ? r.ahead : r.against; }
float length(Leg l) { return g_roads[l >> 1].len; }
V2 dir(Leg l) { return dsense::unit(dsense::flat(g_nodes[to(l)].p) - dsense::flat(g_nodes[from(l)].p)); }

const std::vector<int>& roadsAt(int n) {
    const double now = util::now();
    if (now >= g_nodes[n].askAgain) {
        g_nodes[n].askAgain = 1e18;
        const Vector3 p = g_nodes[n].p;
        for (const float r : {5.f, 12.f})
            for (int k = 0; k < 8; ++k) {
                const float t = (k + (r > 6.f ? 0.5f : 0.f)) * 0.785398f;
                askAt(game::vec(p.x + std::cos(t) * r, p.y + std::sin(t) * r, p.z));
            }
        // A fork's two arms run almost on top of each other at first: look on either side further along each arm.
        const std::vector<int> found = g_nodes[n].roads;
        for (const int r : found) {
            const int other = g_roads[r].a == n ? g_roads[r].b : g_roads[r].a;
            const V2 d = dsense::unit(dsense::flat(g_nodes[other].p) - dsense::flat(p)), s{-d.y, d.x};
            for (const float w : {-3.f, 3.f}) askAt(game::vec(p.x + d.x * 9.f + s.x * w, p.y + d.y * 9.f + s.y * w, p.z));
        }
        // A dead end may only be the edge of what the game has loaded.
        if (g_nodes[n].roads.size() < 2) g_nodes[n].askAgain = now + 3;
    }
    return g_nodes[n].roads;
}

bool crossing(int n) {
    const std::vector<int>& rs = roadsAt(n);
    if (rs.size() < 3) return false;
    const V2 c = dsense::flat(g_nodes[n].p);
    // Streets crossing: two arms at a real angle to each other. A motorway fork's arms all run along one line.
    for (size_t i = 0; i < rs.size(); ++i)
        for (size_t j = i + 1; j < rs.size(); ++j) {
            const Road &x = g_roads[rs[i]], &y = g_roads[rs[j]];
            const V2 u = dsense::unit(dsense::flat(g_nodes[x.a == n ? x.b : x.a].p) - c), v = dsense::unit(dsense::flat(g_nodes[y.a == n ? y.b : y.a].p) - c);
            if (std::fabs(dsense::dot(u, v)) < 0.64f) return true;  // more than 50 degrees off straight
        }
    return false;
}

Leg straightOn(Leg l) {
    const int n = to(l);
    Leg best = -1;
    float bestCost = 1.6f;  // about 90 degrees
    const std::vector<int> rs = roadsAt(n);
    for (const int r : rs) {
        if (r == (l >> 1)) continue;
        const Leg o = r * 2 + (g_roads[r].a == n ? 0 : 1);
        if (lanes(o) <= 0) continue;
        const float c = turn(l, o) - 0.05f * std::min(lanes(o), 4);  // of two nearly straight roads, the bigger
        if (c < bestCost) { bestCost = c; best = o; }
    }
    return best;
}

Leg legAt(Vector3 at, V2 h, float* side) {
    Leg best = -1;
    float bestCost = 1e9f;
    const V2 right{h.y, -h.x};
    const auto tryAt = [&](float f, float s) {
        const int r = askAt(game::vec(at.x + h.x * f + right.x * s, at.y + h.y * f + right.y * s, at.z));
        if (r < 0) return;
        for (int d = 0; d < 2; ++d) {
            const Leg l = r * 2 + d;
            if (lanes(l) <= 0) continue;
            const V2 u = dir(l), w = dsense::flat(at) - dsense::flat(g_nodes[from(l)].p);
            const float along = dsense::dot(w, u), off = -dsense::cross(u, w), al = dsense::dot(u, h);
            const float outside = std::max(0.f, std::max(-along, along - length(l)));
            const float z = std::fabs(at.z - (g_nodes[from(l)].p.z + g_nodes[to(l)].p.z) * 0.5f);
            // Inside its own lanes costs nothing; facing the wrong way costs a lot.
            const float lo = oncoming(l) > 0 ? 0.f : -lanes(l) * 2.1f, hi = oncoming(l) > 0 ? lanes(l) * 4.2f : lanes(l) * 2.1f;
            const float c = std::max(0.f, std::max(lo - off, off - hi)) + outside + std::max(0.f, z - 2.5f) * 4.f + (1.f - al) * 14.f + (al < 0.2f ? 25.f : 0.f);
            if (c < bestCost) { bestCost = c; best = l; if (side) *side = off; }
        }
    };
    for (const float f : {0.f, 10.f})
        for (const float s : {0.f, -6.f, 6.f, -13.f, 13.f}) tryAt(f, s);
    return bestCost < 70.f ? best : -1;
}

void avoid(Leg l, double until) { g_avoid[l] = until; }

// ---- the route -----------------------------------------------------------------------------------------------
namespace {
float legCost(Leg l, float top) {
    // Seconds. Side streets are slower than avenues, and those slower than motorways.
    const int n = lanes(l);
    const bool one = oncoming(l) == 0;
    const float v = std::min(top, one && n >= 3 ? 50.f : n >= 2 ? 24.f : 15.f);
    float c = length(l) / v;
    const auto it = g_avoid.find(l);
    if (it != g_avoid.end() && util::now() < it->second) c += 60.f;
    return c;
}
}  // namespace

void Search::begin(Leg start, Vector3 goal, bool hurry) {
    seen_.clear();
    open_.clear();
    route_.clear();
    goal_ = goal;
    top_ = 50.f;
    hurry_ = hurry;
    best_ = start;
    bestH_ = 1e9f;
    asked_ = 0;
    reached_ = false;
    running_ = start >= 0;
    if (!running_) return;
    seen_[start] = {0.f, -1, false};
    open_.push_back({0.f, start});
}

void Search::finish(Leg end, bool reached) {
    running_ = false;
    reached_ = reached;
    for (Leg l = end; l >= 0; l = seen_[l].prev) route_.push_back(l);
    std::reverse(route_.begin(), route_.end());
}

bool Search::step(double budgetMs) {
    if (!running_) return true;
    const double t0 = util::now();
    const auto more = [](const std::pair<float, Leg>& a, const std::pair<float, Leg>& b) { return a.first > b.first; };
    while ((util::now() - t0) * 1000 < budgetMs) {
        if (open_.empty() || asked_ > 9000) { finish(best_, false); return true; }
        std::pop_heap(open_.begin(), open_.end(), more);
        const Leg l = open_.back().second;
        open_.pop_back();
        State& st = seen_[l];
        if (st.closed) continue;
        st.closed = true;
        const float g = st.g;
        ++asked_;
        const int n = to(l);
        const float h = game::dist(game::vec(g_nodes[n].p.x, g_nodes[n].p.y, 0), game::vec(goal_.x, goal_.y, 0));
        if (h < bestH_) { bestH_ = h; best_ = l; }
        if (h < 24.f && std::fabs(g_nodes[n].p.z - goal_.z) < 12.f) { finish(l, true); return true; }
        const std::vector<int> rs = roadsAt(n);
        for (const int r : rs) {
            const Leg o = r * 2 + (g_roads[r].a == n ? 0 : 1);
            if (lanes(o) <= 0 || (r == (l >> 1) && rs.size() > 1)) continue;  // no turning round except in a dead end
            const float t = turn(l, o);
            const float c = g + legCost(o, top_) + (t > 2.4f ? 25.f : t > 0.6f ? (hurry_ ? 3.f : 4.f) : 0.f);
            State& q = seen_[o];
            if (q.closed || (q.g > 0 && q.g <= c)) continue;
            q.g = c;
            q.prev = l;
            const Vector3& p = g_nodes[to(o)].p;
            const float left = std::sqrt((p.x - goal_.x) * (p.x - goal_.x) + (p.y - goal_.y) * (p.y - goal_.y));
            open_.push_back({c + left / 32.f, o});
            std::push_heap(open_.begin(), open_.end(), more);
        }
    }
    return false;
}

std::string summary() { return util::fmt("%d road points, %d pieces known", int(g_nodes.size()), int(g_roads.size())); }
}  // namespace roadnet
