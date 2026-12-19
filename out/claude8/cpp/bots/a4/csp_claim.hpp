// cpp/bots/a4/csp_claim.hpp — CSP track `csp-claim` (strategies/23, 9/30 evening): flag (F) -> building assignment as
// constraint problems.  Included by params_list.hpp (A4_CL_PARAMS appended to A4_PARAM_LIST); policy.hpp calls
// cl::assign right after its greedy flag matching and cl::esc after its flag-escort tasks (one guarded line each).
// Search side (rollout candidates, opening-search candidate): csp_claim_s.hpp.  All switches default OFF (= a8).
//
// C3 (cl_c3=1, turns > cl_t5 when C5 is on): joint assignment of every flag to a target or to "none" by a bounded
//   branch-and-bound over the cl_k best targets per flag (base utility v / (turns + t_off)).
//   constraints: no two flags on one target (hard); race: our arrival < enemy flag / spawn arrival, else the value is
//   scaled by race_lose_mult (lost) / cl_ct (tie) unless the escort wins the cell; escort: our W that can be on the
//   target at arrival >= enemy W that can reach it (within min(d, cl_h)) + cl_m; W stacks are shared between flags
//   (greedy allocation in search order, restored on backtrack).
//   objective: sum over flags of [v * race * (1 - p) - cl_lam * F_COST * p] / (turns + t_off), p = 1 - (1 - p_route)
//   (1 - p_tgt); p_route = 1 - (1 - cl_q)^X with X = route steps (first cl_h) where enemy W can be on the path cell at
//   that step and more than ours; p_tgt = cl_qt when the escort is short (half when it only equals the enemy).
// C5 (cl_c5=1, turns <= cl_t5): opening claim schedule.  Jobs = buildings not ours; deadline = enemy claim time
//   (nearest enemy flag, or enemy spawn + 1 if it cannot afford a flag now).  Machines = our flags + virtual flags
//   spawned at base one per turn up to the flag cap.  Chains of <= 3 jobs per machine; a job counts v * cl_g^arrival if
//   we arrive strictly first (cl_ct if tied, 0 if later).  Beam search (width cl_bw); each real flag's first job is its
//   target; flags without a job keep the nearest free target.
// cl_esc=1: escort tasks for the C3 targets whose escort constraint is binding (urgent Urg at the target, need = enemy
//   reach + cl_m, max pull distance = arrival time), value cl_ev * (F_COST + 0.5 v).
// cl_rw=1 (9/30 19:0x, after the stage-0 launch; claimA unchanged): a lost / tied race asks the escort allocation for
//   enemy reach + 1 W (win the cell, kill the enemy flag); the race factor becomes 1 when that is met.
// Results (9/30 evening; paired K vs a8, both arms server-emulated, seeds 841000-841029 x 14 opps; out/csp_claim/ on the Studio):
//   stage 0 claimA = cl_cand=2&roll_ncand=45&cl_op=1: target (10 opps) +0.087 [+0.029, +0.144], controls -0.017 [-0.063, +0.029]
//     -> gate PASS, but work p50 1.62x a7 and 1.159x a8 ms/turn -> excluded by the timing rules.
//   claimR = cl_cand=6&roll_ncand=42&cl_op=1 (slot-neutral, informational): target +0.033 [-0.024, +0.091], controls -0.008.
//   mechanism (fdeath, 5 target opps, 150 games): our F deaths/game claimA -1.25 [-1.88, -0.61], claimR -0.69 [-1.37, -0.01];
//     own captures ~0; enemy captures claimA -1.87 [-3.54, -0.20].
//   always-on (dev 840000-015 vs x7c, n=16): cl_c3=1 F deaths 6.0 -> 4.75 but captures 29.7 -> 24.2 (score 0.44 = base);
//     cl_c3=1&cl_esc=1 0.125 vs 0.44 (escort tasks strip garrisons).  cl_op: C5 plan picked on 4/200 maps.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_CL_PARAMS(X) \
    X(cl_c3, 0, 0) \
    X(cl_c5, 0, 0) \
    X(cl_t5, 30, 30) \
    X(cl_k, 5, 5) \
    X(cl_m, 1, 1) \
    X(cl_h, 3, 3) \
    X(cl_q, 0.3, 0.3) \
    X(cl_qt, 0.5, 0.5) \
    X(cl_lam, 1.0, 1.0) \
    X(cl_ct, 0.5, 0.5) \
    X(cl_nodes, 1500, 1500) \
    X(cl_g, 0.9, 0.9) \
    X(cl_bw, 6, 6) \
    X(cl_esc, 0, 0) \
    X(cl_ev, 1.0, 1.0) \
    X(cl_cand, 0, 0) \
    X(cl_op, 0, 0) \
    X(cl_rw, 0, 0)

