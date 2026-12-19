// cpp/core/engine.hpp — exact C++ port of kit/engine (commands.py, state.py, pipeline.py)
// plus the command grammar of kit/runner/protocol.py (parse_commands) and serialize_init/serialize_turn.
//
// Representation (cheap to copy, ~2.9 KB, no heap):
//   eng::Map   — static per game: terrain, buildings (sorted by id; index i), bases, scores, total_turns.
//                Shared read-only by pointer (State::m). Keep the Map alive while States use it.
//   eng::State — dynamic: turn, resources, occupation, owner/stage per building, revealed/depot bitmasks,
//                dense unit counts u[team][kind][cell] (cell = y*W + x).
// Building scores are double so that search-layer simulations can use estimated (float) scores exactly
// like the Python bots do with the embedded kit engine. For kit maps scores are small integers.
// All iteration orders follow the kit (sorted building ids, TEAMS = (Y, K), command order).
// Standard library only.
#pragma once
#include "config.hpp"
#include "protocol.hpp"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace eng {

inline constexpr int W = cfg::W, H = cfg::H, CELLS = W * H, MAXB = 32;
inline constexpr int TY = 0, TK = 1, TN = 2;          // team / owner codes (owner N = 2)
inline constexpr int KF = 0, KW = 1, KS = 2;          // unit kinds
enum BType : uint8_t { PLAZA = 0, HALL, STATION, LIBRARY, ENG, HOSPITAL, WATCH, DEPOT, NBTYPE };
inline const char* const BTYPE_NAME[NBTYPE] = {"PLAZA", "HALL", "STATION", "LIBRARY", "ENG", "HOSPITAL", "WATCH", "DEPOT"};
inline constexpr int DX[4] = {0, 0, -1, 1};           // U D L R
inline constexpr int DY[4] = {-1, 1, 0, 0};
inline constexpr char DIRCH[4] = {'U', 'D', 'L', 'R'};
inline constexpr char TEAMCH[3] = {'Y', 'K', 'N'};
inline constexpr char KINDCH[3] = {'F', 'W', 'S'};

inline int btype_of(const std::string& s) {
    for (int i = 0; i < NBTYPE; i++) if (s == BTYPE_NAME[i]) return i;
    return -1;
}
inline int other(int t) { return t == TY ? TK : TY; }

// ------------------------------------------------------------------ static map
struct Map {
    int total_turns = cfg::TOTAL_TURNS;     // config total_turns (max_turns override)
    char terrain[H][W];                     // '.', '#', 'B', 'H'
    int nb = 0;                             // number of buildings; index i is id-ascending
    int bid[MAXB], bx[MAXB], by[MAXB];
    uint8_t btype[MAXB];
    double bscore[MAXB];
    int8_t bat[CELLS];                      // building index at cell, -1 if none
    int base_x[2] = {0, 0}, base_y[2] = {0, 0};
    double total_score = 0;                 // sum(b.score for b in sorted_buildings())

    Map() { std::memset(terrain, '.', sizeof terrain); std::memset(bat, -1, sizeof bat); }
    static bool in_bounds(int x, int y) { return x >= 0 && y >= 0 && x < W && y < H; }
    bool passable(int x, int y) const { return in_bounds(x, y) && terrain[y][x] != '#'; }
    int building_at(int x, int y) const { return in_bounds(x, y) ? bat[y * W + x] : -1; }
    int index_of_id(int id) const {
        for (int i = 0; i < nb; i++) if (bid[i] == id) return i;
        return -1;
    }
    // Sort buildings by id and rebuild derived indexes. Call after filling bid/bx/by/btype/bscore.
    void finalize() {
        int ord[MAXB]; for (int i = 0; i < nb; i++) ord[i] = i;
        std::stable_sort(ord, ord + nb, [&](int a, int b) { return bid[a] < bid[b]; });
        int id2[MAXB], x2[MAXB], y2[MAXB]; uint8_t t2[MAXB]; double s2[MAXB];
        for (int i = 0; i < nb; i++) { id2[i] = bid[ord[i]]; x2[i] = bx[ord[i]]; y2[i] = by[ord[i]]; t2[i] = btype[ord[i]]; s2[i] = bscore[ord[i]]; }
        for (int i = 0; i < nb; i++) { bid[i] = id2[i]; bx[i] = x2[i]; by[i] = y2[i]; btype[i] = t2[i]; bscore[i] = s2[i]; }
        std::memset(bat, -1, sizeof bat);
        for (int i = nb - 1; i >= 0; i--) if (in_bounds(bx[i], by[i])) bat[by[i] * W + bx[i]] = (int8_t)i;  // first (lowest id) wins
        total_score = 0;
        for (int i = 0; i < nb; i++) total_score += bscore[i];
    }
    // Build from a bot's p::Init. scores[i] (building index = Init order sorted by id) or -1 → score 0.
    static Map from_init(const p::Init& init, const std::vector<double>& scores = {}) {
        Map m;
        for (int y = 0; y < H; y++) for (int x = 0; x < W; x++) m.terrain[y][x] = init.terrain[y][x];
        m.nb = (int)init.buildings.size();
        for (int i = 0; i < m.nb; i++) {
            const auto& b = init.buildings[i];
            m.bid[i] = b.id; m.bx[i] = b.x; m.by[i] = b.y; m.btype[i] = (uint8_t)btype_of(b.type);
            m.bscore[i] = i < (int)scores.size() ? scores[i] : 0.0;
        }
        for (int t = 0; t < 2; t++) { m.base_x[t] = init.bases[t].first; m.base_y[t] = init.bases[t].second; }
        m.finalize();
        return m;
    }
};

