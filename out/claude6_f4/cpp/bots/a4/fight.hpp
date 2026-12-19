// cpp/bots/a4/fight.hpp — a9 track `fight` (9/30): combat tactics at contested buildings.  All switches default OFF:
// the bot is then exactly a7.  Included by params_list.hpp (the parameter list) and so by policy.hpp; the rollout
// candidates that use these switches are in fight_search.hpp.
//
// Evidence (prod diag replays, a7-as-served vs xrush / xmassP / a7Y, 60 games, cpp/fight/loss.py):
//   * 1496 K building losses; 81% "OVER": before the losing turn the enemy had more warriors within 1 step of the
//     building than we did (ENG/HALL: e1 7-12 vs m1 5-9); 19% "EVEN" (a tie lets the escorted flag through); ~0% "MISS"
//     (we had local superiority and did not use it).  So the one-step placement is right; the fight is lost earlier.
//   * but in 57% of the ENG/HALL losses our warriors within 3 steps (m3 9-15) already exceeded e1: the force existed
//     near the building and was not concentrated in time.  Army totals are equal (65 vs 64 at t<=40).
//   * 591 K flags killed (10/game, symmetric with the enemy's); 99% on cells where our arriving warriors were fewer
//     than the enemy warriors within 1 (no safe option left, or pressing onto a target).
// Combat cancels warriors 1:1, so concentration only matters for CONTROL of a cell (flags die / buildings flip where
// one side has warriors left).  The switches below give the search tactical options; fi_cand makes them rollout
// candidates (sc_commit=1: this turn only), so the 8-turn rollout decides when a tactic is worth it.
//
// Switches (a4::Params, "k=v"; they also reach the rollout candidates and the P-based opponent models):
//   fi_def=k   pre-emptive concentration (runs first, before the urgent list): owned ENG / HALL (fi_dall > 0: also any
//              owned building with keep_val >= fi_dall) whose enemy warriors within fi_dr steps (+ spawnable), thr,
//              is >= fi_dmin and exceeds our warriors within 1; pull up to thr + 1 warriors from within fi_dpull.
//              k = 1 / 2 / 3: only the k-th most threatened (keep_val x deficit); k >= 9: all of them in that order.
//   fi_dr (3), fi_dpull (4), fi_dmin (2), fi_dall (0)
//   fi_att=k   local-superiority strike (runs first): enemy flag cells and enemy buildings q where our warriors within
//              fi_ar exceed the enemy's by >= fi_am; value 5 x flags + bval (enemy building); the k-th best gets
//              enemy-within-fi_ar + fi_am warriors from within fi_apull (all or nothing).  k >= 9: every one in order.
//   fi_ar (2), fi_apull (3), fi_am (2)
//   fi_fret=1  flag retreat: a flag whose planned step is in danger (enemy warriors within fi_fr of the step exceed ours
//              by more than fi_fm) takes the least dangerous of stay / its 4 neighbours instead (ties: closer to its
//              target, else to our base); it returns when the danger has passed.   fi_fr (2), fi_fm (0)
//   fi_cand=N  (search) extra rollout candidates, fight_search.hpp: 1 = all, 2 = fight tactics only, 3 = unused a7-era
//              defence switches only.  Raise roll_ncand by the number added (1: +10, 2: +6, 3: +4).
#pragma once
#include <algorithm>
#include <cstdint>
#include <vector>

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_FIGHT_PARAMS(X) \
    X(fi_def, 0, 0) \
    X(fi_dr, 3, 3) \
    X(fi_dpull, 4, 4) \
    X(fi_dmin, 2, 2) \
    X(fi_dall, 0, 0) \
    X(fi_att, 0, 0) \
    X(fi_ar, 2, 2) \
    X(fi_apull, 3, 3) \
    X(fi_am, 2, 2) \
    X(fi_fret, 0, 0) \
    X(fi_fr, 2, 2) \
    X(fi_fm, 0, 0) \
    X(fi_cand, 0, 0)

