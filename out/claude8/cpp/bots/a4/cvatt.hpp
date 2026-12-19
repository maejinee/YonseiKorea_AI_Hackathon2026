// cpp/bots/a4/cvatt.hpp — a9 converge v1c (track B): an ATTACKER opponent model in the rollouts (strategies/22 D2).
// Included by scale.hpp.  Switches live in srv2.hpp (Srv2SP, prefix cv_), all default off = a7 / a8.
//
// Why: all 8 rollout opponent models are our own spreading policy, so no attack ever happens in simulation; a defence
// (or the rule's cv=0 veto candidate) is then judged against an enemy that never converges.
//
//   cv_att=1   on turns where the analytic deficit (below) is > 0 on the REAL state, the 2nd HBA model is replaced by
//              "att" = the best HBA model whose warriors are re-targeted every simulated turn: every enemy W stack within
//              cv_r of OUR largest-deficit ENG/HALL building (re-computed on the simulated state) steps toward it, and the
//              nearest enemy flag follows once its escort outnumbers our W on the building.
//              Decision value (never a pure maximin member): s = (1 - cv_rho) * v1 + cv_rho * min(v1, v_att),
//              v1 = value vs the best HBA model.  Exact pruning (s <= v1).  Untriggered turns: exactly the old search.
//   cv_diag=1  compute the trigger and record the decision (V.last_*) without changing anything (for cf_replay).
//   cv_rho (0.5)  weight of the attacker branch;  cv_te (3)  threat radius tau;  cv_r (5)  re-target radius;
//   cv_fg (1)  require an enemy flag that can arrive within 4 (on the board or spawnable) for the trigger.
//   cv_atg=1   trigger from gar's converge marks instead (a building the cv stage fired on / abandoned this turn; needs cv=1).
// Deficit of our ENG/HALL b:  E = enemy W with BFS distance <= tau (+ W they can spawn if their base / own hospital is
//   within tau-1 of b),  M = our W within tau-1,  deficit = E + 1 - M.  (Analytic, ~microseconds; to be replaced by /
//   aligned with gar's converge fields in converge.hpp when that exists.)
#pragma once
#include <algorithm>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "cpp/core/engine.hpp"
#include "cpp/bots/a4/srv2.hpp"

