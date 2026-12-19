// cpp/bots/a4/end2.hpp — a9 track `end` (9/30): turn-160 post-search steps (switches in end.hpp, default OFF = a7).
// Included by search.hpp after scale.hpp (needs sim_map / value / team_idx).  Called from Bot::decide after the search.
//
//   en_fts=1   final-turn solver.  On turn 160 the whole outcome is one engine step away, so our F / W moves near
//              buildings are hill-climbed (first improvement; move one unit or a whole stack of a (cell, kind) group to
//              another neighbour cell) against a set of enemy replies: the en_fts_k best-predicting pool models'
//              commands of this turn (scale_roll, HBA error order) and, with en_fts_g=1, a greedy final-turn attacker
//              (every enemy flag steps onto the best adjacent building not theirs, enemy warriors escort those flags or
//              guard their buildings next to our flags, the enemy's money is spawned as warriors at its base).
//              Payoff per reply = 0.7 * outcome + 0.3 * logistic(margin / 3) (+ 1e-4 * army tie-break); the plan with
//              the best worst case is played if it beats the search's move.  Budget: en_fts_n evaluations, the rollout
//              guard (time and emulated work; each engine step counts en_fts_wc work units).
//   en_fts=2   also on turn 159: the plan is scored over two turns, turn 160 being the greedy final turn for BOTH sides
//              (fts_greedy from each side's view), at most en_fts_n2 evaluations.
//   en_spend=1 turn 160: money the final move leaves unspent (beyond every possible capture cost) buys scouts.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numeric>
#include <string>
#include <vector>