// ------------------------------------------------------------------ dynamic state
struct State {
    const Map* m = nullptr;
    int turn = 0;
    int res[2] = {cfg::START_RESOURCE, cfg::START_RESOURCE};
    double occ[2] = {0, 0};                 // occupation_score_turns
    int8_t owner[MAXB];                     // 0 Y, 1 K, 2 N
    int8_t stage[MAXB];
    uint32_t revealed[2] = {0, 0};          // bit i = building index i revealed to team
    uint32_t depot_claimed[2] = {0, 0};     // bit i = team already received depot bonus of building i
    uint16_t u[2][3][CELLS];                // unit counts

    State() { std::memset(owner, TN, sizeof owner); std::memset(stage, 0, sizeof stage); std::memset(u, 0, sizeof u); }
    explicit State(const Map* map) : State() { m = map; }

    int get(int t, int k, int x, int y) const { return Map::in_bounds(x, y) ? u[t][k][y * W + x] : 0; }
    void set(int t, int k, int x, int y, int c) { u[t][k][y * W + x] = (uint16_t)(c > 0 ? c : 0); }
    bool team_has_units_at(int cell, int t) const { return u[t][KF][cell] > 0 || u[t][KW][cell] > 0 || u[t][KS][cell] > 0; }
    bool is_revealed(int t, int bi) const { return (revealed[t] >> bi) & 1u; }
};

inline State initial_state(const Map* m) {
    State s(m);
    return s;
}

// ------------------------------------------------------------------ commands
enum Op : uint8_t { OP_SPAWN = 0, OP_MOVE, OP_MOVE2, OP_TELE, OP_PRIORITY };
struct Cmd {
    uint8_t op = 0, kind = 0, d1 = 0, d2 = 0;
    bool has_xy = false;                    // SPAWN with coordinates
    int64_t count = 0;
    int x = 0, y = 0, tx = 0, ty = 0;
    int pb = 0, pe = 0;                     // PRIORITY: coords[pb, pe)
};
struct Commands {
    std::vector<Cmd> cmds;
    std::vector<std::pair<int, int>> coords;   // PRIORITY coordinate storage
    int last_prio = -1;                        // index in cmds of the last PRIORITY (kit: last one wins)
    void clear() { cmds.clear(); coords.clear(); last_prio = -1; }
    bool empty() const { return cmds.empty(); }
};

