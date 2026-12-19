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
//
// converge links (strategies/22-converge-design.md; the converge core is gar's converge.hpp, `cv` / `cv_*`):
//   fi_cvab=m  abandon -> counter, bit mask (7 = all), acting on the buildings the cv stage marked abandoned (all-or-
//              nothing infeasible: the enemy can bring more than we can gather in time):
//              1 hold    our warriors within fi_cvh of an abandoned b (marked THIS turn, not fired this turn): a stack
//                        outnumbered by the enemy warriors standing within one step of it (spawn capacity not counted)
//                        steps to the stay/neighbour cell outside the enemy's one-step reach (eW1 == 0, spawns + TELE
//                        included) closest to b and is committed there; other stacks stay free.  The static garrison
//                        of b is 0 this turn.
//              2 strike  an enemy flag on a building b abandoned within the last 2 turns (any owner now: b is usually
//                        neutral when their flag stands on it, the capture comes next turn): our warriors within 1 of b
//                        go onto b when they are >= eW1[b] + fi_cvm (all or nothing; flags die where our warriors
//                        remain after cancellation).  Runs before hold.
//              4 counter q* = the enemy building the converging stack just left: a drop, over radius 0..2, of the
//                        enemy warriors around it versus the previous turn's map (converge memory) >= fi_cvl, and
//                        doable (our warriors within fi_apull >= enemy within fi_ar + fi_am, or no enemy warrior within
//                        2 and one of our flags within fi_cvd); the best bval (ties: larger drop).  Flags:
//                        tvals[q*] *= 1 + fi_cvf (also draws the field army's flag support); warriors: an fi_att
//                        strike on q* (enemy within fi_ar + fi_am from within fi_apull, all or nothing).
//              Trigger for the counter: any of our buildings abandoned this or the previous turn (cv::abandoned).
//              `cv=1&cv_cap=0` gives the abandon marks without any cv commit (plays exactly as without cv), so
//              `cv=1&cv_cap=0&fi_cvab=k` isolates this link.  Result (9/30, vs a8, n=200, seeds 770140-770339):
//              k=7 za_mass -0.100 +-0.079 (loss), x7c -0.045 +-0.081; k=4 za_mass -0.045 +-0.072 (ns).  Not used.
//   fi_cvh (2), fi_cvm (1), fi_cvl (2), fi_cvf (1.0), fi_cvd (4)
//   fi_cvc=N   (search) one extra rollout candidate "converge off this turn", fight_search.hpp: 1 = cv_cap=0 (no cv
//              task / lock, converge memory and abandon marks kept), 2 = cv=0 (the stage skipped entirely; this also
//              breaks converge's 2-turn history for the next turns).  Raise roll_ncand by 1.
//   fi_stw=1   (search) st_pick (roll_order's pick counts) kept for candidate indices < 64 instead of < 16, so the late
//              candidates (fight, cv0) move forward once picked.
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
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
    X(fi_cand, 0, 0) \
    X(fi_cvab, 0, 0) \
    X(fi_cvh, 2, 2) \
    X(fi_cvm, 1, 1) \
    X(fi_cvl, 2, 2) \
    X(fi_cvf, 1.0, 1.0) \
    X(fi_cvd, 4, 4) \
    X(fi_cvc, 0, 0) \
    X(fi_stw, 0, 0)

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

// ---- converge links (fi_cvab; the converge core is gar's converge.hpp).  M = cv::Mem (Memory::cvm): wc / wn[0] hold
// the enemy warrior map of the previous decision while M.last == turn - 1 (the cv stage shifts it later this turn);
// M.ab[b] / M.fire[b] = the last turn b was abandoned / fired.

// b abandoned THIS turn by the cv stage and not fired (a cv lock / task wins): the buildings bits 1 / 2 act on
template <class CM>
inline bool cv_held(const CM& M, int b, int turn) {
    return int(M.ab[b]) == turn && int(M.fire[b]) != turn;
}

