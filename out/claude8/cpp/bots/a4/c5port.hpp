// cpp/bots/a4/c5port.hpp — port of the teammate bot claude5 (others/claude5.zip = a7 + the code below) behind
// switches.  All switches default OFF: the bot is then exactly a7.  Included by params_list.hpp (parameter list) and so
// by policy.hpp and search.hpp.  claude4's `ad` (adaptive detection, off in claude5) and A4_ERRFILE are NOT ported.
//
// claude5 default spec = a7 + f_cap_early=4&f_cap_mid=4&f_cap_late=4&danger_mult=0.3&op_set=7&op_mode=0&op_nopp=2&egk=6
// In THIS tree its opening sets are OP_SETS[7] (claude5's 6) and OP_SETS[8] (claude5's 7); its 10 plan candidates are
// OP_VARS[13..22] (same indices as in claude5).  Its op_mode=0 partial pick needs c5_ops=1 here, so claude5 here is
//   a7 + f_cap_early=4&f_cap_mid=4&f_cap_late=4&danger_mult=0.3&op_set=8&op_mode=0&op_nopp=2&c5_ops=1&egk=6
//
// Switches (a4::Params):
//   pl_t1/pl_n1/pl_g1, pl_t2/pl_n2/pl_g2, pl_T, pl_slack   map plan: for turn <= pl_T, the pl_nK of OUR-side buildings
//       (D(base) <= D(obase) + pl_slack) of type pl_tK-1 nearest our base get +pl_gK in bval (after econ_scale) and
//       +0.5*pl_gK in keep_val (the opening plan candidates p_* set these)
//   st_gain / st_deny / st_keep   STATION bonuses (my_stn >= 1 / opponent holds 2 / we hold 2)
//   egk (0) / egk_s (2) / egk_r (3)   endgame guard: when rem <= egk, owned buildings with est >= egk_s that an enemy
//       flag can reach within rem get warriors (take_near), after the keyguard block
//   c5_ops (0)   search: op_mode=0 with op_partial != 0 on an opening-search timeout picks among the fully evaluated rows
//       (claude5's op_search change; a7 returns 0 there)
#pragma once
#include <algorithm>
#include <utility>
#include <vector>

#if defined(__clang__)
#pragma clang fp contract(off)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__)
#pragma GCC optimize("fp-contract=off")
#endif

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_C5_PARAMS(X) \
    X(st_gain, 0, 0) \
    X(st_deny, 0, 0) \
    X(st_keep, 0, 0) \
    X(pl_T, 30, 30) \
    X(pl_slack, 0, 0) \
    X(pl_t1, 0, 0) \
    X(pl_n1, 1, 1) \
    X(pl_g1, 0, 0) \
    X(pl_t2, 0, 0) \
    X(pl_n2, 1, 1) \
    X(pl_g2, 0, 0) \
    X(egk, 0, 0) \
    X(egk_s, 2, 2) \
    X(egk_r, 3, 3) \
    X(c5_ops, 0, 0)

