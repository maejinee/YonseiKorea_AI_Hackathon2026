// cpp/bots/a4/converge.hpp — a9 converge CORE (strategies/22-converge-design.md §2, §5; owner: gar track).
// Pre-emptive reinforcement of our ENG / HALL against enemy stacks converging on them 1-4 turns ahead.
// All switches default OFF: the bot is then exactly a7 (the memory below is only written when cv != 0).
// Included by params_list.hpp (parameter list + cv::Mem, which Memory holds) and so by policy.hpp.
//
// Why (22-converge-design.md §1): buildings fall to stacks that arrive from outside a7's 2-3 cell threat radius while
// helpers are called from 4-8 cells away (one turn late), and nothing remembers that a stack is approaching.
//
// Model (analytic, no stack identities, a few microseconds):
//   t_f(b)   earliest enemy FLAG arrival: enemy flags on the board (walk, or TELE between two enemy stations:
//            D(p,sA)+1+D(sB,b)), or a flag spawned at an enemy spawn (base / hospitals): D(s,b) (+1 if it cannot
//            afford a flag now).  Spawned units move on their spawn turn, so D is the arrival turn.
//   E_b(tau) enemy warriors that can stand on b by tau:
//            cv_E=0: APPROACHING stacks (a cell within 1 of b, or a cell whose neighbour held enemy warriors last turn
//                    one step farther from b) + what the enemy can spawn now (money / W cost) at a spawn within tau
//                    + up to 5 by TELE; static / receding stacks count x cv_sw (default 0)
//            cv_E=1: full reach: every enemy stack that can arrive by tau (walk or TELE, TELE part <= 5) + spawns
//                    affordable by tau ((money + (tau - D) x income) / cost)
//            (with cv_E=0 the full reach is used when t_f <= 1)
//   Phi_b    = sum_c eW(c) * max(0, cv_T + 1 - D(c,b)) for this turn and the two previous turns (Mem.wc / wn).
// Trigger:  t_f <= cv_T AND Phi rose over the last cv_rise turns (1 turn if t_f <= 2).
//           With cv_lock, a building that fired within cv_lockT turns stays active while Phi is not falling.
// Stage (policy, after the urgent list is built, before it is merged / assigned; so before keyguard / gd / mf):
//   need = E_b(t_f) + 1.  Our supply M = our free warriors within t_f - cv_early of b.
//   M >= need: lock (cv_lock) our warriors on / next to b onto b (committed first, up to need), then the rest of the
//              need becomes an urgent task (val cv_v + keep_val, md = t_f) solved jointly by the existing mf / mf_mcf.
//   M <  need: commit nothing; b is marked abandoned this turn (Mem.ab, read by cv::abandoned(): fight's counter link).
//   Buildings are ranked by t_f, then keep_val; at most cv_top of them (0 = all); the total need is capped at
//   cv_cap x our warriors.  cv_bld=1 also treats every owned building with keep_val >= cv_kv (default: ENG / HALL only).
//   cv_dbg=1 logs fires / abandons to stderr.
//   cv_E=2   E0s (cv-scan): min(full walk reach, enemy W within 1 + max_k<=tf net inflow into the k-ball over 2 turns)
//            (+ TELE / spawn terms when cv_ts=1)
//   cv_ts=0  no TELE / spawn terms at all (flag arrival from enemy flags on the board only; E without TELE / spawns)
//   cv_gate=1 fire only if E(t_f) >= our warriors within 1 of b + 1 (cv-scan gate: precision 0.87-1.00)
//   Fight's interface: cv::abandoned(G.cvm, cell, turn); cv::prev_ew(G.cvm, cell) = enemy W on cell last turn
//   (valid while cv != 0; the stage updates the history at its end, before the urgent merge).
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

// appended to A4_PARAM_LIST (params_list.hpp): X(name, a4_base3 default, raw a1/a2 default)
#define A4_CV_PARAMS(X) \
    X(cv, 0, 0) \
    X(cv_T, 4, 4) \
    X(cv_rise, 2, 2) \
    X(cv_top, 2, 2) \
    X(cv_E, 0, 0) \
    X(cv_sw, 0, 0) \
    X(cv_early, 1, 1) \
    X(cv_lock, 1, 1) \
    X(cv_lockT, 4, 4) \
    X(cv_cap, 0.4, 0.4) \
    X(cv_v, 1000, 1000) \
    X(cv_bld, 0, 0) \
    X(cv_kv, 10, 10) \
    X(cv_dbg, 0, 0) \
    X(cv_gate, 0, 0) \
    X(cv_ts, 1, 1)