// counter target q* (bit 4), after the flag target values (tvals) are set, before the flag assignment: -1 = none.
// abandoned(cell): cv::abandoned (this or the previous turn).
template <class PP, class CM, class BL, class AbF, class DF, class BvalF, class EWF, class MWF>
inline int cv_q(const PP& P, const CM& M, int turn, char me, char opc, const BL& blist, const int* eW,
                const std::vector<int>& eW_cells, const std::vector<int>& my_flags, AbF abandoned, DF D, BvalF bval,
                EWF eW_within, MWF myW_within, double* tvals) {
    if ((int(P.fi_cvab) & 4) == 0 || int(M.last) != turn - 1 || M.n < 1) return -1;
    bool any = false;
    for (const auto& b : blist)
        if (b.owner == me && abandoned(b.cell)) { any = true; break; }
    if (!any) return -1;
    int q = -1, qd = 0;
    double qv = 0;
    for (const auto& b : blist) {
        if (b.owner != opc) continue;
        const int c = b.cell;
        int drop = 0;
        for (int r = 0; r <= 2; r++) {
            int pr = 0, nw = 0;
            for (int x = 0; x < int(M.nw[0]); x++)
                if (D(int(M.wc[0][x]), c) <= r) pr += int(M.wn[0][x]);
            for (int j : eW_cells)
                if (D(j, c) <= r) nw += eW[j];
            drop = std::max(drop, pr - nw);
        }
        if (double(drop) < P.fi_cvl) continue;
        // doable: a local-superiority strike (fi_att rule), or one of our flags within fi_cvd of an unguarded q
        bool ok = double(myW_within(c, P.fi_apull)) >= double(eW_within(c, P.fi_ar)) + P.fi_am;
        if (!ok && eW_within(c, 2.0) == 0)
            for (int f : my_flags)
                if (double(D(f, c)) <= P.fi_cvd) { ok = true; break; }
        if (!ok) continue;
        const double v = bval(c);
        if (q < 0 || v > qv || (v == qv && (drop > qd || (drop == qd && c < q)))) { q = c; qv = v; qd = drop; }
    }
    if (q >= 0) tvals[q] *= 1.0 + P.fi_cvf;
    return q;
}

// abandon -> counter warriors (bits 2 strike, 1 hold, 4 counter strike on q), right after fight::pre (before the
// urgent assignment / garrison / field army).  eW1 = the policy's enemy one-step reach map (spawns + TELE included).
template <class PP, class CM, class BL, class WM, class EWF, class TakeF, class OptsF, class DF>
inline void cvab(const PP& P, const CM& M, int turn, char me, const BL& blist, int q, const int* eF, const int* eW1,
                 const int* eW, const std::vector<int>& eW_cells, const std::vector<int>& myW_cells, int* avail,
                 int* committed, WM& w_moves, const int16_t* nk, EWF eW_within, TakeF take_near, OptsF opts_of, DF D) {
    const int m = int(P.fi_cvab);
    std::vector<int> ab;   // abandoned THIS turn and not fired this turn (a lock / task of the cv stage wins)
    for (const auto& b : blist)
        if (b.owner == me && cv_held(M, b.cell, turn)) ab.push_back(b.cell);
    if (m & 2)   // any owner: b is usually neutral by the time their flag stands on it (the capture comes next turn)
        for (const auto& bb : blist) {
            const int b = bb.cell;
            if (!(eF[b] > 0 && M.ab[b] != 0 && turn - int(M.ab[b]) <= 2 && int(M.fire[b]) != turn)) continue;
            const int need = eW1[b] + int(P.fi_cvm) - committed[b];
            const int got = need > 0 ? take_near(b, need, 1.0, false) : 0;
#ifdef FI_DBG
            std::fprintf(stderr, "fi t%d STRIKE b(%d,%d) eF=%d eW1=%d need=%d got=%d\n", turn, b % 15, b / 15, eF[b], eW1[b], need, got);
#endif
            (void)got;
        }
    if (m & 1)
        for (int b : ab) {
            std::vector<int> js;
            for (int j : myW_cells)
                if (avail[j] > 0 && double(D(j, b)) <= P.fi_cvh) js.push_back(j);
            std::sort(js.begin(), js.end(), [&](int x, int y) {
                const int dx = D(x, b), dy = D(y, b);
                return dx != dy ? dx < dy : nk[x] < nk[y];
            });
            for (int j : js) {
                const int n = avail[j];
                if (n <= 0) continue;
                int ea = 0;   // enemy warriors physically within one step (no spawn / TELE capacity)
                for (int c : eW_cells)
                    if (D(c, j) <= 1) ea += eW[c];
                if (ea < n) continue;   // not outnumbered by what stands next to it: free
                int o[5];
                const int no = opts_of(j, o);
                int k = -1;
                for (int x = 0; x < no; x++) {
                    const int c = o[x];
                    if (eW1[c] > 0) continue;
                    if (k < 0 || D(c, b) < D(k, b) || (D(c, b) == D(k, b) && nk[c] < nk[k])) k = c;
                }
                if (k < 0) continue;   // nowhere out of reach: left to the later stages
                avail[j] -= n;
                committed[k] += n;
                w_moves.push_back({j, k, n});
#ifdef FI_DBG
                std::fprintf(stderr, "fi t%d HOLD b(%d,%d) %d W (%d,%d)->(%d,%d) eW1 %d->%d me=%c\n", turn, b % 15, b / 15, n, j % 15, j / 15, k % 15, k / 15, eW1[j], eW1[k], me);
#endif
            }
        }
    if ((m & 4) && q >= 0) {
        const int need = eW_within(q, P.fi_ar) + int(P.fi_am) - committed[q];
        if (need > 0) take_near(q, need, P.fi_apull, false);
    }
}

}  // namespace fight
}  // namespace a4
