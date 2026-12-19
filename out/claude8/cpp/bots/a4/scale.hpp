// cpp/bots/a4/scale.hpp — agent cpp_scale (a6 loop): a scaled / generalised rollout behind sc_* switches.
// Included by search.hpp after the engine/policy glue and value(), before struct Bot.
// With sc=0 (default) nothing here runs and the bot is exactly a5.  With sc=1 and every other sc_* switch at its
// default, scale_roll reproduces Bot::roll_inner exactly (same models, candidates, order, values, decision).
//
// Switches (Bot::apply "k=v"):
//   sc=1          use scale_roll instead of the roll_inner body
//   sc_mset=N     opponent-model pool (SC_MSETS[N]); 0 = OPP_MODELS order (self, agg, a1, def) = a5
//   sc_cset=N     candidate list; 0 = ROLL_VARIANTS (a5), 1 = + the first 6 SC_EXTRA_CANDS, 2 = + 14, 3 = + 24
//                 (roll_ncand / roll_opp still set how many are used)
//   sc_hba=1      Bayesian opponent weighting: every pool model predicts the enemy F/W placement of the next turn
//                 (one engine step from this turn: our base move + the model's move); an EMA (sc_alpha) of the
//                 total-variation error ranks the models; the roll_opp best are simulated and weighted
//                 w ~ exp(-10 * sc_beta * (err - min err))
//   sc_rho=r      decision value = (1 - r) * weighted mean + r * min over the simulated models (1 = maximin = a5)
//   sc_trust=t    (hba) switch threshold += t * (min error of the used models)
//   sc_tcut=c     (hba) never switch when the min error of the used models is above c
//   sc_commit=K   the candidate's parameters are followed for the first K simulated turns (1 = this turn only)
#pragma once
#include <array>
#include <cstdlib>
#include <optional>
#include <string>
#include <vector>

#include "cpp/bots/a4/cvatt.hpp"   // a9 converge v1c attacker model (cv_att, default off = a7)

