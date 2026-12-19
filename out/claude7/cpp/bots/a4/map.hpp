// cpp/bots/a4/map.hpp — a9 track `map` (9/30): plaza and station (teleport) control.
// Included by policy.hpp (switch state + policy hooks) and used by search.hpp (Bot member, scope, value term).
// All switches default OFF: the bot is then exactly a7.
//
// Evidence (x7 replays, 507000-507099, a7-as-served = K vs x7a / x7b / x7c, cpp/map/fp.py):
//   - a7 takes the plaza first in 48-62% of games and has MORE stations at t10-t15 (1.2-1.9 vs 0.9-1.6), then loses
//     both: plaza held from t20 on 22 / 27 / 35% (exploiter 67 / 63 / 53%), stations 1.9 -> 1.3-1.6 by t100 while the
//     exploiter goes 1.9 -> 2.2-2.5; at the end 0.9-1.6 vs 2.3-3.0.  Warriors within Manhattan 2 of the plaza
//     (t20-60): a7 6.6-7.6, exploiter 9.7-10.2.  The exploiter teleports twice as often (24-29 TELE / game vs 14-19)
//     and raids a7's side through a7-side stations; a7-side buildings neutralised 9.5-11.6 / game.
//   - a7's valuation: bval(STATION) = score + 0.3, keep_val(STATION) = keep_s * score (no mobility value at all);
//     the plaza is a plain score-3 building (keep_val 6 vs ENG ~61); the rollout value function has no station or
//     plaza term beyond the score difference.  So the field army is pulled to ENG / HALL (our side) and the centre
//     (plaza + 2 stations + 2 WATCH + 2 DEPOT, ~60% of the map score) is thin.
//
// Switches (Bot::apply "k=v"; they act ONLY for our own side: our real decision, our rollout candidates and our side
// inside the rollouts.  Opponent models (other team) keep the a7 policy.)
//   station value (bval = target value for flags / field army, keep_val = defence value; both x econ_scale):
//     mp_st=X     bonus for a station that would be our 2nd (teleport needs >= 2); x mp_st0 for our 1st, x mp_st3
//                 for a 3rd or later
//     mp_std=X    deny bonus for an ENEMY station while the enemy owns >= 2 (its teleport network); x2 when it
//                 owns exactly 2 (neutralising one switches its teleport off)
//     mp_stk=X    keep bonus for our station while we own exactly 2
//     mp_sg=X     geometry-aware station value, X per teleport step gained / denied (geo() below; mp_sg0 = steps
//                 subtracted from every jump, default 1)
//   plaza value:
//     mp_pl=X     bval bonus for the plaza (neutral or enemy);  mp_plk=X keep_val bonus for our plaza
//   plaza anchor (field army, after garrisons; commit / concede):
//     mp_pa=V     strategic target at the plaza with value V, need = max(mp_pa_min, enemy W within mp_pa_er + 1).
//                 Commit only when our free warriors within mp_pa_r (+ those already committed there) cover the need,
//                 or when we own the plaza; otherwise concede (no target).  From turn mp_pa_t.
//   teleport-aware field army:
//     mp_tg=1     the field army's greedy assignment lets warriors standing on one of our stations use the teleport
//                 distance (1 + D(other station, cell)), up to 5 warriors from one station per turn (strat_tele below)
//   teleport defence:
//     mp_td=1     when the a7 teleport pass chose no TELE: teleport up to 5 warriors from a station of ours with spare
//                 warriors to a station of ours that an enemy flag threatens this turn and whose planned defenders are
//                 short (only when the teleport covers the whole shortfall) (tele_def below)
//   rollout value (logit terms added to the a5 VF, every rollout / opening leaf):
//     mp_vt=X     x ([we own >= 2 stations] - [they own >= 2])
//     mp_vs=X     x (our stations - their stations)
//     mp_vp=X     x ([we own the plaza] - [they own it])
//     mp_vg=X     x (our longest teleport jump - theirs), jump = max(0, D - 1 - mp_sg0) steps between two own stations
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