namespace detail {
inline bool is_ws(unsigned char c) { return c == ' ' || (c >= 9 && c <= 13) || (c >= 0x1c && c <= 0x1f); }
// Python int(str) for ASCII tokens: [+-]?digit(_?digit)*. Saturates far outside any game range.
inline bool py_int(const char* s, size_t n, int64_t& out) {
    size_t i = 0; bool neg = false;
    if (n == 0) return false;
    if (s[0] == '+' || s[0] == '-') { neg = s[0] == '-'; i = 1; }
    if (i >= n || s[i] < '0' || s[i] > '9') return false;
    int64_t v = 0;
    while (i < n) {
        char c = s[i];
        if (c == '_') { if (i + 1 >= n || s[i + 1] < '0' || s[i + 1] > '9') return false; i++; continue; }
        if (c < '0' || c > '9') return false;
        if (v < (int64_t)1e17) v = v * 10 + (c - '0'); else v = (int64_t)1e18;
        i++;
    }
    out = neg ? -v : v;
    return true;
}
inline int clamp_coord(int64_t v) { return (int)std::max<int64_t>(-1000000000, std::min<int64_t>(1000000000, v)); }
struct Tok { const char* s; size_t n; bool eq(const char* lit) const { size_t l = std::strlen(lit); return l == n && std::memcmp(s, lit, n) == 0; } };
inline int kind_of(const Tok& t) { if (t.n != 1) return -1; char c = t.s[0]; return c == 'F' ? 0 : c == 'W' ? 1 : c == 'S' ? 2 : -1; }
inline int dir_of(const Tok& t) { if (t.n != 1) return -1; char c = t.s[0]; return c == 'U' ? 0 : c == 'D' ? 1 : c == 'L' ? 2 : c == 'R' ? 3 : -1; }
inline bool coord(const Tok& t, int& out) { int64_t v; if (!py_int(t.s, t.n, v)) return false; out = clamp_coord(v); return true; }
inline bool pos(const Tok& t, int64_t& out) { int64_t v; if (!py_int(t.s, t.n, v) || v <= 0) return false; out = v; return true; }

// Parse one line into cmds (kit _parse_line). Returns true if a command was appended.
inline bool parse_line(const std::string& raw, Commands& out) {
    Tok tok[16]; size_t n = 0; const char* s = raw.data(); size_t L = raw.size(), i = 0;
    while (i < L) {
        while (i < L && is_ws((unsigned char)s[i])) i++;
        if (i >= L) break;
        size_t b = i; while (i < L && !is_ws((unsigned char)s[i])) i++;
        if (n < 16) tok[n] = Tok{s + b, i - b};
        n++;
    }
    if (n == 0) return false;
    const Tok& op = tok[0];
    Cmd c;
    if (op.eq("SPAWN")) {
        if (n != 3 && n != 5) return false;
        int k = kind_of(tok[1]); if (k < 0) return false;
        if (!pos(tok[2], c.count)) return false;
        c.op = OP_SPAWN; c.kind = (uint8_t)k;
        if (n == 5) { if (!coord(tok[3], c.x) || !coord(tok[4], c.y)) return false; c.has_xy = true; }
        out.cmds.push_back(c); return true;
    }
    if (op.eq("MOVE")) {
        if (n != 6) return false;
        if (!coord(tok[1], c.x) || !coord(tok[2], c.y)) return false;
        int k = kind_of(tok[3]); if (k < 0) return false;
        if (!pos(tok[4], c.count)) return false;
        int d = dir_of(tok[5]); if (d < 0) return false;
        c.op = OP_MOVE; c.kind = (uint8_t)k; c.d1 = (uint8_t)d;
        out.cmds.push_back(c); return true;
    }
    if (op.eq("MOVE2")) {
        if (n != 7 || !tok[3].eq("S")) return false;
        if (!coord(tok[1], c.x) || !coord(tok[2], c.y)) return false;
        if (!pos(tok[4], c.count)) return false;
        int d1 = dir_of(tok[5]), d2 = dir_of(tok[6]); if (d1 < 0 || d2 < 0) return false;
        c.op = OP_MOVE2; c.kind = KS; c.d1 = (uint8_t)d1; c.d2 = (uint8_t)d2;
        out.cmds.push_back(c); return true;
    }
    if (op.eq("TELE")) {
        if (n != 7) return false;
        if (!coord(tok[1], c.x) || !coord(tok[2], c.y)) return false;
        int k = kind_of(tok[3]); if (k < 0) return false;
        if (!pos(tok[4], c.count)) return false;
        if (!coord(tok[5], c.tx) || !coord(tok[6], c.ty)) return false;
        c.op = OP_TELE; c.kind = (uint8_t)k;
        out.cmds.push_back(c); return true;
    }
    if (op.eq("PRIORITY")) {
        if ((n - 1) % 2 != 0) return false;
        // tokens beyond 16 need a second pass
        std::vector<int> nums;
        if (n <= 16) {
            for (size_t j = 1; j < n; j++) { int v; if (!coord(tok[j], v)) return false; nums.push_back(v); }
        } else {
            size_t j = 0, idx = 0;
            while (j < L) {
                while (j < L && is_ws((unsigned char)s[j])) j++;
                if (j >= L) break;
                size_t b = j; while (j < L && !is_ws((unsigned char)s[j])) j++;
                if (idx++ == 0) continue;
                int v; if (!coord(Tok{s + b, j - b}, v)) return false; nums.push_back(v);
            }
        }
        c.op = OP_PRIORITY; c.pb = (int)out.coords.size();
        for (size_t j = 0; j + 1 < nums.size(); j += 2) out.coords.push_back({nums[j], nums[j + 1]});
        c.pe = (int)out.coords.size();
        out.last_prio = (int)out.cmds.size();
        out.cmds.push_back(c); return true;
    }
    return false;   // END / unknown → ignored
}
}  // namespace detail

// kit runner/protocol.py parse_commands: malformed lines are ignored individually.
inline Commands parse_commands(const std::vector<std::string>& lines) {
    Commands out; out.cmds.reserve(lines.size());
    for (const auto& ln : lines) detail::parse_line(ln, out);
    return out;
}
inline void parse_commands_into(const std::vector<std::string>& lines, Commands& out) {
    out.clear();
    for (const auto& ln : lines) detail::parse_line(ln, out);
}

// ------------------------------------------------------------------ events / result
enum EvType : uint8_t { EV_COMBAT = 0, EV_NEUTRALIZE, EV_CAPTURE };
struct Event { uint8_t type; int8_t team; int x, y; };   // team -1 = none (combat / combat-neutralize)

enum Reason : uint8_t { R_INSTANT = 0, R_SCORE, R_OCCUPATION, R_UNITS, R_DRAW, R_FORFEIT };
inline const char* const REASON_NAME[6] = {"instant", "score", "occupation_turns", "units", "draw", "forfeit"};
struct Result {
    int winner = 2;          // 0 Y, 1 K, 2 DRAW
    int reason = R_DRAW;
    double score[2] = {0, 0};
    int turns = 0;
};

