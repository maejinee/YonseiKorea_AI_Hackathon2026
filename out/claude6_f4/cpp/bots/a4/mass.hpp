// cpp/bots/a4/mass.hpp — a8 track `mass`: adapt production to mass-warrior openings (all switches default OFF = a7).
// Included by policy.hpp (after params_list.hpp).  Templates on the parameter type so it needs no a4::Params yet.
//
// Evidence (22:00 leaderboard): all 3 a7 losses were against warrior-heavy openers (turn 10: their F4-5 vs our F7-8,
// W +5-10); they won the ENG race and snowballed (combat cancels 1:1, so an early production gap persists).
//
// Switches (a4::Params, "k=v"):
//   mass=1        flag cap follows the enemy: while the enemy leads in warriors (total eW >= total myW + mass_m) and
//                 turn <= mass_t, want_f = min(want_f, max(mass_min, enemy flags + mass_add)); the savings become
//                 warriors (the spawn code spends the rest of the budget on W).  Stateless, reacts from turn 2.
//   mass_t, mass_m, mass_add, mass_min   (defaults 30, 1, 1, 3)
//   mass_k=K      (hysteresis, 0 = off) the cap also holds while we already have >= K more flags than the enemy
//                 (without it the cap lifts as soon as our warriors catch up, and we refill to f_cap)
//   mass_opp=1    rollout opponent-model pool (sc=1) gains a mass-warrior model (appended, HBA ranks it like the rest)
//   op_mass=1     turn-1 opening search gains the same mass-warrior model (appended to the op_nopp models)
#pragma once
#include <algorithm>

namespace a4 {

// flag cap of the mass rule (policy spawn section).  ef_tot = enemy flags on the board.
template <class PP>
inline int mass_want_f(const PP& P, int want_f, int turn, int ef_tot, int total_eW, int total_myW, int nflags) {
    if (P.mass == 0 || double(turn) > P.mass_t) return want_f;
    const bool lead = double(total_eW) >= double(total_myW) + P.mass_m;
    const bool few = P.mass_k > 0 && double(ef_tot) <= double(nflags) - P.mass_k;   // hysteresis: already >= k flags ahead
    if (!lead && !few) return want_f;
    const int cap = std::max(int(P.mass_min), ef_tot + int(P.mass_add));
    return std::min(want_f, cap);
}

// the mass-warrior opponent model (rollout pool with mass_opp=1, opening models with op_mass=1): few flags, warriors,
// aggressive toward enemy clumps, ENG first.
template <class PP>
inline void mass_model(PP& q) {
    q.f_cap_early = 4;
    q.f_cap_mid = 3;
    q.f_cap_late = 3;
    q.early_turn = 14;
    q.s_enemyb = 0.9;
    q.s_chase = 3.5;
    q.late_att = 1.0;
    q.econ_gar = 5;
    q.hall_gar = 5;
    q.eng_gain = 80.0;
    q.eng_deny = 45.0;
    q.mass = 0;
    q.mass_opp = 0;
    q.op_mass = 0;
}

}  // namespace a4