namespace a4 {
namespace mapx {

struct MapSP {
    double mp_st = 0, mp_st0 = 0.5, mp_st3 = 0.25, mp_std = 0, mp_stk = 0;
    double mp_pl = 0, mp_plk = 0;
    double mp_pa = 0, mp_pa_min = 3, mp_pa_r = 4, mp_pa_er = 2, mp_pa_t = 8;
    double mp_vt = 0, mp_vs = 0, mp_vp = 0;
    double mp_tg = 0, mp_sg = 0, mp_sg0 = 1, mp_vg = 0, mp_td = 0;
    bool set(const std::string& k, double v) {
#define A4_MP(name) \
    if (k == #name) { name = v; return true; }
        A4_MP(mp_st) A4_MP(mp_st0) A4_MP(mp_st3) A4_MP(mp_std) A4_MP(mp_stk) A4_MP(mp_pl) A4_MP(mp_plk)
        A4_MP(mp_pa) A4_MP(mp_pa_min) A4_MP(mp_pa_r) A4_MP(mp_pa_er) A4_MP(mp_pa_t) A4_MP(mp_vt) A4_MP(mp_vs) A4_MP(mp_vp) A4_MP(mp_tg) A4_MP(mp_sg) A4_MP(mp_sg0) A4_MP(mp_vg) A4_MP(mp_td)
#undef A4_MP
        return false;
    }
    bool pol() const { return mp_st != 0 || mp_std != 0 || mp_stk != 0 || mp_pl != 0 || mp_plk != 0 || mp_pa != 0 || mp_tg != 0 || mp_sg != 0 || mp_td != 0; }
    bool vf() const { return mp_vt != 0 || mp_vs != 0 || mp_vp != 0 || mp_vg != 0; }
    bool any() const { return pol() || vf(); }
};

// switches in force during one Bot::decide (thread-local; restored on exit because in-process arena opponents run in
// the same thread).  team = our team letter: the policy hooks act only when base_decide plays that team.
inline thread_local const MapSP* cur = nullptr;
inline thread_local char team = 0;
struct Scope {
    const MapSP* oc;
    char ot;
    Scope(const MapSP& m, char t) : oc(cur), ot(team) {
        cur = m.any() ? &m : nullptr;
        team = t;
    }
    ~Scope() {
        cur = oc;
        team = ot;
    }
};
// diagnostics (thread-local counters; read by cpp/map/probe.cpp; no effect on play)
struct Stats {
    long anchor_mine = 0, anchor_commit = 0, anchor_concede = 0, tg_calls = 0, tg_units = 0, tg_moves = 0, td = 0;
};
inline thread_local Stats stats;

// policy switches for the side `me` of this base_decide call (nullptr = a7)
inline const MapSP* active(char me) { return (cur && team == me && cur->pol()) ? cur : nullptr; }

// station counts [ours, theirs] from the policy's building list
template <class BL>
inline void count_st(const BL& blist, char me, char opc, int8_t t_station, int* n) {
    n[0] = n[1] = 0;
    for (const auto& b : blist) {
        if (b.type != t_station) continue;
        if (b.owner == me) n[0]++;
        else if (b.owner == opc) n[1]++;
    }
}

// bval bonus (before econ_scale) of a building of type t owned by o (not us)
inline double gain(const MapSP& M, int t, char o, char opc, const int* n, int t_station, int t_plaza) {
    double b = 0;
    if (t == t_station) {
        double f = n[0] == 1 ? 1.0 : n[0] == 0 ? M.mp_st0 : M.mp_st3;
        b += M.mp_st * f;
        if (o == opc && n[1] >= 2) b += M.mp_std * (n[1] == 2 ? 2.0 : 1.0);
    } else if (t == t_plaza) {
        b += M.mp_pl;
    }
    return b;
}
// keep_val bonus (before econ_scale) of our building of type t
inline double keep(const MapSP& M, int t, const int* n, int t_station, int t_plaza) {
    if (t == t_station) return n[0] == 2 ? M.mp_stk : 0.0;
    if (t == t_plaza) return M.mp_plk;
    return 0.0;
}

// geometry-aware station value (mp_sg != 0).  A team's teleport network is worth its longest jump:
//   J(a, b) = max(0, D(a, b) - 1 - mp_sg0) (steps saved by one TELE), M(S) = max J over pairs of S (0 with < 2);
//   a lone station counts half of its best potential jump to a station the enemy does not own.
//   target (not ours):  mp_sg * ([M(ours + s) - M(ours)] + (enemy-owned ? M(theirs) - M(theirs - s) : 0))
//   keep (ours):        mp_sg * ([M(ours) - M(ours - s)] + [M(theirs + s) - M(theirs)])
// So a station that bridges far (e.g. the enemy's portal into our side) is worth much more than a short hop.
template <class BL, class DD>
inline double geo(const MapSP& M, int cell, char o, char me, char opc, int8_t t_station, const BL& blist, DD D) {
    int sm[8], so[8], sa[8];
    int nm = 0, no = 0, na = 0;
    for (const auto& b : blist) {
        if (b.type != t_station || na >= 8) continue;
        sa[na++] = b.cell;
        if (b.owner == me && nm < 8) sm[nm++] = b.cell;
        else if (b.owner == opc && no < 8) so[no++] = b.cell;
    }
    auto J = [&](int a, int b) { return std::max(0.0, double(D(a, b)) - 1.0 - M.mp_sg0); };
    // M(S) for S = base set (+ add) (- rem); lone station: half its best jump to a station not owned by `enemy`
    auto Mx = [&](const int* S, int n, int add, int rem, const int* E, int ne) -> double {
        int v[9], k = 0;
        for (int x = 0; x < n; x++) if (S[x] != rem) v[k++] = S[x];
        if (add >= 0) v[k++] = add;
        if (k >= 2) {
            double m = 0;
            for (int a = 0; a < k; a++) for (int b = a + 1; b < k; b++) m = std::max(m, J(v[a], v[b]));
            return m;
        }
        if (k == 1) {
            double m = 0;
            for (int x = 0; x < na; x++) {
                if (sa[x] == v[0]) continue;
                bool en = false;
                for (int y = 0; y < ne; y++) if (E[y] == sa[x]) en = true;
                if (!en) m = std::max(m, J(v[0], sa[x]));
            }
            return 0.5 * m;
        }
        return 0.0;
    };
    double b = 0;
    if (o != me) {
        b += Mx(sm, nm, cell, -1, so, no) - Mx(sm, nm, -1, -1, so, no);
        if (o == opc) b += Mx(so, no, -1, -1, sm, nm) - Mx(so, no, -1, cell, sm, nm);
    } else {
        b += Mx(sm, nm, -1, -1, so, no) - Mx(sm, nm, -1, cell, so, no);
        b += Mx(so, no, cell, -1, sm, nm) - Mx(so, no, -1, -1, sm, nm);
    }
    return M.mp_sg * b;
}

// plaza anchor (field army strategic target; policy strat section, after garrisons and before the greedy assignment).
// blist: the policy's building list; avail / committed: the policy's arrays at that point.
template <class BL, class EW, class DD, class AddS>
inline void anchor(const MapSP& M, int turn, const BL& blist, char me, int8_t t_plaza, EW eW_within,
                   const std::vector<int>& myW_cells, const int* avail, const int* committed, DD D, AddS add_s) {
    if (M.mp_pa <= 0 || double(turn) < M.mp_pa_t) return;
    int pc = -1;
    bool mine = false;
    for (const auto& b : blist)
        if (b.type == t_plaza) { pc = b.cell; mine = b.owner == me; break; }
    if (pc < 0) return;
    int need = std::max(int(M.mp_pa_min), eW_within(pc, M.mp_pa_er) + 1);
    if (!mine) {   // commit only when the free warriors nearby can hold it; otherwise concede
        int have = committed[pc];
        for (int j : myW_cells)
            if (avail[j] > 0 && double(D(j, pc)) <= M.mp_pa_r) have += avail[j];
        if (have < need) { stats.anchor_concede++; return; }
        stats.anchor_commit++;
    } else {
        stats.anchor_mine++;
    }
    add_s(pc, M.mp_pa, need);
}

// teleport-aware field army (mp_tg=1; replaces the policy's greedy strat pass).  Same greedy as a7: pairs (source cell
// j with free warriors, strat cell) by strat_v / (dist + 1), ties nk[j] then nk[cell], one pass skipping exhausted
// sources / cells.  With >= 2 stations of ours, a source ON one of our stations also gets a teleport pair with
// dist = 1 + D(other station, cell) when that saves >= tele_save steps (so the policy's teleport pass will take it);
// teleport pairs share one budget of 5 warriors from a single source station per turn (TELE: once per turn, max 5).
// Returns false (nothing done) when we own < 2 stations: the caller then runs the a7 pass unchanged.
template <class BL, class DD, class WM>
inline bool strat_tele(const MapSP& M, const BL& blist, char me, int8_t t_station, const std::vector<int>& myW_cells,
                       int* avail, const std::vector<int>& strat_cells, const double* strat_v, const int* strat_need,
                       const int* committed, DD D, const int16_t* nk, double tele_save, WM& w_moves) {
    if (M.mp_tg == 0) return false;
    std::vector<int> st;
    for (const auto& b : blist)
        if (b.type == t_station && b.owner == me) st.push_back(b.cell);
    if (st.size() < 2) return false;
    int remaining[225];
    for (int cell : strat_cells) remaining[cell] = strat_need[cell] - committed[cell];
    struct Pr { double sc; int j, cell, dst; };   // dst >= 0: teleport pair to station dst
    std::vector<Pr> pr;
    for (int j : myW_cells) {
        if (avail[j] <= 0) continue;
        const bool at_st = std::find(st.begin(), st.end(), j) != st.end();
        for (int cell : strat_cells) {
            if (remaining[cell] <= 0) continue;
            const int d0 = D(j, cell);
            pr.push_back(Pr{strat_v[cell] / (double(d0) + 1.0), j, cell, -1});
            if (!at_st) continue;
            int bd = 0, bs = -1;
            for (int sB : st) {
                if (sB == j) continue;
                int dv = 1 + D(sB, cell);
                if (bs < 0 || dv < bd) { bd = dv; bs = sB; }
            }
            if (bs >= 0 && double(bd) <= double(d0) - tele_save)
                pr.push_back(Pr{strat_v[cell] / (double(bd) + 1.0), j, cell, bs});
        }
    }
    std::stable_sort(pr.begin(), pr.end(), [&](const Pr& a, const Pr& b) {
        if (a.sc != b.sc) return a.sc > b.sc;
        if (nk[a.j] != nk[b.j]) return nk[a.j] < nk[b.j];
        if (nk[a.cell] != nk[b.cell]) return nk[a.cell] < nk[b.cell];
        return a.dst > b.dst;   // teleport pair first on a tie
    });
    stats.tg_calls++;
    int tele_left = 5, tele_src = -1;
    for (const auto& q : pr) {
        if (avail[q.j] <= 0 || remaining[q.cell] <= 0) continue;
        int n = std::min(avail[q.j], remaining[q.cell]);
        if (q.dst >= 0) {
            if (tele_left <= 0 || (tele_src >= 0 && tele_src != q.j)) continue;
            n = std::min(n, tele_left);
            tele_left -= n;
            tele_src = q.j;
            stats.tg_units += n;
            stats.tg_moves++;
        }
        avail[q.j] -= n;
        remaining[q.cell] -= n;
        w_moves.push_back(typename WM::value_type{q.j, q.cell, n});
    }
    return true;
}

// teleport defence (mp_td=1; policy, after the a7 teleport pass when it chose no TELE).  For each station sB of ours
// that an enemy flag can reach this turn (enemy F on it or adjacent) and whose planned warriors this turn (staying +
// arriving from an adjacent cell) are short of eW1[sB] + 1, teleport k <= 5 warriors from another station sA of ours
// with spare warriors (myW[sA] minus what sA itself needs), only when k covers the whole deficit.  The warriors are taken
// from sA's planned moves (staying ones first).  Best = highest keep value of sB.  Returns false when nothing applies.
template <class WM, class DD, class KV>
inline bool tele_def(const MapSP& M, const std::vector<int>& my_st, WM& w_moves, const int* eW1, const int* myW,
                     const std::vector<int>& ef_cells, DD D, KV keep_val, int& src, int& dst, int& k) {
    if (M.mp_td == 0 || my_st.size() < 2) return false;
    double bv = 0;
    bool has = false;
    for (int sB : my_st) {
        bool thr = false;
        for (int p : ef_cells) if (D(p, sB) <= 1) { thr = true; break; }
        if (!thr) continue;
        int arr = 0;
        for (const auto& m : w_moves) {
            if (m.n <= 0) continue;
            if (m.j == sB) { if (m.cell == sB) arr += m.n; }
            else if (m.cell == sB && D(m.j, sB) <= 1) arr += m.n;
        }
        const int deficit = eW1[sB] + 1 - arr;
        if (deficit <= 0 || deficit > 5) continue;
        for (int sA : my_st) {
            if (sA == sB) continue;
            const int need = eW1[sA] > 0 ? eW1[sA] + 1 : 0;
            const int spare = myW[sA] - need;
            if (spare < deficit) continue;
            const double v = keep_val(sB);
            if (!has || v > bv) { has = true; bv = v; src = sA; dst = sB; k = deficit; }
        }
    }
    if (!has) return false;
    int left = k;   // take the warriors out of sA's planned moves: staying first, then the others in order
    for (int pass = 0; pass < 2 && left > 0; pass++)
        for (auto& m : w_moves) {
            if (left <= 0) break;
            if (m.j != src || m.n <= 0 || ((m.cell == src) != (pass == 0))) continue;
            int t = std::min(m.n, left);
            m.n -= t;
            left -= t;
        }
    k -= left;   // warriors not found in the plan (should not happen) are not teleported
    stats.td++;
    return k > 0;
}

// rollout value term (added to the a5 VF logit; search.hpp value()).  ST = eng::State (st.m = map, st.owner[i] = 0 Y,
// 1 K, else neutral); me = our team index.
template <class ST>
inline double vterm(const MapSP& M, const ST& st, int me, int t_station, int t_plaza) {
    const auto& m = *st.m;
    int ns[2] = {0, 0}, pl[2] = {0, 0};
    for (int i = 0; i < m.nb; i++) {
        int o = st.owner[i];
        if (o != 0 && o != 1) continue;
        if (m.btype[i] == t_station) ns[o]++;
        else if (m.btype[i] == t_plaza) pl[o]++;
    }
    const int op = 1 - me;
    double z = 0;
    if (M.mp_vt != 0) z += M.mp_vt * (double(ns[me] >= 2) - double(ns[op] >= 2));
    if (M.mp_vs != 0) z += M.mp_vs * double(ns[me] - ns[op]);
    if (M.mp_vp != 0) z += M.mp_vp * double(pl[me] - pl[op]);
    if (M.mp_vg != 0) {   // geometry: longest teleport jump of each side (BFS between stations, cached per map)
        // cache keyed by content (station cells + terrain checksum): Map objects are rebuilt every decision and a
        // stack address can repeat across games on one worker thread
        static thread_local unsigned long long ckey = 0;
        static thread_local int cn = 0, cidx[8], cd[8][8];
        unsigned long long key = 1469598103934665603ULL;
        for (int i = 0; i < m.nb; i++)
            if (m.btype[i] == t_station) key = (key ^ (unsigned long long)(i * 1000 + m.by[i] * 15 + m.bx[i] + 1)) * 1099511628211ULL;
        for (int y = 0; y < 15; y++)
            for (int x = 0; x < 15; x++) key = (key ^ (unsigned long long)(m.terrain[y][x] == '#')) * 1099511628211ULL;
        if (ckey != key) {
            ckey = key;
            cn = 0;
            for (int i = 0; i < m.nb && cn < 8; i++) if (m.btype[i] == t_station) cidx[cn++] = i;
            for (int a = 0; a < cn; a++) {
                int dist[225], q[225], qh = 0, qt = 0;
                for (int c = 0; c < 225; c++) dist[c] = 999;
                int src = m.by[cidx[a]] * 15 + m.bx[cidx[a]];
                dist[src] = 0;
                q[qt++] = src;
                while (qh < qt) {
                    int u = q[qh++], ux = u % 15, uy = u / 15;
                    static const int DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, 1, -1};
                    for (int k = 0; k < 4; k++) {
                        int nx = ux + DX[k], ny = uy + DY[k];
                        if (nx < 0 || ny < 0 || nx >= 15 || ny >= 15 || m.terrain[ny][nx] == '#') continue;
                        if (dist[ny * 15 + nx] > dist[u] + 1) { dist[ny * 15 + nx] = dist[u] + 1; q[qt++] = ny * 15 + nx; }
                    }
                }
                for (int b = 0; b < cn; b++) cd[a][b] = dist[m.by[cidx[b]] * 15 + m.bx[cidx[b]]];
            }
        }
        double mx[2] = {0, 0};
        for (int a = 0; a < cn; a++)
            for (int b = a + 1; b < cn; b++) {
                int oa = st.owner[cidx[a]];
                if ((oa != 0 && oa != 1) || st.owner[cidx[b]] != oa) continue;
                mx[oa] = std::max(mx[oa], std::max(0.0, double(cd[a][b]) - 1.0 - M.mp_sg0));
            }
        z += M.mp_vg * (mx[me] - mx[op]);
    }
    return z;
}

}  // namespace mapx
}  // namespace a4
