// cpp/bots/a4/op2.hpp — a9 track `open` (9/30): the first turn (3 s) and the opening plan against extreme openers.
// Included by search.hpp (after scale.hpp, before struct Bot).  All switches default OFF: the bot is then exactly a7.
//
// Evidence: the 3 leaderboard losses (22:00) and the x7c exploiter are warrior-heavy openers (enemy F 3-4 / W 2-4 at
// turn 3, W +5-10 at turn 10); a7's opening search (OP_SETS[4], models self / a1 / agg / turtle, Pareto gate with
// margin 0.1 against every model) has no warrior-heavy model and keeps the base opening on ~90% of maps.
// a7's turn 1 uses 424 simulated turns on average (max 600) of the emulated 1.5 s guard (srv_opw=1100).
//
// Switches (Bot::apply "k=v"):
//   op2=1        op2_search replaces op_search: variants OP2_VSETS[op2_vs] (indices into OP2_VARS; OP2_VARS[0..12] =
//                OP_VARS[0..12]), opponent models OP2_MSETS[op2_ms] (OP2_MODELS), criterion op2_crit.  With op2=1 the
//                opening index (Bot::os_idx) is an OP2_VARS index.
//   op2_crit=C   0 maximin value: argmax_i min_k v[i][k], played if > base min + op2_marg and mean_k v[i][k] >= base mean
//                  - op2_mtol;  1 maximin gain: argmax_i min_k (v[i][k] - v[0][k]) >= op2_marg;  2 mixed:
//                  (1 - op2_rho) mean + op2_rho min > base + op2_marg;  3 a7's rule (op_mode=1 Pareto, op_margin, the
//                  same early break; identical choice to a7 when op2_vs=0 and op2_ms=0).
//                Models flagged `mass` are evaluated first for every variant; the rest in ascending base value (crit
//                0-2, exact pruning) or table order (crit 3).
//   op2_re=1     reactive opening (turns 2..op2_rt): when the enemy shows a warrior-heavy opener (enemy W on the board
//                >= op2_dw and enemy F <= op2_df), switch the opening plan to the anti-mass plan: OP2_VARS[op2_ridx]
//                if op2_ridx >= 0, else the variant with the best value against the mass-flagged models found by the
//                turn-1 search (needs op2=1 and a model set with mass models; not played unless > base + op2_rmarg).
//                Fires at most once; the plan then holds until op_T like any opening.
//   op2_near=D   map rule: when the BFS distance between the bases is <= D, play OP2_VARS[op2_nidx] from turn 1 (no
//                opening search).  0 = off.
//   op2_budget=S / op2_work=N   turn-1 search guards for op2_search (wall clock s / simulated turns; 0 = op_budget /
//                op_work).  The server emulation srv_opw still applies (min).
//
// Results (9/30 night, server emulation both arms, K side, dev seeds 660000-669999; tools in cpp/open2/):
//   - Fixed openings vs x7c (a7 + op_set=5&op_force=i, 660000-039, n=40 each): lean -0.15, wlean -0.10, engw -0.075,
//     eng2 -0.05, engdef -0.10, eng -0.175, def -0.025.  NOT evidence against fewer flags: the base arm scored 0.35 there
//     vs its long-run 0.28 against x7c, so any switch that re-rolls these chaotic games regresses by ~ -0.06.
//   - The turn-1 simulation does not predict outcomes: correlation between the simulated value gain of a variant (vs
//     models self / a1 / mass / allin / rush / x7c's own base parameters, horizons 12 / 20 / 30 / 45) and the real paired
//     result vs x7c is 0 to +0.17 (n=224).  Maximin / robust criteria over such values select noise (cpp/open2/corr.py,
//     cf.py).  Coordinator decision 02:5x: no further opening-simulation criteria.
//   - Reactive responses (op2_re, 660100-139, n=40): tg -0.025 / -0.05, hold -0.075 / 0, reg -0.175 / +0.075,
//     hunt -0.10 / -0.075 (x7c / dmB); same base-arm effect (0.375 vs 0.28).  Null; adapt.hpp owns MASS switching.
//   - Detector (eW >= 3 and eF <= 4 at turns 2-6): fires in 3/3 leaderboard losses, 1/7 wins, 0/72 broad games, ~65% of
//     x7c games; 0 of 60 broad / strong pairs changed with op2_re on (handed to adapt).  Zoo (660300-339, n=40 each):
//     za_mass 48%, z_mass 45%, z_hunter 42%, z_raider 30%, z_swarm 10%, every other zoo bot 0%.
//   - a7's own opening search is mildly useful: forcing the base opening (op_force=0) on the 7.5% of maps where a7 picks a
//     non-base variant (151 of 661000-662999): broad -0.023 +-0.020 (n=683), x7c +0.02 +-0.09 (n=151), x7b -0.08 +-0.10.
//   - The mass opening is not what beats a7: vs x7c (x7 replays 507000-099) a7 scores 0.36 when x7c opens few-flag
//     (detector fires, n=69) and 0.19 when x7c's own opening search picks a flag-heavy variant (n=31).
//   - Turn 1 (a7): opening work mean 435, max 870 simulated turns on 4000 maps (661000-664999) < srv_opw 1100, i.e.
//     ~0.33 s mean / ~0.6 s max on the server of the 3 s limit.
#pragma once
#include <algorithm>
#include <cstdint>
#include <deque>
#include <string>
#include <vector>

