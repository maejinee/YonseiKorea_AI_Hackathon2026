// cpp/bots/a4/csp_def.hpp — CSP track `csp-def` (strategies/23 C1, 9/30 evening): multi-front triage of our buildings
// as a small constraint optimisation.  Included by params_list.hpp (A4_CSD_PARAMS + csd::Mem, which Memory holds);
// policy.hpp calls csd::stage next to the converge stage (one guarded line); scale.hpp adds the rollout candidate
// {csd=2} when csd_cand=1 (one guarded line).  All switches default OFF (= a8).
//
// csd=1: memory only (enemy warrior maps of the last two decisions; no behaviour change) -- the base for mode (i)
// csd=2: the stage acts in the base policy (mode ii; with csd_cand=1 the search also gets {csd=2} as a candidate)
// csd_root=1 (default): the stage acts only in the real decision (root candidates), not inside rollouts / opponent
// models (their memory is still updated); csd_root=0: everywhere the policy runs with csd=2.
// Do not combine with cv != 0 (both would own the enemy-map history semantics; csd keeps its own copy anyway).
//
// Threat model (per owned ENG / HALL, csd_bld=1: + any owned building with keep_val >= csd_kv), horizon T = csd_T:
//   t_f      earliest enemy FLAG arrival: enemy flags on the board (walk), or a flag spawned at an enemy spawn (base /
//            hospitals: D, +1 if it cannot afford a flag now).  t_f > T -> not threatened.
//   w_c      intent weight of an enemy W stack at c (D(c,b) <= T): 1 if within 1 of b or MOVED IN (no enemy warriors on c at
//            the last decision: the stack walked or was spawned there), csd_ws otherwise (static).
//   E(tau)   = sum_{D(c,b) <= tau} w_c eW(c) + csd_sp * (opp money + (tau - d_spawn) * income) / W cost (d_spawn <= tau)
//   tau*     = max(t_f, first tau with E(tau) >= 0.75 E(T))            (when the bulk + a flag can be there)
//   need     = ceil(csd_r * E(tau*)) + csd_m
//   gates    G1 board mass (without spawns) by T >= csd_emin; G2 (csd_gate=1) E(tau*) >= our W within csd_lr of b + 1;
//            G3 Phi_b rose (by > csd_dphi per decision) over the last csd_rise decisions (1 if t_f <= 2), or b is held
//            over (in the plan within
//            csd_hold turns); Phi_b = sum eW(c) max(0, T + 1 - D(c,b)).
//   p_b      = 0.3 + 0.2 [Phi rose] + 0.15 [rose twice] + 0.15 [t_f <= 3] + 0.15 [moved-in mass >= csd_emin], <= 0.95;
//              held-over buildings keep p >= csd_pmin.
//   threatened: t_f <= T, G1-G3, p_b >= csd_pmin, and need > our W already on b (else nothing to do).
// Solver: the csd_k threatened buildings with the largest p_b v_b (v_b = the policy's keep_val) are enumerated as
//   subsets D (2^k <= 256, node limit csd_nodes).  D is feasible iff a flow from our free warrior stacks j
//   (capacity avail[j]) to b in D over edges D(j, b) <= tau*_b saturates every need_b (lower bounds = demands),
//   checked exactly by Hall's condition over the subsets of D, and sum need <= csd_cap * our warriors.
//   Objective: sum_{b in D} (p_b v_b - csd_lam * c_b), c_b = W x steps of the nearest need_b free warriors.  The chosen D becomes urgent tasks (val csd_v + v_b, need_b, max distance tau*_b) that the policy's
//   existing all-or-nothing mf / mf_mcf assignment solves first (same constraints -> the same feasibility).
//   Recomputed every turn; no reservations.
// Diagnostics (real decisions only: Mem is copied into rollouts): last_turn / last_nd (|D|) / last_extra (W the plan
//   pulls from >= 1 step away) / last_inf (threatened buildings infeasible even alone).
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_CSD_PARAMS(X) \
    X(csd, 0, 0) \
    X(csd_T, 6, 6) \
    X(csd_k, 6, 6) \
    X(csd_m, 1, 1) \
    X(csd_r, 1.0, 1.0) \
    X(csd_ws, 0.5, 0.5) \
    X(csd_sp, 0.5, 0.5) \
    X(csd_pmin, 0.4, 0.4) \
    X(csd_emin, 4, 4) \
    X(csd_v, 1000, 1000) \
    X(csd_lam, 0.05, 0.05) \
    X(csd_hold, 3, 3) \
    X(csd_bld, 0, 0) \
    X(csd_kv, 10, 10) \
    X(csd_cap, 0.6, 0.6) \
    X(csd_nodes, 256, 256) \
    X(csd_cand, 0, 0) \
    X(csd_root, 1, 1) \
    X(csd_gate, 1, 1) \
    X(csd_rise, 2, 2) \
    X(csd_fb, 0, 0) \
    X(csd_lr, 1, 1) \
    X(csd_dphi, 0, 0)