namespace a4 {
namespace srch {

template <class B>
inline void en_spend_run(B& bot, std::vector<std::string>& out, const p::View& view, const p::Init& init) {
    const char me = init.team.empty() ? 'K' : init.team[0];
    int my_eng = 0, my_hall = 0;
    bool lib = false;
    for (const auto& b : view.buildings) {
        if (b.owner.empty() || b.owner[0] != me) continue;
        if (b.type == "ENG") my_eng++;
        else if (b.type == "HALL") my_hall++;
        else if (b.type == "LIBRARY") lib = true;
    }
    const int wc = std::max(2, 3 - my_eng);
    int spent = 0;
    for (const auto& ln : out) {
        if (ln.rfind("SPAWN ", 0) != 0 || ln.size() < 9) continue;
        const char k = ln[6];
        const long n = std::strtol(ln.c_str() + 8, nullptr, 10);
        if (n > 0) spent += int(n) * (k == 'F' ? 5 : k == 'W' ? wc : 2);
    }
    int caps = 0;   // every capture our flags could make this turn (on or next to a building not ours)
    for (const auto& b : view.buildings) {
        if (!b.owner.empty() && b.owner[0] == me) continue;
        bool near = false;
        for (const auto& u : view.units)
            if (!u.team.empty() && u.team[0] == me && u.kind == "F" && std::abs(u.x - b.x) + std::abs(u.y - b.y) <= 1) {
                near = true;
                break;
            }
        if (near) caps += std::max(1, 2 * (b.type == "PLAZA" ? 2 : 1) - (lib ? 1 : 0));
    }
    const int income = 10 + 2 * my_hall;
    const int left = view.my_resource - spent;
    int n = left / 2;
    while (n > 0 && std::min(40, left - 2 * n + income) < caps) n--;
    if (n <= 0) return;
    out.push_back("SPAWN S " + std::to_string(n));
    bot.ENS.st_spend++;
}

namespace fts {
struct Grp {
    int cell, kind;
    std::array<int, 5> cnt;   // [0] stay, [1 + d] engine direction d (U D L R)
    bool rel;                 // on / next to a building: searched
};
inline const char DIRC[4] = {'U', 'D', 'L', 'R'};
}  // namespace fts

// the greedy final-turn attacker (enemy side commands)
inline std::vector<std::string> fts_greedy(const eng::Map& map, const p::View& view, const p::Init& init, int me) {
    const int op = 1 - me;
    const char mc = init.team.empty() ? 'K' : init.team[0], oc = init.opp.empty() ? 'Y' : init.opp[0];
    int eF[eng::CELLS] = {}, eW[eng::CELLS] = {}, mF[eng::CELLS] = {};
    for (const auto& u : view.units) {
        const int c = u.y * eng::W + u.x;
        if (c < 0 || c >= eng::CELLS || u.team.empty()) continue;
        if (u.team[0] == oc) {
            if (u.kind == "F") eF[c] += u.count;
            else if (u.kind == "W") eW[c] += u.count;
        } else if (u.team[0] == mc && u.kind == "F") {
            mF[c] += u.count;
        }
    }
    char own[eng::CELLS];
    std::fill(own, own + eng::CELLS, 0);
    int op_eng = 0;
    for (const auto& b : view.buildings) {
        const int c = b.y * eng::W + b.x;
        if (c < 0 || c >= eng::CELLS) continue;
        own[c] = b.owner.empty() ? 'N' : b.owner[0];
        if (b.type == "ENG" && own[c] == oc) op_eng++;
    }
    auto sc = [&](int c) { const int bi = map.bat[c]; return bi >= 0 ? map.bscore[bi] : 0.0; };
    std::vector<std::string> g;
    const int wc = std::max(2, 3 - op_eng);
    const int nsp = view.opp_resource / wc;
    const int ob = init.bases[op].second * eng::W + init.bases[op].first;
    if (nsp > 0) {
        g.push_back("SPAWN W " + std::to_string(nsp));
        eW[ob] += nsp;
    }
    bool atk[eng::CELLS] = {}, dfn[eng::CELLS] = {};
    for (int c = 0; c < eng::CELLS; c++) {
        if (!eF[c]) continue;
        if (map.bat[c] >= 0 && own[c] != oc) { atk[c] = true; continue; }
        int best = -1, bd = 0;
        double bv = -1;
        for (int d = 0; d < 4; d++) {
            const int nx = c % eng::W + eng::DX[d], ny = c / eng::W + eng::DY[d];
            if (!map.passable(nx, ny)) continue;
            const int nc = ny * eng::W + nx;
            if (map.bat[nc] < 0 || own[nc] == oc) continue;
            const double v = sc(nc) + (own[nc] == mc ? 0.01 : 0.0);
            if (v > bv) { bv = v; best = nc; bd = d; }
        }
        if (best < 0) continue;
        g.push_back("MOVE " + std::to_string(c % eng::W) + " " + std::to_string(c / eng::W) + " F " + std::to_string(eF[c]) + " " +
                    fts::DIRC[bd]);
        atk[best] = true;
    }
    for (int c = 0; c < eng::CELLS; c++) {   // their buildings (and neutral ones) with our flag on / next to them
        if (map.bat[c] < 0 || own[c] == mc) continue;
        bool near = mF[c] > 0;
        for (int d = 0; d < 4 && !near; d++) {
            const int nx = c % eng::W + eng::DX[d], ny = c / eng::W + eng::DY[d];
            if (eng::Map::in_bounds(nx, ny) && mF[ny * eng::W + nx]) near = true;
        }
        if (near) dfn[c] = true;
    }
    for (int c = 0; c < eng::CELLS; c++) {
        if (!eW[c]) continue;
        int best = -1, bd = -1;
        double bv = 0;
        auto consider = [&](int t, int d) {
            double v = atk[t] ? sc(t) + 0.5 : (dfn[t] ? sc(t) * 0.9 + 0.1 : 0.0);
            if (v > bv) { bv = v; best = t; bd = d; }
        };
        consider(c, -1);
        for (int d = 0; d < 4; d++) {
            const int nx = c % eng::W + eng::DX[d], ny = c / eng::W + eng::DY[d];
            if (map.passable(nx, ny)) consider(ny * eng::W + nx, d);
        }
        if (best < 0 || bd < 0) continue;
        g.push_back("MOVE " + std::to_string(c % eng::W) + " " + std::to_string(c / eng::W) + " W " + std::to_string(eW[c]) + " " +
                    fts::DIRC[bd]);
    }
    return g;
}

template <class B>
inline void en_fts_run(B& bot, std::vector<std::string>& out, const p::View& view, const p::Init& init, Clock::time_point t0) {
    EndState& Z = bot.ENS;
    const EndSP& E = bot.EN;
    if (Z.m_turn != view.turn || Z.mcmds.empty()) return;
    if (bg_over(bot.B, t0, bot.S.roll_budget, bot.work, bot.wcap)) return;
    Z.st_fts++;
    const int me = team_idx(init.team), op = 1 - me;
    const char mc = init.team.empty() ? 'K' : init.team[0];
    eng::Map map;
    sim_map(map, view, init, [&](const p::Building& b) -> double {
        auto it = bot.rs_score.find(b.id);
        if (it != bot.rs_score.end()) return double(it->second);
        if (b.score >= 0) return double(b.score);
        return prior_score(b.type);
    });
    const eng::State s0 = en_s0(bot, eng::sim_state_from_view(&map, view, init), view.turn);
    // enemy replies: the best-predicting pool models, then the greedy attacker
    std::vector<int> ord(Z.mcmds.size());
    std::iota(ord.begin(), ord.end(), 0);
    const auto& err = bot.XS.err;
    std::stable_sort(ord.begin(), ord.end(), [&](int a, int b) {
        const int ia = Z.mids[a], ib = Z.mids[b];
        const double ea = ia >= 0 && ia < int(err.size()) ? err[ia] : 1.0, eb = ib >= 0 && ib < int(err.size()) ? err[ib] : 1.0;
        return ea < eb;
    });
    std::vector<eng::Commands> resp;
    const int k = std::max(1, std::min(int(E.en_fts_k), int(ord.size())));
    for (int q = 0; q < k; q++) {
        resp.emplace_back();
        eng::parse_commands_into(Z.mcmds[ord[q]], resp.back());
    }
    if (E.en_fts_g != 0) {
        resp.emplace_back();
        eng::parse_commands_into(fts_greedy(map, view, init, me), resp.back());
    }
    // our plan: fixed lines (everything but F / W MOVEs) + per (cell, kind) direction counts
    std::vector<std::string> fixed_lines;
    eng::Commands fixed, one;
    int avail[2][eng::CELLS] = {};
    for (const auto& u : view.units) {
        if (u.team.empty() || u.team[0] != mc || (u.kind != "F" && u.kind != "W")) continue;
        const int c = u.y * eng::W + u.x;
        if (c >= 0 && c < eng::CELLS) avail[u.kind == "F" ? 0 : 1][c] += u.count;
    }
    const int mb = init.bases[me].second * eng::W + init.bases[me].first;
    struct Mv { int k, c, d, n; };
    std::vector<Mv> mvs;
    for (const auto& ln : out) {
        one.clear();
        if (!eng::detail::parse_line(ln, one)) continue;
        const eng::Cmd& c = one.cmds[0];
        if (c.op == eng::OP_MOVE && c.kind <= 1) {
            if (eng::Map::in_bounds(c.x, c.y)) mvs.push_back(Mv{int(c.kind), c.y * eng::W + c.x, int(c.d1), int(c.count)});
            continue;
        }
        fixed_lines.push_back(ln);
        eng::detail::parse_line(ln, fixed);
        if (c.op == eng::OP_SPAWN && c.kind <= 1) {
            const int at = c.has_xy ? (eng::Map::in_bounds(c.x, c.y) ? c.y * eng::W + c.x : -1) : mb;
            if (at >= 0) avail[c.kind][at] += int(c.count);
        } else if (c.op == eng::OP_TELE && c.kind <= 1 && eng::Map::in_bounds(c.x, c.y)) {
            int& a = avail[c.kind][c.y * eng::W + c.x];
            a = std::max(0, a - int(std::min<int64_t>(c.count, 5)));
        }
    }
    std::vector<fts::Grp> gr;
    int gidx[2][eng::CELLS];
    for (int kk = 0; kk < 2; kk++)
        for (int c = 0; c < eng::CELLS; c++) {
            gidx[kk][c] = -1;
            if (avail[kk][c] <= 0) continue;
            bool rel = map.bat[c] >= 0;
            for (int d = 0; d < 4 && !rel; d++) {
                const int nx = c % eng::W + eng::DX[d], ny = c / eng::W + eng::DY[d];
                if (eng::Map::in_bounds(nx, ny) && map.bat[ny * eng::W + nx] >= 0) rel = true;
            }
            gidx[kk][c] = int(gr.size());
            gr.push_back(fts::Grp{c, kk, {avail[kk][c], 0, 0, 0, 0}, rel});
        }
    for (const auto& m : mvs) {
        const int gi = gidx[m.k][m.c];
        if (gi < 0 || m.d < 0 || m.d > 3) continue;
        const int nx = m.c % eng::W + eng::DX[m.d], ny = m.c / eng::W + eng::DY[m.d];
        if (!map.passable(nx, ny)) continue;
        const int n = std::min(m.n, gr[gi].cnt[0]);
        gr[gi].cnt[0] -= n;
        gr[gi].cnt[1 + m.d] += n;
    }
    bool any_rel = false;
    for (const auto& g : gr) any_rel = any_rel || g.rel;
    if (!any_rel) return;
    eng::Commands plan;
    auto build = [&]() {
        plan = fixed;
        for (const auto& g : gr)
            for (int d = 0; d < 4; d++) {
                if (g.cnt[1 + d] <= 0) continue;
                eng::Cmd c;
                c.op = eng::OP_MOVE;
                c.kind = uint8_t(g.kind);
                c.x = g.cell % eng::W;
                c.y = g.cell / eng::W;
                c.count = g.cnt[1 + d];
                c.d1 = uint8_t(d);
                plan.cmds.push_back(c);
            }
    };
    const double wv = E.en_fts_wc;
    auto pay = [&](const SimResult& res, const eng::State& st) -> double {
        if (!res_done(res)) return value(st, res, me);
        const eng::Result& r = *res;
        const double o = r.winner == me ? 1.0 : (r.winner == 2 ? 0.5 : 0.0);
        const double m = r.score[me] - r.score[op];
        const double a = double(eng::unit_value(st, me) - eng::unit_value(st, op));
        return 0.7 * o + 0.3 / (1.0 + std::exp(-m / 3.0)) + 1e-4 * std::tanh(a / 30.0);
    };
    bool stop = false;
    double wacc = 0;
    const bool two = view.turn < 160;   // en_fts=2 on turn 159: turn 160 = greedy final turn for both sides
    const p::Init init_o = opp_init(init);
    eng::Commands g1, g2;
    // worst case over the replies; stops early once it cannot beat `bound`
    auto eval = [&](double bound) -> double {
        build();
        double mn = 9.0;
        for (const auto& rc : resp) {
            eng::State st = s0;
            SimResult res = eng::run_turn(st, me == 1 ? rc : plan, me == 1 ? plan : rc);
            wacc += wv;
            if (two && !res_done(res)) {
                const int tn = st.turn + 1;
                eng::parse_commands_into(fts_greedy(map, eng::view_of(st, init_o, tn, 0u), init_o, op), g1);   // ours
                eng::parse_commands_into(fts_greedy(map, eng::view_of(st, init, tn, 0u), init, me), g2);       // theirs
                res = eng::run_turn(st, me == 1 ? g2 : g1, me == 1 ? g1 : g2);
                wacc += 2.0 * wv;
            }
            if (wacc >= 1.0) { bot.work += (long long)wacc; wacc -= std::floor(wacc); }
            mn = std::min(mn, pay(res, st));
            if (mn <= bound) break;
        }
        Z.st_fts_ev++;
        return mn;
    };
    double cur = eval(-1.0);
    const double v0 = cur;
    int evals = 1;
    const int nmax = std::max(1, int(two ? E.en_fts_n2 : E.en_fts_n));
    bool improved = true, changed = false;
    while (improved && !stop) {
        improved = false;
        for (size_t gi = 0; gi < gr.size() && !stop; gi++) {
            if (!gr[gi].rel) continue;
            const int c = gr[gi].cell;
            for (int d1 = 0; d1 < 5 && !stop; d1++) {
                for (int d2 = 0; d2 < 5 && !stop; d2++) {
                    if (d1 == d2 || gr[gi].cnt[d1] <= 0) continue;
                    if (d2 > 0 && !map.passable(c % eng::W + eng::DX[d2 - 1], c / eng::W + eng::DY[d2 - 1])) continue;
                    const int all = gr[gi].cnt[d1];
                    const int amts[2] = {all, 1};
                    for (int ai = 0; ai < 2 && !stop; ai++) {
                        const int a = amts[ai];
                        if (a <= 0 || (ai == 1 && all == 1)) continue;
                        if (gr[gi].cnt[d1] < a) continue;
                        if (evals >= nmax || bg_over(bot.B, t0, bot.S.roll_budget, bot.work, bot.wcap)) { stop = true; break; }
                        gr[gi].cnt[d1] -= a;
                        gr[gi].cnt[d2] += a;
                        const double v = eval(cur);
                        evals++;
                        if (v > cur + 1e-12) {
                            cur = v;
                            improved = true;
                            changed = true;
                        } else {
                            gr[gi].cnt[d2] -= a;
                            gr[gi].cnt[d1] += a;
                        }
                    }
                }
            }
        }
    }
    if (!changed || !(cur > v0 + 1e-12)) return;
    Z.st_fts_sw++;
    std::vector<std::string> nout = fixed_lines;
    for (const auto& g : gr)
        for (int d = 0; d < 4; d++)
            if (g.cnt[1 + d] > 0)
                nout.push_back("MOVE " + std::to_string(g.cell % eng::W) + " " + std::to_string(g.cell / eng::W) + " " +
                               (g.kind == 0 ? "F" : "W") + " " + std::to_string(g.cnt[1 + d]) + " " + fts::DIRC[d]);
    out.swap(nout);
}

// after the search (Bot::decide): turn-160 steps
template <class B>
inline void en_post(B& bot, std::vector<std::string>& out, const p::View& view, const p::Init& init, Clock::time_point t0) {
    if (view.turn < 160 && !(view.turn == 159 && bot.EN.en_fts >= 2)) return;
    if (bot.EN.en_fts != 0) {
        try {
            en_fts_run(bot, out, view, init, t0);
        } catch (...) {
        }
    }
    if (bot.EN.en_spend != 0 && view.turn >= 160) en_spend_run(bot, out, view, init);
}

}  // namespace srch
}  // namespace a4
