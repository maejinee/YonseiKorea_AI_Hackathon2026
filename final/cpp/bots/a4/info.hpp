// cpp/bots/a4/info.hpp — a9 track `info` (9/30): building scores, the only hidden information (RULES.md §7).
// Included by policy.hpp (switch state + priors) and used by search.hpp / scale.hpp (Bot hooks).  All switches
// default OFF: the bot is then exactly a7.
//
// Map generator facts (cpp/core/mapgen.hpp, read-only; only the DISTRIBUTION is used, never the seed):
//   PLAZA (7,7) = 3.  Five SINCHON pairs HALL LIBRARY ENG HOSPITAL STATION at x 0-4 (mirror x 10-14): U{1,2} each.
//   Three CENTER pairs STATION WATCH DEPOT at x 5-9: U{2,3,4} each.  Pair scores are independent draws, so an
//   unrevealed pair's posterior is its prior (the odd total holds by construction and constrains nothing); the only
//   inference is the mirror (a pair shares its score) and the building's region (which STATION pair it is).
// a7 treats -1 as: policy est() = revealed score of the cell or its mirror (G.known), else prior_of(type) with
// STATION = 2.25 whatever its x; rollout map (scale.hpp sc=1 path) = revealed score by id, else prior_score(type)
// (NO mirror lookup there).  a7 never builds scouts.
//
// Switches (Bot::apply "k=v"):
//   inf_pri=1   STATION prior by region: x 5-9 (center pair, U{2,3,4}) = 3.0, else (sinchon pair, U{1,2}) = 1.5
//               (policy est() and the rollout / opening simulation maps).  a7: 2.25 for both.
//   inf_mir=1   rollout / opening simulation maps take a revealed mirror's score (policy est() already does).
//   inf_cheat=1 DEV ONLY (compiled only in arena builds, ARENA_ROOT): the bot sees every building's TRUE score from
//               turn 1 (the map is regenerated from the seed found in [inf_lo, inf_hi) by matching bases and
//               buildings).  Measures the ceiling of this track.  Never in a submission (no-op there).
//               inf_cheat=2: report only (stderr "INF t=..": unknown counts / prior errors), play unchanged.
// Results (9/30, server emulation, seeds 670000-670299):
//   ceiling inf_cheat=1 - a7: broad a4base 5 n=1000 -0.004 +-0.015; strong n=624 +0.007 +-0.047  (about zero)
//   report mode (vs x7c, 20 games): unknown after mirror 5.8 buildings at turn 10, 0.85 at 15, 0.2 at 20, 0 from 30;
//     the rollout map (no mirror) keeps 3-4 buildings at the prior all game (sum |prior - true| about 2-3)
//   inf_mir=1&inf_pri=1 - a7: broad n=500 +0.004 +-0.018; strong n=123 +0.000 +-0.115; ALL n=623 +0.003 +-0.027 (null)
#pragma once
#include <cmath>
#include <cstdio>
#include <map>
#include <string>
#include <vector>

#include "cpp/core/protocol.hpp"
#ifdef ARENA_ROOT
#include "cpp/core/mapgen.hpp"
#endif