namespace a4 {
namespace csd {

constexpr int CN = 225;
constexpr int CL = 64;
// the real decision (set by Bot::decide when csd != 0; thread_local like econ::vf_eng_k): with csd_root=1 the stage
// acts only there (our team, the current turn), not in rollout turns nor in opponent-model predictions
inline thread_local int root_turn = -1;
inline thread_local char root_me = 0;
struct Mem {
    uint8_t wc[2][CL];
    uint8_t wn[2][CL];
    uint8_t nw[2] = {0, 0};
    uint8_t fire[CN];
    int16_t last = -9;
    int16_t n = 0;
    // diagnostics of the last decision that ran the stage
    int16_t last_turn = -1, last_nd = 0, last_extra = 0, last_inf = 0, last_thr = 0;
    Mem() { for (int i = 0; i < CN; i++) fire[i] = 0; }
};

template <class PP, class BL, class DF, class KeepF, class PushF>
inline void stage(const PP& P, Mem& M, int turn, char me, int t_eng, int t_hall, const BL& blist, const int* eW,
                  const std::vector<int>& eW_cells, const std::vector<int>& ef_cells, const int* myW,
                  const std::vector<int>& myW_cells, const int* avail, const std::vector<int>& op_spawns, int opp_res,
                  int wc_op, char opc, int total_myW, DF D, KeepF keep_val, PushF push) {
    if (M.last != turn - 1) M.n = 0;
    if (P.csd >= 2 && (P.csd_root == 0 || (turn == root_turn && me == root_me))) {
        const int T = std::max(1, std::min(15, int(P.csd_T)));
        int op_income = 10;
        for (const auto& bb : blist) if (bb.owner == opc && bb.type == t_hall) op_income += 2;
        // last decision's enemy warrior presence
        uint8_t prev[CN];
        for (int i = 0; i < CN; i++) prev[i] = 0;
        if (M.n >= 1) for (int x = 0; x < M.nw[0]; x++) prev[M.wc[0][x]] = 1;
        auto phi_now = [&](int b) { double s = 0; for (int c : eW_cells) { int w = T + 1 - D(c, b); if (w > 0) s += double(eW[c]) * w; } return s; };
        auto phi_old = [&](int b, int which) {
            double s = 0;
            for (int x = 0; x < M.nw[which]; x++) { int w = T + 1 - D(M.wc[which][x], b); if (w > 0) s += double(M.wn[which][x]) * w; }
            return s;
        };
        struct Th { int b, tau, need; double p, v; };
        std::vector<Th> th;
        for (const auto& bb : blist) {
            if (bb.owner != me) continue;
            const int b = bb.cell;
            const bool econ = bb.type == t_eng || bb.type == t_hall;
            const double v = keep_val(b);
            if (!econ && !(P.csd_bld != 0 && v >= P.csd_kv)) continue;
            int tf = 9999, ds = 9999;
            for (int q : ef_cells) tf = std::min(tf, D(q, b));
            for (int s : op_spawns) ds = std::min(ds, D(s, b));
            if (P.csd_fb == 0) tf = std::min(tf, ds + (opp_res >= 5 ? 0 : 1));   // csd_fb=1: flags on the board only
            if (tf > T) continue;
            // intent-weighted enemy mass by horizon (board stacks; spawn potential separately)
            double Eb[16] = {0}, Et[16] = {0};
            double appr = 0;
            for (int c : eW_cells) {
                const int d = D(c, b);
                if (d > T) continue;
                const bool ap = d <= 1 || (M.n >= 1 && prev[c] == 0);   // on / next to b, or moved in since last turn
                if (ap) appr += eW[c];
                Eb[d] += (ap ? 1.0 : P.csd_ws) * eW[c];
            }
            for (int tau = 1; tau <= T; tau++) Eb[tau] += Eb[tau - 1];
            for (int tau = 0; tau <= T; tau++) Et[tau] = Eb[tau];
            if (ds <= T)
                for (int tau = ds; tau <= T; tau++) Et[tau] += P.csd_sp * double(opp_res + (tau - ds) * op_income) / double(std::max(1, wc_op));
            if (Eb[T] < P.csd_emin) continue;                       // G1: real enemy mass on the board
            const double ET = Et[T];
            int tau_m = T;
            for (int tau = 0; tau <= T; tau++) if (Et[tau] >= 0.75 * ET) { tau_m = tau; break; }
            const int tau = std::max(1, std::max(tf, tau_m));
            const int need = int(std::ceil(P.csd_r * Et[tau] - 1e-9)) + int(P.csd_m);
            int loc1 = 0;
            for (int j : myW_cells) if (D(j, b) <= int(P.csd_lr)) loc1 += myW[j];
            if (P.csd_gate != 0 && Et[tau] < double(loc1 + 1)) continue;   // G2: we would lose it as things stand
            // intent: Phi rising (G3) + attack likelihood
            const double f0 = phi_now(b);
            const bool r1 = M.n >= 1 && f0 > phi_old(b, 0) + P.csd_dphi;
            const bool r2 = r1 && M.n >= 2 && phi_old(b, 0) > phi_old(b, 1) + P.csd_dphi;
            const bool held = M.fire[b] != 0 && turn - int(M.fire[b]) <= int(P.csd_hold);
            const bool trig = (tf <= 2 ? r1 : (P.csd_rise >= 2 ? r2 : r1));
            if (!trig && !held) continue;
            double p = 0.3;
            if (r1) p += 0.2;
            if (r2) p += 0.15;
            if (tf <= 3) p += 0.15;
            if (appr >= P.csd_emin) p += 0.15;
            p = std::min(0.95, p);
            if (held) p = std::max(p, double(P.csd_pmin));
            if (p < P.csd_pmin) continue;
            if (myW[b] >= need) continue;   // already enough on the cell
            th.push_back(Th{b, tau, need, p, v});
        }
        int nd = 0, extra = 0, inf = 0;
        if (!th.empty()) {
            std::sort(th.begin(), th.end(), [](const Th& a, const Th& b) {
                if (a.p * a.v != b.p * b.v) return a.p * a.v > b.p * b.v;
                return a.b < b.b;
            });
            const int K = std::min<int>(int(th.size()), std::max(1, std::min(8, int(P.csd_k))));
            th.resize(K);
            // Hall's condition (K <= 8 demand nodes): the subset D is feasible iff every A within D has
            // need(A) <= supply(A) = our free W able to reach at least one building of A by its tau*
            const int full = 1 << K;
            int sup[256], nd_[256];
            for (int m = 0; m < full; m++) sup[m] = nd_[m] = 0;
            int cost1[8] = {0};
            for (int i = 0; i < K; i++) {   // move-cost estimate: nearest need_i free W (distance sum)
                int left = th[i].need;
                for (int d = 0; d <= th[i].tau && left > 0; d++)
                    for (int j : myW_cells) if (avail[j] > 0 && D(j, th[i].b) == d) { int n = std::min(left, avail[j]); cost1[i] += n * d; left -= n; if (left <= 0) break; }
            }
            for (int j : myW_cells) {
                if (avail[j] <= 0) continue;
                int r = 0;
                for (int i = 0; i < K; i++) if (D(j, th[i].b) <= th[i].tau) r |= 1 << i;
                if (!r) continue;
                for (int m = 1; m < full; m++) if (m & r) sup[m] += avail[j];
            }
            for (int m = 1; m < full; m++) { const int i = __builtin_ctz(m); nd_[m] = nd_[m & (m - 1)] + th[i].need; }
            const int cap = int(P.csd_cap * double(total_myW));
            uint8_t infs[256];
            infs[0] = 0;
            for (int m = 1; m < full; m++) {
                bool bad = nd_[m] > sup[m] || nd_[m] > cap;
                for (int i = 0; i < K && !bad; i++) if (m >> i & 1) bad = infs[m & ~(1 << i)] != 0;
                infs[m] = bad;
                if (__builtin_popcount(unsigned(m)) == 1 && bad) inf++;
            }
            double best = 0;
            int bmask = 0, nodes = 0;
            for (int m = 1; m < full && nodes < int(P.csd_nodes); m++) {
                nodes++;
                if (infs[m]) continue;
                double val = 0;
                for (int i = 0; i < K; i++) if (m >> i & 1) val += th[i].p * th[i].v - P.csd_lam * double(cost1[i]);
                if (val > best) { best = val; bmask = m; }
            }
            for (int i = 0; i < K; i++) {
                if (!(bmask >> i & 1)) continue;
                nd++;
                extra += std::max(0, th[i].need - myW[th[i].b]);
                M.fire[th[i].b] = uint8_t(std::min(255, turn));
                push(th[i].b, P.csd_v + th[i].v, th[i].need, double(th[i].tau));
            }
        }
        M.last_turn = int16_t(turn);
        M.last_nd = int16_t(nd);
        M.last_extra = int16_t(extra);
        M.last_inf = int16_t(inf);
        M.last_thr = int16_t(th.size());
    }
    // memory: enemy warrior maps
    M.nw[1] = M.nw[0];
    for (int x = 0; x < M.nw[0]; x++) { M.wc[1][x] = M.wc[0][x]; M.wn[1][x] = M.wn[0][x]; }
    M.nw[0] = 0;
    for (int c : eW_cells)
        if (M.nw[0] < CL) { M.wc[0][M.nw[0]] = uint8_t(c); M.wn[0][M.nw[0]] = uint8_t(std::min(255, eW[c])); M.nw[0]++; }
    M.n = int16_t(std::min(2, M.n + 1));
    M.last = int16_t(turn);
}

}  // namespace csd
}  // namespace a4
