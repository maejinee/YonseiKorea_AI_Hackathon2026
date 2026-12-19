// cpp/bots/a4/end.hpp — a9 track `end` (9/30): the last turns of the game (close games at turn 160) and tie-breakers.
// Included by search.hpp (before value()).  All switches default OFF: the bot is then exactly a7.
//
// Game end (RULES.md §8): instant (enemy score 0 and ours > half the map total), else at turn 160: owned score sum ->
// cumulative occupation-turns (true scores) -> surviving army value (F 5 / W 3 / S 2) -> draw.
// a7's rollout (roll_h = 8) reaches turn 160 from turn 153 on; there value() returns the bare outcome 1 / 0.5 / 0, so
// when every candidate wins (or every one loses) against the models the search is blind.  roll_to = 158 also skips
// turns 159-160.  The simulation state starts with occupation 0, so a simulated score tie is decided by the few
// simulated turns only.
//
// Switches (Bot::apply "k=v"):
//   en_tv=E     terminal value shaping: a rollout that reaches turn 160 is valued (1 - E) * outcome + E * logistic(margin
//               / en_tvs) (outcome 1 / 0.5 / 0; margin = our simulated score minus theirs), so candidates stay ranked by
//               margin when they all win or all lose against the models.  Instant results stay 1 / 0.  0 = a7.
//   en_tvs=S    margin scale of en_tv (default 3 = one plaza).
//   en_tvw=1    en_tv shapes only simulated draws / losses; a simulated win stays 1 (no margin chasing when winning).
//   en_pl=1     PLACEBO for en_tv (with en_tv=0): finished rollouts get a +-5e-7 pseudo-random tie-break from the final
//               scores (no game meaning), so it changes the same late decisions at random: the chance baseline.
//   en_occ=1    seed every rollout state with the estimated cumulative occupation-turns of both teams (ownership seen
//               each turn x the simulation's building scores), so a simulated score tie at 160 is broken as the engine does.
//   en_last=1   also search turns 159 and 160 (= roll_to=160&roll_last=1 of srv2).
//   en_n=N      endgame window: en_h / en_dp act only when rem = 160 - turn <= N.
//   en_h=1      (window) the rollout horizon reaches turn 160: roll_h = max(roll_h, rem + 1).
//   en_dp=M     (window) deepening over up to M opponent models (srv2 dp=1&dp_max=M) inside the window only.
//   en_cm=K     (window) plan-level candidates: each candidate's parameters are followed for K simulated turns (sc_commit;
//               K >= 99: to turn 160), with srv2 kdedup=1 (identical first moves dropped).
//   en_spend=1  turn 160: money the final move leaves unspent (beyond every possible capture cost) buys scouts
//               (army-value tie-break; money has no value at the end).  (end2.hpp)
//   en_fts=1    final-turn solver (turn 160, end2.hpp): hill-climb our F / W moves near buildings against the en_fts_k
//               best-predicting pool models' commands + a greedy final-turn attacker (en_fts_g=1), maximin of the final
//               result (outcome, margin); en_fts_n = max evaluations, en_fts_wc = work units per engine step.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

#include "cpp/core/engine.hpp"