namespace a4 {
namespace info {

// switches in force during one Bot::decide (thread-local; restored on exit because in-process arena opponents run
// in the same thread)
inline thread_local int pri = 0;
inline thread_local int mir = 0;
struct Scope {
    int op, om;
    Scope(double p1, double m1) : op(pri), om(mir) { pri = p1 != 0; mir = m1 != 0; }
    ~Scope() { pri = op; mir = om; }
};

// STATION prior by x (inf_pri)
inline double station_prior(int x) { return (x >= 5 && x <= 9) ? 3.0 : 1.5; }

struct InfoSP {
    double inf_pri = 0, inf_mir = 0, inf_cheat = 0, inf_lo = 670000, inf_hi = 680000;
    bool set(const std::string& k, double v) {
#define A4_IF(name) \
    if (k == #name) { name = v; return true; }
        A4_IF(inf_pri) A4_IF(inf_mir) A4_IF(inf_cheat) A4_IF(inf_lo) A4_IF(inf_hi)
#undef A4_IF
        return false;
    }
};

struct InfoState {
    int cheat = 0;               // 0 = seed not searched yet, 1 = found, -1 = not found
    std::map<int, int> truth;    // id -> true score (inf_cheat)
    p::View cv;                  // the view with true scores (inf_cheat)
};

// unrevealed building score for a simulation map (search / scale sim_map lambdas), after the id lookup failed:
// mirror (inf_mir), then the prior (inf_pri: STATION by region).  `known` = id -> revealed score.
template <class PriorF>
inline double sim_prior(const std::map<int, int>& known, const p::View& view, const p::Building& b, PriorF prior) {
    if (mir) {
        const int mx = 14 - b.x, my = 14 - b.y;
        for (const auto& o : view.buildings) {
            if (o.x != mx || o.y != my) continue;
            auto it = known.find(o.id);
            if (it != known.end()) return double(it->second);
            if (o.score >= 0) return double(o.score);
            break;
        }
    }
    if (pri && b.type == "STATION") return station_prior(b.x);
    return prior(b.type);
}

#ifdef ARENA_ROOT
// dev-only: find the seed whose generated map has these bases and buildings; fill truth (id -> score)
inline bool cheat_find(InfoState& st, const p::Init& init, long long lo, long long hi) {
    for (long long s = lo; s < hi; s++) {
        try {
            mapgen::detail::Builder b(s);
            b.place_plaza();
            b.place_bases();
            if (b.bases[0][0] != init.bases[0].first || b.bases[0][1] != init.bases[0].second) continue;
            if (b.bases[1][0] != init.bases[1].first || b.bases[1][1] != init.bases[1].second) continue;
            b.place_building_pairs();
            if (b.nb != int(init.buildings.size())) continue;
            bool ok = true;
            for (const auto& ib : init.buildings) {
                bool hit = false;
                for (int k = 0; k < b.nb; k++)
                    if (b.m.bid[k] == ib.id) { hit = b.m.bx[k] == ib.x && b.m.by[k] == ib.y; break; }
                if (!hit) { ok = false; break; }
            }
            if (!ok) continue;
            st.truth.clear();
            for (int k = 0; k < b.nb; k++) st.truth[b.m.bid[k]] = int(b.m.bscore[k]);
            return true;
        } catch (...) {
            continue;
        }
    }
    return false;
}
#endif

// the view the bot decides from: the real one, or (inf_cheat, arena builds only) the real one with every true score
template <class B>
inline const p::View& view_in(B& bot, const p::View& view, const p::Init& init) {
    if (bot.I.inf_cheat == 0) return view;
#ifdef ARENA_ROOT
    InfoState& st = bot.IS;
    if (st.cheat == 0) st.cheat = cheat_find(st, init, (long long)bot.I.inf_lo, (long long)bot.I.inf_hi) ? 1 : -1;
    if (st.cheat < 0) return view;
    if (bot.I.inf_cheat == 2) {   // report only: how much a7 does not know (stderr), the view is unchanged
        static const int TS[] = {1, 5, 10, 15, 20, 30, 40, 60, 80, 100, 120, 140, 160};
        bool rep = false;
        for (int t : TS) rep |= view.turn == t;
        if (rep) {
            int ud = 0, um = 0, uo = 0, un = 0;
            double ed = 0, em = 0;
            for (const auto& b : view.buildings) {
                if (b.score >= 0) continue;
                const double tr = st.truth.count(b.id) ? st.truth[b.id] : 0;
                const double pr = b.type == "STATION" ? 2.25 : (b.type == "PLAZA" || b.type == "WATCH" || b.type == "DEPOT") ? 3.0 : 1.5;
                ud++;
                ed += std::abs(pr - tr);
                int ms = -1;
                for (const auto& o : view.buildings)
                    if (o.x == 14 - b.x && o.y == 14 - b.y) ms = o.score;
                if (ms >= 0) continue;
                um++;
                em += std::abs(pr - tr);
                if (b.owner == init.opp) uo++;
                if (b.owner == "N") un++;
            }
            std::fprintf(stderr, "INF t=%d ud=%d um=%d uo=%d un=%d ed=%.2f em=%.2f\n", view.turn, ud, um, uo, un, ed, em);
        }
        return view;
    }
    st.cv = view;
    for (auto& b : st.cv.buildings) {
        auto it = st.truth.find(b.id);
        if (it != st.truth.end()) b.score = it->second;
    }
    return st.cv;
#else
    (void)init;
    return view;
#endif
}

}  // namespace info
}  // namespace a4
