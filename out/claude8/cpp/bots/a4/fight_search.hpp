// cpp/bots/a4/fight_search.hpp — a9 track `fight`: extra rollout candidates (scale.hpp candidate list, sc=1 path).
// Included by search.hpp after search_tables.hpp.  Active only with fi_cand > 0 (default 0 = a7); raise roll_ncand by
// the number of candidates added, otherwise they are cut off by roll_ncand.  Switch semantics: fight.hpp.
#pragma once
#include <vector>

#include "cpp/bots/a4/search_tables.hpp"

namespace a4 {
namespace srch {

// fight tactics (fight.hpp switches), this turn only (sc_commit=1)
inline const std::vector<Named> FI_CANDS_FIGHT = {
    {"fdef1", {{"fi_def", 1}}},    // concentrate on the most threatened ENG / HALL
    {"fdef2", {{"fi_def", 2}}},    // ... the second one
    {"fdefA", {{"fi_def", 9}}},    // ... all threatened ENG / HALL
    {"fatt1", {{"fi_att", 1}}},    // strike the best locally inferior enemy flag / building
    {"fatt2", {{"fi_att", 2}}},    // ... the second best
    {"fret", {{"fi_fret", 1}}},    // flags step back from danger
};
// a7-era defence switches that were judged only as always-on rules (econ track: no effect / harmful), never as options
inline const std::vector<Named> FI_CANDS_OLD = {
    {"es2", {{"es", 2}}},            // econ shield ENG + HALL (econ.hpp)
    {"tg2", {{"tg", 2}}},            // threat garrison ENG + HALL
    {"ev", {{"ev", 1.0}}},           // evict enemy warrior stacks parked on our buildings
    {"stgb", {{"staging_b", 1}}},    // stage next to a defended enemy building
};

// converge (strategies/22): "converge off this turn" so the search can abandon (fi_cvc, fight.hpp)
inline const std::vector<Named> FI_CANDS_CV = {
    {"cv0", {{"cv_cap", 0}}},   // fi_cvc=1: no cv task / lock this turn (memory + abandon marks kept)
    {"cvoff", {{"cv", 0}}},     // fi_cvc=2: the cv stage skipped entirely
};
inline void fight_cvc(std::vector<const Named*>& cl, int mode) {
    if (mode == 1 || mode == 2) cl.push_back(&FI_CANDS_CV[mode - 1]);
}
// fi_stw: roll_order's pick counts (Bot::st_pick[64]) kept for candidate slots < 64 instead of a7's < 16
template <class PP>
inline int fi_pkn(const PP& P) { return P.fi_stw != 0 ? 64 : 16; }

// append to the scale.hpp candidate list: 1 = both, 2 = fight tactics only, 3 = the old switches only
inline void fight_cands(std::vector<const Named*>& cl, int mode) {
    if (mode == 1 || mode == 2)
        for (const auto& v : FI_CANDS_FIGHT) cl.push_back(&v);
    if (mode == 1 || mode == 3)
        for (const auto& v : FI_CANDS_OLD) cl.push_back(&v);
}

}  // namespace srch
}  // namespace a4
