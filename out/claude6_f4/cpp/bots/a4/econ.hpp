// cpp/bots/a4/econ.hpp — economy-protection rules for the a4 base policy (agent a7 econ; all switches default OFF).
//
// Diagnosis (test/0929_1000_lost + local a5-as-K losses vs opp_mcts / opp_planner / a6): games are even at turn
// 20; the warrior gap that follows comes almost entirely from the ENG discount (and HALL income).  Our ENG is
// lost to a local mass or to a flag that walks onto an empty ENG cell while most of our army is elsewhere
// (median ~15-25% of our warriors within 4 steps).  Combat trades 1:1, so the ENG discount (3 -> 2 per warrior)
// decides the production race.
//
// es (econ shield): for each ENG we own (es>=2: also HALL) that an enemy flag can reach within es_h turns
// (enemy flags, plus enemy spawn points when the opponent can afford a flag), make our warriors dominate at every
// radius d = 1..min(es_h, tF + es_x): our warriors committed to the building >= enemy warriors within d (incl.
// what the opponent can spawn within reach) + 1, pulling only warriors within d so that they arrive in time.
// Tie rule: equal numbers let an escorted enemy flag survive and neutralize, hence the +1.  Runs before
// keyguard / urgent, i.e. with the highest warrior priority.
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

namespace a4 {
namespace econ {

// vf_eng (search value, default 1 = a5): multiplier on the ENG-count difference in the rollout / opening value
// function.  The learned VF values one ENG at ~7 warriors; mechanically the discount is worth ~R/2 warriors over
// the R remaining turns.  thread_local like vf2_mode: every a4::Bot sets it at the start of its decide().
inline thread_local double vf_eng_k = 1.0;

template <class TypF, class TEnemyF, class EWithinF, class TakeF, class KeepF>
inline void shield(int mode, int h, int x, const std::vector<int>& owned, const int16_t* nk, const int* committed,
                   int t_eng, int t_hall, TypF typ, TEnemyF t_enemy, EWithinF eW_within, TakeF take_near, KeepF keep_val) {
    struct E { int tF; double nv; int nkv, i; };
    std::vector<E> v;
    for (int i : owned) {
        int t = typ(i);
        if (!(t == t_eng || (mode >= 2 && t == t_hall))) continue;
        int tF = t_enemy(i);
        if (tF > h) continue;
        v.push_back(E{tF, -keep_val(i), int(nk[i]), i});
    }
    std::sort(v.begin(), v.end(), [](const E& a, const E& b) {
        if (a.tF != b.tF) return a.tF < b.tF;
        if (a.nv != b.nv) return a.nv < b.nv;
        return a.nkv < b.nkv;
    });
    for (const auto& e : v) {
        int H = std::min(h, std::max(1, e.tF + x));
        for (int d = 1; d <= H; d++) {
            int need = eW_within(e.i, double(d)) + 1 - committed[e.i];
            if (need > 0) take_near(e.i, need, double(d), true);
        }
    }
}

}  // namespace econ
}  // namespace a4
