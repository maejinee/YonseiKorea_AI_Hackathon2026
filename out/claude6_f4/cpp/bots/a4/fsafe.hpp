// cpp/bots/a4/fsafe.hpp — a9 track `fsafe` (9/30): flag-unit (F) survival and routing.
// Included by params_list.hpp (A4_FSAFE_PARAMS appended to A4_PARAM_LIST) and used by policy.hpp flag planning /
// finalize through one-line, switch-guarded hooks.  All switches default OFF: the bot is then exactly a7.
//
// Evidence (cpp/fsafe/fdeath.cpp, a7 as served vs x7c, 20 games): our F die 7.2 / game (x7c 6.1); 87% on route cells,
// 89% without escort; 94% at a point where NO option (stay / 4 steps) was ex-ante safe by the policy's own count
// (our arriving W >= enemy W within 1 + spawn), and 33% walked onto a cell where an enemy W was already standing.
// In that "no safe option" branch (finalize `unsafe_none`) a7 picks min(eW1 - w_arr) then nearest to base: a standing
// enemy W on the cell counts the same as one that would have to step in.
//
// Switches (policy Params, "k=v"):
//   fs_occ=X   no-safe-option choice by risk = fs_occ * enemy W standing on the cell + fs_adj * the rest of eW1 (enemy W
//              that must step in, + spawn / tele potential) - our W arriving; ties: nearest to base, then nk (a7 order).
//              0 = a7 (eW1 - w_arr).
//   fs_adj=X   weight of the stepping-in threat in fs_occ's risk (default 0.5).
//   fs_q=X     flag-specific warrior need (finalize safe() and the flag-escort urgent task): our W arriving must cover
//              ceil(fs_q * eW1) (min 1) instead of all eW1 enemy W that could step in (a7 need_of = ceil(0.99 * eW1)).
//              Measured: an enemy W next to our flag steps onto it ~35% of the time, stays ~50%; 58-65% of our flag deaths
//              had exactly one threatening W and 77-84% had none of our W within 1, so a partial escort looked cheap.
// Results (9/30 04:00, fdeath vs x7c / x7b, seeds 670500-670519, a7 as served; F deaths per game, our captures):
//   a7                     7.2 / 8.2   caps 26.3 / 25.5
//   fs_occ=1 (fs_adj 0.5)  7.3 / 7.95  caps 26.8 / 25.1   walk-ins 33->24% / 49->26%, but the W then step in instead;
//                          paired on REG6 (670600-670649, n=366): -0.016 +-0.037 -> null
//   fs_q=0.5               8.0 (x7c)   caps 21.9          worse: partial escorts get overwhelmed -> rejected
//   (trap=2&trap_m=-1)     6.85 (x7c)  caps 24.9          fewer deaths, but passive
// Conclusion: flag deaths are the price of activity against W-heavy opponents; local dodging does not change them.
#pragma once
#include <array>

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_FSAFE_PARAMS(X) \
    X(fs_occ, 0, 0) \
    X(fs_adj, 0.5, 0.5) \
    X(fs_q, 0, 0)

namespace a4 {
namespace fsafe {

// finalize `unsafe_none`: the least risky of opts[0..no) (stay + passable neighbours).
// eW = enemy W on the cell now, eW1 = enemy W that can be on the cell after the move (policy threat map),
// w_arr = our W arriving there (planned), D = BFS distance, nk = tie order.
template <class PP, class DF>
inline int pick_trapped(const PP& P, const int* opts, int no, int base, const int* eW, const int* eW1, const int* w_arr,
                        const int16_t* nk, DF D) {
    int best = opts[0];
    double br = 0;
    int bd = 0, bn = 0;
    for (int x = 0; x < no; x++) {
        const int k = opts[x];
        const double r = P.fs_occ * double(eW[k]) + P.fs_adj * double(eW1[k] - eW[k]) - double(w_arr[k]);
        const int d = D(k, base), n = nk[k];
        if (x == 0 || r < br || (r == br && (d < bd || (d == bd && n < bn)))) {
            best = k;
            br = r;
            bd = d;
            bn = n;
        }
    }
    return best;
}

// fs_q: flag-specific need for e enemy W that could reach the cell
inline int fneed(double q, int e) {
    if (e <= 0) return 0;
    int n = int(double(e) * q + 0.999);
    return n < 1 ? 1 : n;
}

}  // namespace fsafe
}  // namespace a4
