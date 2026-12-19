// cpp/bots/a4/srv2.hpp — a8 srv2 track (9/29 night): stronger search inside the server budget.
// Included by search.hpp (after budget.hpp).  All switches default OFF: the bot is then exactly a7.
//
// Switches (Bot::apply "k=v"):
//   roll_last=1   (claude3) the rollout guard `rem < 1` becomes `rem < 0`, so with roll_to=160 the last turn (turn
//                 160) is searched too (the default roll_to=158 still skips turns 159-160; use roll_to=160).
//   pr_mix=1      (claude3) exact pruning for the mixed decision value sc_rho < 1 (a6 path, with roll_prune != 0):
//                 an unevaluated model counts as value 1 in the weighted mean, the running minimum bounds the min,
//                 so a candidate whose upper bound cannot beat base + threshold / the best completed one is cut.
//                 Same decision as the full search, less work.  (a7's roll_prune only prunes when sc_rho == 1.)
//   dp=1          budget-adaptive deepening over opponent models (a6 path): after the normal search (roll_opp
//                 models) completes, run it again with roll_opp+1, +2, ... up to dp_max HBA-ranked models
//                 (values already computed are reused, the same exact pruning is applied).  A pass that the
//                 guard cuts is discarded and the last complete pass decides; so dp only adds work on turns that
//                 have budget left and never changes a truncated turn.
//   dp_max=N      maximum number of opponent models for dp (default 4).
//   dv=1          deep verification (a6 path): after the search (and dp), the base and the dv_k (default 2) best
//                 candidates are evaluated again with horizon dv_h (default 16) against the same models (exact pruning);
//                 the decision is then taken among them only.  dv_gate=1: verify only candidates that already beat the
//                 base (the long horizon can only veto a switch).  A pass cut by the guard is discarded.
//   cv_att / cv_diag / cv_rho / cv_te / cv_r / cv_fg: a9 converge v1c attacker model, see cvatt.hpp.
//   kdedup=1      with sc_commit=K > 1, still drop candidates whose first-turn commands equal an earlier one (a6/a7 keep
//                 them because their simulated follow-up differs); keeps the work of K > 1 at the K = 1 level.
#pragma once
#include <algorithm>
#include <string>
#include <vector>

namespace a4 {
namespace srch {

struct Srv2SP {
    double roll_last = 0, pr_mix = 0, dp = 0, dp_max = 4, dv = 0, dv_k = 2, dv_h = 16, dv_gate = 0, kdedup = 0;
    double cv_att = 0, cv_diag = 0, cv_rho = 0.5, cv_te = 3, cv_r = 5, cv_fg = 1, cv_atg = 0;   // a9 converge v1c (cvatt.hpp)
    int att_fix = -1;                           // v1c: the trigger building (fallback target in the rollouts)
    int last_trig = -1, last_vi = -2;           // diagnostics (cv_att / cv_diag): target building index, picked variant
    long long st_att = 0, st_attp = 0;          // diagnostics: triggered turns, completed attacker passes
    long long st_dp[8] = {0, 0, 0, 0, 0, 0, 0, 0};   // diagnostics: dp passes completed with k extra models
    long long st_dv = 0;                              // diagnostics: completed dv passes
    bool set(const std::string& k, double v) {
#define A4_S2(name) \
    if (k == #name) { name = v; return true; }
        A4_S2(roll_last) A4_S2(pr_mix) A4_S2(dp) A4_S2(dp_max) A4_S2(dv) A4_S2(dv_k) A4_S2(dv_h) A4_S2(dv_gate) A4_S2(kdedup)
        A4_S2(cv_att) A4_S2(cv_diag) A4_S2(cv_rho) A4_S2(cv_te) A4_S2(cv_r) A4_S2(cv_fg) A4_S2(cv_atg)
#undef A4_S2
        return false;
    }
    int rem_min() const { return roll_last != 0 ? 0 : 1; }   // rollout needs rem >= rem_min() (a7: 1)
};

// mixed decision value (scale.hpp score): (1 - rho) * weighted mean + rho * min; v[j] > 1.5 = not evaluated
inline double s2_mix(const std::vector<double>& v, const std::vector<double>& w, double rho) {
    double mn = 2.0, mw = 0.0;
    for (size_t j = 0; j < v.size(); j++) {
        mn = std::min(mn, v[j]);
        mw += w[j] * v[j];
    }
    return (1.0 - rho) * mw + rho * mn;
}
// (claude3) upper bound of s2_mix over the first w.size() entries of v: unevaluated models (> 1.5) count as 1;
// pmin = running minimum over the evaluated ones (values are in [0, 1])
inline double s2_mix_ub(const std::vector<double>& v, const std::vector<double>& w, double rho, double pmin) {
    double mw = 0.0;
    for (size_t k = 0; k < w.size(); k++) mw += w[k] * (v[k] > 1.5 ? 1.0 : v[k]);
    return (1.0 - rho) * mw + rho * pmin;
}

}  // namespace srch
}  // namespace a4