namespace a4 {
namespace srch {

struct Op2SP {
    double op2 = 0, op2_vs = 0, op2_ms = 0, op2_crit = 0, op2_marg = 0.02, op2_rho = 0.5, op2_mtol = 1.0;
    double op2_re = 0, op2_rt = 6, op2_dw = 3, op2_df = 4, op2_ridx = -1, op2_rmarg = 0.0;
    double op2_near = 0, op2_nidx = 0, op2_budget = 0, op2_work = 0, op2_full = 0;
    bool set(const std::string& k, double v) {
#define A4_O2(name) \
    if (k == #name) { name = v; return true; }
        A4_O2(op2) A4_O2(op2_vs) A4_O2(op2_ms) A4_O2(op2_crit) A4_O2(op2_marg) A4_O2(op2_rho) A4_O2(op2_mtol)
        A4_O2(op2_re) A4_O2(op2_rt) A4_O2(op2_dw) A4_O2(op2_df) A4_O2(op2_ridx) A4_O2(op2_rmarg)
        A4_O2(op2_near) A4_O2(op2_nidx) A4_O2(op2_budget) A4_O2(op2_work) A4_O2(op2_full)
#undef A4_O2
        return false;
    }
    // op2 index space (os_idx = OP2_VARS index) is used by any of these
    bool on() const { return op2 != 0 || op2_near != 0 || (op2_re != 0 && op2_ridx >= 0); }
};

struct Op2State {
    int anti = -1;          // anti-mass plan (OP2_VARS index), -1 = none
    int dbase = -1;         // BFS distance between the bases (turn 1)
    int fired = 0, fire_turn = 0;
    std::vector<int> vars;  // variants evaluated (OP2_VARS indices), row order of rows
    std::vector<std::vector<double>> rows;   // values by model (NaN-free; 2.0 = not evaluated)
};

// ------------------------------------------------------------------ tables
struct Op2Model {
    const char* name;
    OverList over;
    int kind;   // 0 plain (P + over), 1 mass.hpp mass_model, 2 plain but flagged mass
    bool mass;
};
inline const std::vector<Op2Model>& op2_models() {
    static const std::vector<Op2Model> M = {
        {"self", {}, 0, false},                                                                               // 0
        {"a1", OP_A1, 0, false},                                                                              // 1
        {"agg", {{"s_enemyb", 0.6}, {"s_chase", 3.5}, {"late_att", 1.0}, {"econ_gar", 5}, {"hall_gar", 5}, {"f_cap_early", 8}}, 0, false},  // 2
        {"turtle", {{"f_cap_early", 5}, {"early_turn", 16}, {"econ_gar", 10}, {"hall_gar", 10}, {"s_enemyb", 0.15}}, 0, false},             // 3
        {"mass", {}, 1, true},                                                                                // 4 (mass.hpp)
        // warrior all-in: 2-3 flags, everything else warriors, attack enemy clumps, ENG first, thin garrisons
        {"allin", {{"f_cap_early", 3}, {"f_cap_mid", 2}, {"f_cap_late", 2}, {"early_turn", 12}, {"s_enemyb", 1.2},
                   {"s_chase", 4.0}, {"late_att", 1.5}, {"econ_gar", 3}, {"hall_gar", 3}, {"garrison_hot", 0},
                   {"eng_gain", 90.0}, {"eng_deny", 55.0}}, 2, true},                                        // 5
        {"rush", {{"f_cap_early", 4}, {"f_cap_mid", 3}, {"s_enemyb", 0.6}, {"s_chase", 3.5}, {"econ_gar", 5}, {"hall_gar", 5}, {"late_att", 1.0}}, 2, true},  // 6
        {"flag", {{"f_cap_early", 9}, {"f_cap_mid", 6}, {"f_cap_late", 6}}, 0, false},                        // 7
        // DIAGNOSTIC ONLY (mset 5, never in a candidate): the base parameters of the strong-pool exploiter x7c, to measure
        // whether the opening simulation predicts real outcomes against it
        {"x7cp", {{"f_cap_early", 3}, {"f_cap_mid", 3}, {"f_cap_late", 3}, {"early_turn", 19}, {"garrison_hot", 1}, {"econ_gar", 6},
                   {"hall_gar", 3}, {"econ_gar_f", 0.087}, {"danger_mult", 0.317}, {"race_lose_mult", 0.723}, {"t_off", 2.173},
                   {"bold", 0.932}, {"s_sup", 0.644}, {"s_chase", 2.969}, {"s_enemyb", 1.173}, {"s_own", 0.39}, {"esc_mult", 0.696},
                   {"guard_tf", 2}, {"late_att", 1.306}, {"late_def", 1.243}, {"eng_gain", 79.601}, {"eng_deny", 34.488},
                   {"hall_gain", 15.275}, {"depot_gain", 2.014}, {"pred_model", 0.783}}, 2, true},   // 8
    };
    return M;
}
inline const std::vector<std::vector<int>> OP2_MSETS = {
    {0, 1, 2, 3},            // 0: a7 (op_nopp=4)
    {4, 0, 1, 2, 3},         // 1: + mass
    {4, 5, 0, 1, 2, 3},      // 2: + mass + allin
    {4, 5, 0, 2},            // 3: light: mass, allin, self, agg
    {4, 5, 6, 0, 1, 2, 3, 7},   // 4: everything
    {8, 4, 5, 6, 0, 1, 2, 3, 7},   // 5: DIAGNOSTIC (x7cp first)
};

// OP2_VARS[0..12] = OP_VARS[0..12] (same order), then the op2 variants
inline const std::vector<Named>& op2_vars() {
    static const std::vector<Named> V = [] {
        std::vector<Named> v;
        for (int i = 0; i < 13 && i < int(OP_VARS.size()); i++) v.push_back(OP_VARS[i]);
        // ---- op2 (anti-mass / map) variants
        v.push_back({"f6", {{"f_cap_early", 6}}});                                                                   // 13
        v.push_back({"f5", {{"f_cap_early", 5}}});                                                                   // 14
        v.push_back({"lean_eng", {{"f_cap_early", 5}, {"early_turn", 16}, {"eng_gain", 80.0}, {"eng_deny", 45.0}, {"econ_gar", 9}}});   // 15
        v.push_back({"wl_eng", {{"f_cap_early", 4}, {"f_cap_mid", 3}, {"early_turn", 14}, {"eng_gain", 90.0}, {"eng_deny", 55.0},
                                {"econ_gar", 10}, {"hall_gar", 8}}});                                                  // 16
        v.push_back({"lean_def", {{"f_cap_early", 5}, {"early_turn", 16}, {"econ_gar", 10}, {"hall_gar", 9}, {"danger_mult", 0.6}}});  // 17
        v.push_back({"wl_agg", {{"f_cap_early", 4}, {"f_cap_mid", 3}, {"early_turn", 14}, {"s_enemyb", 1.2}, {"s_chase", 3.5},
                                {"eng_deny", 55.0}}});                                                                // 18
        v.push_back({"f5_eng", {{"f_cap_early", 5}, {"eng_gain", 80.0}, {"eng_deny", 45.0}}});                       // 19
        // ---- reactive responses (op2_ridx) to a warrior-heavy opener seen at turns 2-6
        v.push_back({"hold", {{"f_cap_early", 5}, {"f_cap_mid", 3}, {"early_turn", 30}}});                             // 20 no more flags
        v.push_back({"reg", {{"garrison_hot", 0}, {"econ_gar_r", 4}, {"econ_gar_f", 0.11}}});                          // 21 base7 REG garrison
        v.push_back({"tg", {{"tg", 1}}});                                                                             // 22 ENG threat garrison
        v.push_back({"hunt", {{"s_chase", 4.0}, {"s_enemyb", 1.3}, {"chase_r", 2}}});                                 // 23 kill their few flags
        v.push_back({"tg2", {{"tg", 2}}});                                                                            // 24 ENG + HALL threat garrison
        v.push_back({"hold_tg", {{"f_cap_early", 5}, {"f_cap_mid", 3}, {"early_turn", 30}, {"tg", 1}}});               // 25
        v.push_back({"eng_tg", {{"eng_gain", 80.0}, {"eng_deny", 45.0}, {"tg", 1}}});                                  // 26
        return v;
    }();
    return V;
}
inline const std::vector<std::vector<int>> OP2_VSETS = {
    {0, 2, 4, 7, 3, 1, 6, 5, 8},                                  // 0: a7 (OP_SETS[4])
    {0, 2, 4, 9, 7, 3, 10, 1, 6, 11, 5, 8, 12},                   // 1: OP_SETS[5]
    {0, 13, 14, 2, 15, 16, 11, 10, 17, 4, 7, 3, 12, 6},           // 2: few-flag first + a7 extras
    {0, 13, 14, 15, 16, 17, 18, 19, 2, 11, 10, 12},               // 3: anti-mass family
};

inline const OverList* op2_over(bool has, int idx, double op) {
    if (!(has && idx && op != 0)) return nullptr;
    const auto& V = op2_vars();
    if (idx < 0 || idx >= int(V.size())) return nullptr;
    const OverList* ov = &V[idx].over;
    return ov->empty() ? nullptr : ov;
}

// BFS distance between the two bases on the INIT terrain
inline int op2_dbase(const p::Init& init) {
    const int W = init.width, H = init.height;
    if (W <= 0 || H <= 0) return -1;
    auto a = init.base(), b = init.opp_base();
    std::vector<int> d(size_t(W * H), -1);
    std::deque<int> q;
    d[size_t(a.second * W + a.first)] = 0;
    q.push_back(a.second * W + a.first);
    while (!q.empty()) {
        int c = q.front();
        q.pop_front();
        int x = c % W, y = c / W;
        const int dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
        for (int k = 0; k < 4; k++) {
            int nx = x + dx[k], ny = y + dy[k];
            if (!init.passable(nx, ny)) continue;
            int n = ny * W + nx;
            if (d[size_t(n)] >= 0) continue;
            d[size_t(n)] = d[size_t(c)] + 1;
            q.push_back(n);
        }
    }
    return d[size_t(b.second * W + b.first)];
}

// ------------------------------------------------------------------ turn-1 search
// Mirrors Bot::op_search (same simulation, same value, same guards) with the op2 tables and criteria.
// Returns the chosen OP2_VARS index; fills bot.OS2 (anti plan, rows).
template <class BOT>
int op2_search(BOT& bot, const p::View& view, const p::Init& init, Clock::time_point t0) {
    const Op2SP& O = bot.O2;
    Op2State& Z = bot.OS2;
    const SP& S = bot.S;
    Z.dbase = op2_dbase(init);
    if (O.op2_near > 0 && Z.dbase >= 0 && Z.dbase <= int(O.op2_near)) {
        int ni = int(O.op2_nidx);
        return (ni >= 0 && ni < int(op2_vars().size())) ? ni : 0;
    }
    if (S.op_force >= 0) return int(S.op_force) < int(op2_vars().size()) ? int(S.op_force) : 0;
    // op2=0 (only op2_near / a fixed reactive plan): a7's search and rule (vset 0 = OP_SETS[4], models 0 = op_nopp 4)
    const bool own = O.op2 != 0;
    const int vs = own ? std::max(0, std::min(int(OP2_VSETS.size()) - 1, int(O.op2_vs))) : 0;
    const int ms = own ? std::max(0, std::min(int(OP2_MSETS.size()) - 1, int(O.op2_ms))) : 0;
    const std::vector<int>& vl = OP2_VSETS[vs];
    const std::vector<int>& ml = OP2_MSETS[ms];
    const auto& MT = op2_models();
    const auto& VT = op2_vars();
    const int crit = own ? int(O.op2_crit) : 3;
    int me = team_idx(init.team);
    p::Init io = opp_init(init);
    std::vector<char> shown;
    std::map<int, int> sc_id, sc_xy;
    for (const auto& b : view.buildings) {
        if (b.score >= 0) {
            if (int(shown.size()) <= b.id) shown.resize(b.id + 1, 0);
            shown[b.id] = 1;
            sc_id[b.id] = b.score;
            sc_xy[b.y * 1000 + b.x] = b.score;
        }
    }
    eng::Map map;
    sim_map(map, view, init, [&](const p::Building& b) -> double {
        auto it = sc_id.find(b.id);
        if (it != sc_id.end()) return double(it->second);
        auto jt = sc_xy.find((14 - b.y) * 1000 + (14 - b.x));
        if (jt != sc_xy.end()) return double(jt->second);
        return prior_score(b.type);
    });
    uint32_t mask = shown_mask(map, shown);
    eng::State s0 = eng::sim_state_from_view(&map, view, init);
    Memory g0 = pol_fresh(init, bot.P);
    Memory go0 = pol_fresh(io, bot.P);
    const Params& pb = bot.P;
    std::vector<Params> models;
    std::vector<char> mmass;
    for (int mi : ml) {
        Params q = pb;
        if (MT[mi].kind == 1) mass_model(q);
        else pol_over(q, MT[mi].over);
        models.push_back(q);
        mmass.push_back(MT[mi].mass ? 1 : 0);
    }
    const int nm = int(models.size());
    const int H = int(S.op_H), T = int(S.op_T);
    const double budget = O.op2_budget > 0 ? O.op2_budget : S.op_budget;
    double wcap = bg_opcap(bot.B);
    if (O.op2_work > 0) wcap = wcap > 0 ? std::min(wcap, O.op2_work) : O.op2_work;
    const int navg = std::max(1, int(S.op_avg));
    eng::Commands a1, a2;
    auto sim = [&](const Params& pv, const Params& po) -> double {
        Memory gm = g0, go = go0;
        eng::State st = s0;
        SimResult res;
        int tn = view.turn;
        std::vector<double> acc;
        while (!res_done(res) && tn <= H) {
            if (bg_over(bot.B, t0, budget, bot.work_op, wcap)) throw Timeout{};
            p::View v1 = eng::view_of(st, init, tn, mask);
            std::vector<std::string> c1 = pol_call(v1, init, gm, tn <= T ? pv : pb);
            p::View v2 = eng::view_of(st, io, tn, mask);
            std::vector<std::string> c2 = pol_call(v2, io, go, po);
            eng::parse_commands_into(c1, a1);
            eng::parse_commands_into(c2, a2);
            res = eng::run_turn(st, me == 1 ? a2 : a1, me == 1 ? a1 : a2);
            bot.work_op++;
            tn = st.turn + 1;
            if (tn > H - navg + 1 || res_done(res)) {
                double v = value(st, res, me);
                bot.log_val(v);
                acc.push_back(v);
            }
        }
        if (acc.empty()) {
            double v = value(st, res, me);
            bot.log_val(v);
            return v;
        }
        PySum s;
        for (double a : acc) s.add(a);
        return s.result() / double(acc.size());
    };
    Z.vars.clear();
    Z.rows.clear();
    auto mean_of = [&](const std::vector<double>& r) {
        PySum s;
        for (double a : r) s.add(a);
        return s.result() / double(r.size());
    };
    auto min_of = [&](const std::vector<double>& r) { double m = r[0]; for (double a : r) m = std::min(m, a); return m; };
    auto score_of = [&](const std::vector<double>& r, const std::vector<double>& b0) {
        if (crit == 1) { double m = 2; for (int k = 0; k < nm; k++) m = std::min(m, r[k] - b0[k]); return m; }
        if (crit == 2) return (1.0 - O.op2_rho) * mean_of(r) + O.op2_rho * min_of(r);
        return min_of(r);
    };
    int best = 0;        // chosen OP2_VARS index
    int anti = -1;       // best against the mass-flagged models
    double anti_v = -1;
    double base_mass = 2;   // base value min over mass models
    try {
        std::vector<double> b0;
        for (int k = 0; k < nm; k++) b0.push_back(sim(pb, models[k]));
        Z.vars.push_back(vl[0]);
        Z.rows.push_back(b0);
        bool any_mass = false;
        for (int k = 0; k < nm; k++) if (mmass[k]) { any_mass = true; base_mass = std::min(base_mass, b0[k]); }
        // model order: mass models first, then ascending base value (crit 0-2) / table order (crit 3)
        std::vector<int> mo(nm);
        for (int k = 0; k < nm; k++) mo[k] = k;
        std::stable_sort(mo.begin(), mo.end(), [&](int x, int y) {
            if (mmass[x] != mmass[y]) return mmass[x] > mmass[y];
            if (crit == 3) return false;
            return b0[x] < b0[y];
        });
        const double base_sc = crit == 1 ? 0.0 : score_of(b0, b0);
        const double base_mean = mean_of(b0);
        bool has_best = false;
        double best_sc = 0;
        for (size_t vi = 1; vi < vl.size(); vi++) {
            Params pv = pb;
            pol_over(pv, VT[vl[vi]].over);
            std::vector<double> row(nm, 2.0);
            int ne = 0;
            double rmin = 2.0, rsum = 0, gmin = 2.0;
            bool mass_done = !any_mass;
            bool cut = false;
            for (int q = 0; q < nm; q++) {
                int k = mo[q];
                row[k] = sim(pv, models[k]);
                ne++;
                rmin = std::min(rmin, row[k]);
                rsum += row[k];
                gmin = std::min(gmin, row[k] - b0[k]);
                if (!mass_done) {
                    bool all = true;
                    double mm = 2;
                    for (int j = 0; j < nm; j++) if (mmass[j]) { if (row[j] > 1.5) all = false; else mm = std::min(mm, row[j]); }
                    if (all) {
                        mass_done = true;
                        if (mm > anti_v) { anti_v = mm; anti = vl[vi]; }
                    }
                    if (!mass_done) continue;   // mass models are never pruned
                }
                // exact pruning: this variant can no longer be chosen
                if (O.op2_full != 0) continue;   // diagnostic: full table
                if (crit == 3) {
                    if (gmin < S.op_margin || (has_best && gmin <= best_sc)) { cut = true; break; }
                } else if (crit == 1) {
                    if (gmin < O.op2_marg || (has_best && gmin <= best_sc)) { cut = true; break; }
                } else if (crit == 2) {
                    double ub = (1.0 - O.op2_rho) * (rsum + double(nm - ne)) / double(nm) + O.op2_rho * rmin;
                    if (ub <= base_sc + O.op2_marg || (has_best && ub <= best_sc)) { cut = true; break; }
                } else {
                    if (rmin <= base_sc + O.op2_marg || (has_best && rmin <= best_sc)) { cut = true; break; }
                }
            }
            Z.vars.push_back(vl[vi]);
            Z.rows.push_back(row);
            if (cut || ne < nm) continue;
            double sc = crit == 3 ? gmin : score_of(row, b0);
            bool ok;
            if (crit == 3) ok = sc >= S.op_margin;
            else if (crit == 1) ok = sc >= O.op2_marg;
            else ok = sc > base_sc + O.op2_marg && mean_of(row) >= base_mean - O.op2_mtol;
            if (ok && (!has_best || sc > best_sc)) {
                has_best = true;
                best_sc = sc;
                best = vl[vi];
            }
        }
    } catch (const Timeout&) {
        bot.os_abort = true;
    }
    if (anti >= 0 && !(anti_v > base_mass + O.op2_rmarg)) anti = -1;
    Z.anti = anti;
    return best;
}

// ------------------------------------------------------------------ reactive opening (turns 2..op2_rt)
template <class BOT>
void op2_react(BOT& bot, const p::View& view, const p::Init& init) {
    const Op2SP& O = bot.O2;
    Op2State& Z = bot.OS2;
    if (Z.fired || view.turn < 2 || double(view.turn) > O.op2_rt) return;
    int plan = O.op2_ridx >= 0 ? int(O.op2_ridx) : Z.anti;
    if (plan <= 0 || plan >= int(op2_vars().size()) || plan == bot.os_idx) return;
    int ew = 0, ef = 0;
    for (const auto& u : view.units) {
        if (u.team != init.opp) continue;
        if (u.kind == "W") ew += u.count;
        else if (u.kind == "F") ef += u.count;
    }
    if (double(ew) >= O.op2_dw && double(ef) <= O.op2_df) {
        bot.os_idx = plan;
        bot.cache_ok = false;
        Z.fired = 1;
        Z.fire_turn = view.turn;
    }
}

}  // namespace srch
}  // namespace a4
