// cpp/bots/a4/budget.hpp — a7 server-speed track: deterministic work budget, anytime rollout, time dilation.
// Included by search.hpp before scale.hpp.  All switches default OFF: the bot is then exactly a5 (the only
// always-on part is the work counter itself, which never changes a decision).
//
// Why: the platform server runs our binary ~10x slower than our machines.  a5's rollout guard (roll_budget
// 0.15 s) then throws the whole search away and plays the base move on ~17% of turns (27% in a long game).
//
// Switches (Bot::apply "k=v"):
//   roll_work=N   cap the rollout at N simulated engine turns per decision (0 = off).  Counted: every
//                 eng::run_turn inside the rollout simulations (the first, fixed step of a (candidate, model)
//                 pair included).  Checked exactly where the time guard is checked (before each pair and before
//                 each simulated turn), so "work >= N" behaves like "time > roll_budget": without roll_any the
//                 bot plays the base move (= a5's abort), with roll_any it plays the best completed candidate.
//                 Load-independent: the same state gives the same move on any machine.
//   op_work=N     cap the opening search (turn 1) at N simulated engine turns (0 = off); exceeding it acts like
//                 op_budget running out (op_partial keeps the best candidate that already passed the gate).
//   roll_any=1    anytime rollout: when a guard fires (work or time), play the best candidate among those whose
//                 every opponent model is done, if it beats the base by roll_margin (the base is always
//                 evaluated first); a partially evaluated candidate is discarded.  0 = a5 (play the base move).
//   roll_order=1  evaluate candidates base first, then by past pick count (st_pick, descending; ties keep the
//                 generation order).  With a complete search the decision is unchanged (the argmax is taken in
//                 generation order); it only matters when a guard truncates the search.
//   roll_prune=1  exact maximin pruning: stop simulating a candidate as soon as its running minimum over the
//                 opponent models can no longer be played (<= base + roll_margin, or < the best completed
//                 candidate).  Same decision as the full search, less work (a6 path: only with sc_rho=1).
//                 roll_prune=2 also evaluates the opponent models most often giving the minimum first.
//   slowx=F       multiply every measured elapsed time by F before comparing it with roll_budget / op_budget
//                 (time dilation; cross-check only: it is load-dependent).  1 = a5.
//
// Server emulation for evaluation (recommended; deterministic, load-independent, no slowdown): add to BOTH arms
//     roll_budget=100&op_budget=100&pguard=0&srv_work=200&srv_jit=70&srv_opw=1100
// (relaxed wall clock + the server's guard emulated in work units, see below).  a5 as it plays on the server is
// `cpp:a4?xs=2&op_nopp=4&fp=0` + that string.  Calibration (9/29 10:00 replays, cpp/tests/pov_to_trace.py +
// cpp/tests/srv_replay.cpp): the replay reproduces all 286 server command blocks; server ms ~ 17 + 10.9 x
// Studio-local ms (~0.5-0.7 ms per simulated turn on the server, 0.05 ms on the M4 Max).
//
// Results (9/29, dev seeds, K side, vs a5-as-served = a5 + the emulation string; details in cpp/search_NOTES.md):
//   a6 search + roll_any=1&roll_order=1&roll_prune=2 + roll_budget=0.18 (emulated srv_work=240&srv_jit=84):
//     broad pool 8 +0.076 +-0.018 (n=1600), strong pool (cpp/sel/a7strong.txt) +0.300 +-0.047 (n=500).
//   the same with the 0.15 s guard +0.070 (broad); with roll_work=180 (0.15 s guard) +0.067 (broad), +0.238 (strong).
//   a5 with unlimited time vs a5-as-served: +0.077 (screen, n=480): the server truncation alone costs a5 ~0.08.
// Guard scaling for the emulation: srv_work / srv_jit scale linearly with roll_budget (0.18 s -> 240/84, 0.20 s ->
// 267/93); srv_opw with op_budget (1.5 s -> 1100, 2.0 s -> 1467).
#pragma once
#include <algorithm>
#include <cstdint>
#include <string>

namespace a4 {
namespace srch {

struct BudgetSP {
    double roll_work = 0, op_work = 0, roll_any = 0, roll_order = 0, slowx = 1, roll_prune = 0;
    double srv_work = 0, srv_jit = 0, srv_opw = 0;   // server emulation (see below); 0 = off
    bool set(const std::string& k, double v) {
#define A4_BG(name) \
    if (k == #name) { name = v; return true; }
        A4_BG(roll_work) A4_BG(op_work) A4_BG(roll_any) A4_BG(roll_order) A4_BG(slowx) A4_BG(roll_prune)
        A4_BG(srv_work) A4_BG(srv_jit) A4_BG(srv_opw)
#undef A4_BG
        return false;
    }
};

// Server emulation (evaluation only, not for the submission): the platform's 0.15 s rollout guard fires after
// roughly 160-240 simulated turns (P(fire) ~0.15 / 0.37 / 0.7 at 160 / 200 / 240 turns, never at <= 154,
// measured on the 9/29 replays; srv_work=200&srv_jit=70 reproduces the server's 23 base-move turns exactly).  srv_work=N&srv_jit=J emulates it as a per-decision work threshold N + J*(2u-1), u in [0,1) a hash
// of the observed state (deterministic, load-independent).  When it is reached the bot reacts exactly as to its
// time guard (base move; best completed candidate with roll_any=1).  srv_opw=N does the same for the opening
// (fixed threshold).  The effective cap is min(roll_work, server threshold).
inline double bg_hash01(const p::View& v) {
    uint64_t h = 0x9E3779B97F4A7C15ull ^ uint64_t(v.turn) * 0x100000001B3ull;
    auto mix = [&](uint64_t x) {
        h ^= x + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        h ^= h >> 31;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 29;
    };
    mix(uint64_t(v.my_resource));
    mix(uint64_t(v.opp_resource));
    for (const auto& u : v.units) mix(uint64_t(u.x) | uint64_t(u.y) << 8 | uint64_t(u.count) << 16 | uint64_t(u.kind.empty() ? 0 : u.kind[0]) << 40 | uint64_t(u.team.empty() ? 0 : u.team[0]) << 48);
    return double(h >> 11) * (1.0 / 9007199254740992.0);
}
inline double bg_cap(const BudgetSP& B, const p::View& v) {
    double cap = B.roll_work > 0 ? B.roll_work : 0;
    if (B.srv_work > 0) {
        double t = B.srv_work + B.srv_jit * (2.0 * bg_hash01(v) - 1.0);
        if (t < 1) t = 1;
        cap = cap > 0 ? std::min(cap, t) : t;
    }
    return cap;
}
inline double bg_opcap(const BudgetSP& B) {
    double cap = B.op_work > 0 ? B.op_work : 0;
    if (B.srv_opw > 0) cap = cap > 0 ? std::min(cap, B.srv_opw) : B.srv_opw;
    return cap;
}

// Guard for the rollout / opening: time (scaled by slowx) or work over its cap.  With the defaults this is
// exactly `secs_since(t0) > budget` (x * 1.0 == x).
inline bool bg_over(const BudgetSP& B, Clock::time_point t0, double budget, long long work, double work_cap) {
    if (work_cap > 0 && double(work) >= work_cap) return true;
    return secs_since(t0) * B.slowx > budget;
}

}  // namespace srch
}  // namespace a4