namespace a4 {
namespace srch {

struct ScaleSP {
    double sc = 0, sc_mset = 0, sc_cset = 0, sc_hba = 0, sc_alpha = 0.3, sc_beta = 4.0, sc_rho = 1.0, sc_trust = 0.0,
           sc_tcut = 9.0, sc_commit = 1;
    bool set(const std::string& k, double v) {
#define A4_SC(name) \
    if (k == #name) { name = v; return true; }
        A4_SC(sc) A4_SC(sc_mset) A4_SC(sc_cset) A4_SC(sc_hba) A4_SC(sc_alpha) A4_SC(sc_beta) A4_SC(sc_rho)
        A4_SC(sc_trust) A4_SC(sc_tcut) A4_SC(sc_commit)
#undef A4_SC
        return false;
    }
};

// ------------------------------------------------------------------ opponent models
// spec == nullptr: P (the bot's own parameters) + over; otherwise Params::from_spec(spec) (a full, different bot)
struct ScModel {
    const char* name;
    const char* spec;
    OverList over;
};
inline const std::vector<ScModel>& sc_models() {
    static const std::vector<ScModel> M = {
        {"self", nullptr, {}},                                                                              // 0
        {"agg", nullptr, {{"s_enemyb", 0.6}, {"s_chase", 3.5}, {"late_att", 1.0}, {"econ_gar", 5}, {"hall_gar", 5}}},  // 1
        {"a1", nullptr, OP_A1},                                                                             // 2
        {"def", nullptr, {{"econ_gar", 10}, {"hall_gar", 10}, {"garrison_hot", 2}, {"danger_mult", 0.7}}},  // 3
        // ---- new (a6): big garrisons / low aggression, all-in rush, many flags, a3 base policy (no gd/blotto/mf)
        {"turtle", nullptr, {{"econ_gar", 12}, {"hall_gar", 12}, {"s_enemyb", 0.1}, {"s_chase", 1.5}, {"late_att", 0.3}}},  // 4
        {"rush", nullptr,
         {{"s_enemyb", 0.9}, {"s_chase", 4.0}, {"late_att", 1.5}, {"econ_gar", 3}, {"hall_gar", 3}, {"f_cap_early", 5}}},  // 5
        {"flag", nullptr, {{"f_cap_early", 9}, {"f_cap_mid", 6}, {"f_cap_late", 6}}},                       // 6
        {"a3base", "a3_base", {}},                                                                          // 7
        // ---- the a1-family league specs (= broad-pool opponents; eval-pool models, report separately)
        {"x11", "a2?adapt=1&bold=0.95&danger_mult=0.33&depot_gain=2.38&early_turn=31&econ_gar=8&econ_gar_f=0.1&econ_gar_r=6&eng_deny=36.0&eng_gain=56.0&esc_mult=1.26&f_cap_early=7&f_cap_late=3&f_cap_mid=2&final_rush=0&gar_r=5&garrison=1&garrison_hot=1&guard_tf=3&hall_gain=11.03&hall_gar=2&late_att=1.13&late_def=0.59&pred_model=0.35&race_lose_mult=0.55&s_chase=1.89&s_enemyb=0.2&s_own=0.26&s_sup=1.14&sym=1&tele=1", {}},  // 8
        {"x13", "a2?adapt=0&bold=0.96&danger_mult=0.28&depot_gain=2.54&early_turn=26&econ_gar=8&econ_gar_f=0.11&econ_gar_r=6&eng_deny=40.5&eng_gain=47.98&esc_mult=0.55&f_cap_early=5&f_cap_late=3&f_cap_mid=5&final_rush=0&gar_r=5&garrison=1&garrison_hot=1&guard_tf=4&hall_gain=8.5&hall_gar=9&late_att=1.0&late_def=1.27&pred_model=0.05&race_lose_mult=0.69&s_chase=1.78&s_enemyb=0.3&s_own=0.22&s_sup=0.7&sym=1&tele=1", {}},  // 9
        {"ours18", "a2?adapt=0&bold=1.0&danger_mult=0.42&depot_gain=2.99&early_turn=20&econ_gar=8&econ_gar_f=0.12&econ_gar_r=5&endgame=0&eng_deny=30.01&eng_gain=56.15&esc_mult=0.77&f_cap_early=6&f_cap_late=4&f_cap_mid=4&final_rush=1&gar_r=5&garrison=1&garrison_hot=1&guard_tf=3&hall_gain=17.35&hall_gar=8&keyguard=0&kg_r=3&kg_tf=2&late_att=0.5&late_def=1.02&pred_model=0.17&race_lose_mult=0.63&s_chase=2.41&s_enemyb=0.24&s_own=0.44&s_sup=0.69&sym=0&tele=1", {}},  // 10
        {"ours26", "a2?adapt=0&bold=0.99&danger_mult=0.46&depot_gain=2.66&early_turn=21&econ_gar=7&econ_gar_f=0.16&econ_gar_r=5&endgame=1&eng_deny=32.23&eng_gain=57.67&esc_mult=0.75&f_cap_early=7&f_cap_late=4&f_cap_mid=4&final_rush=1&gar_r=5&garrison=1&garrison_hot=1&guard_tf=2&hall_gain=16.76&hall_gar=7&keyguard=2&kg_r=3&kg_tf=2&late_att=0.5&late_def=1.09&pred_model=0.52&race_lose_mult=0.79&s_chase=2.62&s_enemyb=0.24&s_own=0.36&s_sup=0.84&sym=1&tele=1", {}},  // 11
        {"a1x", "a1", {}},                                                                                  // 12
    };
    return M;
}
// pool sets (indices into sc_models()); the first entries are used first without hba
inline const std::vector<std::vector<int>> SC_MSETS = {
    {0, 1, 2, 3},                                   // 0: a5 (OPP_MODELS)
    {0, 1, 2, 3, 4, 5, 6, 7},                       // 1: a5 + turtle, rush, flag, a3base
    {0, 1, 2, 3, 4, 5},                             // 2: a5 + turtle, rush
    {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12},     // 3: 1 + the league specs (eval-pool models)
    {0, 1, 2, 3, 7},                                // 4: a5 + a3base
    {0, 2, 3, 4, 5, 7},                             // 5: self, a1, def, turtle, rush, a3base
};

// ------------------------------------------------------------------ extra rollout candidates (after ROLL_VARIANTS)
inline const std::vector<Named> SC_EXTRA_CANDS = {
    {"rush", {{"s_enemyb", 0.9}, {"s_chase", 4.0}, {"late_att", 1.5}, {"econ_gar", 3}, {"hall_gar", 3}}},
    {"turtle", {{"econ_gar", 12}, {"hall_gar", 12}, {"garrison_hot", 2}, {"s_enemyb", 0.1}, {"s_chase", 1.5}}},
    {"eco", {{"eng_gain", 68.0}, {"hall_gain", 22.0}}},
    {"dang", {{"danger_mult", 0.8}}},
    {"kg3", {{"keyguard", 3}}},
    {"late", {{"late_att", 1.2}, {"late_def", 0.6}}},
    // ---- sc_cset=2 adds these as well
    {"sup", {{"s_sup", 1.3}, {"s_own", 0.6}}},
    {"nopred", {{"pred_model", 0.0}}},
    {"thin", {{"econ_gar", 4}, {"hall_gar", 4}}},
    {"f5", {{"f_cap_early", 8}, {"f_cap_mid", 5}, {"f_cap_late", 5}}},
    {"nogd", {{"gd", 0}}},
    {"chase", {{"chase_r", 2}, {"s_chase", 3.0}}},
    {"esc", {{"esc_mult", 1.3}}},
    {"thr", {{"t_off", 1.0}}},
    // ---- sc_cset=3 adds these as well
    {"kg1", {{"keyguard", 1}}},
    {"noblot", {{"blotto", 0}}},
    {"nomf", {{"mf", 0}}},
    {"trap0", {{"trap", 0}}},
    {"dlo", {{"danger_mult", 0.25}}},
    {"race", {{"race_lose_mult", 1.0}}},
    {"eng2", {{"eng_gain", 100.0}, {"eng_deny", 60.0}}},
    {"depot", {{"depot_gain", 5.0}}},
    {"sen", {{"s_enemyb", 0.4}}},
    {"gh3", {{"garrison_hot", 3}}},
};
// sc_cset=1 uses the first 6 extras, 2 the first 14, 3 all 24
inline constexpr int SC_EXTRA_N[4] = {0, 6, 14, 24};

struct ScaleState {
    bool built = false, b_has = false, inited = false, has_pred = false;
    int b_idx = -1;
    std::vector<int> pool;                    // model indices
    std::vector<Params> m_par;                // parameters per pool model
    std::vector<Params> c_early, c_late;      // candidate parameters (turn <= op_T with the opening override / later)
    std::vector<Memory> gopp;                 // live memory per pool model
    std::vector<double> err;                  // EMA prediction error per pool model
    std::vector<std::array<uint16_t, 2 * eng::CELLS>> pred;   // predicted enemy F/W counts per pool model
    // diagnostics
    int use_cnt[16] = {0};
    double minerr_sum = 0;
    int minerr_n = 0;
};

template <class B>
inline void scale_build(B& bot) {
    const ScaleSP& X = bot.X;
    ScaleState& XS = bot.XS;
    int ms = int(X.sc_mset);
    if (ms < 0 || ms >= int(SC_MSETS.size())) ms = 0;
    const auto& M = sc_models();
    if (XS.pool.empty()) {
        XS.pool = SC_MSETS[ms];
        XS.m_par.clear();
        for (int mi : XS.pool) {
            if (M[mi].spec) {
                XS.m_par.push_back(Params::from_spec(M[mi].spec));
            } else {
                Params q = bot.P;
                pol_over(q, M[mi].over);
                XS.m_par.push_back(q);
            }
        }
        if (bot.P.mass_opp != 0) {   // a8 mass (mass.hpp): mass-warrior pool model (default off = a7)
            XS.pool.push_back(15);
            Params q = bot.P;
            mass_model(q);
            XS.m_par.push_back(q);
        }
        if (bot.E.evo_opp > 0) evo_opp_build(bot);   // a9 evo_opp (evo.hpp): evolved opponent-model slots (default off = a7)
    }
    std::vector<const Named*> cl;
    for (const auto& v : ROLL_VARIANTS) cl.push_back(&v);
    const int cset = std::max(0, std::min(3, int(X.sc_cset)));
    for (int e = 0; e < int(SC_EXTRA_CANDS.size()) && e < SC_EXTRA_N[cset]; e++) cl.push_back(&SC_EXTRA_CANDS[e]);
    if (bot.P.fi_cand != 0) fight_cands(cl, int(bot.P.fi_cand));   // a9 fight (fight_search.hpp) (default off = a7)
    if (bot.P.fi_cvc != 0) fight_cvc(cl, int(bot.P.fi_cvc));   // a9 fight converge cv0 candidate (fight_search.hpp) (default off = a7)
    if (bot.P.csd_cand != 0) { static const Named csd_c{"csd", {{"csd", 2}}}; cl.push_back(&csd_c); }   // csp-def mode (i): rollout candidate {csd=2} (csp_def.hpp) (default off = a8)
    if (bot.P.cl_cand != 0) cl_cands(cl, int(bot.P.cl_cand));   // csp-claim C3 / C5 rollout candidates (csp_claim_s.hpp) (default off = a8)
    if (bot.P.ce_cand != 0) { static const Named CE_CAND{"csp_end", {{"ce_use", 1}}}; cl.push_back(&CE_CAND); }   // csp-end C2 mode (i) rollout candidate (csp_end.hpp) (default off = a8)
    int nc =std::max(0, std::min(int(bot.S.roll_ncand), int(cl.size())));
    XS.c_early.clear();
    XS.c_late.clear();
    for (int ci = 0; ci < nc; ci++) {
        Params a = bot.p_op;
        pol_over(a, cl[ci]->over);
        XS.c_early.push_back(a);
        Params b = bot.P;
        pol_over(b, cl[ci]->over);
        XS.c_late.push_back(b);
    }
    XS.built = true;
    XS.b_has = bot.os_has_idx;
    XS.b_idx = bot.os_idx;
}

template <class B>
std::vector<std::string> scale_roll(B& bot, const p::View& view, const p::Init& init, Clock::time_point t0) {
    const SP& S = bot.S;
    const ScaleSP& X = bot.X;
    ScaleState& XS = bot.XS;
    bool first = pol_empty(bot.G);
    std::optional<Memory> g_pre;
    if (!first) g_pre = bot.G;
    std::vector<std::string> base_cmds = bot.open_decide(view, init);
    try {
        if (!bot.cache_ok) bot.build_cache();
        if (!XS.built || XS.b_has != bot.os_has_idx || XS.b_idx != bot.os_idx) scale_build(bot);
        const int me = team_idx(init.team);
        const int op = 1 - me;
        for (const auto& b : view.buildings) {
            if (b.score >= 0) {
                if (int(bot.rs_shown.size()) <= b.id) bot.rs_shown.resize(b.id + 1, 0);
                bot.rs_shown[b.id] = 1;
                bot.rs_score[b.id] = b.score;
            }
        }
        const int npool = int(XS.m_par.size());
        if (!XS.inited) {
            bot.init_o = opp_init(init);
            bot.rs_init = true;
            XS.gopp.assign(npool, Memory{});
            XS.err.assign(npool, 0.5);
            XS.inited = true;
        }
        const p::Init& init_o = bot.init_o;
        const bool hba = X.sc_hba != 0;
        // Bayesian opponent modelling: last turn's predictions vs the observed enemy F/W placement now
        if (hba && XS.has_pred) {
            std::array<int, 2 * eng::CELLS> obs{};
            int tot = 0;
            for (const auto& u : view.units) {
                if (u.team != init.opp || u.kind == "S") continue;
                int k = u.kind == "F" ? 0 : 1;
                int c = u.y * eng::W + u.x;
                if (c < 0 || c >= eng::CELLS) continue;
                obs[k * eng::CELLS + c] += u.count;
                tot += u.count;
            }
            const double a = X.sc_alpha;
            for (int mi = 0; mi < npool; mi++) {
                long long e = 0;
                for (int c = 0; c < 2 * eng::CELLS; c++) e += std::llabs((long long)XS.pred[mi][c] - obs[c]);
                double ee = double(e) / (2.0 * double(std::max(1, tot)));
                XS.err[mi] = (1.0 - a) * XS.err[mi] + a * ee;
            }
        }
        if (hba && XS.has_pred && bot.E.evo_opp > 0) evo_opp_step(bot, view);   // a9 evo_opp (evo.hpp) (default off = a7)
        // pool models decide from the real opponent's view every turn (keeps their memory going)
        p::View vo = view;
        std::swap(vo.my_resource, vo.opp_resource);
        vo.team = init_o.team;
        vo.opp = init_o.opp;
        for (auto& b : vo.buildings)
            if (!(b.id >= 0 && b.id < int(bot.rs_shown.size()) && bot.rs_shown[b.id])) b.score = -1;
        struct OppNow {
            int mi;
            std::vector<std::string> cm;
            Memory g;
        };
        std::vector<OppNow> opp_all;
        opp_all.reserve(npool);
        for (int mi = 0; mi < npool; mi++) {
            std::vector<std::string> cm = pol_call(vo, init_o, XS.gopp[mi], XS.m_par[mi]);
            opp_all.push_back(OppNow{mi, std::move(cm), XS.gopp[mi]});
        }
        if (bot.EN.en_fts != 0) en_keep(bot, opp_all, view.turn);   // a9 end en_fts (default off = a7)
        eng::Map map;
        sim_map(map, view, init, [&](const p::Building& b) -> double {
            auto it = bot.rs_score.find(b.id);
            if (it != bot.rs_score.end()) return double(it->second);
            if (b.score >= 0) return double(b.score);
            return info::sim_prior(bot.rs_score, view, b, prior_score);   // a9 info inf_mir / inf_pri (off = a7)
        });
        const uint32_t mask = shown_mask(map, bot.rs_shown);
        const eng::State s0 = en_s0(bot, eng::sim_state_from_view(&map, view, init), view.turn);   // a9 end en_occ (default off = a7)
        const int s2att = (bot.V.cv_att != 0 || bot.V.cv_diag != 0) ? cvatt::trigger(bot, s0, me, view.turn) : -1;   // a9 converge v1c (cvatt.hpp)
        const bool s2a = bot.V.cv_att != 0 && s2att >= 0; bot.V.last_trig = s2att; bot.V.last_vi = -2; bot.V.st_att += s2a;   // a9 v1c
        eng::Commands pc_me, pc_op, a1, a2;
        p::View v1, v2;   // perf: rollout views reused across simulated turns (view_of_into keeps the capacity)
        if (hba) {
            eng::parse_commands_into(base_cmds, pc_me);
            XS.pred.resize(npool);
            for (int mi = 0; mi < npool; mi++) {
                eng::parse_commands_into(opp_all[mi].cm, pc_op);
                eng::State st1 = s0;
                eng::run_turn(st1, me == 1 ? pc_op : pc_me, me == 1 ? pc_me : pc_op);
                for (int c = 0; c < eng::CELLS; c++) {
                    XS.pred[mi][c] = st1.u[op][eng::KF][c];
                    XS.pred[mi][eng::CELLS + c] = st1.u[op][eng::KW][c];
                }
            }
            XS.has_pred = true;
        }
        // models simulated this turn (+ decision weights)
        const int nuse = std::max(1, std::min(int(S.roll_opp), npool) - (s2a ? 1 : 0));   // a9 v1c: att replaces the 2nd model
        std::vector<int> use;
        if (hba) {
            std::vector<int> ord(npool);
            for (int i = 0; i < npool; i++) ord[i] = i;
            std::stable_sort(ord.begin(), ord.end(), [&](int x, int y) { return XS.err[x] < XS.err[y]; });
            use.assign(ord.begin(), ord.begin() + nuse);
        } else {
            for (int i = 0; i < nuse; i++) use.push_back(i);
        }
        double minerr = 0;
        std::vector<double> w(use.size(), 1.0 / double(use.size()));
        if (hba) {
            minerr = XS.err[use[0]];
            for (int j : use) minerr = std::min(minerr, XS.err[j]);
            double sw = 0;
            for (size_t j = 0; j < use.size(); j++) {
                w[j] = std::exp(-X.sc_beta * (XS.err[use[j]] - minerr) * 10.0);
                sw += w[j];
            }
            for (auto& x : w) x /= sw;
        }
        int rem = cfg::TOTAL_TURNS - view.turn;
        if (first || view.turn < S.roll_from || view.turn > S.roll_to || rem < bot.V.rem_min()) return base_cmds;   // a8 srv2 roll_last (a7: rem < 1)
        const int K = std::max(1, int(X.sc_commit));
        struct Cand {
            std::vector<std::string> cm;
            Memory g;
            bool is_base;
            int vi;
        };
        std::vector<Cand> cands;
        cands.push_back(Cand{base_cmds, Memory{}, true, -1});
        const bool early = bot.op_over(view.turn) != nullptr;
        for (size_t ci = 0; ci < XS.c_early.size(); ci++) {
            Memory g = *g_pre;
            std::vector<std::string> cm = pol_call(view, init, g, early ? XS.c_early[ci] : XS.c_late[ci]);
            bool dup = false;
            for (auto& c : cands)
                if (c.cm == cm) { dup = true; break; }
            if (!dup || (K > 1 && bot.V.kdedup == 0)) {   // a8 srv2 kdedup: drop duplicates also with sc_commit > 1
                if (!dup && ci + 1 < fi_pkn(bot.P)) bot.st_distinct[ci + 1]++;   // a9 fight fi_stw (diagnostic; a7: < 16)
                cands.push_back(Cand{std::move(cm), std::move(g), false, int(ci)});
            }
        }
        if (cands.size() == 1 && !(bot.E.evo != 0 && bot.E.evo_solo != 0)) return base_cmds;   // a9 evo_solo (a7: size 1 -> base)
        if (hba) {
            for (int j : use)
                if (XS.pool[j] < 16) XS.use_cnt[XS.pool[j]]++;
            XS.minerr_sum += minerr;
            XS.minerr_n++;
        }
        const int H = int(S.roll_h);
        const double budget = S.roll_budget;
        // a7 (budget.hpp): vals by candidate index; evaluation order (roll_order); anytime cut (roll_any)
        std::vector<std::vector<double>> vals(cands.size());
        std::vector<char> done(cands.size(), 0);
        const std::vector<int> ord = bot.bg_order(cands);
        bool cut = false;
        // a7 roll_prune (maximin only, sc_rho == 1): exact cut-off against base + threshold / best completed
        const bool prune = bot.B.roll_prune != 0 && X.sc_rho == 1.0 && !s2a;   // a9 v1c: no maximin pruning on att turns
        const double pr_thr = S.roll_margin + (hba ? X.sc_trust * minerr : 0.0);
        double pr_best = 0, base_min = 0;
        bool pr_has = false;
        // a8 srv2 (srv2.hpp): pr_mix = exact pruning for sc_rho < 1 (claude3); dp = per-model values of every evaluated
        // candidate (pruned ones included) for the deepening passes
        const bool mixp = bot.V.pr_mix != 0 && bot.B.roll_prune != 0 && X.sc_rho < 1.0;
        double mix_base = 0, mix_best = 0;
        bool mix_has = false;
        std::vector<std::vector<double>> dp_per(bot.V.dp != 0 ? cands.size() : 0);
        for (int oi = 0; oi < int(ord.size()) && !cut; oi++) {
            auto& c = cands[ord[oi]];
            bool pruned = false;
            double pmin = 2.0;
            std::vector<double> per(use.size(), 2.0);   // a7: by position in use (evaluated in order mo)
            int amin = -1;
            eng::parse_commands_into(c.cm, pc_me);
            const Memory& gc = c.is_base ? bot.G : c.g;
            const std::vector<int> mo = bot.bg_morder(use);
            for (int q = 0; q < int(mo.size()); q++) {
                const int pj = mo[q], j = use[pj];
                const OppNow& on = opp_all[j];
                if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) {   // a7: = secs_since(t0) > budget
                    bot.st_abort++;
                    if (bot.B.roll_any == 0) return base_cmds;
                    cut = true;
                    break;
                }
                eng::parse_commands_into(on.cm, pc_op);
                eng::State st = s0;
                SimResult res = eng::run_turn(st, me == 1 ? pc_op : pc_me, me == 1 ? pc_me : pc_op);
                bot.work++;   // a7
                Memory gm = gc, go = on.g;
                const Params& po = XS.m_par[on.mi];
                int h = 1;
                while (!res_done(res) && h < H) {
                    if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) {   // a7: = secs_since(t0) > budget
                        bot.st_abort++;
                        if (bot.B.roll_any == 0) return base_cmds;
                        cut = true;
                        break;
                    }
                    int tn = st.turn + 1;
                    const bool ov = bot.op_over(tn) != nullptr;
                    const Params& pme = (!c.is_base && h < K) ? (ov ? XS.c_early[c.vi] : XS.c_late[c.vi])
                                                              : (ov ? bot.p_op : bot.P);
                    eng::view_of_into(v1, st, init, tn, mask);
                    std::vector<std::string> c1 = pol_call(v1, init, gm, pme);
                    eng::view_of_into(v2, st, init_o, tn, mask);
                    std::vector<std::string> c2 = pol_call(v2, init_o, go, po);
                    eng::parse_commands_into(c1, a1);
                    eng::parse_commands_into(c2, a2);
                    res = eng::run_turn(st, me == 1 ? a2 : a1, me == 1 ? a1 : a2);
                    bot.work++;   // a7
                    h++;
                }
                if (cut) break;   // a7
                double v = value(st, res, me);
                bot.log_val(v);
                per[pj] = v;
                if (amin < 0 || v < pmin) amin = j;
                pmin = std::min(pmin, v);
                if (prune && !c.is_base && done[0] && (pmin <= base_min + pr_thr || (pr_has && pmin < pr_best))) {
                    pruned = true;   // a7 roll_prune
                    break;
                }
                if (mixp && !c.is_base && done[0]) {   // a8 srv2 pr_mix (claude3): upper bound of the mixed value
                    const double ub = s2_mix_ub(per, w, X.sc_rho, pmin);
                    if (ub <= mix_base + pr_thr || (mix_has && ub < mix_best)) {
                        pruned = true;
                        break;
                    }
                }
            }
            if (!cut && amin >= 0 && amin < 16) bot.st_minm[amin]++;   // a7: which model gave the minimum
            if (!cut && !dp_per.empty()) dp_per[ord[oi]] = per;   // a8 srv2 dp
            if (!cut && !pruned) {
                vals[ord[oi]] = std::move(per);
                done[ord[oi]] = 1;
                if (c.is_base) base_min = pmin;
                else if (!pr_has || pmin > pr_best) { pr_best = pmin; pr_has = true; }
                if (mixp) {   // a8 srv2 pr_mix
                    const double sc = s2_mix(vals[ord[oi]], w, X.sc_rho);
                    if (c.is_base) mix_base = sc;
                    else if (!mix_has || sc > mix_best) { mix_best = sc; mix_has = true; }
                }
            }
        }
        if (!done[0]) return base_cmds;   // a7: the base itself was cut
        if (!cut) bot.st_turns++;
        // a8 srv2 (dp / dv): one rollout of candidate c against pool model j for Hx turns, exactly as in the loop above;
        // returns 3.0 when the guard fires
        auto s2_sim = [&](const Cand& c, int j, int Hx) -> double {
            const OppNow& on = opp_all[j];
            if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) return 3.0;
            eng::parse_commands_into(c.cm, pc_me);
            eng::parse_commands_into(on.cm, pc_op);
            eng::State st = s0;
            SimResult res = eng::run_turn(st, me == 1 ? pc_op : pc_me, me == 1 ? pc_me : pc_op);
            bot.work++;
            Memory gm = c.is_base ? bot.G : c.g, go = on.g;
            const Params& po = XS.m_par[on.mi];
            int h = 1;
            while (!res_done(res) && h < Hx) {
                if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) return 3.0;
                int tn = st.turn + 1;
                const bool ov = bot.op_over(tn) != nullptr;
                const Params& pme = (!c.is_base && h < K) ? (ov ? XS.c_early[c.vi] : XS.c_late[c.vi]) : (ov ? bot.p_op : bot.P);
                eng::view_of_into(v1, st, init, tn, mask);
                std::vector<std::string> c1 = pol_call(v1, init, gm, pme);
                eng::view_of_into(v2, st, init_o, tn, mask);
                std::vector<std::string> c2 = pol_call(v2, init_o, go, po);
                eng::parse_commands_into(c1, a1);
                eng::parse_commands_into(c2, a2);
                res = eng::run_turn(st, me == 1 ? a2 : a1, me == 1 ? a1 : a2);
                bot.work++;
                h++;
            }
            const double v = value(st, res, me);
            bot.log_val(v);
            return v;
        };
        std::vector<int> s2_models = use;   // a8 srv2: the models behind vals / w (dp may extend them)
        // a8 srv2 dp (srv2.hpp): budget-adaptive deepening over the opponent models.  Pass m repeats the search above
        // with the m best models (cached values reused, same exact pruning); a pass the guard cuts is discarded.
        if (!dp_per.empty() && !cut) {
            const int mmax = std::max(nuse, std::min(int(bot.V.dp_max), npool));
            std::vector<int> use2;
            if (hba) {
                std::vector<int> o2(npool);
                for (int i = 0; i < npool; i++) o2[i] = i;
                std::stable_sort(o2.begin(), o2.end(), [&](int x, int y) { return XS.err[x] < XS.err[y]; });
                use2.assign(o2.begin(), o2.begin() + mmax);   // first nuse = use
            } else {
                for (int i = 0; i < mmax; i++) use2.push_back(i);
            }
            std::vector<std::vector<double>> cv(cands.size(), std::vector<double>(mmax, 2.0));
            for (size_t i = 0; i < cands.size(); i++)
                for (int q = 0; q < nuse && q < int(dp_per[i].size()); q++) cv[i][q] = dp_per[i][q];
            for (int m = nuse + 1; m <= mmax; m++) {
                std::vector<double> wm(m, 1.0 / double(m));
                if (hba) {
                    double sw = 0;
                    for (int q = 0; q < m; q++) {
                        wm[q] = std::exp(-X.sc_beta * (XS.err[use2[q]] - minerr) * 10.0);
                        sw += wm[q];
                    }
                    for (auto& x : wm) x /= sw;
                }
                const std::vector<int> mo2 = bot.bg_morder(std::vector<int>(use2.begin(), use2.begin() + m));
                std::vector<std::vector<double>> vm(cands.size());
                std::vector<char> dm(cands.size(), 0);
                double bmin = 0, bbest = 0, xbase = 0, xbest = 0;
                bool bhas = false, xhas = false, pcut = false;
                for (int oi = 0; oi < int(ord.size()) && !pcut; oi++) {
                    const int ci = ord[oi];
                    auto& c = cands[ci];
                    std::vector<double>& per = cv[ci];
                    std::vector<int> qo;   // cached models first (free), then the missing ones
                    for (int q : mo2)
                        if (per[q] <= 1.5) qo.push_back(q);
                    for (int q : mo2)
                        if (per[q] > 1.5) qo.push_back(q);
                    double pmin = 2.0;
                    bool pruned = false;
                    for (int q : qo) {
                        if (per[q] > 1.5) {
                            const double v = s2_sim(c, use2[q], H);
                            if (v > 2.5) { pcut = true; break; }
                            per[q] = v;
                        }
                        pmin = std::min(pmin, per[q]);
                        if (!c.is_base && dm[0]) {
                            if (prune && (pmin <= bmin + pr_thr || (bhas && pmin < bbest))) { pruned = true; break; }
                            if (mixp) {
                                const double ub = s2_mix_ub(per, wm, X.sc_rho, pmin);
                                if (ub <= xbase + pr_thr || (xhas && ub < xbest)) { pruned = true; break; }
                            }
                        }
                    }
                    if (pcut) break;
                    if (!pruned) {
                        vm[ci].assign(per.begin(), per.begin() + m);
                        dm[ci] = 1;
                        if (c.is_base) bmin = pmin;
                        else if (!bhas || pmin > bbest) { bbest = pmin; bhas = true; }
                        if (mixp) {
                            const double sc = s2_mix(vm[ci], wm, X.sc_rho);
                            if (c.is_base) xbase = sc;
                            else if (!xhas || sc > xbest) { xbest = sc; xhas = true; }
                        }
                    }
                }
                if (pcut) break;   // this pass is discarded: the last complete pass decides
                vals = std::move(vm);
                done = std::move(dm);
                w = std::move(wm);
                s2_models.assign(use2.begin(), use2.begin() + m);
                if (m - nuse < 8) bot.V.st_dp[m - nuse]++;
            }
        }
        // a8 srv2 dv (srv2.hpp): deep verification.  The base and the dv_k best candidates of the search above are
        // evaluated again with the horizon dv_h (same models, same exact pruning) and the decision is taken among them.
        // dv_gate=1: only candidates that already beat the base are verified (the long horizon can only veto).
        // A pass the guard cuts is discarded (the decision above stands).
        if (bot.V.dv != 0 && !cut) {
            const int nm = int(s2_models.size());
            const double sb = s2_mix(vals[0], w, X.sc_rho);
            std::vector<std::pair<double, int>> rk;
            for (int i = 1; i < int(vals.size()); i++) {
                if (!done[i]) continue;
                const double si = s2_mix(vals[i], w, X.sc_rho);
                if (bot.V.dv_gate != 0 && !(si > sb + pr_thr)) continue;
                rk.push_back({si, i});
            }
            std::stable_sort(rk.begin(), rk.end(), [](const std::pair<double, int>& x, const std::pair<double, int>& y) {
                return x.first > y.first;
            });
            const int kk = std::min(int(rk.size()), std::max(0, int(bot.V.dv_k)));
            if (kk > 0) {
                std::vector<int> set{0};
                for (int r = 0; r < kk; r++) set.push_back(rk[r].second);
                const std::vector<int> mo3 = bot.bg_morder(s2_models);
                const int H2 = std::max(1, int(bot.V.dv_h));
                std::vector<std::vector<double>> vv(cands.size());
                std::vector<char> dd(cands.size(), 0);
                double bmin = 0, bbest = 0, xbase = 0, xbest = 0;
                bool bhas = false, xhas = false, pcut = false;
                for (int ci : set) {
                    std::vector<double> per(nm, 2.0);
                    double pmin = 2.0;
                    bool pruned = false;
                    for (int q : mo3) {
                        const double v = s2_sim(cands[ci], s2_models[q], H2);
                        if (v > 2.5) { pcut = true; break; }
                        per[q] = v;
                        pmin = std::min(pmin, v);
                        if (ci != 0) {
                            if (prune && (pmin <= bmin + pr_thr || (bhas && pmin < bbest))) { pruned = true; break; }
                            if (mixp) {
                                const double ub = s2_mix_ub(per, w, X.sc_rho, pmin);
                                if (ub <= xbase + pr_thr || (xhas && ub < xbest)) { pruned = true; break; }
                            }
                        }
                    }
                    if (pcut) break;
                    if (pruned) continue;
                    vv[ci] = per;
                    dd[ci] = 1;
                    if (ci == 0) bmin = pmin;
                    else if (!bhas || pmin > bbest) { bbest = pmin; bhas = true; }
                    if (mixp) {
                        const double sc = s2_mix(per, w, X.sc_rho);
                        if (ci == 0) xbase = sc;
                        else if (!xhas || sc > xbest) { xbest = sc; xhas = true; }
                    }
                }
                if (!pcut) {
                    vals = std::move(vv);
                    done = std::move(dd);
                    bot.V.st_dv++;
                }
            }
        }
        if (s2a && !cut) cvatt::att_pass(bot, cands, ord, vals, done, w, use[0], opp_all, s0, mask, init, init_o, me, H, K, t0, budget, pr_thr);   // a9 v1c
        if (bot.E.evo != 0 && !cut && g_pre)   // a9 evo (evo.hpp): evolved genomes after the portfolio (default off = a7)
            evo_phase(bot, view, init, init_o, t0, budget, *g_pre, cands, vals, done, w, s2_models, opp_all, s0, mask, me, H, K,
                      early, pr_thr, prune, X.sc_rho);
        const double rho = X.sc_rho;
        auto score = [&](int i) -> double {
            const auto& v = vals[i];
            double mn = 2.0, mw = 0.0;
            for (size_t j = 0; j < v.size(); j++) {
                mn = std::min(mn, v[j]);
                mw += w[j] * v[j];
            }
            if (rho == 1.0) return mn;
            return (1.0 - rho) * mw + rho * mn;
        };
        int best = 0;
        double sbest = score(0);
        const double s0v = sbest;
        for (int i = 1; i < int(vals.size()); i++) {
            if (!done[i]) continue;   // a7
            double si = score(i);
            if (si > sbest) {
                sbest = si;
                best = i;
            }
        }
        double thr = S.roll_margin;
        bool allow = true;
        if (hba) {
            thr += X.sc_trust * minerr;
            if (minerr > X.sc_tcut) allow = false;
        }
        bot.V.last_vi = (allow && best != 0 && sbest > s0v + thr) ? cands[best].vi : -1;   // a9 v1c diagnostics
        if (allow && best != 0 && sbest > s0v + thr) {
            bot.st_switch++;
            if (cut) bot.st_any++;   // a7
            if (cands[best].vi + 1 < fi_pkn(bot.P)) bot.st_pick[cands[best].vi + 1]++;   // a9 fight fi_stw (a7: < 16)
            bot.G = std::move(cands[best].g);
            return cands[best].cm;
        }
        return base_cmds;
    } catch (...) {
        bot.st_exc++;
        return base_cmds;
    }
}

}  // namespace srch
}  // namespace a4