// ------------------------------------------------------------------ derived effects
inline int eng_count(const State& s, int t) {
    int c = 0;
    for (int i = 0; i < s.m->nb; i++) if (s.m->btype[i] == ENG && s.owner[i] == t) c++;
    return c;
}
inline bool owns_library(const State& s, int t) {
    for (int i = 0; i < s.m->nb; i++) if (s.m->btype[i] == LIBRARY && s.owner[i] == t) return true;
    return false;
}
inline int unit_cost(const State& s, int t, int kind) {
    int base = cfg::UNIT_COST[kind];
    if (kind == KW) return std::max(base - eng_count(s, t) * cfg::ENG_DISCOUNT_PER, cfg::ENG_COST_FLOOR);
    return base;
}
inline void add_resource(State& s, int t, int amount) { s.res[t] = std::min(s.res[t] + amount, cfg::RESOURCE_CAP); }
inline int capture_cost(const State& s, int t, int bi, int has_library = -1) {
    int cost = cfg::CAPTURE_COST;
    if (s.m->btype[bi] == PLAZA) cost *= cfg::PLAZA_MULTIPLIER;
    bool lib = has_library < 0 ? owns_library(s, t) : has_library != 0;
    if (lib) cost -= cfg::LIBRARY_DISCOUNT;
    return std::max(cost, cfg::MIN_CAPTURE_COST);
}
inline double team_score(const State& s, int t) {
    double v = 0;
    for (int i = 0; i < s.m->nb; i++) if (s.owner[i] == t) v += s.m->bscore[i];
    return v;
}
inline long long unit_value(const State& s, int t) {
    long long v = 0;
    for (int k = 0; k < 3; k++) { long long c = 0; for (int i = 0; i < CELLS; i++) c += s.u[t][k][i]; v += c * cfg::TIEBREAK_VALUE[k]; }
    return v;
}

// ------------------------------------------------------------------ 2. spawn
inline void step_spawn(State& s, const Commands* cmds[2]) {
    const Map& m = *s.m;
    for (int t = 0; t < 2; t++) {
        for (const Cmd& c : cmds[t]->cmds) {
            if (c.op != OP_SPAWN) continue;
            if (c.kind > 2 || c.count <= 0) continue;
            int bx, by;
            if (!c.has_xy) { bx = m.base_x[t]; by = m.base_y[t]; }
            else {
                bx = c.x; by = c.y;
                int bi = m.building_at(bx, by);
                if (!(bi >= 0 && m.btype[bi] == HOSPITAL && s.owner[bi] == t)) continue;
            }
            int cost = unit_cost(s, t, c.kind);
            int afford = s.res[t] / cost;   // res >= 0
            int64_t n = std::min<int64_t>(c.count, afford);
            if (n <= 0) continue;
            s.res[t] -= (int)n * cost;
            int cell = by * W + bx;
            s.u[t][c.kind][cell] = (uint16_t)(s.u[t][c.kind][cell] + n);
        }
    }
}

// ------------------------------------------------------------------ 3. move
inline void step_move(State& s, const Commands* cmds[2]) {
    const Map& m = *s.m;
    // movable = copy of units (s.u itself), arrivals separate; result = movable + arrivals
    uint16_t arr[2][3][CELLS];
    bool any_arr = false;
    std::memset(arr, 0, sizeof arr);
    auto take = [&](int x, int y, int t, int k, int64_t count) -> int {
        if (!Map::in_bounds(x, y)) return 0;
        uint16_t& av = s.u[t][k][y * W + x];
        int64_t n = std::min<int64_t>(std::max<int64_t>(0, count), av);
        if (n > 0) av = (uint16_t)(av - n);
        return (int)n;
    };
    auto arrive = [&](int x, int y, int t, int k, int n) {
        if (n <= 0) return;
        arr[t][k][y * W + x] = (uint16_t)(arr[t][k][y * W + x] + n); any_arr = true;
    };
    for (int t = 0; t < 2; t++) {
        int tele_used = 0;
        for (const Cmd& c : cmds[t]->cmds) {
            if (c.op == OP_MOVE) {
                if (c.d1 > 3 || c.kind > 2) continue;
                int nx = c.x + DX[c.d1], ny = c.y + DY[c.d1];
                if (!m.passable(nx, ny)) continue;
                arrive(nx, ny, t, c.kind, take(c.x, c.y, t, c.kind, c.count));
            } else if (c.op == OP_MOVE2) {
                if (c.d1 > 3 || c.d2 > 3) continue;
                int mx = c.x + DX[c.d1], my = c.y + DY[c.d1];
                int nx = mx + DX[c.d2], ny = my + DY[c.d2];
                if (!m.passable(mx, my) || !m.passable(nx, ny)) continue;
                arrive(nx, ny, t, KS, take(c.x, c.y, t, KS, c.count));
            } else if (c.op == OP_TELE) {
                if (tele_used >= cfg::TELE_PER_TURN) continue;
                if (c.kind > 2 || c.count <= 0) continue;
                if (c.x == c.tx && c.y == c.ty) continue;
                int src = m.building_at(c.x, c.y), dst = m.building_at(c.tx, c.ty);
                if (src < 0 || dst < 0) continue;
                if (m.btype[src] != STATION || m.btype[dst] != STATION) continue;
                if (s.owner[src] != t || s.owner[dst] != t) continue;
                int stations = 0;
                for (int i = 0; i < m.nb; i++) if (m.btype[i] == STATION && s.owner[i] == t) stations++;
                if (stations < cfg::TELE_MIN_STATIONS) continue;
                int64_t want = std::min<int64_t>(c.count, cfg::TELE_MAX_UNITS);
                int n = take(c.x, c.y, t, c.kind, want);
                if (n <= 0) continue;
                arrive(c.tx, c.ty, t, c.kind, n);
                tele_used++;
            }
        }
    }
    if (any_arr) {
        uint16_t* a = &s.u[0][0][0]; const uint16_t* b = &arr[0][0][0];
        for (int i = 0; i < 2 * 3 * CELLS; i++) a[i] = (uint16_t)(a[i] + b[i]);
    }
}