namespace a4 {
namespace cl {

constexpr int CN = 225;   // cells (15 x 15)
constexpr int CINF = 999;

// per-decision scratch between assign (flag planning) and esc (warrior planning) of the same base_decide call
struct EscTask { int cell, need, md; double val; };
struct Scratch {
    bool valid = false;
    int n = 0;
    EscTask t[32];
};
inline Scratch& scratch() { static thread_local Scratch s; return s; }

struct Stack { int cell, n; };

// enemy W that can be on cell q within r moves (+ current spawn potential when a spawn point is within r)
inline int e_reach(const int16_t* D, int q, int r, const int* eW, const std::vector<int>& eW_cells,
                   const std::vector<int>& op_spawns, int op_spawn_w) {
    const int16_t* dq = D + q * CN;
    int tot = 0;
    for (int j : eW_cells) if (dq[j] <= r) tot += eW[j];
    if (op_spawn_w > 0)
        for (int s : op_spawns) if (dq[s] <= r) { tot += op_spawn_w; break; }
    return tot;
}
inline int m_reach(const int16_t* D, int q, int r, const std::vector<Stack>& ws) {
    const int16_t* dq = D + q * CN;
    int tot = 0;
    for (const auto& s : ws) if (dq[s.cell] <= r) tot += s.n;
    return tot;
}

// ------------------------------------------------------------------ C5: opening claim schedule
template <class PP, class OwnF, class SS>
inline bool c5_plan(const PP& P, int rem, char me, char opc, const SS& S, const std::vector<int>& flag_agents,
                    std::vector<int>& f_target, const std::vector<int>& targets, const double* tvals,
                    const std::vector<int>& ef_cells, const std::vector<int>& op_spawns, int opp_resource, int want_f,
                    int spawn_f_at, OwnF own) {
    const int16_t* D = &S.D[0][0];
    const int nfa = int(flag_agents.size());
    if (nfa == 0) return false;
    struct Job { int cell; double v; int dl; int extra; };
    std::vector<Job> jobs;
    for (int t : targets) {
        const char o = own(t);
        if (o == me) continue;
        Job j{t, tvals[t], CINF, o == opc ? 1 : 0};
        if (o != opc) {
            int e = CINF;
            for (int p : ef_cells) e = std::min(e, int(D[p * CN + t]));
            const int sp = opp_resource >= 5 ? 0 : 1;
            for (int s : op_spawns) e = std::min(e, int(D[s * CN + t]) + sp);
            j.dl = e;
        }
        if (j.v <= 0) continue;
        jobs.push_back(j);
        if (jobs.size() >= 30) break;
    }
    const int nj = int(jobs.size());
    if (nj == 0) return false;
    // machines: real flags (time 0), then virtual flags at the flag spawn point (one per turn)
    const int nv = std::max(0, std::min(6, want_f - nfa));
    const int nm = std::min(16, nfa + nv);
    int m_pos0[16], m_t0[16];
    for (int m = 0; m < nm; m++) {
        if (m < nfa) { m_pos0[m] = flag_agents[m]; m_t0[m] = 0; }
        else { m_pos0[m] = spawn_f_at; m_t0[m] = m - nfa + 1; }
    }
    const int hz = std::min(rem, 40);
    struct St {
        double tot;
        uint32_t taken;
        int8_t len[16];
        int16_t pos[16], tm[16], first[16];
    };
    St s0{};
    s0.tot = 0;
    s0.taken = 0;
    for (int m = 0; m < nm; m++) { s0.len[m] = 0; s0.pos[m] = int16_t(m_pos0[m]); s0.tm[m] = int16_t(m_t0[m]); s0.first[m] = -1; }
    std::vector<St> beam{s0}, nxt;
    St best = s0;
    const int bw = std::max(1, std::min(16, int(P.cl_bw)));
    struct Ex { double g; int si, m, j, a; };
    std::vector<Ex> ex, all;
    const double gam = P.cl_g;
    double gpow[64];
    gpow[0] = 1.0;
    for (int i = 1; i < 64; i++) gpow[i] = gpow[i - 1] * gam;
    for (int depth = 0; depth < 3 * nm && depth < nj && !beam.empty(); depth++) {
        all.clear();
        for (int si = 0; si < int(beam.size()); si++) {
            const St& s = beam[si];
            ex.clear();
            for (int m = 0; m < nm; m++) {
                if (s.len[m] >= 3) continue;
                const int16_t* dp = D + s.pos[m] * CN;
                for (int j = 0; j < nj; j++) {
                    if (s.taken >> j & 1u) continue;
                    const int d = dp[jobs[j].cell];
                    if (d >= CINF) continue;
                    const int a = s.tm[m] + d + jobs[j].extra;
                    if (a > hz) continue;
                    double f = 1.0;
                    if (jobs[j].dl < CINF) {
                        if (a > jobs[j].dl) continue;
                        if (a == jobs[j].dl) f = P.cl_ct;
                    }
                    const double g = jobs[j].v * f * gpow[std::min(a, 63)];
                    if (g <= 0) continue;
                    ex.push_back(Ex{g, si, m, j, a});
                }
            }
            const int keep = std::min(int(ex.size()), bw);
            std::partial_sort(ex.begin(), ex.begin() + keep, ex.end(), [&](const Ex& x, const Ex& y) {
                if (x.g != y.g) return x.g > y.g;
                if (x.m != y.m) return x.m < y.m;
                return x.j < y.j;
            });
            for (int k = 0; k < keep; k++) all.push_back(ex[k]);
        }
        if (all.empty()) break;
        const int keep = std::min(int(all.size()), bw);
        std::partial_sort(all.begin(), all.begin() + keep, all.end(), [&](const Ex& x, const Ex& y) {
            const double tx = beam[x.si].tot + x.g, ty = beam[y.si].tot + y.g;
            if (tx != ty) return tx > ty;
            if (x.si != y.si) return x.si < y.si;
            if (x.m != y.m) return x.m < y.m;
            return x.j < y.j;
        });
        nxt.clear();
        for (int k = 0; k < keep; k++) {
            const Ex& e = all[k];
            St s = beam[e.si];
            s.tot += e.g;
            s.taken |= 1u << e.j;
            if (s.len[e.m] == 0) s.first[e.m] = int16_t(jobs[e.j].cell);
            s.len[e.m]++;
            s.pos[e.m] = int16_t(jobs[e.j].cell);
            s.tm[e.m] = int16_t(e.a);
            if (s.tot > best.tot) best = s;
            nxt.push_back(s);
        }
        beam.swap(nxt);
    }
    // real flags: first job; the rest the best free target by v / (d + t_off)
    bool taken[CN] = {};
    for (int m = 0; m < nfa && m < nm; m++)
        if (best.first[m] >= 0) taken[best.first[m]] = true;
    for (int fi = 0; fi < nfa; fi++) {
        if (fi < nm && best.first[fi] >= 0) { f_target[fi] = best.first[fi]; continue; }
        const int c = flag_agents[fi];
        int bt = -1;
        double bu = 0;
        for (int t : targets) {
            if (taken[t] || own(t) == me) continue;
            const int d = D[c * CN + t];
            if (d >= CINF || d > rem) continue;
            const double u = tvals[t] / (double(d) + P.t_off);
            if (bt < 0 || u > bu) { bu = u; bt = t; }
        }
        f_target[fi] = bt;
        if (bt >= 0) taken[bt] = true;
    }
    return true;
}

// ------------------------------------------------------------------ C3: flag assignment with escort / race constraints
template <class PP, class OwnF, class SS>
inline void c3_assign(const PP& P, int rem, int eg, char opc, const SS& S, const std::vector<int>& flag_agents,
                      std::vector<int>& f_target, const std::vector<int>& targets, const double* tvals,
                      const int* tenemy, const int* eW, const std::vector<int>& eW_cells, const int* myW,
                      const std::vector<int>& myW_cells, const std::vector<int>& op_spawns, int op_spawn_w, int f_cost,
                      OwnF own) {
    const int16_t* D = &S.D[0][0];
    const int nfa = std::min(int(flag_agents.size()), 12);
    if (nfa == 0) return;
    std::vector<Stack> ws;
    for (int j : myW_cells) if (myW[j] > 0 && ws.size() < 48) ws.push_back(Stack{j, myW[j]});
    const int nws = int(ws.size());
    const int H = std::max(1, int(P.cl_h));
    const int K = std::max(1, std::min(8, int(P.cl_k)));
    struct Opt {
        int t, d, turns, E, dem, dal;   // dal = W to allocate (dem, or with cl_rw a lost / tied race: >= E + 1)
        double v, race, pr, den;
        uint64_t elig;   // W stacks that can be on t at arrival
        double ev0;      // EV with a full escort at the given race factor (search order)
        double ub;       // EV with a full escort and a won race (admissible bound)
    };
    std::vector<std::vector<Opt>> opts(nfa);
    std::vector<double> fub(nfa, 0.0);
    struct U { double u; int t, d; };
    std::vector<U> us;
    for (int fi = 0; fi < nfa; fi++) {
        const int c = flag_agents[fi];
        const int16_t* dc = D + c * CN;
        us.clear();
        for (int t : targets) {
            const int d = dc[t];
            if (d >= CINF || d > rem + eg) continue;
            const bool own_op = own(t) == opc;
            const int turns = d + (own_op ? 1 : 0);
            us.push_back(U{tvals[t] / (double(turns) + P.t_off), t, d});
        }
        const int keep = std::min(int(us.size()), K);
        std::partial_sort(us.begin(), us.begin() + keep, us.end(), [](const U& a, const U& b) {
            if (a.u != b.u) return a.u > b.u;
            return a.t < b.t;
        });
        for (int x = 0; x < keep; x++) {
            Opt o{};
            o.t = us[x].t;
            o.d = us[x].d;
            const bool own_op = own(o.t) == opc;
            o.turns = o.d + (own_op ? 1 : 0);
            o.v = tvals[o.t];
            if (own_op && o.d + 1 > rem + eg) o.v *= 0.5;
            o.den = double(o.turns) + P.t_off;
            // race
            o.race = 1.0;
            if (!own_op) {
                if (tenemy[o.t] < o.d) o.race = P.race_lose_mult;
                else if (tenemy[o.t] == o.d) o.race = P.cl_ct;
            }
            // escort constraint at the target
            o.E = e_reach(D, o.t, std::max(1, std::min(o.d, H)), eW, eW_cells, op_spawns, op_spawn_w);
            o.dem = o.E > 0 ? o.E + int(P.cl_m) : 0;
            o.dal = (P.cl_rw != 0 && o.race < 1.0) ? std::max(o.dem, o.E + 1) : o.dem;
            o.elig = 0;
            const int16_t* dt = D + o.t * CN;
            for (int k = 0; k < nws; k++) if (dt[ws[k].cell] <= o.d) o.elig |= uint64_t(1) << k;
            // route exposure along one shortest path (least enemy-adjacent step first)
            int X = 0, p = c;
            const int L = std::min(o.d - 1, H);
            for (int k = 1; k <= L; k++) {
                const int16_t* dp = D + p * CN;
                const int d0 = dp[o.t];
                int bq = -1, bs = 0;
                for (int q = 0; q < S.nbn[p]; q++) {
                    const int nb = S.nbc[p][q];
                    if (D[nb * CN + o.t] != d0 - 1) continue;
                    const int sc = e_reach(D, nb, 1, eW, eW_cells, op_spawns, 0);
                    if (bq < 0 || sc < bs) { bq = nb; bs = sc; }
                }
                if (bq < 0) break;
                p = bq;
                const int Ek = e_reach(D, p, k, eW, eW_cells, op_spawns, op_spawn_w);
                const int Mk = m_reach(D, p, k, ws);
                if (Ek > 0 && Ek > Mk) X++;
            }
            o.pr = 1.0 - std::pow(1.0 - P.cl_q, double(X));
            // race lost / tie: our escort must also win the cell (enemy W there + 1)
            o.ev0 = (o.v * o.race * (1.0 - o.pr) - P.cl_lam * double(f_cost) * o.pr) / o.den;
            o.ub = (o.v * (1.0 - o.pr) - P.cl_lam * double(f_cost) * o.pr) / o.den;
            opts[fi].push_back(o);
        }
        std::sort(opts[fi].begin(), opts[fi].end(), [](const Opt& a, const Opt& b) {
            if (a.ev0 != b.ev0) return a.ev0 > b.ev0;
            return a.t < b.t;
        });
        for (const Opt& o : opts[fi]) fub[fi] = std::max(fub[fi], o.ub);
    }
    // search order: flags by their best bound
    std::vector<int> ord(nfa);
    for (int i = 0; i < nfa; i++) ord[i] = i;
    std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) { return fub[a] > fub[b]; });
    std::vector<double> rest(nfa + 1, 0.0);
    for (int i = nfa - 1; i >= 0; i--) rest[i] = rest[i + 1] + fub[ord[i]];
    int avail[48];
    for (int k = 0; k < nws; k++) avail[k] = ws[k].n;
    std::vector<int> cur(nfa, -1), bestv(nfa, -1), cur_dem(nfa, 0), best_dem(nfa, 0), cur_md(nfa, 0), best_md(nfa, 0);
    std::vector<double> cur_val(nfa, 0), best_val(nfa, 0);
    bool used[CN] = {};
    double best = -1e18;
    long nodes = 0;
    const long lim = std::max(50L, long(P.cl_nodes));
    // escort allocation: nearest eligible stacks first
    auto alloc = [&](const Opt& o, int* taken_n) -> int {
        int got = 0;
        if (o.dal <= 0) return 0;
        const int16_t* dt = D + o.t * CN;
        int idx[48], ni = 0;
        for (int k = 0; k < nws; k++) if ((o.elig >> k & 1u) && avail[k] > 0) idx[ni++] = k;
        std::sort(idx, idx + ni, [&](int a, int b) {
            if (dt[ws[a].cell] != dt[ws[b].cell]) return dt[ws[a].cell] < dt[ws[b].cell];
            return a < b;
        });
        for (int x = 0; x < ni && got < o.dal; x++) {
            const int k = idx[x];
            const int n = std::min(avail[k], o.dal - got);
            avail[k] -= n;
            taken_n[k] += n;
            got += n;
        }
        return got;
    };
    auto dfs = [&](auto&& self, int i, double acc) -> void {
        if (nodes++ > lim) return;
        if (acc + rest[i] <= best) return;
        if (i == nfa) {
            best = acc;
            bestv = cur;
            best_dem = cur_dem;
            best_md = cur_md;
            best_val = cur_val;
            return;
        }
        const int fi = ord[i];
        for (const Opt& o : opts[fi]) {
            if (used[o.t]) continue;
            int tk[48] = {};
            const int got = alloc(o, tk);
            double pt = 0.0;
            if (o.dem > 0 && got < o.dem) pt = got >= o.E ? 0.5 * P.cl_qt : P.cl_qt;
            double race = o.race;
            if (race < 1.0 && o.E == 0 && got > 0) race = 1.0;          // an escort wins an empty contested cell
            if (race < 1.0 && o.dem > 0 && got >= o.dem) race = 1.0;    // ... or out-numbers the enemy reach
            if (race < 1.0 && P.cl_rw != 0 && got >= o.E + 1) race = 1.0;   // cl_rw: our W win the cell (kills the enemy flag)
            const double p = 1.0 - (1.0 - o.pr) * (1.0 - pt);
            const double ev = (o.v * race * (1.0 - p) - P.cl_lam * double(f_cost) * p) / o.den;
            used[o.t] = true;
            cur[fi] = o.t;
            cur_dem[fi] = (o.dal > 0 && got > 0) ? got : 0;
            cur_md[fi] = o.d;
            cur_val[fi] = o.v;
            self(self, i + 1, acc + ev);
            used[o.t] = false;
            for (int k = 0; k < nws; k++) avail[k] += tk[k];
            if (nodes > lim) break;
        }
        cur[fi] = -1;   // "none"
        cur_dem[fi] = 0;
        self(self, i + 1, acc);
    };
    dfs(dfs, 0, 0.0);
    if (best <= -1e17) return;
    bool tk2[CN] = {};
    for (int fi = 0; fi < nfa; fi++) { f_target[fi] = bestv[fi]; if (bestv[fi] >= 0) tk2[bestv[fi]] = true; }
    for (int fi = nfa; fi < int(f_target.size()); fi++)
        if (f_target[fi] >= 0 && tk2[f_target[fi]]) f_target[fi] = -1;
    Scratch& sc = scratch();
    for (int fi = 0; fi < nfa && sc.n < 32; fi++) {
        if (bestv[fi] < 0 || best_dem[fi] <= 0) continue;
        sc.t[sc.n++] = EscTask{bestv[fi], best_dem[fi], std::max(1, best_md[fi]), P.cl_ev * (double(f_cost) + 0.5 * best_val[fi])};
    }
}

