// cpp/bots/a4/csp_end.hpp — CSP program track csp-end (C2, 9/30 18:4x): endgame score maximisation as a small
// constraint optimisation problem (strategies/23-csp-program.md).  All switches default OFF: the bot is then exactly a8.
// Included by params_list.hpp (parameter list, so also by policy.hpp).  The root solver (template on the Bot) runs once
// per turn from Bot::decide (search.hpp); base_decide (policy.hpp) applies this turn's plan only for OUR root calls
// (same team, same turn, same game memory) when ce_use != 0 — rollout steps and opponent models never see it.
//
// Model (turn t, rem = 160 - t, M = rem + 1 moves left, lookahead Lh = min(M, ce_L)); tau = number of moves from now:
//   E_b(tau)  enemy W within distance tau of b, plus the W the enemy can spawn now (opp_resource / its W cost) when its
//             nearest spawn cell is within tau
//   tF_b      earliest enemy flag arrival: min distance of an enemy flag (or of an enemy spawn cell when it can pay 5)
//   HOLD b    (ours, tF_b <= Lh)  for every tau in [max(1, tF_b), Lh]:   our W at b by tau >= E_b(tau) + ce_m
//   TAKE b    (not ours; our nearest flag at d, t1 = max(1, d) <= min(Lh, M); 2 stages if enemy-owned and t1 + 1 <= M,
//             else 1 = neutralise only)  for tau in [t1, min(Lh, t1 + stages - 1)]:   our W at b by tau >= E_b(tau) + ce_m  (when E_b > 0);
//             one flag per take
//   our W at b by tau = W assigned to b from groups (cells, incl. this turn's affordable spawn at the base) at distance
//             <= tau; a group can be split, its total assignment <= its size
//   value     HOLD = s_b * (2 if an enemy flag could also finish a capture by 160, else 1);
//             TAKE = ce_tv * s_b * (2 if enemy-owned and captured by 160, else 1)
// Solve: branch and bound over the decision buildings (the ce_k most valuable), include-first; each inclusion is
// checked by an incremental bipartite max-flow (W groups -> (building, tau) demand increments, nearest groups first);
// at most ce_nodes checks.  The best feasible set gives the plan: W commits (group cell -> building, n) and flag
// retargets (flag cell -> take building).
// Apply (policy.hpp, ce_use): flag retargets right after f_target; W commits (Move3, before keyguard / gd / mf /
// urgent tasks, so they take precedence and stay committed).
//
// Switches (a4::Params "k=v"; they reach rollout candidates / P-based models, but only root calls apply the plan):
//   ce=1        root solver on (Bot::decide) when rem <= ce_n
//   ce_use=1    base_decide applies this turn's plan.  Mode (ii) = ce=1&ce_use=1 (base AND every root candidate)
//   ce_cand=1   mode (i): one extra rollout candidate {ce_use=1} (scale.hpp; raise roll_ncand by 1, a8: 43)
//   ce_n (15) window · ce_m (1) margin · ce_L (4) lookahead · ce_take (1) take decisions · ce_tv (0.8) take weight
//   ce_k (10) decision buildings · ce_nodes (600) feasibility checks
//   ce_th (0)   threat model: 0 = every enemy stack within tau counts at every building (worst case per building);
//               1 = each enemy stack (and its spawn) counts only at its nearest decision building (no double counting)
#pragma once
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include <cstdio>

#include "cpp/core/protocol.hpp"

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_CE_PARAMS(X) \
    X(ce, 0, 0) \
    X(ce_use, 0, 0) \
    X(ce_cand, 0, 0) \
    X(ce_n, 15, 15) \
    X(ce_m, 1, 1) \
    X(ce_L, 4, 4) \
    X(ce_take, 1, 1) \
    X(ce_tv, 0.8, 0.8) \
    X(ce_k, 10, 10) \
    X(ce_nodes, 600, 600) \
    X(ce_th, 0, 0)