// ------------------------------------------------------------------ 4. combat
inline void step_combat(State& s, std::vector<Event>* ev = nullptr) {
    const Map& m = *s.m;
    for (int x = 0; x < W; x++) for (int y = 0; y < H; y++) {    // sorted (x, y)
        int cell = y * W + x;
        if (!(s.team_has_units_at(cell, TY) && s.team_has_units_at(cell, TK))) continue;
        int yW = s.u[TY][KW][cell], kW = s.u[TK][KW][cell];
        int mm = std::min(yW, kW);
        bool removed = mm > 0;
        if (mm > 0) { s.u[TY][KW][cell] = (uint16_t)(yW - mm); s.u[TK][KW][cell] = (uint16_t)(kW - mm); yW -= mm; kW -= mm; }
        int bi = m.bat[cell];
        bool pulled = false;
        int victim = -1;
        if (yW > 0 && kW == 0) victim = TK; else if (kW > 0 && yW == 0) victim = TY;
        if (victim >= 0) {
            bool had_flag = s.u[victim][KF][cell] > 0;
            bool r = had_flag || s.u[victim][KS][cell] > 0;
            s.u[victim][KF][cell] = 0; s.u[victim][KS][cell] = 0;
            if (bi >= 0 && s.owner[bi] == victim && had_flag) { s.owner[bi] = TN; s.stage[bi] = 1; pulled = true; }
            removed = removed || r;
        }
        if (ev && removed) {
            ev->push_back(Event{EV_COMBAT, -1, x, y});
            if (pulled) ev->push_back(Event{EV_NEUTRALIZE, -1, x, y});
        }
    }
}

// ------------------------------------------------------------------ 6. income
inline void step_income(State& s) {
    for (int t = 0; t < 2; t++) {
        int halls = 0; for (int i = 0; i < s.m->nb; i++) if (s.m->btype[i] == HALL && s.owner[i] == t) halls++;
        add_resource(s, t, cfg::BASE_INCOME + halls * cfg::HALL_BONUS);
    }
}

