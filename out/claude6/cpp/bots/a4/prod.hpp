// cpp/bots/a4/prod.hpp — a8 track `prod` (9/29 night): future production capacity in the search value function.
// Included by search.hpp (before value()).  All switches default OFF: the bot is then exactly a7.
//
// Evidence (a7 22:00 leaderboard, test/0929_2200_a7_all/): income and spending are equal to turn 40 even in losses;
// losses are decided by who holds the economic engine (our ENG 15-41 turns vs their 65-94, HALL 30-90 vs 81-161).
// Rules: income per turn = 10 + 2 * HALLs owned; warrior cost = 3, or 2 with >= 1 ENG (2 ENGs are still 2).
// Combat cancels 1:1, so the warrior gap is the cumulative production gap.  The learned VF (search_tables VF_W,
// 6 linear features) adds ENG / HALL counts linearly, ignoring that their worth scales with the remaining turns R
// and with each other (production = income / cost).
//
// Term (added to the logistic VF's linear predictor z, before the logistic):
//     dprod = R * [ (10 + 2 * HALL_me) / cost_me - (10 + 2 * HALL_op) / cost_op ]   (warriors over the rest of the game)
//     z    += vfp * w_W(R) * dprod
// w_W(R) = the VF's own per-warrior weight in the remaining-turns bucket, so vfp is the fraction of the future
// production gap that counts as warriors on the board now.  With the VF's existing W-difference term the sum is the
// logit of a "future army" difference  w_W * (W_me - W_op + vfp * dprod).
//
// Switches (Bot::apply "k=v"):
//   vfp=X       weight in the rollout value (every rollout leaf, sc=1 path included); 0 = a7
//   vfp_op=X    weight in the turn-1 opening search value (op_search leaves at op_H = 30); 0 = a7
//   vfp_h=N     cap R at N turns (ownership is not permanent); 0 = no cap (R = remaining turns)
//   vfp_rep=1   replace the VF's linear ENG / HALL terms by the production term (default 0: add on top)
#pragma once
#include <algorithm>
#include <string>

#include "cpp/bots/a4/search_tables.hpp"

namespace a4 {
namespace srch {

struct ProdSP {
    double vfp = 0, vfp_op = 0, vfp_h = 0, vfp_rep = 0;
    bool set(const std::string& k, double v) {
#define A4_PD(name) \
    if (k == #name) { name = v; return true; }
        A4_PD(vfp) A4_PD(vfp_op) A4_PD(vfp_h) A4_PD(vfp_rep)
#undef A4_PD
        return false;
    }
};

namespace prod {

// the weight in force for the current phase (thread_local like vf2_mode / econ::vf_eng_k): the Bot sets it at the
// start of every decide() (rollout: vfp) and swaps in vfp_op for the opening search.
inline thread_local double k = 0;
inline thread_local double h = 0;
inline thread_local double rep = 0;

// set the phase weight for a scope, restoring the previous one on exit
struct Scope {
    double ok, oh, orep;
    Scope(double k1, double h1, double r1) : ok(k), oh(h), orep(rep) { k = k1; h = h1; rep = r1; }
    ~Scope() { k = ok; h = oh; rep = orep; }
};

// warriors produced per turn: income / warrior cost
inline double rate(double eng, double hall) { return (10.0 + 2.0 * hall) / (eng >= 1.0 ? 2.0 : 3.0); }

// z increment.  f[t] = {score, ENG, HALL, W, F, res} of team t; d = f[me] - f[op] after vf_eng (as fed to vf_linear)
inline double term(const double f[2][6], const double d[6], int me, int rem) {
    int r = 0;
    while (r < 4 && rem > VF_HI[r]) r++;
    const double* w = VF_W[r];
    const int op = 1 - me;
    const double R = h > 0 ? std::min(double(rem), h) : double(rem);
    const double dprod = R * (rate(f[me][1], f[me][2]) - rate(f[op][1], f[op][2]));
    double z = k * w[4] * dprod;
    if (rep != 0) z -= w[2] * d[1] + w[3] * d[2];
    return z;
}

}  // namespace prod
}  // namespace srch
}  // namespace a4