namespace a4 {
namespace fight {

struct Task {
    double s;
    int nkv, i, need;
};
inline void sort_tasks(std::vector<Task>& v) {
    std::sort(v.begin(), v.end(), [](const Task& a, const Task& b) {
        if (a.s != b.s) return a.s > b.s;
        return a.nkv < b.nkv;
    });
}

// pre-urgent concentration (policy warrior planning, right after the a7 econ shield).  blist entries have .cell,
// .type, .owner; t_eng / t_hall / f_cost are the policy's constants (passed in: this header precedes them).
template <class PP, class BL, class TypF, class KeepF, class BvalF, class EWF, class MWF, class TakeF>
inline void pre(const PP& P, char me, char opc, const BL& blist, const int* eF, const int16_t* nk, const int* committed,
                int t_eng, int t_hall, int f_cost, TypF typ, KeepF keep_val, BvalF bval, EWF eW_within, MWF myW_within,
                TakeF take_near) {
    if (P.fi_def != 0) {
        std::vector<Task> v;
        for (const auto& b : blist) {
            if (b.owner != me) continue;
            const int i = b.cell, t = typ(i);
            const bool key = t == t_eng || t == t_hall;
            if (!key && !(P.fi_dall > 0 && keep_val(i) >= P.fi_dall)) continue;
            const int thr = eW_within(i, P.fi_dr);
            if (double(thr) < P.fi_dmin) continue;
            const int deficit = thr + 1 - myW_within(i, 1);
            if (deficit <= 0) continue;
            v.push_back(Task{keep_val(i) * double(deficit), int(nk[i]), i, thr + 1});
        }
        sort_tasks(v);
        const int k = int(P.fi_def);
        for (int x = 0; x < int(v.size()); x++) {
            if (k < 9 && x != k - 1) continue;
            const int need = v[x].need - committed[v[x].i];
            if (need > 0) take_near(v[x].i, need, P.fi_dpull, true);
        }
    }
    if (P.fi_att != 0) {
        std::vector<Task> v;
        auto consider = [&](int q, double val) {
            const int e = eW_within(q, P.fi_ar), m = myW_within(q, P.fi_ar);
            if (double(m) < double(e) + P.fi_am) return;
            v.push_back(Task{val, int(nk[q]), q, e + int(P.fi_am)});
        };
        std::vector<char> seen(size_t(15 * 15), 0);
        for (const auto& b : blist) {
            if (b.owner != opc) continue;
            seen[b.cell] = 1;
            consider(b.cell, double(f_cost * eF[b.cell]) + bval(b.cell));
        }
        for (int q = 0; q < 15 * 15; q++)
            if (eF[q] > 0 && !seen[q]) consider(q, double(f_cost * eF[q]));
        sort_tasks(v);
        const int k = int(P.fi_att);
        for (int x = 0; x < int(v.size()); x++) {
            if (k < 9 && x != k - 1) continue;
            const int need = v[x].need - committed[v[x].i];
            if (need > 0) take_near(v[x].i, need, P.fi_apull, false);
        }
    }
}

// flag retreat (policy flag planning): planned step j of the flag at c (target t, -1 = none) -> the step to take
template <class PP, class OptsF, class EWF, class MWF, class DF>
inline int fret(const PP& P, int c, int j, int t, int base, const int16_t* nk, OptsF opts_of, EWF eW_within,
                MWF myW_within, DF D) {
    const double r = P.fi_fr;
    auto danger = [&](int k) { return eW_within(k, r) - myW_within(k, r); };
    if (double(danger(j)) <= P.fi_fm) return j;
    int o[5];
    const int no = opts_of(c, o);
    int best = j;
    int bd = danger(j), bdist = D(j, t >= 0 ? t : base), bnk = nk[j];
    for (int x = 0; x < no; x++) {
        const int k = o[x];
        const int dk = danger(k), dist = D(k, t >= 0 ? t : base);
        if (dk < bd || (dk == bd && (dist < bdist || (dist == bdist && nk[k] < bnk)))) {
            best = k;
            bd = dk;
            bdist = dist;
            bnk = nk[k];
        }
    }
    return best;
}

}  // namespace fight
}  // namespace a4