// ------------------------------------------------------------------ 7. capture
inline void step_capture(State& s, const Commands* cmds[2], std::vector<Event>* ev = nullptr) {
    const Map& m = *s.m;
    bool library[2] = {owns_library(s, TY), owns_library(s, TK)};
    int depot_pending[2] = {0, 0};
    for (int t = 0; t < 2; t++) {
        int opp = other(t);
        int cand[MAXB], nc = 0;
        for (int i = 0; i < m.nb; i++) {
            int cell = m.by[i] * W + m.bx[i];
            if (s.u[t][KF][cell] <= 0) continue;
            if (s.u[opp][KF][cell] > 0) continue;
            if (s.owner[i] == t && s.stage[i] >= 2) continue;
            cand[nc++] = i;
        }
        if (nc == 0) continue;
        // _capture_order: PRIORITY coords first (dedup), then rest by (-revealed score, home key)
        int order[MAXB], no = 0; uint32_t used = 0;
        const Commands& cm = *cmds[t];
        if (cm.last_prio >= 0) {
            const Cmd& pc = cm.cmds[cm.last_prio];
            for (int j = pc.pb; j < pc.pe; j++) {
                int px = cm.coords[j].first, py = cm.coords[j].second;
                for (int q = 0; q < nc; q++) {
                    int i = cand[q];
                    if (m.bx[i] == px && m.by[i] == py) {   // by_pos: unique positions
                        if (!((used >> i) & 1u)) { order[no++] = i; used |= 1u << i; }
                        break;
                    }
                }
            }
        }
        int rest[MAXB], nr = 0;
        for (int q = 0; q < nc; q++) if (!((used >> cand[q]) & 1u)) rest[nr++] = cand[q];
        bool rot = m.base_x[t] * 2 > W - 1;
        auto key1 = [&](int i) { return -(s.is_revealed(t, i) ? m.bscore[i] : 0.0); };
        auto hk = [&](int i) { return rot ? std::make_pair(H - 1 - m.by[i], W - 1 - m.bx[i]) : std::make_pair(m.by[i], m.bx[i]); };
        std::stable_sort(rest, rest + nr, [&](int a, int b) {
            double ka = key1(a), kb = key1(b);
            if (ka != kb) return ka < kb;
            return hk(a) < hk(b);
        });
        for (int q = 0; q < nr; q++) order[no++] = rest[q];
        for (int q = 0; q < no; q++) {
            int i = order[q];
            int cost = capture_cost(s, t, i, library[t] ? 1 : 0);
            if (s.res[t] < cost) continue;
            s.res[t] -= cost;
            if (s.owner[i] == TN) {
                s.owner[i] = (int8_t)t; s.stage[i] = 2;
                s.revealed[t] |= 1u << i;
                if (m.btype[i] == DEPOT) {
                    if (!((s.depot_claimed[t] >> i) & 1u)) { s.depot_claimed[t] |= 1u << i; depot_pending[t] += cfg::DEPOT_BONUS; }
                }
                if (ev) ev->push_back(Event{EV_CAPTURE, (int8_t)t, m.bx[i], m.by[i]});
            } else {
                s.owner[i] = TN; s.stage[i] = 1;
                if (ev) ev->push_back(Event{EV_NEUTRALIZE, (int8_t)t, m.bx[i], m.by[i]});
            }
        }
    }
    for (int t = 0; t < 2; t++) if (depot_pending[t]) add_resource(s, t, depot_pending[t]);
    for (int t = 0; t < 2; t++) {
        double v = 0; for (int i = 0; i < m.nb; i++) if (s.owner[i] == t) v += m.bscore[i];
        s.occ[t] += v;
    }
}

// ------------------------------------------------------------------ 8. reveal
inline void step_reveal(State& s) {
    const Map& m = *s.m;
    for (int t = 0; t < 2; t++) {
        int sx[CELLS], sy[CELLS], ns = 0;
        for (int x = 0; x < W; x++) for (int y = 0; y < H; y++) if (s.u[t][KS][y * W + x] > 0) { sx[ns] = x; sy[ns] = y; ns++; }
        int wx[MAXB], wy[MAXB], nw = 0;
        for (int i = 0; i < m.nb; i++) if (m.btype[i] == WATCH && s.owner[i] == t) { wx[nw] = m.bx[i]; wy[nw] = m.by[i]; nw++; }
        for (int i = 0; i < m.nb; i++) {
            if (s.is_revealed(t, i)) continue;
            int bxx = m.bx[i], byy = m.by[i];
            bool rv = false;
            if (Map::in_bounds(bxx, byy) && s.team_has_units_at(byy * W + bxx, t)) rv = true;
            else if (s.owner[i] == t) rv = true;
            else {
                for (int j = 0; j < ns && !rv; j++) if (std::max(std::abs(bxx - sx[j]), std::abs(byy - sy[j])) <= cfg::SCOUT_REVEAL_RANGE) rv = true;
                for (int j = 0; j < nw && !rv; j++) if (std::max(std::abs(bxx - wx[j]), std::abs(byy - wy[j])) <= cfg::WATCH_REVEAL_RANGE) rv = true;
            }
            if (rv) s.revealed[t] |= 1u << i;
        }
    }
}

// ------------------------------------------------------------------ 9. victory
inline std::optional<Result> step_victory(const State& s) {
    const Map& m = *s.m;
    double sc[2] = {team_score(s, TY), team_score(s, TK)};
    double total = 0; for (int i = 0; i < m.nb; i++) total += m.bscore[i];
    auto mk = [&](int w, int reason) { Result r; r.winner = w; r.reason = reason; r.score[0] = sc[0]; r.score[1] = sc[1]; r.turns = s.turn; return r; };
    for (int t = 0; t < 2; t++) if (sc[other(t)] == 0 && sc[t] * 2 > total) return mk(t, R_INSTANT);
    if (s.turn < m.total_turns) return std::nullopt;
    if (sc[0] != sc[1]) return mk(sc[0] > sc[1] ? TY : TK, R_SCORE);
    if (s.occ[0] != s.occ[1]) return mk(s.occ[0] > s.occ[1] ? TY : TK, R_OCCUPATION);
    long long uv0 = unit_value(s, TY), uv1 = unit_value(s, TK);
    if (uv0 != uv1) return mk(uv0 > uv1 ? TY : TK, R_UNITS);
    return mk(2, R_DRAW);
}