namespace a4 {
namespace cspe {

constexpr int CN = 225, CWD = 15, CINF = 999;
constexpr int MAXG = 48, MAXND = 96, MAXIT = 16;

struct Plan {
    int turn = -1;
    char me = 0;
    const void* sid = nullptr;                // the game's Static (Memory::st) — identifies the game
    std::vector<std::array<int, 3>> wm;       // (group cell, building cell, n)
    std::vector<std::array<int, 2>> ft;       // (flag cell, take building cell)
    double val = 0;
};
inline thread_local Plan cur;
struct Stats {
    long long solves = 0, nonempty = 0, holds = 0, takes = 0, nodes = 0, wplan = 0, wapplied = 0, fapplied = 0, trunc = 0;
};
inline thread_local Stats st;

struct Item {
    int cell = 0, kind = 0;   // 0 hold, 1 take
    double v = 0;
    int fcell = -1;           // take: flag cell
    int nd = 0;
    int tau[8] = {0}, inc[8] = {0};
};

// incremental bipartite flow (fixed-size, copyable for backtracking)
struct Flow {
    int ng = 0, nn = 0;
    int cap[MAXG], used[MAXG];
    int dgi[MAXG][MAXIT];          // group -> item distance
    int nitem[MAXND], ntau[MAXND], nneed[MAXND], nfill[MAXND];
    int16_t x[MAXND][MAXG];
    int gord[MAXIT][MAXG];         // groups by distance to item (nearest first)
    int gn[MAXIT];

    bool edge(int g, int v) const { return dgi[g][nitem[v]] <= ntau[v]; }