namespace a4 {
namespace srch {
namespace cvatt {

// BFS distance (turns of 1-step moves) from cell c0 over passable cells; 99 = unreachable
inline void bfs(const eng::Map& m, int c0, uint8_t* d) {
    std::memset(d, 99, eng::CELLS);
    int q[eng::CELLS];
    int qh = 0, qt = 0;
    d[c0] = 0;
    q[qt++] = c0;
    while (qh < qt) {
        int c = q[qh++];
        int x = c % eng::W, y = c / eng::W;
        for (int k = 0; k < 4; k++) {
            int nx = x + eng::DX[k], ny = y + eng::DY[k];
            if (!m.passable(nx, ny)) continue;
            int nc = ny * eng::W + nx;
            if (d[nc] != 99) continue;
            d[nc] = uint8_t(d[c] + 1);
            q[qt++] = nc;
        }
    }
}

// our (team me) ENG / HALL with the largest deficit > 0 on state s, or -1
inline int target(const eng::State& s, int me, const Srv2SP& V) {
    const eng::Map& m = *s.m;
    const int op = 1 - me;
    const int te = std::max(1, int(V.cv_te));
    int best = -1;
    int bdef = 0;
    uint8_t d[eng::CELLS];
    for (int i = 0; i < m.nb; i++) {
        if (s.owner[i] != me) continue;
        if (m.btype[i] != eng::ENG && m.btype[i] != eng::HALL) continue;
        bfs(m, m.by[i] * eng::W + m.bx[i], d);
        int E = 0, M = 0;
        bool flag = false;
        for (int c = 0; c < eng::CELLS; c++) {
            if (d[c] <= te) E += s.u[op][eng::KW][c];
            if (d[c] <= te - 1) M += s.u[me][eng::KW][c];
            if (d[c] <= 4 && s.u[op][eng::KF][c] > 0) flag = true;
        }
        // spawn sources of the enemy: its base and the hospitals it owns
        int sd = d[m.base_y[op] * eng::W + m.base_x[op]];
        for (int j = 0; j < m.nb; j++)
            if (m.btype[j] == eng::HOSPITAL && s.owner[j] == op) sd = std::min<int>(sd, d[m.by[j] * eng::W + m.bx[j]]);
        if (sd <= te - 1) E += s.res[op] / std::max(1, eng::unit_cost(s, op, eng::KW));
        if (sd <= 3 && s.res[op] >= cfg::UNIT_COST[eng::KF]) flag = true;
        if (V.cv_fg != 0 && !flag) continue;
        const int def = E + 1 - M;
        if (def > bdef) {
            bdef = def;
            best = i;
        }
    }
    return best;
}

// The trigger on the real state s0 (after this turn's base decision, so bot.G.cvm holds gar's converge marks):
//   cv_atg=0: our largest-deficit ENG/HALL (target above);  cv_atg=1: a building the cv stage fired on or abandoned this
//   turn (gar's fields; the analytic target when it names one, else the marked building).  Returns a building index.
template <class B>
inline int trigger(B& bot, const eng::State& s0, int me, int turn) {
    const int t = target(s0, me, bot.V);
    bot.V.att_fix = t;
    if (bot.V.cv_atg == 0) return t;
    const auto& M = bot.G.cvm;
    const eng::Map& m = *s0.m;
    int mk = -1;
    for (int i = 0; i < m.nb; i++) {
        const int c = m.by[i] * eng::W + m.bx[i];
        if (int(M.fire[c]) == turn || int(M.ab[c]) == turn) { mk = i; break; }
    }
    if (mk < 0) { bot.V.att_fix = -1; return -1; }
    bot.V.att_fix = t >= 0 ? t : mk;
    return bot.V.att_fix;
}

// Re-target the opponent (team op) on state s toward our building b: W stacks within r step toward b; the nearest flag
// steps toward b (onto it only when the enemy W next to / on b outnumber ours on b).  The moves are put in FRONT of the
// parsed commands, so the policy's own orders for these stacks find no units left (the engine takes min(count, left)).
inline void retarget(const eng::State& s, int op, int b, eng::Commands& cm, int r) {
    if (b < 0) return;
    const eng::Map& m = *s.m;
    const int me = 1 - op;
    uint8_t d[eng::CELLS];
    const int bc = m.by[b] * eng::W + m.bx[b];
    bfs(m, bc, d);
    std::vector<eng::Cmd> add;
    auto step = [&](int c, int kind, int n) {
        int x = c % eng::W, y = c / eng::W;
        int bk = -1, bd = d[c];
        for (int k = 0; k < 4; k++) {
            int nx = x + eng::DX[k], ny = y + eng::DY[k];
            if (!m.passable(nx, ny)) continue;
            int nd = d[ny * eng::W + nx];
            if (nd < bd) { bd = nd; bk = k; }
        }
        if (bk < 0) return;
        eng::Cmd q;
        q.op = eng::OP_MOVE;
        q.kind = uint8_t(kind);
        q.d1 = uint8_t(bk);
        q.count = n;
        q.x = x;
        q.y = y;
        add.push_back(q);
    };
    int ew_near = 0;
    int fc = -1, fd = 99;
    for (int c = 0; c < eng::CELLS; c++) {
        if (d[c] > r) continue;
        const int w = s.u[op][eng::KW][c];
        if (d[c] <= 1) ew_near += w;
        if (w > 0 && d[c] > 0) step(c, eng::KW, w);
        if (s.u[op][eng::KF][c] > 0 && d[c] > 0 && d[c] < fd) { fd = d[c]; fc = c; }
    }
    if (fc >= 0 && (fd > 1 || ew_near > s.u[me][eng::KW][bc])) step(fc, eng::KF, s.u[op][eng::KF][fc]);
    if (add.empty()) return;
    cm.cmds.insert(cm.cmds.begin(), add.begin(), add.end());
    if (cm.last_prio >= 0) cm.last_prio += int(add.size());
}

// The attacker pass (scale_roll, after the normal search that used only the best HBA model m0 on a triggered turn, with
// pruning off).  For every candidate that could still win (exact: s <= v1), roll it out against "att" and set
// vals[i] = {s_i}, w = {1} so the unchanged decision code picks by s.  Returns false (nothing changed) if the guard fires.
template <class B, class CandV, class OppV>
inline bool att_pass(B& bot, const CandV& cands, const std::vector<int>& ord, std::vector<std::vector<double>>& vals,
                     std::vector<char>& done, std::vector<double>& w, int m0, const OppV& opp_all, const eng::State& s0,
                     uint32_t mask, const p::Init& init, const p::Init& init_o, int me, int H, int K, Clock::time_point t0,
                     double budget, double pr_thr) {
    const Srv2SP& V = bot.V;
    const double rho = std::min(1.0, std::max(0.0, V.cv_rho));
    const int op = 1 - me;
    const int r = int(V.cv_r);
    const auto& on = opp_all[m0];
    const Params& po = bot.XS.m_par[on.mi];
    eng::Commands pc_me, pc_op, a1, a2;
    std::vector<double> sv(cands.size(), 0.0);
    std::vector<char> dn(cands.size(), 0);
    double sb = 0, sbest = 0;
    bool has = false;
    for (int oi = 0; oi < int(ord.size()); oi++) {
        const int ci = ord[oi];
        if (!done[ci] || vals[ci].empty()) continue;
        const auto& c = cands[ci];
        const double v1 = vals[ci][0];
        if (!c.is_base) {
            if (!dn[0]) return false;
            if (v1 <= sb + pr_thr || (has && v1 < sbest)) continue;   // s <= v1: cannot be chosen
        }
        if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) return false;
        eng::parse_commands_into(c.cm, pc_me);
        eng::parse_commands_into(on.cm, pc_op);
        eng::State st = s0;
        { int tg = target(st, me, V); retarget(st, op, tg >= 0 ? tg : V.att_fix, pc_op, r); }
        SimResult res = eng::run_turn(st, me == 1 ? pc_op : pc_me, me == 1 ? pc_me : pc_op);
        bot.work++;
        Memory gm = c.is_base ? bot.G : c.g, go = on.g;
        int h = 1;
        while (!res_done(res) && h < H) {
            if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) return false;
            const int tn = st.turn + 1;
            const bool ov = bot.op_over(tn) != nullptr;
            const Params& pme = (!c.is_base && h < K) ? (ov ? bot.XS.c_early[c.vi] : bot.XS.c_late[c.vi])
                                                      : (ov ? bot.p_op : bot.P);
            p::View v1v = eng::view_of(st, init, tn, mask);
            std::vector<std::string> c1 = pol_call(v1v, init, gm, pme);
            p::View v2 = eng::view_of(st, init_o, tn, mask);
            std::vector<std::string> c2 = pol_call(v2, init_o, go, po);
            eng::parse_commands_into(c1, a1);
            eng::parse_commands_into(c2, a2);
            { int tg = target(st, me, V); retarget(st, op, tg >= 0 ? tg : V.att_fix, a2, r); }
            res = eng::run_turn(st, me == 1 ? a2 : a1, me == 1 ? a1 : a2);
            bot.work++;
            h++;
        }
        const double va = value(st, res, me);
        bot.log_val(va);
        const double sc = (1.0 - rho) * v1 + rho * std::min(v1, va);
        sv[ci] = sc;
        dn[ci] = 1;
        if (c.is_base) sb = sc;
        else if (!has || sc > sbest) { sbest = sc; has = true; }
    }
    if (!dn[0]) return false;
    for (size_t i = 0; i < cands.size(); i++) {
        if (dn[i]) { vals[i].assign(1, sv[i]); done[i] = 1; }
        else done[i] = 0;
    }
    w.assign(1, 1.0);
    bot.V.st_attp++;
    return true;
}

}  // namespace cvatt
}  // namespace srch
}  // namespace a4