// ------------------------------------------------------------------ orchestrator
// In place (kit run_turn clones; here the caller copies if it needs the old state).
inline std::optional<Result> run_turn(State& s, const Commands& cy, const Commands& ck, std::vector<Event>* ev = nullptr) {
    s.turn += 1;
    for (int i = 0; i < s.m->nb; i++) if (s.owner[i] == TN && s.stage[i] == 1) s.stage[i] = 0;
    const Commands* cmds[2] = {&cy, &ck};
    step_spawn(s, cmds);
    step_move(s, cmds);
    step_combat(s, ev);
    step_income(s);
    step_capture(s, cmds, ev);
    step_reveal(s);
    return step_victory(s);
}

// ------------------------------------------------------------------ serialization (kit runner/protocol.py)
// Python str() of a building score: ints print as ints; non-integral doubles use the shortest round-trip repr.
inline std::string fmt_num(double v) {
    if (v == (double)(long long)v && v > -1e15 && v < 1e15) return std::to_string((long long)v);
    char buf[64];
    for (int prec = 1; prec <= 17; prec++) {
        std::snprintf(buf, sizeof buf, "%.*g", prec, v);
        if (std::strtod(buf, nullptr) == v) break;
    }
    return buf;
}
inline void append_int(std::string& out, long long v) { char buf[24]; int n = std::snprintf(buf, sizeof buf, "%lld", v); out.append(buf, n); }

inline std::string serialize_init(const State& s, int team) {
    const Map& m = *s.m;
    std::string o; o.reserve(1024);
    o += "INIT "; append_int(o, W); o += ' '; append_int(o, H); o += '\n';
    o += "TEAM "; o += TEAMCH[team]; o += '\n';
    for (int y = 0; y < H; y++) { o += "MAP "; o.append(m.terrain[y], W); o += '\n'; }
    o += "BUILDINGS "; append_int(o, m.nb); o += '\n';
    for (int i = 0; i < m.nb; i++) {
        append_int(o, m.bid[i]); o += ' '; append_int(o, m.bx[i]); o += ' '; append_int(o, m.by[i]); o += ' '; o += BTYPE_NAME[m.btype[i]]; o += '\n';
    }
    o += "BASE Y "; append_int(o, m.base_x[0]); o += ' '; append_int(o, m.base_y[0]); o += '\n';
    o += "BASE K "; append_int(o, m.base_x[1]); o += ' '; append_int(o, m.base_y[1]); o += '\n';
    o += "END\n";
    return o;
}

inline std::string serialize_turn(const State& s, int team, int turn) {
    const Map& m = *s.m;
    std::string o; o.reserve(2048);
    o += "TURN "; append_int(o, turn); o += '\n';
    o += "RESOURCE "; append_int(o, s.res[team]); o += ' '; append_int(o, s.res[other(team)]); o += '\n';
    int cnt = 0;
    for (int t = 0; t < 2; t++) for (int k = 0; k < 3; k++) for (int c = 0; c < CELLS; c++) if (s.u[t][k][c]) cnt++;
    o += "UNITS "; append_int(o, cnt); o += '\n';
    for (int t = 0; t < 2; t++) for (int k = 0; k < 3; k++) for (int c = 0; c < CELLS; c++) if (s.u[t][k][c]) {
        o += TEAMCH[t]; o += ' '; o += KINDCH[k]; o += ' '; append_int(o, c % W); o += ' '; append_int(o, c / W); o += ' '; append_int(o, s.u[t][k][c]); o += '\n';
    }
    o += "BUILDINGS "; append_int(o, m.nb); o += '\n';
    for (int i = 0; i < m.nb; i++) {
        append_int(o, m.bid[i]); o += ' '; append_int(o, m.bx[i]); o += ' '; append_int(o, m.by[i]); o += ' ';
        o += BTYPE_NAME[m.btype[i]]; o += ' '; o += TEAMCH[s.owner[i]]; o += ' '; append_int(o, s.stage[i]); o += ' ';
        if (s.is_revealed(team, i)) o += fmt_num(m.bscore[i]); else o += "-1";
        o += '\n';
    }
    o += "END\n";
    return o;
}