    // add a demand node and saturate it; false = infeasible (caller restores)
    bool add(int item, int tau, int need) {
        if (nn >= MAXND) return false;
        const int v = nn++;
        nitem[v] = item;
        ntau[v] = tau;
        nneed[v] = need;
        nfill[v] = 0;
        for (int g = 0; g < ng; g++) x[v][g] = 0;
        int pg[MAXG], pu[MAXG], q[MAXG];
        bool vis[MAXG];
        while (nfill[v] < nneed[v]) {
            for (int g = 0; g < ng; g++) vis[g] = false;
            int qh = 0, qt = 0;
            for (int k = 0; k < gn[item]; k++) {
                const int g = gord[item][k];
                if (!edge(g, v)) continue;
                vis[g] = true;
                pg[g] = -1;
                pu[g] = v;
                q[qt++] = g;
            }
            int found = -1;
            while (qh < qt) {
                const int g = q[qh++];
                if (used[g] < cap[g]) { found = g; break; }
                for (int u = 0; u < nn; u++) {
                    if (u == v || x[u][g] <= 0) continue;
                    const int it = nitem[u];
                    for (int k = 0; k < gn[it]; k++) {
                        const int g2 = gord[it][k];
                        if (vis[g2] || !edge(g2, u)) continue;
                        vis[g2] = true;
                        pg[g2] = g;
                        pu[g2] = u;
                        q[qt++] = g2;
                    }
                }
            }
            if (found < 0) return false;
            int d = std::min(nneed[v] - nfill[v], cap[found] - used[found]);
            for (int g = found; pg[g] >= 0; g = pg[g]) d = std::min(d, int(x[pu[g]][pg[g]]));
            if (d <= 0) return false;
            used[found] += d;
            for (int g = found;;) {
                x[pu[g]][g] = int16_t(x[pu[g]][g] + d);
                if (pg[g] < 0) { nfill[v] += d; break; }
                x[pu[g]][pg[g]] = int16_t(x[pu[g]][pg[g]] - d);
                g = pg[g];
            }
        }
        return true;
    }
};

inline double prior_type(const std::string& t) {
    if (t == "PLAZA") return 3.0;
    if (t == "WATCH" || t == "DEPOT") return 3.0;
    if (t == "STATION") return 2.0;
    return 1.5;
}

// the root solver: this turn's plan into cur (cur.turn = -1 when outside the window / nothing to do)
template <class B>
inline void root(B& bot, const p::View& view, const p::Init& init) {
    cur.turn = -1;
    cur.wm.clear();
    cur.ft.clear();
    const auto& P = bot.P;
    const int rem = 160 - view.turn;
    if (!(double(rem) <= P.ce_n) || !bot.G.st || init.team.empty() || init.opp.empty()) return;
    const auto& S = *bot.G.st;
    auto D = [&](int a, int b) -> int { return (a < 0 || b < 0) ? CINF : int(S.D[a][b]); };
    const char me = init.team[0], opc = init.opp[0];
    st.solves++;
    const int M = rem + 1;
    const int Lh = std::max(1, std::min(M, std::min(7, int(P.ce_L))));
    const int m = std::max(0, int(P.ce_m));

    int myW[CN] = {}, myF[CN] = {}, eW[CN] = {}, eF[CN] = {};
    std::vector<int> ewc, efc;
    for (const auto& u : view.units) {
        const int c = u.y * CWD + u.x;
        if (c < 0 || c >= CN || u.team.empty() || u.kind.empty()) continue;
        if (u.team[0] == me) {
            if (u.kind[0] == 'W') myW[c] += u.count;
            else if (u.kind[0] == 'F') myF[c] += u.count;
        } else {
            if (u.kind[0] == 'W') { if (!eW[c]) ewc.push_back(c); eW[c] += u.count; }
            else if (u.kind[0] == 'F') { if (!eF[c]) efc.push_back(c); eF[c] += u.count; }
        }
    }
    int my_eng = 0, op_eng = 0;
    std::vector<int> ospw;
    {
        auto ob = init.opp_base();
        ospw.push_back(ob.second * CWD + ob.first);
    }
    for (const auto& b : view.buildings) {
        const char o = b.owner.empty() ? 'N' : b.owner[0];
        if (b.type == "ENG" && o == me) my_eng++;
        if (b.type == "ENG" && o == opc) op_eng++;
        if (b.type == "HOSPITAL" && o == opc) ospw.push_back(b.y * CWD + b.x);
    }
    const int wc_me = std::max(2, 3 - my_eng), wc_op = std::max(2, 3 - op_eng);
    const int espawn = view.opp_resource / wc_op;
    const bool ef_spawn = view.opp_resource >= 5;
    const int mybase = init.base().second * CWD + init.base().first;
    // our W groups (+ this turn's affordable spawn at the base)
    std::vector<int> gcell;
    std::vector<int> gcap;
    {
        int add_base = view.my_resource / wc_me;
        int tmp[CN];
        std::memcpy(tmp, myW, sizeof(tmp));
        if (add_base > 0 && mybase >= 0 && mybase < CN) tmp[mybase] += add_base;
        for (int c = 0; c < CN; c++)
            if (tmp[c] > 0) { gcell.push_back(c); gcap.push_back(tmp[c]); }
    }
    // decision items: pass 1 = candidates with their tau windows, pass 2 = demands
    std::vector<Item> items;
    std::vector<std::array<int, 2>> win;   // per item: tau range [lo, hi]
    std::vector<int> fcells;
    for (int c = 0; c < CN; c++) if (myF[c] > 0) fcells.push_back(c);
    for (const auto& b : view.buildings) {
        const int c = b.y * CWD + b.x;
        if (c < 0 || c >= CN) continue;
        const char o = b.owner.empty() ? 'N' : b.owner[0];
        double s = b.score >= 0 ? double(b.score) : (bot.G.known[c] >= 0 ? double(bot.G.known[c]) : prior_type(b.type));
        if (s <= 0) continue;
        Item it;
        it.cell = c;
        if (o == me) {
            int tF = CINF;
            for (int f : efc) tF = std::min(tF, D(f, c));
            if (ef_spawn) for (int sp : ospw) tF = std::min(tF, D(sp, c));
            if (tF > Lh) continue;
            it.kind = 0;
            it.v = s * (std::max(1, tF) + 1 <= M ? 2.0 : 1.0);
            items.push_back(it);
            win.push_back({std::max(1, tF), Lh});
        } else if (P.ce_take != 0 && !fcells.empty()) {
            if (eF[c] > 0) continue;   // contested by an enemy flag
            int stg = o == opc ? 2 : 1;
            int bd = CINF, bf = -1;
            for (int f : fcells) { const int d = D(f, c); if (d < bd) { bd = d; bf = f; } }
            const int t1 = std::max(1, bd);   // capture phase of the first stage (a flag already on b: this turn)
            if (bf < 0 || t1 > Lh || t1 > M) continue;
            if (t1 + stg - 1 > M) stg = 1;    // enemy-owned, no time to capture: neutralising still costs them s_b
            it.kind = 1;
            it.fcell = bf;
            it.v = P.ce_tv * s * ((o == opc && stg == 2) ? 2.0 : 1.0);
            items.push_back(it);
            win.push_back({t1, std::min(Lh, t1 + stg - 1)});
        }
    }
    // enemy warriors per item: ce_th=0 every stack within tau counts at every item (worst case per building);
    // ce_th=1 each enemy stack (and the enemy's spawn) is attributed to its nearest decision building only
    // (ties: all nearest), so the enemy army is not counted twice across fronts
    const int nit = int(items.size());
    std::vector<std::vector<char>> att(nit);
    const bool part = P.ce_th != 0;
    if (part) {
        for (int i = 0; i < nit; i++) att[i].assign(ewc.size() + 1, 0);
        for (size_t k = 0; k <= ewc.size(); k++) {
            int bd = CINF;
            for (int i = 0; i < nit; i++) {
                int d = CINF;
                if (k < ewc.size()) d = D(ewc[k], items[i].cell);
                else for (int sp : ospw) d = std::min(d, D(sp, items[i].cell));
                bd = std::min(bd, d);
            }
            for (int i = 0; i < nit; i++) {
                int d = CINF;
                if (k < ewc.size()) d = D(ewc[k], items[i].cell);
                else for (int sp : ospw) d = std::min(d, D(sp, items[i].cell));
                if (d == bd && bd < CINF) att[i][k] = 1;
            }
        }
    }
    auto E = [&](int i, int tau) {
        const int b = items[i].cell;
        int t = 0;
        for (size_t k = 0; k < ewc.size(); k++)
            if ((!part || att[i][k]) && D(ewc[k], b) <= tau) t += eW[ewc[k]];
        if (espawn > 0 && (!part || att[i][ewc.size()])) {
            int ds = CINF;
            for (int sp : ospw) ds = std::min(ds, D(sp, b));
            if (ds <= tau) t += espawn;
        }
        return t;
    };
    {
        std::vector<Item> keep;
        for (int i = 0; i < nit; i++) {
            Item it = items[i];
            int prev = 0;
            for (int tau = win[i][0]; tau <= win[i][1] && it.nd < 8; tau++) {
                const int e = E(i, tau);
                const int need = it.kind == 0 ? e + m : (e > 0 ? e + m : 0);
                if (need > prev) { it.tau[it.nd] = tau; it.inc[it.nd] = need - prev; it.nd++; prev = need; }
            }
            if (it.kind == 0 && it.nd == 0) continue;
            keep.push_back(it);
        }
        items.swap(keep);
    }
    if (items.empty()) return;
    std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.v > b.v; });
    const int ni = std::min<int>(int(items.size()), std::min(MAXIT, std::max(1, int(P.ce_k))));
    items.resize(ni);
    // groups: only those that can reach some item within Lh
    static thread_local Flow f0;
    Flow& F0 = f0;
    F0.ng = 0;
    F0.nn = 0;
    for (size_t g = 0; g < gcell.size() && F0.ng < MAXG; g++) {
        bool rel = false;
        for (int i = 0; i < ni && !rel; i++) rel = D(gcell[g], items[i].cell) <= Lh;
        if (!rel) continue;
        const int k = F0.ng++;
        F0.cap[k] = gcap[g];
        F0.used[k] = 0;
        for (int i = 0; i < ni; i++) F0.dgi[k][i] = D(gcell[g], items[i].cell);
        gcell[k] = gcell[g];   // compact (k <= g)
    }
    for (int i = 0; i < ni; i++) {
        F0.gn[i] = 0;
        for (int g = 0; g < F0.ng; g++) if (F0.dgi[g][i] <= Lh) F0.gord[i][F0.gn[i]++] = g;
        std::stable_sort(F0.gord[i], F0.gord[i] + F0.gn[i], [&](int a, int b) { return F0.dgi[a][i] < F0.dgi[b][i]; });
    }
    // branch and bound (include first), flow state copies per depth
    std::vector<double> suf(ni + 1, 0.0);
    for (int i = ni - 1; i >= 0; i--) suf[i] = suf[i + 1] + items[i].v;
    static thread_local std::vector<Flow> stack;
    if (int(stack.size()) < ni + 1) stack.resize(ni + 1);
    static thread_local Flow best_f;
    double best = 0;
    bool has_best = false;
    std::vector<char> inset(ni, 0), best_set(ni, 0);
    int fused[CN] = {};
    int nodes = 0;
    const int nmax = std::max(1, int(P.ce_nodes));
    bool trunc = false;
    // recursive lambda via explicit function object
    struct Rec {
        static void go(int i, double val, Flow& fl, int& nodes, int nmax, bool& trunc, int ni, const std::vector<Item>& items,
                       const std::vector<double>& suf, std::vector<Flow>& stack, double& best, bool& has_best, Flow& best_f,
                       std::vector<char>& inset, std::vector<char>& best_set, int* fused, const int* myF) {
            if (val + suf[i] <= best + 1e-9 && has_best) return;
            if (i == ni) {
                if (!has_best || val > best + 1e-9) {
                    best = val;
                    has_best = true;
                    best_f = fl;
                    best_set = inset;
                }
                return;
            }
            const Item& it = items[i];
            bool can = true;
            if (it.kind == 1 && fused[it.fcell] >= myF[it.fcell]) can = false;
            if (can && nodes < nmax) {
                nodes++;
                Flow& nf = stack[i];
                nf = fl;
                bool ok = true;
                for (int k = 0; k < it.nd && ok; k++) ok = nf.add(i, it.tau[k], it.inc[k]);
                if (ok) {
                    inset[i] = 1;
                    if (it.kind == 1) fused[it.fcell]++;
                    go(i + 1, val + it.v, nf, nodes, nmax, trunc, ni, items, suf, stack, best, has_best, best_f, inset, best_set,
                       fused, myF);
                    if (it.kind == 1) fused[it.fcell]--;
                    inset[i] = 0;
                }
            } else if (can) {
                trunc = true;
            }
            go(i + 1, val, fl, nodes, nmax, trunc, ni, items, suf, stack, best, has_best, best_f, inset, best_set, fused, myF);
        }
    };
    Rec::go(0, 0.0, F0, nodes, nmax, trunc, ni, items, suf, stack, best, has_best, best_f, inset, best_set, fused, myF);
    st.nodes += nodes;
    if (trunc) st.trunc++;
    if (!has_best || best <= 0) return;
    // the plan
    cur.turn = view.turn;
    cur.me = me;
    cur.sid = bot.G.st.get();
    cur.val = best;
    int agg[MAXG][MAXIT];
    for (int g = 0; g < best_f.ng; g++) for (int i = 0; i < ni; i++) agg[g][i] = 0;
    for (int v = 0; v < best_f.nn; v++)
        for (int g = 0; g < best_f.ng; g++) agg[g][best_f.nitem[v]] += best_f.x[v][g];
    for (int i = 0; i < ni; i++) {
        if (!best_set[i]) continue;
        if (items[i].kind == 0) st.holds++;
        else {
            st.takes++;
            cur.ft.push_back({items[i].fcell, items[i].cell});
        }
        for (int g = 0; g < best_f.ng; g++)
            if (agg[g][i] > 0) {
                cur.wm.push_back({gcell[g], items[i].cell, agg[g][i]});
                st.wplan += agg[g][i];
            }
    }
    if (!cur.wm.empty() || !cur.ft.empty()) st.nonempty++;
#ifdef CSPE_DEBUG
    std::fprintf(stderr, "[cspe] t=%d me=%c R=%d oR=%d items=%d nodes=%d best=%.2f\n", view.turn, me, view.my_resource, view.opp_resource, ni, nodes, best);
    for (int i = 0; i < ni; i++) {
        std::fprintf(stderr, "   %s %s (%d,%d) v=%.2f dem:", best_set[i] ? "IN " : "out", items[i].kind ? "TAKE" : "HOLD", items[i].cell % CWD,
                     items[i].cell / CWD, items[i].v);
        for (int k = 0; k < items[i].nd; k++) std::fprintf(stderr, " t%d+%d", items[i].tau[k], items[i].inc[k]);
        std::fprintf(stderr, "\n");
    }
    for (const auto& e : cur.wm) std::fprintf(stderr, "   W (%d,%d)->(%d,%d) x%d\n", e[0] % CWD, e[0] / CWD, e[1] % CWD, e[1] / CWD, e[2]);
    for (const auto& e : cur.ft) std::fprintf(stderr, "   F (%d,%d)->(%d,%d)\n", e[0] % CWD, e[0] / CWD, e[1] % CWD, e[1] / CWD);
#endif
}