namespace a4 {
namespace cv {

constexpr int CN = 225;   // 15 x 15 (a4::NN is defined after this header)

// per-game memory (a member of a4::Memory; copied with it into every rollout, so kept small)
constexpr int CL = 64;    // enemy warrior cells remembered per turn
struct Mem {
    uint8_t wc[2][CL];   // enemy warrior cells at the previous two decisions (0 = last turn)
    uint8_t wn[2][CL];   // their counts (saturating at 255)
    uint8_t nw[2];       // list lengths
    uint8_t fire[CN];    // last turn a building fired (0 = never)
    uint8_t ab[CN];      // last turn a building was abandoned (0 = never)
    int16_t last = -9;   // turn of the last update
    int16_t n = 0;       // consecutive maps stored (0..2)
    Mem() {
        nw[0] = nw[1] = 0;
        for (int i = 0; i < CN; i++) fire[i] = ab[i] = 0;
    }
};

// fight's counter link: was b abandoned by the converge stage on this turn (or the previous one)?
inline bool abandoned(const Mem& M, int cell, int turn) {
    return M.ab[cell] != 0 && (int(M.ab[cell]) == turn || int(M.ab[cell]) == turn - 1);
}
// enemy warriors on `cell` at the last decision before the current stage ran (after the stage: this turn's)
inline int prev_ew(const Mem& M, int cell) {
    for (int x = 0; x < M.nw[0]; x++) if (M.wc[0][x] == cell) return M.wn[0][x];
    return 0;
}

// the stage.  blist entries have .cell / .type / .owner; D(a, b) = the policy's all-pairs distance; take_near(cell,
// need, md, partial) = the policy's assignment helper (updates avail / committed / moves); push(cell, val, need, md)
// appends to the policy's urgent list.
template <class PP, class BL, class DF, class KeepF, class TakeF, class PushF>
inline void stage(const PP& P, Mem& M, int turn, char me, char opc, const BL& blist, int t_eng, int t_hall,
                  int t_station, const int* eW, const std::vector<int>& eW_cells, const std::vector<int>& ef_cells,
                  const std::vector<int>& myW_cells, const int* avail, const std::vector<int>& op_spawns, int opp_res,
                  int wc_op, int total_myW, DF D, KeepF keep_val, TakeF take_near, PushF push) {
    if (M.last != turn - 1) M.n = 0;   // history must be consecutive
    const int T = int(P.cv_T);
    // enemy stations / income
    std::vector<int> op_st;
    int op_hall = 0;
    for (const auto& b : blist) {
        if (b.owner == opc && b.type == t_station) op_st.push_back(b.cell);
        if (b.owner == opc && b.type == t_hall) op_hall++;
    }
    const int op_income = 10 + 2 * op_hall;
    const bool tele = op_st.size() >= 2;
    auto tele_d = [&](int c, int b) {   // walk to an enemy station, TELE to another, walk to b
        int best = 9999;
        if (!tele) return best;
        for (int sA : op_st)
            for (int sB : op_st)
                if (sA != sB) best = std::min(best, D(c, sA) + 1 + D(sB, b));
        return best;
    };
    auto phi = [&](int b, int which) {   // which: -1 = now, 0 = last turn, 1 = two turns ago
        double s = 0;
        if (which < 0) {
            for (int c : eW_cells) { int w = T + 1 - D(c, b); if (w > 0) s += double(eW[c]) * w; }
        } else {
            for (int x = 0; x < M.nw[which]; x++) {
                int w = T + 1 - D(M.wc[which][x], b);
                if (w > 0) s += double(M.wn[which][x]) * w;
            }
        }
        return s;
    };

    struct Fire { int tf, b, need, M; double kv; bool trig; };
    std::vector<Fire> fires;
    for (const auto& bb : blist) {
        if (bb.owner != me) continue;
        const int b = bb.cell;
        const bool econ = bb.type == t_eng || bb.type == t_hall;
        const double kv = keep_val(b);
        if (!econ && !(P.cv_bld != 0 && kv >= P.cv_kv)) continue;
        // earliest enemy flag arrival
        int tf = 9999;
        for (int p : ef_cells) tf = std::min(tf, P.cv_ts != 0 ? std::min(D(p, b), tele_d(p, b)) : D(p, b));
        if (P.cv_ts != 0)
            for (int s : op_spawns) tf = std::min(tf, D(s, b) + (opp_res >= 5 ? 0 : 1));
        if (tf > T) continue;
        // intent: Phi rising
        const double f0 = phi(b, -1);
        const int need_rise = tf <= 2 ? 1 : int(P.cv_rise);
        bool trig = false;
        if (M.n >= need_rise) {
            const double f1 = phi(b, 0);
            trig = f0 > f1;
            if (trig && need_rise >= 2) trig = f1 > phi(b, 1);
        }
        bool active = trig;
        if (!active && P.cv_lock != 0 && M.fire[b] != 0 && turn - int(M.fire[b]) <= int(P.cv_lockT) && M.n >= 1)
            active = f0 >= phi(b, 0);   // recently fired and Phi not falling: keep holding
        if (!active) continue;
        // enemy warriors that can stand on b by tf
        const bool full = P.cv_E == 1 || tf <= 1;
        double E = 0, e_tele = 0;
        if (P.cv_E == 2 && M.n >= 2) {
            // E0s (cv-scan's strict ID-free variant): min(full walk, W within 1 + net 2-turn inflow into the k-ball, k <= tf)
            int walk = 0, r1 = 0, infl = 0;
            for (int c : eW_cells) { const int dw = D(c, b); if (dw <= tf) walk += eW[c]; if (dw <= 1) r1 += eW[c]; }
            for (int k2 = 1; k2 <= tf; k2++) {
                int now = 0, old = 0;
                for (int c : eW_cells) if (D(c, b) <= k2) now += eW[c];
                for (int x = 0; x < M.nw[1]; x++) if (D(M.wc[1][x], b) <= k2) old += M.wn[1][x];
                infl = std::max(infl, now - old);
            }
            E = double(std::min(walk, r1 + infl));
            if (P.cv_ts != 0)
                for (int c : eW_cells) if (D(c, b) > tf && tele_d(c, b) <= tf) e_tele += eW[c];
        } else {
            for (int c : eW_cells) {
                const int dw = D(c, b);
                if (dw <= tf) {
                    double w = 1.0;
                    if (!full && dw > 1) {
                        bool appr = false;
                        if (M.n >= 1)
                            for (int x = 0; x < M.nw[0] && !appr; x++) {
                                const int c2 = M.wc[0][x];
                                if (D(c2, c) == 1 && D(c2, b) == dw + 1) appr = true;
                            }
                        w = appr ? 1.0 : P.cv_sw;
                    }
                    E += w * eW[c];
                } else if (P.cv_ts != 0 && tele_d(c, b) <= tf) {
                    e_tele += eW[c];
                }
            }
        }
        E += std::min(5.0, e_tele);
        if (P.cv_ts != 0) {   // spawns at the nearest enemy spawn within tf
            int ds = 9999;
            for (int s : op_spawns) ds = std::min(ds, D(s, b));
            if (ds <= tf) {
                const int money = full ? opp_res + (tf - ds) * op_income : opp_res;
                E += double(money / std::max(1, wc_op));
            }
        }
        if (P.cv_gate != 0) {   // cv-scan gate: a real local deficit (E >= our warriors within 1 + 1)
            int loc1 = 0;
            for (int j : myW_cells) if (D(j, b) <= 1) loc1 += avail[j];
            if (E < double(loc1 + 1)) continue;
        }
        const int need = int(E + 0.999) + 1;
        int sup = 0;
        const int reach = tf - int(P.cv_early);
        for (int j : myW_cells) if (avail[j] > 0 && D(j, b) <= reach) sup += avail[j];
        fires.push_back(Fire{tf, b, need, sup, kv, trig});
    }
    std::sort(fires.begin(), fires.end(), [](const Fire& a, const Fire& b) {
        if (a.tf != b.tf) return a.tf < b.tf;
        if (a.kv != b.kv) return a.kv > b.kv;
        return a.b < b.b;
    });
    const int top = int(P.cv_top);
    const int cap = int(P.cv_cap * double(total_myW));
    int used = 0, k = 0;
    for (const auto& f : fires) {
        if (top > 0 && k >= top) break;
        k++;
        if (f.M < f.need) {   // all or nothing: abandon
            M.ab[f.b] = uint8_t(std::min(255, turn));
            if (P.cv_dbg != 0)
                std::fprintf(stderr, "cv t%d ABANDON b(%d,%d) tf=%d E+1=%d M=%d\n", turn, f.b % 15, f.b / 15, f.tf, f.need, f.M);
            continue;
        }
        if (used + f.need > cap) {
            if (P.cv_dbg != 0)
                std::fprintf(stderr, "cv t%d CAP b(%d,%d) need=%d used=%d cap=%d\n", turn, f.b % 15, f.b / 15, f.need, used, cap);
            continue;
        }
        used += f.need;
        if (f.trig) M.fire[f.b] = uint8_t(std::min(255, turn));
        int got = 0;
        if (P.cv_lock != 0) got = take_near(f.b, f.need, 1.0, true);   // hold: on / next to b first, onto b
        const int rest = f.need - got;
        if (rest > 0) push(f.b, P.cv_v + f.kv, rest, double(f.tf));
        if (P.cv_dbg != 0)
            std::fprintf(stderr, "cv t%d %s b(%d,%d) tf=%d E+1=%d M=%d locked=%d task=%d\n", turn, f.trig ? "FIRE" : "HOLD",
                         f.b % 15, f.b / 15, f.tf, f.need, f.M, got, rest);
    }
    // memory: shift the enemy warrior maps
    M.nw[1] = M.nw[0];
    for (int x = 0; x < M.nw[0]; x++) { M.wc[1][x] = M.wc[0][x]; M.wn[1][x] = M.wn[0][x]; }
    M.nw[0] = 0;
    for (int c : eW_cells)
        if (M.nw[0] < CL) { M.wc[0][M.nw[0]] = uint8_t(c); M.wn[0][M.nw[0]] = uint8_t(std::min(255, eW[c])); M.nw[0]++; }
    M.n = int16_t(std::min(2, M.n + 1));
    M.last = int16_t(turn);
}

}  // namespace cv
}  // namespace a4
