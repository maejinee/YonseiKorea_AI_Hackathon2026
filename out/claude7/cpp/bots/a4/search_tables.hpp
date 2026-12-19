// a4 search tables, value function and search switches (no engine/policy dependency; unit-testable).
// Verbatim from strategies/bots/a4fC.py (_OP_A1, _OP_MODELS, _OP_VARS, _OP_SETS, _ROLL_VARIANTS, _OPP_MODELS, _VF, PRIOR).
#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <string>
#include <vector>

// Python evaluates float expressions without fused multiply-add: keep contraction off here too (policy.hpp does
// the same; this covers standalone includes such as cpp/tests/test_vf.cpp).
#if defined(__clang__)
#pragma clang fp contract(off)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__) && defined(__FP_FAST_FMA) && !defined(A4_NO_FP_PRAGMA)   // perf: only where FMA exists (x86-64 baseline has none)
#pragma GCC optimize("fp-contract=off")
#endif

namespace a4 {
namespace srch {

// ------------------------------------------------------------------ tables (verbatim from a4fC.py)
struct Over {
    const char* k;
    double v;
};
using OverList = std::vector<Over>;
struct Named {
    const char* name;
    OverList over;
};

inline const OverList OP_A1 = {
    {"adapt", 0}, {"bold", 1.0}, {"danger_mult", 0.3}, {"depot_gain", 2.5}, {"early_turn", 25}, {"econ_gar", 8},
    {"econ_gar_f", 0.12}, {"econ_gar_r", 6}, {"endgame", 0}, {"eng_deny", 35.0}, {"eng_gain", 50.0}, {"esc_mult", 1.0},
    {"f_cap_early", 6}, {"f_cap_late", 3}, {"f_cap_mid", 4}, {"final_rush", 0}, {"garrison_hot", 2}, {"guard_tf", 4},
    {"hall_gain", 8.0}, {"hall_gar", 8}, {"keyguard", 0}, {"kg_tf", 3}, {"late_att", 1.0}, {"late_def", 1.0},
    {"pred_model", 0.0}, {"race_lose_mult", 0.6}, {"s_chase", 2.0}, {"s_enemyb", 0.25}, {"s_own", 0.5},
    {"s_sup", 0.8}, {"trap", 0}, {"cc_flag", 0}};

inline const std::vector<Named> OP_MODELS = {
    {"self", {}},
    {"a1", OP_A1},
    {"agg", {{"s_enemyb", 0.6}, {"s_chase", 3.5}, {"late_att", 1.0}, {"econ_gar", 5}, {"hall_gar", 5}, {"f_cap_early", 8}}},
    {"turtle", {{"f_cap_early", 5}, {"early_turn", 16}, {"econ_gar", 10}, {"hall_gar", 10}, {"s_enemyb", 0.15}}},
    // ---- a7 econ (active only with op_nopp >= 5): warrior rush, few flags (the top teams' opening in the 9/29 losses)
    {"rush", {{"f_cap_early", 4}, {"f_cap_mid", 3}, {"s_enemyb", 0.6}, {"s_chase", 3.5}, {"econ_gar", 5}, {"hall_gar", 5}, {"late_att", 1.0}}},
    // ---- a7 srv opening (active only with op_nopp >= 6 / 7): generic eco / flag-heavy styles
    {"eco", {{"eng_gain", 68.0}, {"hall_gain", 22.0}}},
    {"flag", {{"f_cap_early", 9}, {"f_cap_mid", 6}, {"f_cap_late", 6}}},
};

inline const std::vector<Named> OP_VARS = {
    {"base", {}},
    {"greedy", {{"f_cap_early", 9}, {"early_turn", 30}, {"t_off", 1.5}}},
    {"lean", {{"f_cap_early", 5}, {"early_turn", 16}}},
    {"eng", {{"eng_gain", 80.0}, {"eng_deny", 45.0}, {"econ_gar", 9}, {"hall_gar", 5}}},
    {"hall", {{"hall_gain", 28.0}, {"hall_gar", 8}}},
    {"aggr", {{"s_enemyb", 0.5}, {"s_chase", 3.5}, {"eng_deny", 50.0}}},
    {"f8", {{"f_cap_early", 8}}},
    {"eco", {{"eng_gain", 68.0}, {"hall_gain", 22.0}}},
    {"def", {{"econ_gar", 9}, {"hall_gar", 9}, {"danger_mult", 0.6}}},
    // ---- a7 srv opening (only in OP_SETS[5]): ENG-race / warrior-early variants
    {"eng2", {{"eng_gain", 100.0}, {"eng_deny", 60.0}}},
    {"engw", {{"eng_gain", 80.0}, {"eng_deny", 50.0}, {"s_enemyb", 0.5}, {"f_cap_early", 5}}},
    {"wlean", {{"f_cap_early", 4}, {"f_cap_mid", 3}, {"early_turn", 14}}},
    {"engdef", {{"eng_gain", 80.0}, {"eng_deny", 45.0}, {"econ_gar", 10}, {"hall_gar", 8}}},
    // ---- c5port (claude5 map plans, OP_VARS[13..22]; only in OP_SETS[7] / [8]): take our-side buildings of one type first (c5port.hpp pl_*)
    {"p_eng", {{"pl_t1", 5}, {"pl_g1", 25.0}}},
    {"p_hall", {{"pl_t1", 2}, {"pl_g1", 25.0}}},
    {"p_stn", {{"pl_t1", 3}, {"pl_n1", 2}, {"pl_g1", 20.0}, {"pl_slack", 2}, {"tele_save", 1}}},
    {"p_hosp", {{"pl_t1", 6}, {"pl_g1", 25.0}}},
    {"p_depot", {{"pl_t1", 8}, {"pl_g1", 25.0}, {"pl_slack", 2}}},
    {"p_plaza", {{"pl_t1", 1}, {"pl_g1", 20.0}}},
    {"p_watch", {{"pl_t1", 7}, {"pl_g1", 20.0}, {"pl_slack", 2}}},
    {"p_lib", {{"pl_t1", 4}, {"pl_g1", 25.0}}},
    {"p_engstn", {{"pl_t1", 5}, {"pl_g1", 25.0}, {"pl_t2", 3}, {"pl_n2", 2}, {"pl_g2", 20.0}, {"pl_slack", 2}, {"tele_save", 1}}},
    {"p_center", {{"pl_t1", 1}, {"pl_g1", 20.0}, {"pl_t2", 8}, {"pl_g2", 20.0}, {"pl_slack", 2}}},
};

inline const std::vector<std::vector<int>> OP_SETS = {
    {0, 1, 2, 3, 4, 5},
    {0, 4, 5},
    {0, 4, 5, 6, 7, 8},
    {0, 1, 2, 3, 4, 5, 6, 7, 8},
    {0, 2, 4, 7, 3, 1, 6, 5, 8},
    {0, 2, 4, 9, 7, 3, 10, 1, 6, 11, 5, 8, 12},   // a7 srv opening: set 4 + eng2 / engw / wlean / engdef
    {0, 2, 11, 10},                                // a8 mass: base / lean / wlean / engw (few-flag openings, op_set=6)
    {0, 2, 4, 7, 3, 1, 6, 5, 8, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22},   // c5port: claude5 set 6 (set 4 + 10 map plans), op_set=7
    {0, 13, 14, 15, 16, 17, 18, 19, 20, 21, 22},                           // c5port: claude5 set 7 (map plans only), op_set=8
    {0},                                           // claude6 route opening port (default off = a9): op_set=9 = turn-1 route plans (search.hpp dyn_ov)
};

// rollout candidates: the first 3 are Python's _ROLL_VARIANTS; the rest are C++-only (speed variant)
inline const std::vector<Named> ROLL_VARIANTS = {
    {"agg", {{"s_enemyb", 0.6}, {"s_chase", 3.5}, {"late_att", 1.0}, {"econ_gar", 5}, {"hall_gar", 5}}},
    {"def", {{"econ_gar", 10}, {"hall_gar", 10}, {"garrison_hot", 2}, {"danger_mult", 0.7}}},
    {"flag", {{"f_cap_early", 9}, {"f_cap_mid", 6}, {"f_cap_late", 6}}},
    // ---- C++-only extensions (inactive at roll_ncand=3); ordered by how often they differ from the base move
    {"eng", {{"eng_gain", 80.0}, {"eng_deny", 45.0}, {"econ_gar", 9}, {"hall_gar", 5}}},
    {"hall", {{"hall_gain", 28.0}, {"hall_gar", 8}}},
    {"aggr", {{"s_enemyb", 0.5}, {"s_chase", 3.5}, {"eng_deny", 50.0}}},
    {"blpn", {{"blotto", 3}, {"bl_gate", 0}, {"bl_relax", 1}}},          // Blotto partial net (blotto_candidate)
    {"lean", {{"f_cap_early", 5}, {"f_cap_mid", 3}, {"f_cap_late", 3}}},
};
// opponent models: the first 2 are Python's _OPP_MODELS; the rest are C++-only
inline const std::vector<Named> OPP_MODELS = {
    {"self", {}},
    {"agg", {{"s_enemyb", 0.6}, {"s_chase", 3.5}, {"late_att", 1.0}, {"econ_gar", 5}, {"hall_gar", 5}}},
    // ---- C++-only extensions (inactive at roll_opp=2)
    {"a1", OP_A1},
    {"def", {{"econ_gar", 10}, {"hall_gar", 10}, {"garrison_hot", 2}, {"danger_mult", 0.7}}},
};

// (max remaining turns, [intercept, score diff, ENG, HALL, W, F, resource])
inline constexpr int VF_HI[5] = {20, 50, 90, 130, 160};
inline constexpr double VF_W[5][7] = {
    {0.1404, 0.1383, -0.231, 0.176, 0.0934, 0.2575, -0.0205},
    {0.222, 0.0855, 0.5332, 0.8013, 0.1226, 0.1747, 0.0459},
    {0.2598, 0.0457, 0.7984, 0.9287, 0.1079, 0.2268, 0.0607},
    {0.3898, 0.0297, 0.4845, 0.5796, 0.102, 0.1709, 0.0369},
    {0.6031, 0.0298, 0.664, 0.3571, 0.0891, 0.054, 0.0206},
};

// PRIOR score estimates for unrevealed buildings (a4fC PRIOR dict, default 2.0)
inline double prior_score(const std::string& type) {
    if (type == "PLAZA" || type == "WATCH" || type == "DEPOT") return 3.0;
    if (type == "HALL" || type == "LIBRARY" || type == "ENG" || type == "HOSPITAL") return 1.5;
    if (type == "STATION") return 2.25;
    return 2.0;
}

// Python 3.12+ builtin sum() over floats, starting from the int 0: the first item is taken as is, the rest
// are added with Neumaier compensation, and the compensation is added once at the end (if nonzero, finite).
// (CPython bltinmodule.c builtin_sum_impl float path.)
struct PySum {
    double f = 0.0, c = 0.0;
    bool any = false;
    void add(double x) {
        if (!any) {
            f = 0.0 + x;
            any = true;
            return;
        }
        volatile double t = f + x;
        if (std::fabs(f) >= std::fabs(x)) {
            volatile double a = f - t;
            c = c + (a + x);
        } else {
            volatile double a = x - t;
            c = c + (a + f);
        }
        f = t;
    }
    double result() const {
        if (!any) return 0.0;
        double r = f;
        if (c != 0.0 && std::isfinite(c)) r = r + c;
        return r;
    }
};

// _vf_linear: w[0] + sum(w[k+1] * d[k] for k).  Each product is materialised (volatile) so no compiler can
// fuse multiply+add (FMA) differently from Python.
inline double vf_linear(const double d[6], int rem) {
    for (int r = 0; r < 5; r++) {
        if (rem <= VF_HI[r]) {
            const double* w = VF_W[r];
            PySum s;
            for (int k = 0; k < 6; k++) {
                volatile double prod = w[k + 1] * d[k];
                s.add(prod);
            }
            return w[0] + s.result();
        }
    }
    return 0.0;
}

// logistic tail of _value
inline double vf_logistic(double z) {
    if (z > 30) return 1.0;
    if (z < -30) return 0.0;
    volatile double e = std::exp(-z);
    return 1.0 / (1.0 + e);
}

// ------------------------------------------------------------------ search switches (Python P op_*/roll_*)
struct SP {
    // opening (r2_opening); final settings: op=1, op_set=4, op_nopp=3, op_mode=1, op_margin=0.1, op_budget=1.5
    double op = 1, op_T = 30, op_H = 30, op_set = 4, op_nopp = 3, op_mode = 1, op_rule = 0.5, op_margin = 0.1,
           op_avg = 1, op_budget = 1.5, op_partial = 1, op_force = -1, op_debug = 0;
    // rollout (A53)
    double roll = 1, roll_h = 6, roll_from = 2, roll_to = 158, roll_budget = 0.15, roll_margin = 0.0, roll_opp = 2,
           roll_ncand = 3, roll_gc = 1;
    double vf2_roll = 0, vf2_op = 0;   // cpp_vf (a6): value function v2 (vf2.hpp) in rollouts / opening; 0 = a5
    double vf2_avg = 0;                // cpp_vf (a6): rollout leaf value = mean over the last N simulated states; <=1 = a5
    bool set(const std::string& k, double v) {
#define A4_SP(name) \
    if (k == #name) { name = v; return true; }
        A4_SP(op) A4_SP(op_T) A4_SP(op_H) A4_SP(op_set) A4_SP(op_nopp) A4_SP(op_mode) A4_SP(op_rule) A4_SP(op_margin)
        A4_SP(op_avg) A4_SP(op_budget) A4_SP(op_partial) A4_SP(op_force) A4_SP(op_debug)
        A4_SP(roll) A4_SP(roll_h) A4_SP(roll_from) A4_SP(roll_to) A4_SP(roll_budget) A4_SP(roll_margin)
        A4_SP(roll_opp) A4_SP(roll_ncand) A4_SP(roll_gc)
        A4_SP(vf2_roll) A4_SP(vf2_op) A4_SP(vf2_avg)
#undef A4_SP
        return false;
    }
};

using Clock = std::chrono::steady_clock;
inline double secs_since(Clock::time_point t0) {
    return std::chrono::duration<double>(Clock::now() - t0).count();
}
struct Timeout {};

}  // namespace srch
}  // namespace a4
