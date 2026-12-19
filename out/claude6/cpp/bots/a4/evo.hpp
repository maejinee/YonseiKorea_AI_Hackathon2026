// cpp/bots/a4/evo.hpp — a9 track `evo` (9/29 night): online evolutionary planning inside a7's rollout search.
// Included by search.hpp right before scale.hpp.  Every switch defaults OFF: with evo=0 the bot is exactly a7.
//
// Idea (Rolling Horizon Evolution / Online Evolution, Justesen et al.; Liu, Perez-Liebana & Lucas 2016): a7 scores a
// FIXED portfolio (base + 32 hand-made base-policy variants, ~5 distinct actions per turn, median 80 simulated turns)
// and leaves most of the server budget (240 +- 84 simulated turns at the 0.18 s guard) unused.  evo=1 spends that
// leftover on evolved candidates, scored exactly like the portfolio: maximin (sc_rho) over the HBA-selected opponent
// models of the leaf value after roll_h turns, same exact pruning (roll_prune), same anytime guard.
// Two genome types (steady state: a new evaluated candidate joins the population at once):
//   1. PARAMETER genomes (evo_par=1): 29 base-policy parameters (aggression, target weights, flag caps, garrison
//      sizes, switches; evo_dims()).  Action = the base policy with those parameters this turn.  Seeded with the
//      evaluated portfolio (base included); the evo_keep best evolved genomes of the last turn are proposed first
//      (RHEA shift buffer / population seeding).  Variation: binary tournament among the evo_mu best -> uniform
//      crossover (evo_px) and/or mutation of 1-4 dims (evo_sig x range; integer dims step >= 1; binary dims flip).
//      A genome whose action equals an existing candidate's is dropped without simulation (charged evo_gc work).
//   2. ACTION genomes (evo_act=N proposals, "Online Evolution"): the command list itself.  Parents = the evo_mu best
//      evaluated candidates; mutation = change a MOVE's direction / drop it / split it / move an idle stack /
//      change a SPAWN (count +-1, F<->W, add W 1); crossover (evo_apx) = per stack (x, y, kind) the moves of one
//      parent, the spawns of one parent.  The rollout memory is the parent's.  Proposals charged evo_agc work.
// Budget: stop at evo_w total simulated turns this decision (portfolio included), after the proposal caps, or
// when the rollout guard fires (time or srv_* work emulation) -- a candidate cut half way is discarded.
// Safety: the base is always candidate 0; the decision is a7's (best > base + roll_margin); evo_margin > 0 also
// requires an evolved candidate to beat the best portfolio candidate by that margin.  RNG: splitmix64 seeded from
// the observed state (deterministic, no <random> distributions, same on clang and GCC).
// Switches (Bot::apply "k=v"; only read on the a6/a7 scale path, sc=1):
//   evo=1        on (0 = a7)
//   evo_w=N      total simulated-turn target of the decision (portfolio + evo), default 200
//   evo_par=1    parameter genomes on (default 1); evo_tries=N proposals per turn (default 40)
//   evo_gc=g     work charged per parameter proposal (its base-policy call), default 0.5 (a simulated turn = two
//                policy calls + an engine step; measured ms/work evo ~ a7)
//   evo_keep=N   evolved parameter genomes carried to the next turn, default 4 (0 = no persistence)
//   evo_mu=N     parents = the N best evaluated candidates, default 4
//   evo_px=p     parameter crossover probability, default 0.5
//   evo_sig=s    mutation step, fraction of the dim's range, default 0.15
//   evo_pm=p     P(one more mutated dim / action edit), default 0.35 (1 + geometric, at most 4)
//   evo_margin=m an evolved candidate must beat the best portfolio candidate by m (default 0)
//   evo_solo=1   also evolve when every portfolio variant duplicates the base move (default 1)
//   evo_seed=N   RNG salt (default 0)
//   evo_ad=1     adaptive dims: a mutated dim is drawn with P ~ (new+1)/(tries+2), counted over the game (how often
//                changing that dim gave a distinct action); 0 = uniform
//   evo_act=N    action genome proposals per turn after the parameter phase (default 0 = off)
//   evo_apx=p    action crossover probability (default 0.2); evo_agc=g work per action proposal (default 0.1)
//   evo_t=T      soft time budget (s since the decision started) for proposing new candidates; on the server the hard
//                guard (roll_budget) stays the backstop.  Under the srv_* work emulation it is emulated as work >=
//                this decision's threshold x T / evo_tref (evo_tref = the guard the emulation stands for, default 0.18).
//                0 = off (default)
//   evo_opp=N    OPPONENT-MODEL evolution (coevolution of the opponent side, independent of evo=1; needs sc_hba=1):
//                N (<= 3) extra slots in the HBA pool.  From turn evo_ofrom on, every turn the worst slot (highest
//                prediction-error EMA) is replaced by a mutated copy (evo_osig, 1-3 dims of the 29) of a binary-
//                tournament pick among the 3 lowest-error pool models, inheriting its memory and its error + evo_od.
//                The models that best predict the observed opponent are then simulated as before.  Charged 2 work
//                per slot and turn (one policy call + one engine step each).  0 = off (default)
//   evo_ver=N    held-out verification (anti-overfitting): an evolved candidate that beats the best portfolio candidate
//                is also simulated (with that portfolio candidate) against the N next HBA-ranked pool models that the
//                search did not use; it is kept only if it still wins on the maximin over all models (default 0 = off;
//                a guard firing during verification rejects it)
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

