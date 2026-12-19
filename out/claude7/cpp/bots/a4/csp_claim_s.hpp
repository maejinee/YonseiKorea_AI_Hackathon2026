// cpp/bots/a4/csp_claim_s.hpp — CSP track `csp-claim`, search side (policy side and switch list: csp_claim.hpp).
// Included by search.hpp after fight_search.hpp.  All switches default OFF (= a8).
//   cl_cand=N  extra rollout candidates appended to the scale.hpp list (fi_cand pattern; raise roll_ncand by the number
//              added): 1 = c3, c5 (+2); 2 = c3e, c3, c5 (+3); 3 = c5 (+1); 4 = c3 (+1); 5 = c3e (+1)
//              slot-neutral (keep roll_ncand=42): 6 = c3e, c3, c5 replace the a7-era options tg2, ev, stgb (fi_cand=1's
//              FI_CANDS_OLD, never judged as options); 7 = c3, c5 replace ev, stgb; 8 = c3, c5 replace es2, tg2; 9 = c3e, c5
//              replace ev, stgb.  Removal is by name, so other tracks' candidates are untouched.
//   cl_op=1    the C5 claim schedule (cl_c5=1) as one more opening candidate of a8's turn-1 opening search (op_mode=1
//              Pareto rule, same margin and models); chosen index = OPX, mapped by op_over_list.
#pragma once
#include <string>
#include <vector>

#include "cpp/bots/a4/search_tables.hpp"

namespace a4 {
namespace srch {

inline const std::vector<Named> CL_CANDS = {
    {"c3e", {{"cl_c3", 1}, {"cl_esc", 1}}},   // C3 assignment + its escort tasks, this turn only (sc_commit=1)
    {"c3", {{"cl_c3", 1}}},                   // C3 assignment only
    {"c5", {{"cl_c5", 1}}},                   // C5 opening schedule (turns <= cl_t5; identical to the base later -> dedup)
};
inline void cl_cands(std::vector<const Named*>& cl, int mode) {
    if (mode == 1) { cl.push_back(&CL_CANDS[1]); cl.push_back(&CL_CANDS[2]); }
    else if (mode == 2) for (const auto& v : CL_CANDS) cl.push_back(&v);
    else if (mode == 3) cl.push_back(&CL_CANDS[2]);
    else if (mode == 4) cl.push_back(&CL_CANDS[1]);
    else if (mode == 5) cl.push_back(&CL_CANDS[0]);
    else if (mode >= 6 && mode <= 9) {
        auto drop = [&](const char* nm) {
            for (size_t i = 0; i < cl.size(); i++)
                if (std::string(cl[i]->name) == nm) { cl.erase(cl.begin() + long(i)); return; }
        };
        if (mode == 8) { drop("es2"); drop("tg2"); }
        else {
            if (mode == 6) drop("tg2");
            drop("ev");
            drop("stgb");
        }
        if (mode == 6 || mode == 9) cl.push_back(&CL_CANDS[0]);
        if (mode != 9) cl.push_back(&CL_CANDS[1]);
        cl.push_back(&CL_CANDS[2]);
    }
}

// opening candidate
constexpr int CL_OPX = 77;
inline const OverList& cl_op_over() {
    static const OverList o = {{"cl_c5", 1}};
    return o;
}
// called in op_search's Pareto branch (op_mode=1) after the OP_SETS variants: evaluates base + cl_c5=1 against every
// model with a7's rule (>= marg better than base against every model; largest minimum gain wins); sim may throw Timeout
template <class SimF, class PP>
inline void cl_op_more(SimF& sim, const PP& pb, const std::vector<PP>& models, const std::vector<double>& base_row,
                       double marg, int& best, bool& has_best, double& best_d, int& got,
                       std::vector<std::vector<double>>& table) {
    PP pv = pb;
    pol_over(pv, cl_op_over());
    const int nm = int(models.size());
    std::vector<double> row;
    bool has_dmin = false;
    double dmin = 0;
    for (int k = 0; k < nm; k++) {
        double v = sim(pv, models[k]);
        row.push_back(v);
        double d = v - base_row[k];
        dmin = !has_dmin ? d : std::min(dmin, d);
        has_dmin = true;
        if (dmin < marg || (has_best && dmin <= best_d)) break;
    }
    table.push_back(row);
    if (int(row.size()) == nm && dmin >= marg && (!has_best || dmin > best_d)) {
        best = CL_OPX;
        best_d = dmin;
        has_best = true;
        got = CL_OPX;
    }
}

}  // namespace srch
}  // namespace a4
