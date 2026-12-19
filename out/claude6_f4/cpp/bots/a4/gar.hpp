// cpp/bots/a4/gar.hpp — a9 track `gar` (army allocation): threat-based dynamic econ garrisons.  All switches default
// OFF: the bot is then exactly a7.  Included by params_list.hpp (the parameter list) and so by policy.hpp.
//
// Evidence (base7, strategies/19-a8-loop.md): a regression over 26k CEM games around a7 says the static econ garrison
// wastes warriors: lower econ_gar_f (t -4.4), garrison_hot=0 (t -3.1), econ_gar_r 5->4 (t -2.3); REG6 (a8 candidate)
// = a7 + f_cap_early=6&garrison_hot=0&econ_gar_r=4&econ_gar_f=0.11&late_att=0.4 gained +0.061 (n=1680).
// a7's econ garrison is threat-agnostic: every ENG / HALL with expo <= econ_gar_r (expo = distance to an enemy spawn,
// or to an enemy flag + 1) keeps max(econ_gar | hall_gar, econ_gar_f * ALL enemy warriors) warriors, pulled from up to
// gar_md cells away, wherever the enemy army actually is.  A building is lost only to enemy FLAGS, and holding it needs
// our warriors on it >= the enemy warriors arriving + 1 (combat cancels 1:1), so the right size depends on the enemy
// warriors that can reach THAT building, and on whether an enemy flag can get there at all.
//
// Switches (a4::Params, "k=v"; they also reach the rollout candidates and the P-based opponent models):
//   gar=1   release: an econ building no enemy flag can reach within gar_k turns keeps min(static, gar_min);
//           otherwise the a7 static size
//   gar=2   threat-sized: unreachable -> min(static, gar_min); otherwise max(gar_min, thr + gar_add), capped by gar_cap
//           (> 0), where thr = enemy warriors within gar_tr of the building (including the ones the enemy can spawn
//           at its base / hospitals this turn, as in eW_within); can exceed the static size (concentrates on threats)
//   gar=3   capped: unreachable -> min(static, gar_min); otherwise min(static, max(gar_min, thr + gar_add))
//   gar_k (5)  flag-reach horizon in turns: t_enemy = min distance of an enemy flag, or of an enemy spawn when the
//              enemy can afford a flag
//   gar_tr (3) threat radius for thr;  gar_add (1);  gar_cap (0 = none);  gar_min (0)
#pragma once
#include <algorithm>

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_GAR_PARAMS(X) \
    X(gar, 0, 0) \
    X(gar_k, 5, 5) \
    X(gar_tr, 3, 3) \
    X(gar_add, 1, 1) \
    X(gar_cap, 0, 0) \
    X(gar_min, 0, 0)

namespace a4 {

// econ garrison size of one ENG / HALL (policy garrison section, only when P.gar != 0).
//   stat = the a7 static size max(econ_gar | hall_gar, int(econ_gar_f * total enemy warriors))
//   t_en = turns until an enemy flag can stand on it;  thr = enemy warriors within gar_tr (incl. spawnable)
template <class PP>
inline int gar_econ(const PP& P, int stat, int t_en, int thr) {
    const int lo = int(P.gar_min);
    if (double(t_en) > P.gar_k) return std::min(stat, lo);
    if (P.gar == 1) return stat;
    int need = std::max(lo, thr + int(P.gar_add));
    if (P.gar_cap > 0) need = std::min(need, int(P.gar_cap));
    if (P.gar == 3) return std::min(stat, need);
    return need;
}

}  // namespace a4