// policy.hpp hooks (ce_use): flags right after f_target, warriors before the keyguard block
inline bool mine(int turn, char me, const void* sid) { return cur.turn == turn && cur.me == me && cur.sid == sid; }

inline void apply_f(int turn, char me, const void* sid, const std::vector<int>& fa, std::vector<int>& ft) {
    if (!mine(turn, me, sid) || cur.ft.empty()) return;
    std::vector<char> done(fa.size(), 0);
    for (const auto& e : cur.ft) {
        int fi = -1;
        for (size_t i = 0; i < fa.size(); i++)
            if (!done[i] && fa[i] == e[0]) { fi = int(i); break; }
        if (fi < 0) continue;
        done[fi] = 1;
        const int old = ft[fi];
        if (old == e[1]) continue;
        for (size_t i = 0; i < ft.size(); i++)
            if (int(i) != fi && ft[i] == e[1]) ft[i] = old;
        ft[fi] = e[1];
        st.fapplied++;
    }
}

template <class PushF>
inline void apply_w(int turn, char me, const void* sid, int* avail, int* committed, PushF&& push) {
    if (!mine(turn, me, sid)) return;
    for (const auto& e : cur.wm) {
        const int k = std::min(e[2], avail[e[0]]);
        if (k <= 0) continue;
        avail[e[0]] -= k;
        committed[e[1]] += k;
        push(e[0], e[1], k);
        st.wapplied += k;
    }
}

}  // namespace cspe
}  // namespace a4