namespace a4 {
namespace c5 {

// true when any building-value switch (plan / station) is on; then fills plan_b[0..nn) and st = {my_stn, op_stn}
template <class PP, class BL, class DF>
inline bool prep(const PP& P, int turn, const BL& blist, char me, char opc, int t_station, int base, int obase, DF&& D,
                 int inf, int nn, double* plan_b, int* st) {
    const bool pl = (P.pl_t1 > 0 && P.pl_g1 != 0) || (P.pl_t2 > 0 && P.pl_g2 != 0) || P.pl_rg != 0;   // pl_rg: claude6 route opening port (default off = a9)
    if (!pl && P.st_gain == 0 && P.st_deny == 0 && P.st_keep == 0) return false;
    for (int i = 0; i < nn; i++) plan_b[i] = 0.0;
    st[0] = st[1] = 0;
    for (const auto& b : blist) {
        if (b.type == t_station && b.owner == me) st[0]++;
        if (b.type == t_station && b.owner == opc) st[1]++;
    }
    if (turn <= P.pl_T) {
        const double pt[2] = {P.pl_t1, P.pl_t2}, pn[2] = {P.pl_n1, P.pl_n2}, pg[2] = {P.pl_g1, P.pl_g2};
        for (int q = 0; q < 2; q++) {
            if (pt[q] <= 0 || pg[q] == 0) continue;
            int ty = int(pt[q]) - 1;
            std::vector<std::pair<int, int>> cand;
            for (const auto& b : blist) {
                if (b.type != ty) continue;
                int dm = D(base, b.cell), dop = D(obase, b.cell);
                if (dm >= inf || double(dm) > double(dop) + P.pl_slack) continue;
                cand.push_back({dm * nn + b.cell, b.cell});
            }
            std::sort(cand.begin(), cand.end());
            for (int k = 0; k < int(cand.size()) && k < int(pn[q]); k++) plan_b[cand[k].second] += pg[q];
        }
        if (P.pl_rg != 0) {   // claude6 route opening port (default off = a9): route pl_r1..4 (= cell + 1), earlier = larger bonus
            const double rr[4] = {P.pl_r1, P.pl_r2, P.pl_r3, P.pl_r4};
            for (int k = 0; k < 4; k++) {
                int c = int(rr[k]) - 1;
                if (c < 0 || c >= nn) continue;
                for (const auto& b : blist) {
                    if (b.cell != c) continue;
                    if (b.owner != me) plan_b[c] += P.pl_rg * (1.0 - 0.15 * k);
                    break;
                }
            }
        }
    }
    return true;
}

// bval STATION bonuses (claude5 order: after the +0.3, before econ_scale)
template <class PP>
inline void st_bval(const PP& P, double& bonus, int t, char o, char opc, const int* st, int t_station) {
    if (t != t_station) return;
    if (st[0] >= 1) bonus += P.st_gain;
    if (o == opc && st[1] == 2) bonus += P.st_deny;
}

// endgame guard (claude5 egk block; policy calls it right after the keyguard block when P.egk != 0)
template <class PP, class EST, class DF, class NK, class TN, class EWW>
inline void egk(const PP& P, int rem, const std::vector<int>& owned, const std::vector<int>& ef_cells, EST&& est, DF&& D,
                const NK& nk, const int* eW1, const int* committed, TN&& take_near, EWW&& eW_within, int inf) {
    if (!(P.egk != 0 && rem <= P.egk && !ef_cells.empty())) return;
    struct EK { double nv; int tF, nkv, i; };
    std::vector<EK> ek;
    for (int i : owned) {
        if (est(i) < P.egk_s) continue;
        int tF = inf;
        for (int p : ef_cells) tF = std::min(tF, int(D(p, i)));
        if (tF <= rem) ek.push_back(EK{-est(i), tF, nk[i], i});
    }
    std::sort(ek.begin(), ek.end(), [](const EK& a, const EK& b) {
        if (a.nv != b.nv) return a.nv < b.nv;
        if (a.tF != b.tF) return a.tF < b.tF;
        return a.nkv < b.nkv;
    });
    for (const auto& e : ek) {
        int i = e.i;
        if (e.tF <= 1) take_near(i, eW1[i] + 1, 1, true);
        int need1 = eW_within(i, 2) + 1 - committed[i];
        if (need1 > 0) take_near(i, need1, P.egk_r, true);
    }
}

// op_search timeout with op_mode=0 (c5_ops=1): best (1-rho)*mean + rho*min among the fully evaluated rows, kept only
// when it beats the base row by more than op_margin.  Sum = the caller's PySum (Neumaier, as in search.hpp).
template <class Sum, class Tab>
inline int op_pick(const Tab& os_table, double rho, double margin) {
    int nmod = int(os_table[0].size());
    double b0 = 0, bb = 0;
    int best = 0;
    for (int i = 0; i < int(os_table.size()); i++) {
        const auto& r = os_table[i];
        if (int(r.size()) != nmod) continue;
        Sum sm;
        double mn = r[0];
        for (double a : r) { sm.add(a); if (a < mn) mn = a; }
        double v = (1.0 - rho) * (sm.result() / double(r.size())) + rho * mn;
        if (i == 0) { b0 = v; bb = v; }
        else if (v > bb) { bb = v; best = i; }
    }
    if (best && bb <= b0 + margin) best = 0;
    return best;
}

}  // namespace c5
}  // namespace a4