// policy hook (flag planning, after the greedy matching): overwrite f_target
template <class PP, class OwnF, class SS>
inline void assign(const PP& P, int turn, int rem, int eg, char me, char opc, const SS& S,
                   const std::vector<int>& flag_agents, std::vector<int>& f_target, const std::vector<int>& targets,
                   const double* tvals, const int* tenemy, const int* eW, const std::vector<int>& eW_cells,
                   const int* myW, const std::vector<int>& myW_cells, const std::vector<int>& ef_cells,
                   const std::vector<int>& op_spawns, int op_spawn_w, int opp_resource, int want_f, int spawn_f_at,
                   int f_cost, OwnF own) {
    Scratch& sc = scratch();
    sc.valid = true;
    sc.n = 0;
    if (flag_agents.empty()) return;
    if (P.cl_c5 != 0 && turn <= P.cl_t5) {
        c5_plan(P, rem, me, opc, S, flag_agents, f_target, targets, tvals, ef_cells, op_spawns, opp_resource, want_f,
                spawn_f_at, own);
        return;
    }
    if (P.cl_c3 != 0)
        c3_assign(P, rem, eg, opc, S, flag_agents, f_target, targets, tvals, tenemy, eW, eW_cells, myW, myW_cells,
                  op_spawns, op_spawn_w, f_cost, own);
}

// policy hook (warrior planning, after the flag-escort tasks): C3 escort tasks
template <class PP, class PushF>
inline void esc(const PP& P, PushF push) {
    Scratch& sc = scratch();
    if (!sc.valid) return;
    sc.valid = false;
    if (P.cl_esc == 0) return;
    for (int i = 0; i < sc.n; i++) push(sc.t[i].cell, sc.t[i].val, sc.t[i].need, double(sc.t[i].md));
    sc.n = 0;
}

}  // namespace cl
}  // namespace a4