namespace a4 {
namespace srch {

struct EndSP {
    double en_tv = 0, en_tvs = 3, en_occ = 0, en_last = 0, en_n = 0, en_h = 0, en_dp = 0, en_spend = 0;
    double en_fts = 0, en_fts_n = 200, en_fts_k = 4, en_fts_wc = 0.25, en_fts_g = 1, en_fts_n2 = 60;   // final-turn solver (end2.hpp)
    double en_tvw = 0;  // 1: en_tv shapes only draws / losses (a simulated win stays 1)
    double en_cm = 0;   // (window) commit: candidates' parameters followed for en_cm simulated turns (>= 99: to the end), kdedup
    double en_pl = 0;   // placebo: breaks exact ties of finished rollouts pseudo-randomly (chance baseline for en_tv)
    bool set(const std::string& k, double v) {
#define A4_EN(name) \
    if (k == #name) { name = v; return true; }
        A4_EN(en_tv) A4_EN(en_tvs) A4_EN(en_occ) A4_EN(en_last) A4_EN(en_n) A4_EN(en_h) A4_EN(en_dp) A4_EN(en_spend)
        A4_EN(en_fts) A4_EN(en_fts_n) A4_EN(en_fts_k) A4_EN(en_fts_wc) A4_EN(en_fts_g) A4_EN(en_fts_n2) A4_EN(en_pl) A4_EN(en_cm) A4_EN(en_tvw)
#undef A4_EN
        return false;
    }
};

struct EndState {
    std::vector<std::array<int8_t, eng::MAXB>> hist;         // en_occ: building owners seen at turns 2..t (state after t-1)
    int hist_turn = -1;
    long long st_spend = 0, st_win = 0;                      // diagnostics
    std::vector<std::vector<std::string>> mcmds;             // en_fts: this turn's pool-model commands (enemy side)
    std::vector<int> mids;                                   // en_fts: their pool indices
    int m_turn = -1;
    long long st_fts = 0, st_fts_sw = 0, st_fts_ev = 0;      // diagnostics: solver runs / switched / evaluations
};

namespace en {
// terminal-value weight / scale in force (thread_local like prod::k): set by Bot::decide every turn
inline thread_local double tv = 0;
inline thread_local double tvs = 3;
inline thread_local double pl = 0;   // en_pl placebo
inline thread_local double tvw = 0;  // en_tvw

// value of a finished rollout (res = the engine result), me = team index
inline double term(const eng::Result& r, int me) {
    const double o = r.winner == me ? 1.0 : (r.winner == 2 ? 0.5 : 0.0);
    if (pl != 0 && tv == 0) {   // placebo: a tie-break with no game meaning (hash of the final scores and turn)
        uint64_t h = uint64_t(r.score[0] * 4) * 0x9E3779B97F4A7C15ull ^ uint64_t(r.score[1] * 4 + 7) * 0xBF58476D1CE4E5B9ull ^ uint64_t(r.turns);
        h ^= h >> 31;
        h *= 0x94D049BB133111EBull;
        h ^= h >> 29;
        return o + 1e-6 * (double(h >> 11) * (1.0 / 9007199254740992.0) - 0.5);
    }
    if (r.reason == eng::R_INSTANT || (tvw != 0 && o == 1.0)) return o;
    const double m = r.score[me] - r.score[1 - me];
    return (1.0 - tv) * o + tv / (1.0 + std::exp(-m / tvs));
}
}  // namespace en

// per turn, before the search (Bot::decide): phase switches for the endgame window.  Search settings are only changed
// inside the window (which lasts to the end once entered), so other tracks' per-turn settings are left alone before it.
template <class B>
inline void en_turn(B& bot, const p::View& view) {
    const EndSP& E = bot.EN;
    EndState& Z = bot.ENS;
    en::tv = E.en_tv;
    en::tvs = E.en_tvs > 0 ? E.en_tvs : 3.0;
    en::pl = E.en_pl;
    en::tvw = E.en_tvw;
    if (E.en_last != 0) {
        bot.S.roll_to = 160;
        bot.V.roll_last = 1;
    }
    const int rem = 160 - view.turn;
    if (!(E.en_n > 0 && rem <= E.en_n)) return;
    Z.st_win++;
    if (E.en_h != 0) bot.S.roll_h = std::max(bot.S.roll_h, double(rem + 1));
    if (E.en_dp > 0) {
        bot.V.dp = 1;
        bot.V.dp_max = E.en_dp;
    }
    if (E.en_cm > 0) {
        bot.X.sc_commit = E.en_cm >= 99 ? double(rem + 1) : E.en_cm;
        bot.V.kdedup = 1;
    }
}

// the rollout start state (scale_roll): with en_occ, record this turn's owners and seed the occupation-turns
template <class B>
inline eng::State en_s0(B& bot, eng::State s, int turn) {
    EndState& Z = bot.ENS;
    const eng::Map& m = *s.m;
    if (turn >= 2 && turn != Z.hist_turn) {   // always recorded (no effect on any decision; lets a forked game switch en_occ on)
        std::array<int8_t, eng::MAXB> a{};
        for (int i = 0; i < m.nb && i < eng::MAXB; i++) a[i] = s.owner[i];
        Z.hist.push_back(a);
        Z.hist_turn = turn;
    }
    if (bot.EN.en_occ == 0) return s;
    double occ[2] = {0, 0};
    for (const auto& a : Z.hist)
        for (int i = 0; i < m.nb && i < eng::MAXB; i++)
            if (a[i] == 0 || a[i] == 1) occ[a[i]] += m.bscore[i];
    s.occ[0] = occ[0];
    s.occ[1] = occ[1];
    return s;
}

// scale_roll (en_fts): keep this turn's pool-model commands for the final-turn solver (end2.hpp)
template <class B, class V>
inline void en_keep(B& bot, const V& opp_all, int turn) {
    EndState& Z = bot.ENS;
    Z.mcmds.clear();
    Z.mids.clear();
    for (const auto& o : opp_all) {
        Z.mcmds.push_back(o.cm);
        Z.mids.push_back(o.mi);
    }
    Z.m_turn = turn;
}

}  // namespace srch
}  // namespace a4