namespace a4 {
namespace srch {

struct EvoSP {
    double evo = 0, evo_w = 200, evo_tries = 40, evo_gc = 0.5, evo_keep = 4, evo_mu = 4, evo_px = 0.5, evo_sig = 0.15,
           evo_pm = 0.35, evo_margin = 0, evo_solo = 1, evo_seed = 0, evo_ad = 0, evo_par = 1, evo_act = 0,
           evo_apx = 0.2, evo_agc = 0.1, evo_ver = 0, evo_t = 0, evo_tref = 0.18, evo_opp = 0, evo_od = 0.02,
           evo_osig = 0.15, evo_ofrom = 6;
    bool set(const std::string& k, double v) {
#define A4_EV(name) \
    if (k == #name) { name = v; return true; }
        A4_EV(evo) A4_EV(evo_w) A4_EV(evo_tries) A4_EV(evo_gc) A4_EV(evo_keep) A4_EV(evo_mu) A4_EV(evo_px)
        A4_EV(evo_sig) A4_EV(evo_pm) A4_EV(evo_margin) A4_EV(evo_solo) A4_EV(evo_seed) A4_EV(evo_ad)
        A4_EV(evo_par) A4_EV(evo_act) A4_EV(evo_apx) A4_EV(evo_agc) A4_EV(evo_ver) A4_EV(evo_t) A4_EV(evo_tref)
        A4_EV(evo_opp) A4_EV(evo_od) A4_EV(evo_osig) A4_EV(evo_ofrom)
#undef A4_EV
        return false;
    }
};

// ------------------------------------------------------------------ genome dimensions
// kind 0 = continuous [lo, hi], 1 = integer [lo, hi], 2 = binary {lo, hi}.  Every key any portfolio variant sets
// (ROLL_VARIANTS, SC_EXTRA_CANDS) is here, so decode(encode(variant)) == variant exactly.
struct EvoDim {
    double Params::*m;
    double lo, hi;
    int kind;
};
inline constexpr int EVO_D = 29;
inline const std::array<EvoDim, EVO_D>& evo_dims() {
    static const std::array<EvoDim, EVO_D> D = {{
        {&Params::s_enemyb, 0.05, 1.2, 0},       {&Params::s_chase, 1.0, 4.5, 0},
        {&Params::late_att, 0.2, 1.8, 0},        {&Params::late_def, 0.4, 1.6, 0},
        {&Params::danger_mult, 0.15, 1.0, 0},    {&Params::eng_gain, 30.0, 110.0, 0},
        {&Params::eng_deny, 15.0, 70.0, 0},      {&Params::hall_gain, 5.0, 32.0, 0},
        {&Params::depot_gain, 1.5, 6.0, 0},      {&Params::s_sup, 0.5, 1.5, 0},
        {&Params::s_own, 0.1, 0.8, 0},           {&Params::esc_mult, 0.4, 1.5, 0},
        {&Params::t_off, 1.0, 3.0, 0},           {&Params::race_lose_mult, 0.5, 1.1, 0},
        {&Params::pred_model, 0.0, 1.0, 0},
        {&Params::econ_gar, 2, 13, 1},           {&Params::hall_gar, 2, 13, 1},
        {&Params::garrison_hot, 1, 3, 1},        {&Params::f_cap_early, 3, 10, 1},
        {&Params::f_cap_mid, 2, 7, 1},           {&Params::f_cap_late, 2, 7, 1},
        {&Params::keyguard, 0, 3, 1},            {&Params::chase_r, 1, 3, 1},
        {&Params::gd, 0, 2, 2},                  {&Params::blotto, 0, 3, 2},
        {&Params::mf, 0, 1, 2},                  {&Params::trap, 0, 1, 2},
        {&Params::bl_gate, 0, 1, 2},             {&Params::bl_relax, 0, 1, 2},
    }};
    return D;
}
using Genome = std::array<double, EVO_D>;
inline Genome evo_encode(const Params& q) {
    Genome g{};
    const auto& D = evo_dims();
    for (int d = 0; d < EVO_D; d++) g[d] = q.*(D[d].m);
    return g;
}
inline Params evo_decode(const Params& base, const Genome& g) {
    Params q = base;
    const auto& D = evo_dims();
    for (int d = 0; d < EVO_D; d++) q.*(D[d].m) = g[d];
    return q;
}

// deterministic RNG (splitmix64); gauss = Irwin-Hall(4) approximation (portable, no <random> distributions)
struct EvoRng {
    uint64_t s;
    uint64_t next() {
        uint64_t z = (s += 0x9E3779B97F4A7C15ull);
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ull;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBull;
        return z ^ (z >> 31);
    }
    double u() { return double(next() >> 11) * (1.0 / 9007199254740992.0); }
    int below(int n) { return n <= 1 ? 0 : int(u() * double(n)) % n; }
    double gauss() { return (u() + u() + u() + u() - 2.0) * 1.7320508075688772; }
};
inline uint64_t evo_hash(const p::View& v, double salt) {
    uint64_t h = 0xD1B54A32D192ED03ull ^ (uint64_t(v.turn) * 0x9E3779B97F4A7C15ull) ^ uint64_t(int64_t(salt));
    auto mix = [&](uint64_t x) {
        h ^= x + 0x9E3779B97F4A7C15ull + (h << 6) + (h >> 2);
        h ^= h >> 31;
        h *= 0xBF58476D1CE4E5B9ull;
        h ^= h >> 29;
    };
    mix(uint64_t(v.my_resource));
    mix(uint64_t(v.opp_resource));
    for (const auto& u : v.units)
        mix(uint64_t(u.x) | uint64_t(u.y) << 8 | uint64_t(u.count) << 16 | uint64_t(u.kind.empty() ? 0 : u.kind[0]) << 40 |
            uint64_t(u.team.empty() ? 0 : u.team[0]) << 48);
    return h;
}

inline void evo_mut1(double& x, const EvoDim& d, EvoRng& r, double sig) {
    if (d.kind == 2) {
        x = (x == d.hi) ? d.lo : d.hi;
        return;
    }
    const double span = d.hi - d.lo;
    if (d.kind == 1) {
        const double x0 = std::round(x);
        long step = std::lround(r.gauss() * sig * span);
        if (step == 0) step = r.u() < 0.5 ? -1 : 1;
        double y = std::min(d.hi, std::max(d.lo, x0 + double(step)));
        if (y == x0) y = std::min(d.hi, std::max(d.lo, x0 - double(step)));
        x = y;
        return;
    }
    double y = x + r.gauss() * sig * span;
    if (y < d.lo) y = d.lo + std::min(span, d.lo - y);   // reflect
    if (y > d.hi) y = d.hi - std::min(span, y - d.hi);
    x = std::min(d.hi, std::max(d.lo, y));
}

// ------------------------------------------------------------------ action genomes (command lists)
struct EvoLine {
    int op = 2;   // 0 MOVE x y K n D, 1 SPAWN K n [x y], 2 other (kept verbatim)
    int x = 0, y = 0, kind = 0, n = 0, dir = 0, sx = -1, sy = -1;
    std::string raw;
};
inline constexpr char EVO_KC[3] = {'F', 'W', 'S'};
inline constexpr char EVO_DC[4] = {'U', 'D', 'L', 'R'};
inline constexpr int EVO_DX[4] = {0, 0, -1, 1}, EVO_DY[4] = {-1, 1, 0, 0};
inline int evo_kidx(const std::string& t) { return t == "F" ? 0 : t == "W" ? 1 : t == "S" ? 2 : -1; }
inline int evo_didx(const std::string& t) { return t == "U" ? 0 : t == "D" ? 1 : t == "L" ? 2 : t == "R" ? 3 : -1; }
inline EvoLine evo_parse(const std::string& s) {
    EvoLine L;
    L.raw = s;
    std::vector<std::string> tk;
    size_t i = 0;
    while (i < s.size()) {
        size_t j = s.find(' ', i);
        if (j == std::string::npos) j = s.size();
        if (j > i) tk.push_back(s.substr(i, j - i));
        i = j + 1;
    }
    if (tk.size() == 6 && tk[0] == "MOVE") {
        const int k = evo_kidx(tk[3]), d = evo_didx(tk[5]);
        if (k >= 0 && d >= 0) {
            L.op = 0;
            L.x = std::atoi(tk[1].c_str());
            L.y = std::atoi(tk[2].c_str());
            L.kind = k;
            L.n = std::atoi(tk[4].c_str());
            L.dir = d;
        }
    } else if ((tk.size() == 3 || tk.size() == 5) && tk[0] == "SPAWN") {
        const int k = evo_kidx(tk[1]);
        if (k >= 0) {
            L.op = 1;
            L.kind = k;
            L.n = std::atoi(tk[2].c_str());
            if (tk.size() == 5) {
                L.sx = std::atoi(tk[3].c_str());
                L.sy = std::atoi(tk[4].c_str());
            }
        }
    }
    return L;
}
inline std::string evo_fmt(const EvoLine& L) {
    if (L.op == 0)
        return "MOVE " + std::to_string(L.x) + " " + std::to_string(L.y) + " " + EVO_KC[L.kind] + " " + std::to_string(L.n) +
               " " + EVO_DC[L.dir];
    if (L.op == 1) {
        std::string s = std::string("SPAWN ") + EVO_KC[L.kind] + " " + std::to_string(L.n);
        if (L.sx >= 0) s += " " + std::to_string(L.sx) + " " + std::to_string(L.sy);
        return s;
    }
    return L.raw;
}

// Per-game state (persistence across turns) + diagnostics
struct EvoState {
    std::vector<Genome> arch;     // evolved elites of the last turn (proposed first)
    std::vector<Params> gpar;     // this turn: rollout parameters per evolved candidate (vi = EVO_VI0 + index)
    long long st_phase = 0, st_tries = 0, st_dup = 0, st_new = 0, st_done = 0, st_best = 0, st_arch_new = 0,
              st_arch_best = 0, st_cut = 0;
    long long st_atries = 0, st_adup = 0, st_anew = 0, st_adone = 0, st_abest = 0;   // action genomes
    long long st_ver = 0, st_verrej = 0;                                              // evo_ver checks / rejections
    long long st_oturns = 0, st_orep = 0;                                             // evo_opp steps / replacements
    int o_first = -1;                                                                 // evo_opp: first slot index
    double dim_try[EVO_D] = {0}, dim_new[EVO_D] = {0}, dim_imp[EVO_D] = {0};   // per dim: proposals / distinct / improved
};
inline constexpr int EVO_VI0 = 1000;   // Cand::vi of evolved candidates (>= 16: never counted in st_pick)

// The evolution phase: called by scale_roll after the portfolio search completed (not cut).  Appends evolved
// candidates to cands / vals / done (their vals by position in `models`, like the portfolio's).
template <class B, class CandV, class OppV>
void evo_phase(B& bot, const p::View& view, const p::Init& init, const p::Init& init_o, Clock::time_point t0,
               double budget, const Memory& g_pre, CandV& cands, std::vector<std::vector<double>>& vals,
               std::vector<char>& done, const std::vector<double>& w, const std::vector<int>& models, const OppV& opp_all,
               const eng::State& s0, uint32_t mask, int me, int H, int K, bool early, double pr_thr, bool prune,
               double rho) {
    using CandT = typename CandV::value_type;
    const EvoSP& E = bot.E;
    EvoState& ES = bot.ES;
    ES.st_phase++;
    ES.gpar.clear();
    const auto& D = evo_dims();
    const Params& pbase = early ? bot.p_op : bot.P;
    const auto& XS = bot.XS;
    const int nm = int(models.size());
    auto fit = [&](const std::vector<double>& v) -> double {
        double mn = 2.0, mw = 0.0;
        for (size_t j = 0; j < v.size(); j++) {
            mn = std::min(mn, v[j]);
            mw += w[j] * v[j];
        }
        if (rho == 1.0) return mn;
        return (1.0 - rho) * mw + rho * mn;
    };
    // population: evaluated (done) candidates, sorted by fitness (desc, stable); ci = index in cands
    struct Ind {
        double f;
        Genome g;
        int evolved;   // 0 portfolio, 1 parameter genome, 2 action genome
        int arch;      // 1 = came from the archive
        int ci;
    };
    std::vector<Ind> pop;
    double f_port = -1, f_best_nb = -1;   // best non-evolved (incl. base); best non-base
    bool has_nb = false;
    for (size_t i = 0; i < cands.size(); i++) {
        if (!done[i]) continue;
        const double f = fit(vals[i]);
        Genome g;
        if (cands[i].is_base) {
            g = evo_encode(pbase);
        } else if (cands[i].vi >= 0 && cands[i].vi < int(XS.c_early.size())) {
            g = evo_encode(early ? XS.c_early[cands[i].vi] : XS.c_late[cands[i].vi]);
        } else {
            continue;
        }
        f_port = std::max(f_port, f);
        if (!cands[i].is_base && (!has_nb || f > f_best_nb)) { f_best_nb = f; has_nb = true; }
        pop.push_back(Ind{f, g, 0, 0, int(i)});
    }
    if (pop.empty()) return;
    auto insert = [&](Ind&& x) {
        size_t k = 0;
        while (k < pop.size() && pop[k].f >= x.f) k++;
        pop.insert(pop.begin() + long(k), std::move(x));
    };
    {
        std::vector<Ind> tmp = std::move(pop);
        pop.clear();
        for (auto& x : tmp) insert(std::move(x));
    }
    EvoRng rng{evo_hash(view, E.evo_seed)};
    const int mu = std::max(1, int(E.evo_mu));
    auto pick = [&]() -> int {   // binary tournament among the mu best
        const int m = std::min(mu, int(pop.size()));
        const int a = rng.below(m), b = rng.below(m);
        return std::min(a, b);
    };
    auto pick2 = [&](int a) -> int {   // a second, different parent
        const int m = std::min(mu, int(pop.size()));
        int b = pick();
        if (b == a) b = m >= 2 ? (a + 1 + rng.below(m - 1)) % m : (a + 1) % int(pop.size());
        return b;
    };
    // ---------------------------------------------------------------- evaluation (shared by both genome types)
    // one rollout of candidate c against pool model j (exactly as scale_roll's loop); 3.0 = guard fired
    eng::Commands pc_me, pc_op, a1, a2;
    auto sim = [&](const CandT& c, const Params& pg, int j) -> double {   // (c.is_base: the live memory bot.G)
        const auto& on = opp_all[j];
        if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) return 3.0;
        eng::parse_commands_into(c.cm, pc_me);
        eng::parse_commands_into(on.cm, pc_op);
        eng::State st = s0;
        SimResult res = eng::run_turn(st, me == 1 ? pc_op : pc_me, me == 1 ? pc_me : pc_op);
        bot.work++;
        Memory gm = c.is_base ? bot.G : c.g, go = on.g;
        const Params& po = XS.m_par[on.mi];
        int h = 1;
        while (!res_done(res) && h < H) {
            if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) return 3.0;
            const int tn = st.turn + 1;
            const bool ov = bot.op_over(tn) != nullptr;
            const Params& pme = (h < K) ? pg : (ov ? bot.p_op : bot.P);
            p::View v1 = eng::view_of(st, init, tn, mask);
            std::vector<std::string> c1 = pol_call(v1, init, gm, pme);
            p::View v2 = eng::view_of(st, init_o, tn, mask);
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
    const std::vector<int> mo = bot.bg_morder(models);
    double base_min = 2.0;
    for (double x : vals[0]) base_min = std::min(base_min, x);
    double pr_best = f_best_nb;
    bool pr_has = has_nb;
    // evaluates c (exact maximin pruning); appends it to cands / vals / done.  Returns 0 pruned, 1 done (f set),
    // -1 guard fired (c discarded)
    auto evaluate = [&](CandT&& c, const Params& pg, double& f) -> int {
        std::vector<double> per(size_t(nm), 2.0);
        double pmin = 2.0;
        bool pruned = false;
        for (int q = 0; q < nm; q++) {
            const int pj = mo[size_t(q)], j = models[size_t(pj)];
            const double v = sim(c, pg, j);
            if (v > 2.5) return -1;
            per[size_t(pj)] = v;
            pmin = std::min(pmin, v);
            if (prune && rho == 1.0 && done[0] && (pmin <= base_min + pr_thr || (pr_has && pmin < pr_best))) {
                pruned = true;
                break;
            }
        }
        cands.push_back(std::move(c));
        vals.push_back(pruned ? std::vector<double>{} : per);
        done.push_back(pruned ? 0 : 1);
        if (pruned) return 0;
        f = fit(per);
        if (!pr_has || pmin > pr_best) { pr_best = pmin; pr_has = true; }
        return 1;
    };
    const double wmax = E.evo_w - (E.evo_ver > 0 ? 2.0 * double(H) * E.evo_ver : 0.0);   // evo_ver: reserve 2 rollouts per model
    auto soft_over = [&]() -> bool {   // evo_t: soft time budget (emulated in work units under srv_*)
        if (!(E.evo_t > 0)) return false;
        if (bot.B.srv_work > 0) return double(bot.work) >= bot.wcap * E.evo_t / std::max(1e-9, E.evo_tref);
        return secs_since(t0) * bot.B.slowx > E.evo_t;
    };
    double charge = 0;
    auto charge_work = [&](double g) {
        charge += g;
        while (charge >= 1.0) { bot.work++; charge -= 1.0; }
    };
    const size_t n_port = cands.size();
    bool stop = false;
    // ---------------------------------------------------------------- 1. parameter genomes
    std::vector<Genome> tried;
    for (const auto& x : pop) tried.push_back(x.g);
    auto seen = [&](const Genome& g) {
        for (const auto& t : tried)
            if (t == g) return true;
        return false;
    };
    auto mutate = [&](Genome& g, int nmin) {
        int n = std::max(1, nmin);
        while (n < 4 && rng.u() < E.evo_pm) n++;
        for (int k = 0; k < n; k++) {
            int d = rng.below(EVO_D);
            if (E.evo_ad != 0) {   // adaptive: P(d) ~ (new + 1) / (tries + 2)
                double tw = 0, cw[EVO_D];
                for (int k2 = 0; k2 < EVO_D; k2++) { tw += (ES.dim_new[k2] + 1.0) / (ES.dim_try[k2] + 2.0); cw[k2] = tw; }
                const double x = rng.u() * tw;
                d = 0;
                while (d < EVO_D - 1 && cw[d] <= x) d++;
            }
            evo_mut1(g[d], D[d], rng, E.evo_sig);
        }
    };
    size_t ai = 0;   // next archive genome
    Genome par{};    // the (first) parent of the last proposal (for the per-dim statistics)
    auto propose = [&](Genome& out, int& from_arch) -> bool {
        from_arch = 0;
        while (ai < ES.arch.size()) {
            const Genome& g = ES.arch[ai++];
            if (!seen(g)) { out = g; from_arch = 1; return true; }
        }
        for (int attempt = 0; attempt < 8; attempt++) {
            Genome g;
            if (pop.size() >= 2 && rng.u() < E.evo_px) {
                const int a = pick();
                const int b = pick2(a);
                g = pop[size_t(a)].g;
                par = g;
                const Genome& gb = pop[size_t(b)].g;
                for (int d = 0; d < EVO_D; d++)
                    if (g[d] != gb[d] && rng.u() < 0.5) g[d] = gb[d];
                if (g == pop[size_t(a)].g || g == gb || rng.u() < 0.5) mutate(g, 1);
            } else {
                g = pop[size_t(pick())].g;
                par = g;
                mutate(g, 1);
            }
            if (!seen(g)) { out = g; return true; }
        }
        return false;
    };
    for (int t = 0; E.evo_par != 0 && t < int(E.evo_tries) && !stop; t++) {
        if (double(bot.work) >= wmax || soft_over()) break;
        if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) { ES.st_cut++; stop = true; break; }
        Genome g;
        int from_arch = 0;
        if (!propose(g, from_arch)) break;
        tried.push_back(g);
        ES.st_tries++;
        charge_work(E.evo_gc);
        Params pg = evo_decode(pbase, g);
        Memory gg = g_pre;
        std::vector<std::string> cm = pol_call(view, init, gg, pg);
        bool dup = false;
        for (const auto& c : cands)
            if (c.cm == cm) { dup = true; break; }
        if (!from_arch)
            for (int d = 0; d < EVO_D; d++)
                if (g[d] != par[d]) { ES.dim_try[d] += 1; if (!dup) ES.dim_new[d] += 1; }
        if (dup) { ES.st_dup++; continue; }
        ES.st_new++;
        if (from_arch) ES.st_arch_new++;
        const int vi = EVO_VI0 + int(ES.gpar.size());
        ES.gpar.push_back(pg);
        double f = 0;
        const int r = evaluate(CandT{std::move(cm), std::move(gg), false, vi}, ES.gpar.back(), f);
        if (r < 0) { ES.st_cut++; stop = true; break; }   // anytime: a candidate cut half way is discarded
        if (r == 0) continue;
        ES.st_done++;
        if (!from_arch && f > pop.front().f)
            for (int d = 0; d < EVO_D; d++)
                if (g[d] != par[d]) ES.dim_imp[d] += 1;
        insert(Ind{f, g, 1, from_arch, int(cands.size()) - 1});
    }
    // ---------------------------------------------------------------- 2. action genomes (Online Evolution)
    if (E.evo_act > 0 && !stop) {
        const eng::Map& map = *s0.m;
        std::vector<std::vector<std::string>> sorted_cm;   // canonical (sorted) command lists for the duplicate test
        auto canon = [](std::vector<std::string> v) { std::sort(v.begin(), v.end()); return v; };
        for (const auto& c : cands) sorted_cm.push_back(canon(c.cm));
        auto parse_all = [&](const std::vector<std::string>& cm) {
            std::vector<EvoLine> L;
            L.reserve(cm.size());
            for (const auto& s : cm) L.push_back(evo_parse(s));
            return L;
        };
        auto passable_dir = [&](int x, int y, int d) { return map.passable(x + EVO_DX[d], y + EVO_DY[d]); };
        auto amutate = [&](std::vector<EvoLine>& A) -> bool {
            for (int attempt = 0; attempt < 6; attempt++) {
                std::vector<int> mv;
                for (int i = 0; i < int(A.size()); i++)
                    if (A[i].op == 0) mv.push_back(i);
                const int op = rng.below(5);
                if (op <= 2 && mv.empty()) continue;
                if (op == 0) {   // change a move's direction
                    EvoLine& L = A[size_t(mv[size_t(rng.below(int(mv.size())))])];
                    int opts[4], no = 0;
                    for (int d = 0; d < 4; d++)
                        if (d != L.dir && passable_dir(L.x, L.y, d)) opts[no++] = d;
                    if (no == 0) continue;
                    L.dir = opts[rng.below(no)];
                    return true;
                }
                if (op == 1) {   // drop a move (the stack stays)
                    A.erase(A.begin() + mv[size_t(rng.below(int(mv.size())))]);
                    return true;
                }
                if (op == 2) {   // split a move
                    std::vector<int> sp;
                    for (int i : mv)
                        if (A[size_t(i)].n >= 2) sp.push_back(i);
                    if (sp.empty()) continue;
                    EvoLine& L = A[size_t(sp[size_t(rng.below(int(sp.size())))])];
                    L.n = 1 + rng.below(L.n - 1);
                    return true;
                }
                if (op == 3) {   // move an idle F / W stack (units not moved by any MOVE line)
                    std::vector<std::pair<int, int>> idle;   // (cell, kind) with free units
                    std::vector<int> fr;
                    for (int k = 0; k < 2; k++)
                        for (int c = 0; c < eng::CELLS; c++) {
                            int n = int(s0.u[me][k][c]);
                            if (n <= 0) continue;
                            for (const auto& L : A)
                                if (L.op == 0 && L.kind == k && L.y * eng::W + L.x == c) n -= L.n;
                            if (n > 0) { idle.push_back({c, k}); fr.push_back(n); }
                        }
                    if (idle.empty()) continue;
                    const int q = rng.below(int(idle.size()));
                    const int c = idle[size_t(q)].first, x = c % eng::W, y = c / eng::W;
                    int opts[4], no = 0;
                    for (int d = 0; d < 4; d++)
                        if (passable_dir(x, y, d)) opts[no++] = d;
                    if (no == 0) continue;
                    EvoLine L;
                    L.op = 0;
                    L.x = x;
                    L.y = y;
                    L.kind = idle[size_t(q)].second;
                    L.n = fr[size_t(q)];
                    L.dir = opts[rng.below(no)];
                    A.push_back(L);
                    return true;
                }
                // op 4: spawns
                std::vector<int> spn;
                for (int i = 0; i < int(A.size()); i++)
                    if (A[size_t(i)].op == 1 && A[size_t(i)].kind <= 1) spn.push_back(i);
                if (spn.empty()) {
                    EvoLine L;
                    L.op = 1;
                    L.kind = 1;
                    L.n = 1;
                    A.insert(A.begin(), L);
                    return true;
                }
                EvoLine& L = A[size_t(spn[size_t(rng.below(int(spn.size())))])];
                const int r = rng.below(3);
                if (r == 0) L.n += 1;
                else if (r == 1 && L.n >= 2) L.n -= 1;
                else L.kind = 1 - L.kind;
                return true;
            }
            return false;
        };
        auto across = [&](const std::vector<EvoLine>& A, const std::vector<EvoLine>& Bv) {
            std::vector<EvoLine> out;
            const bool spb = rng.u() < 0.5;
            for (const auto& L : (spb ? Bv : A))
                if (L.op == 1) out.push_back(L);
            std::vector<int> keys;
            auto key = [](const EvoLine& L) { return (L.y * eng::W + L.x) * 3 + L.kind; };
            for (const auto* src : {&A, &Bv})
                for (const auto& L : *src)
                    if (L.op == 0 && std::find(keys.begin(), keys.end(), key(L)) == keys.end()) keys.push_back(key(L));
            for (int k : keys) {
                const auto& src = rng.u() < 0.5 ? A : Bv;
                for (const auto& L : src)
                    if (L.op == 0 && key(L) == k) out.push_back(L);
            }
            for (const auto& L : A)
                if (L.op == 2) out.push_back(L);
            return out;
        };
        for (int t = 0; t < int(E.evo_act); t++) {
            if (double(bot.work) >= wmax || soft_over()) break;
            if (bg_over(bot.B, t0, budget, bot.work, bot.wcap)) { ES.st_cut++; break; }
            ES.st_atries++;
            charge_work(E.evo_agc);
            const int a = pick();
            const int ca = pop[size_t(a)].ci;
            std::vector<EvoLine> A = parse_all(cands[size_t(ca)].cm);
            if (pop.size() >= 2 && rng.u() < E.evo_apx) {
                const int b = pick2(a);
                A = across(A, parse_all(cands[size_t(pop[size_t(b)].ci)].cm));
                if (rng.u() < 0.5) amutate(A);
            } else {
                int n = 1;
                while (n < 4 && rng.u() < E.evo_pm) n++;
                bool ok = false;
                for (int k = 0; k < n; k++) ok = amutate(A) || ok;
                if (!ok) continue;
            }
            std::vector<std::string> cm;
            cm.reserve(A.size());
            for (const auto& L : A) cm.push_back(evo_fmt(L));
            std::vector<std::string> sc = canon(cm);
            bool dup = false;
            for (const auto& s : sorted_cm)
                if (s == sc) { dup = true; break; }
            if (dup) { ES.st_adup++; continue; }
            ES.st_anew++;
            sorted_cm.push_back(std::move(sc));
            Memory gm = cands[size_t(ca)].is_base ? bot.G : cands[size_t(ca)].g;   // the parent's rollout memory
            const int vi = EVO_VI0 + int(ES.gpar.size());
            ES.gpar.push_back(pbase);
            double f = 0;
            const int r = evaluate(CandT{std::move(cm), std::move(gm), false, vi}, ES.gpar.back(), f);
            if (r < 0) { ES.st_cut++; break; }
            if (r == 0) continue;
            ES.st_adone++;
            insert(Ind{f, pop[size_t(a)].g, 2, 0, int(cands.size()) - 1});
        }
    }
    // evo_ver: held-out verification of the best evolved candidate(s) against unused pool models
    if (E.evo_ver > 0) {
        const int npool = int(XS.m_par.size());
        std::vector<int> ordm(static_cast<size_t>(npool), 0);
        for (int i = 0; i < npool; i++) ordm[size_t(i)] = i;
        if (int(XS.err.size()) == npool)
            std::stable_sort(ordm.begin(), ordm.end(), [&](int x, int y) { return XS.err[size_t(x)] < XS.err[size_t(y)]; });
        std::vector<int> ho;
        for (int j : ordm) {
            if (int(ho.size()) >= int(E.evo_ver)) break;
            if (std::find(models.begin(), models.end(), j) == models.end()) ho.push_back(j);
        }
        int ip = -1;   // best portfolio candidate (incl. base), first best
        for (size_t i = 0; i < n_port; i++)
            if (done[i] && (ip < 0 || fit(vals[i]) > fit(vals[size_t(ip)]))) ip = int(i);
        auto params_of = [&](int i) -> const Params& {
            const int vi = cands[size_t(i)].vi;
            if (vi >= EVO_VI0 && vi - EVO_VI0 < int(ES.gpar.size())) return ES.gpar[size_t(vi - EVO_VI0)];
            if (!cands[size_t(i)].is_base && vi >= 0 && vi < int(XS.c_early.size())) return early ? XS.c_early[size_t(vi)] : XS.c_late[size_t(vi)];
            return pbase;
        };
        double ext_p = 2.0;
        bool has_p = false, vcut = false;
        auto ext = [&](int i, double& out) -> bool {   // min over the held-out models; false = guard fired
            out = 2.0;
            for (int j : ho) {
                const double v = sim(cands[size_t(i)], params_of(i), j);
                if (v > 2.5) return false;
                out = std::min(out, v);
            }
            return true;
        };
        while (!ho.empty() && ip >= 0) {
            int ie = -1;
            double fe = -1;
            for (size_t i = n_port; i < cands.size(); i++)
                if (done[i] && fit(vals[i]) > fe) { fe = fit(vals[i]); ie = int(i); }
            if (ie < 0 || !(fe > fit(vals[size_t(ip)]))) break;
            if (vcut) { done[size_t(ie)] = 0; continue; }
            if (!has_p) {
                if (!ext(ip, ext_p)) { vcut = true; done[size_t(ie)] = 0; continue; }
                has_p = true;
            }
            double ext_e = 2.0;
            if (!ext(ie, ext_e)) { vcut = true; done[size_t(ie)] = 0; continue; }
            ES.st_ver++;
            if (std::min(fe, ext_e) > std::min(fit(vals[size_t(ip)]), ext_p)) break;   // survives: it will be played
            done[size_t(ie)] = 0;
            ES.st_verrej++;
        }
    }
    // evo_margin: an evolved candidate must beat the best portfolio candidate by the margin
    double f_evo = -1;
    int i_evo = -1;
    for (size_t i = n_port; i < cands.size(); i++) {
        if (!done[i]) continue;
        const double f = fit(vals[i]);
        if (E.evo_margin > 0 && !(f > f_port + E.evo_margin)) { done[i] = 0; continue; }
        if (f > f_evo) { f_evo = f; i_evo = int(i); }
    }
    if (i_evo >= 0 && f_evo > f_port) {
        for (const auto& x : pop)
            if (x.ci == i_evo) {
                if (x.evolved == 2) ES.st_abest++;
                else ES.st_best++;
                if (x.arch) ES.st_arch_best++;
                break;
            }
    }
    // persistence: the evo_keep best evolved parameter genomes (evaluated this turn) are proposed first next turn
    std::vector<Genome> na;
    const size_t keep = size_t(std::max(0, int(E.evo_keep)));
    for (const auto& x : pop) {
        if (na.size() >= keep) break;
        if (x.evolved == 1) na.push_back(x.g);
    }
    for (size_t k = ai; k < ES.arch.size() && na.size() < keep; k++) na.push_back(ES.arch[k]);   // not reached this turn
    ES.arch = std::move(na);
}


// ------------------------------------------------------------------ evo_opp: evolved opponent models (HBA pool slots)
// Called by scale_build when the pool is first built: appends N slots (copies of the first pool model = self).
// Pool ids 13.. (never used to index sc_models(); < 16 for the use_cnt / st_minm counters).
template <class B>
void evo_opp_build(B& bot) {
    auto& XS = bot.XS;
    const int n = std::max(0, std::min(3, int(bot.E.evo_opp)));
    if (n == 0 || XS.m_par.empty()) return;
    bot.ES.o_first = int(XS.m_par.size());
    for (int k = 0; k < n; k++) {
        XS.pool.push_back(13 + k);
        XS.m_par.push_back(XS.m_par[0]);
    }
}
// Called by scale_roll right after this turn's prediction errors were updated, before the pool models decide.
template <class B>
void evo_opp_step(B& bot, const p::View& view) {
    auto& XS = bot.XS;
    EvoState& ES = bot.ES;
    const EvoSP& E = bot.E;
    const int npool = int(XS.m_par.size());
    const int f0 = ES.o_first;
    if (f0 <= 0 || f0 >= npool || int(XS.err.size()) != npool || int(XS.gopp.size()) != npool) return;
    bot.work += 2LL * (npool - f0);   // the slots' policy calls + prediction steps this turn
    if (view.turn < int(E.evo_ofrom)) return;
    ES.st_oturns++;
    int wst = f0;   // worst slot
    for (int i = f0; i < npool; i++)
        if (XS.err[size_t(i)] > XS.err[size_t(wst)]) wst = i;
    std::vector<int> ord(size_t(npool), 0);
    for (int i = 0; i < npool; i++) ord[size_t(i)] = i;
    std::stable_sort(ord.begin(), ord.end(), [&](int x, int y) { return XS.err[size_t(x)] < XS.err[size_t(y)]; });
    EvoRng rng{evo_hash(view, E.evo_seed + 7919.0)};
    const int m = std::min(3, npool);
    const int a = rng.below(m), b = rng.below(m);
    const int par = ord[size_t(std::min(a, b))];
    if (par == wst) return;   // the worst slot is itself the best model: keep it
    Genome g = evo_encode(XS.m_par[size_t(par)]);
    const auto& D = evo_dims();
    int nd = 1;
    while (nd < 3 && rng.u() < E.evo_pm) nd++;
    for (int k = 0; k < nd; k++) {
        const int d = rng.below(EVO_D);
        evo_mut1(g[size_t(d)], D[size_t(d)], rng, E.evo_osig);
    }
    XS.m_par[size_t(wst)] = evo_decode(XS.m_par[size_t(par)], g);
    XS.gopp[size_t(wst)] = XS.gopp[size_t(par)];
    XS.err[size_t(wst)] = XS.err[size_t(par)] + E.evo_od;
    ES.st_orep++;
}

}  // namespace srch
}  // namespace a4