// ------------------------------------------------------------------ direct (text-free) views
// p::Init for `team`, identical to p::parse_init(serialize_init(...)).
inline p::Init init_of(const Map& m, int team) {
    p::Init i;
    i.width = W; i.height = H; i.team = p::team_name(team); i.opp = p::team_name(other(team));
    i.terrain.reserve(H);
    for (int y = 0; y < H; y++) i.terrain.emplace_back(m.terrain[y], W);
    i.buildings.reserve(m.nb);
    for (int b = 0; b < m.nb; b++) { p::Building v; v.id = m.bid[b]; v.x = m.bx[b]; v.y = m.by[b]; v.type = BTYPE_NAME[m.btype[b]]; i.buildings.push_back(std::move(v)); }
    i.bases[0] = {m.base_x[0], m.base_y[0]}; i.bases[1] = {m.base_x[1], m.base_y[1]};
    return i;
}
// p::View as the bot `init.team` would parse it at `turn`, showing scores of buildings whose index bit is in
// `shown_mask` (score cast to int; -1 otherwise). Units in kit order (team Y,K; kind F,W,S; y; x).
inline p::View view_of(const State& s, const p::Init& init, int turn, uint32_t shown_mask) {
    const Map& m = *s.m;
    int team = init.team == "Y" ? TY : TK;
    p::View v;
    v.turn = turn; v.my_resource = s.res[team]; v.opp_resource = s.res[other(team)];
    v.team = init.team; v.opp = init.opp;
    int cnt = 0;
    for (int t = 0; t < 2; t++) for (int k = 0; k < 3; k++) for (int c = 0; c < CELLS; c++) if (s.u[t][k][c]) cnt++;
    v.units.reserve(cnt);
    for (int t = 0; t < 2; t++) for (int k = 0; k < 3; k++) for (int c = 0; c < CELLS; c++) if (s.u[t][k][c]) {
        p::Unit a; a.team = p::team_name(t); a.kind = p::kind_name(k); a.x = c % W; a.y = c / W; a.count = s.u[t][k][c];
        v.units.push_back(std::move(a));
    }
    v.buildings.reserve(m.nb);
    for (int i = 0; i < m.nb; i++) {
        p::Building b; b.id = m.bid[i]; b.x = m.bx[i]; b.y = m.by[i]; b.type = BTYPE_NAME[m.btype[i]];
        b.owner = p::team_name(s.owner[i]); b.stage = s.stage[i];
        b.score = ((shown_mask >> i) & 1u) ? (int)m.bscore[i] : -1;
        v.buildings.push_back(std::move(b));
    }
    return v;
}
// Same content as view_of(s, init, turn, shown_mask), written into an existing View so that its unit / building
// vectors keep their capacity (no allocation per simulated turn in the rollouts).
inline void view_of_into(p::View& v, const State& s, const p::Init& init, int turn, uint32_t shown_mask) {
    const Map& m = *s.m;
    int team = init.team == "Y" ? TY : TK;
    v.turn = turn; v.my_resource = s.res[team]; v.opp_resource = s.res[other(team)];
    v.team = init.team; v.opp = init.opp;
    v.units.clear();
    for (int t = 0; t < 2; t++) for (int k = 0; k < 3; k++) for (int c = 0; c < CELLS; c++) if (s.u[t][k][c]) {
        p::Unit a; a.team = p::team_name(t); a.kind = p::kind_name(k); a.x = c % W; a.y = c / W; a.count = s.u[t][k][c];
        v.units.push_back(std::move(a));
    }
    v.buildings.clear();
    for (int i = 0; i < m.nb; i++) {
        p::Building b; b.id = m.bid[i]; b.x = m.bx[i]; b.y = m.by[i]; b.type = BTYPE_NAME[m.btype[i]];
        b.owner = p::team_name(s.owner[i]); b.stage = s.stage[i];
        b.score = ((shown_mask >> i) & 1u) ? (int)m.bscore[i] : -1;
        v.buildings.push_back(std::move(b));
    }
}
// Default: scores shown = the team's revealed set (what the kit sends).
inline p::View view_of(const State& s, const p::Init& init, int turn) {
    return view_of(s, init, turn, s.revealed[init.team == "Y" ? TY : TK]);
}
inline uint32_t mask_of_ids(const Map& m, const std::vector<int>& ids) {
    uint32_t mask = 0;
    for (int id : ids) { int i = m.index_of_id(id); if (i >= 0) mask |= 1u << i; }
    return mask;
}

// ------------------------------------------------------------------ search helper (mirrors a4 _sim_state)
// State from a bot's view: buildings' owner/stage from the view, units/resources from the view,
// turn = view.turn - 1, depot_claimed = {owner} for owned DEPOTs, revealed = all buildings for both teams.
// `m` must hold the simulation scores (e.g. Map::from_init(init, scores)).
inline State sim_state_from_view(const Map* m, const p::View& v, const p::Init& init) {
    State s(m);
    int me = init.team == "Y" ? TY : TK;
    s.res[me] = v.my_resource; s.res[other(me)] = v.opp_resource;
    s.turn = v.turn - 1;
    for (const auto& b : v.buildings) {
        int i = m->index_of_id(b.id); if (i < 0) continue;
        s.owner[i] = (int8_t)(b.owner == "Y" ? TY : b.owner == "K" ? TK : TN);
        s.stage[i] = (int8_t)b.stage;
        if (m->btype[i] == DEPOT && s.owner[i] != TN) s.depot_claimed[s.owner[i]] |= 1u << i;
    }
    for (const auto& u : v.units) s.u[p::team_index(u.team)][p::kind_index(u.kind)][u.y * W + u.x] = (uint16_t)u.count;
    uint32_t all = m->nb >= 32 ? 0xffffffffu : ((1u << m->nb) - 1);
    s.revealed[0] = s.revealed[1] = all;
    return s;
}

}  // namespace eng
