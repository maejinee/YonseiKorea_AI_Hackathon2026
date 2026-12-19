// a4 search layers: first-turn opening search + per-turn rollout policy switching + value function.
// An exact port of the bottom of strategies/bots/a4fC.py (identical to a4fB2 when fp=0):
//   _op_search / _open_decide / _OP_VARS / _OP_SETS / _OP_MODELS        (opening, turn 1)
//   _roll_decide_inner / _ROLL_VARIANTS / _OPP_MODELS / _sim_state / _mkview / _opp_view / _p_at / _op_over
//   _value / _vf_linear / _VF
// Rule #1: with the default switches (roll_ncand=3, roll_opp=2, roll_h=6, op_nopp=3) the commands are
// identical to Python a4fC on every turn.  The extra variants / models (search_tables.hpp) are appended AFTER
// the Python ones, so they only act when a spec raises roll_ncand / roll_opp / op_nopp (speed variant, xs=N).
//
// Python G/P swapping (_call) maps to a4::Policy objects holding their own Params + Memory.
#pragma once
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "cpp/core/engine.hpp"
#include "cpp/bots/a4/policy.hpp"
#include "cpp/bots/a4/search_tables.hpp"
#include "cpp/bots/a4/budget.hpp"  // a7 server speed: roll_work / op_work / roll_any / roll_order / slowx (default off = a5)
#include "cpp/bots/a4/srv2.hpp"    // a8 srv2: roll_last / pr_mix / dp (default off = a7)
#include "cpp/bots/a4/vf2.hpp"   // cpp_vf (a6): value function v2 behind vf2_roll / vf2_op (default off = a5)
#include "cpp/bots/a4/prod.hpp"  // a8 prod: future-production term in value() behind vfp / vfp_op (default off = a7)
#include "cpp/bots/a4/end.hpp"   // a9 end: endgame terminal value / occupation / window en_* (default off = a7)
#include "cpp/bots/a4/fight_search.hpp"  // a9 fight: extra rollout candidates behind fi_cand (default off = a7)
#include "cpp/bots/a4/csp_claim_s.hpp"  // csp-claim: rollout / opening candidates behind cl_cand / cl_op (default off = a8)

namespace a4 {
namespace srch {

// ================================================================== policy glue
// _call(view, init, g, p): the base policy (_base_decide) with memory g and parameters p.
inline std::vector<std::string> pol_call(const p::View& v, const p::Init& i, Memory& g, const Params& prm) {
    return a4::base_decide(prm, g, v, i);
}
// Python `not G` (memory never set up)
inline bool pol_empty(const Memory& g) { return g.empty(); }
// _fresh_g(init_x): a memory after _setup(init_x) with parameters prm (only sym is read)
inline Memory pol_fresh(const p::Init& i, const Params& prm) { return a4::fresh_memory(i, prm); }
inline bool pol_set(Params& prm, const std::string& k, double v) { return prm.set(k, v); }
inline void pol_over(Params& prm, const OverList& ov) {
    for (const auto& o : ov) prm.set(o.k, o.v);
}

// ================================================================== engine glue
inline int team_idx(const std::string& t) { return t == "Y" ? 0 : 1; }
inline p::Init opp_init(const p::Init& init) {
    p::Init o = init;
    o.team = init.opp;
    o.opp = init.team;
    return o;
}
// eng::Map carrying the simulation scores (score_of(building) for each building of init)
template <class F>
inline void sim_map(eng::Map& m, const p::View& view, const p::Init& init, F score_of) {
    std::vector<double> sc(init.buildings.size(), 0.0);
    for (size_t k = 0; k < init.buildings.size(); k++) {
        const p::Building* vb = nullptr;
        for (const auto& b : view.buildings)
            if (b.id == init.buildings[k].id) { vb = &b; break; }
        sc[k] = score_of(vb ? *vb : init.buildings[k]);
    }
    m = eng::Map::from_init(init, sc);
}
inline uint32_t shown_mask(const eng::Map& m, const std::vector<char>& shown_by_id) {
    uint32_t mask = 0;
    for (int i = 0; i < m.nb; i++) {
        int id = m.bid[i];
        if (id >= 0 && id < int(shown_by_id.size()) && shown_by_id[id]) mask |= 1u << i;
    }
    return mask;
}
using SimResult = std::optional<eng::Result>;
inline bool res_done(const SimResult& r) { return r.has_value(); }
inline int res_winner(const SimResult& r) { return r->winner == 2 ? -1 : r->winner; }

// ------------------------------------------------------------------ value function (_value)
// me = team index (0 = Y, 1 = K)
inline thread_local int vf2_mode = 0;   // cpp_vf (a6): set by Bot per phase from S.vf2_roll / S.vf2_op
inline double value(const eng::State& st, const SimResult& res, int me) {
    if ((en::tv != 0 || en::pl != 0) && res_done(res)) return en::term(*res, me);   // a9 end en_tv / en_pl (default 0 = a7)
    if (vf2_mode) return vf2::value(st, res, me, vf2_mode);   // cpp_vf (a6)
    if (res_done(res)) {
        int w = res_winner(res);
        return w == me ? 1.0 : (w >= 0 ? 0.0 : 0.5);
    }
    const eng::Map& m = *st.m;
    double f[2][6] = {{0, 0, 0, 0, 0, 0}, {0, 0, 0, 0, 0, 0}};
    for (int i = 0; i < m.nb; i++) {
        int o = st.owner[i];
        if (o != 0 && o != 1) continue;
        f[o][0] += m.bscore[i];     // multiples of 0.25: exact in any order
        if (m.btype[i] == eng::ENG) f[o][1] += 1;
        else if (m.btype[i] == eng::HALL) f[o][2] += 1;
    }
    for (int t = 0; t < 2; t++) {
        long long w = 0, fl = 0;
        for (int c = 0; c < eng::CELLS; c++) {
            w += st.u[t][eng::KW][c];
            fl += st.u[t][eng::KF][c];
        }
        f[t][3] = double(w);
        f[t][4] = double(fl);
        f[t][5] = double(st.res[t]);
    }
    int op = 1 - me;
    double d[6];
    for (int k = 0; k < 6; k++) d[k] = f[me][k] - f[op][k];
    if (econ::vf_eng_k != 1.0) d[1] = d[1] * econ::vf_eng_k;   // a7 econ vf_eng (default 1 = a5)
    int rem = std::max(0, cfg::TOTAL_TURNS - st.turn);
    if (mapx::cur && mapx::cur->vf()) return vf_logistic(vf_linear(d, rem) + mapx::vterm(*mapx::cur, st, me, eng::STATION, eng::PLAZA) + (prod::k != 0 ? prod::term(f, d, me, rem) : 0.0));   // a9 map (off = a7)
    if (prod::k != 0) return vf_logistic(vf_linear(d, rem) + prod::term(f, d, me, rem));   // a8 prod (default off = a7)
    return vf_logistic(vf_linear(d, rem));
}

}  // namespace srch
}  // namespace a4
#include "cpp/bots/a4/evo.hpp"     // a9 evo: online evolution of base-policy parameter genomes (default off = a7)
#include "cpp/bots/a4/adapt.hpp"   // a9 adapt: opponent-style detection + profile switch ad_* (default off = a7)
#include "cpp/bots/a4/scale.hpp"   // cpp_scale (a6): scaled rollout behind sc_* switches (default off = a5)
#include "cpp/bots/a4/op2.hpp"     // a9 open: turn-1 opening plan op2_* (default off = a7)
#include "cpp/bots/a4/end2.hpp"    // a9 end: turn-160 final-turn solver en_fts / en_spend (default off = a7)
namespace a4 {
namespace srch {

// ------------------------------------------------------------------ the bot
struct Bot {
    Params P;   // policy parameters (Python P)
    SP S;       // search switches (Python P op_* / roll_*)
    ScaleSP X;       // cpp_scale (a6) switches sc_* (scale.hpp)
    ScaleState XS;   // cpp_scale (a6) state
    BudgetSP B;      // a7 server speed switches (budget.hpp)
    Srv2SP V;        // a8 srv2 switches (srv2.hpp)
    EvoSP E;         // a9 evo switches (evo.hpp)
    EvoState ES;     // a9 evo state (evo.hpp)
    ProdSP PD;       // a8 prod switches vfp* (prod.hpp)
    info::InfoSP I;  info::InfoState IS;   // a9 info switches inf_* / state (info.hpp)
    AdaptSP AD; AdaptState ADS;   // a9 adapt switches ad_* / state (adapt.hpp)
    mapx::MapSP MP;   // a9 map switches mp_* (map.hpp)
    Op2SP O2; Op2State OS2;   // a9 open switches op2_* / state (op2.hpp)
    EndSP EN; EndState ENS;   // a9 end switches en_* / state (end.hpp)
    long long work = 0, work_op = 0;   // a7: simulated engine turns of this decision's rollout / of the opening
    double wcap = 0;                   // a7: this decision's rollout work cap (roll_work, srv_work/srv_jit)
    int st_any = 0;                    // a7: turns where a truncated (anytime) search switched
    int st_minm[16] = {0};             // a7: per opponent model, how often it gave a candidate's minimum
    Memory G;   // live memory (Python G)

    // opening state (OS)
    bool os_has_idx = false;
    int os_idx = 0;
    bool os_abort = false;
    double os_ms = 0;
    std::vector<std::vector<double>> os_table;

    // rollout state (RS)
    bool rs_init = false;
    std::vector<char> rs_shown;          // by building id
    std::map<int, int> rs_score;         // id -> revealed score
    p::Init init_o;
    std::vector<Memory> gopp;
    int st_turns = 0, st_switch = 0, st_abort = 0, st_exc = 0;
    int st_pick[64] = {0};               // wins per candidate (0 = base, 1.. = ROLL_VARIANTS index + 1); a7 uses [0, 16) (fi_stw: 64)
    int st_distinct[64] = {0};           // turns on which variant ci produced a distinct candidate (a7: [0, 16); fi_stw: 64)
    double last_ms = 0;

    // diagnostics: every value() result in call order (for oracle comparison)
    std::vector<double>* vals_log = nullptr;

    // cached parameter sets (P is fixed once the game starts)
    bool cache_ok = false;
    std::vector<Params> p_opp;           // P + OPP_MODELS[mi]
    std::vector<Params> p_cand;          // P + op_over + ROLL_VARIANTS[ci]  (turn <= op_T)
    std::vector<Params> p_cand_late;     // P + ROLL_VARIANTS[ci]            (turn  > op_T)
    Params p_op;                         // P + op_over

    // a4fC "최종 박은 설정" on top of the a4_base3 defaults of a4::Params
    static constexpr const char* FINAL_SPEC =
        "gd=2&gd_r=3&gd_tf=3&gd_after=1&blotto=3&op=1&mf=1&fp=2&fp_th=1&fp_adj=1&roll=1";

    Bot() { apply(FINAL_SPEC); }

    // spec "k=v&k=v": search keys go to S (and to P when P has them), the rest to P
    void apply(const std::string& spec) {
        size_t i = 0;
        while (i <= spec.size()) {
            size_t j = spec.find('&', i);
            if (j == std::string::npos) j = spec.size();
            std::string part = spec.substr(i, j - i);
            i = j + 1;
            if (part.empty()) continue;
            size_t e = part.find('=');
            if (e == std::string::npos) continue;
            std::string k = part.substr(0, e), v = part.substr(e + 1);
            double x = std::strtod(v.c_str(), nullptr);
            if (k == "xs") {
                speed_preset(int(x));
                continue;
            }
            if (k == "op_mmask" || k == "rp_g" || k == "rp_n" || k == "rp_len" || k == "rp_slack" || k == "rp_static") {   // claude6 route opening port (default off = a9): claude6 op_mmask / rt_* (renamed rp_*: garrt.hpp owns rt_n)
                (k == "op_mmask" ? op_mmask : k == "rp_g" ? rp_g : k == "rp_n" ? rp_n : k == "rp_len" ? rp_len : k == "rp_slack" ? rp_slack : rp_static) = x;
                continue;
            }
            if (k == "pguard") {            // policy wall-clock guards (process-global a4::clock_guards)
                if (a4::clock_guards != (x != 0)) a4::clock_guards = x != 0;   // write once (threads may read)
                continue;
            }
            bool s = S.set(k, x) || X.set(k, x) || B.set(k, x) || V.set(k, x) || E.set(k, x) || PD.set(k, x) || I.set(k, x) || MP.set(k, x) || O2.set(k, x) || AD.set(k, x) || EN.set(k, x);   // a9: E (evo); a8: PD (prod)
            bool q = pol_set(P, k, x);
            if (!s && !q) std::fprintf(stderr, "a4: unknown param %s\n", k.c_str());
        }
        cache_ok = false;
    }

    // speed variant presets (C++ only; judged separately by the coordinator)
    void speed_preset(int level) {
        if (level == 1) { S.roll_ncand = 6; S.roll_opp = 3; S.roll_h = 8; }
        else if (level == 2) { S.roll_ncand = 8; S.roll_opp = 4; S.roll_h = 10; }
        else if (level == 3) { S.roll_ncand = 6; S.roll_opp = 4; S.roll_h = 8; S.op_nopp = 4; }
        else if (level == 4) { S.roll_ncand = 4; S.roll_opp = 3; S.roll_h = 8; }
    }

    void log_val(double v) {
        if (vals_log) vals_log->push_back(v);
    }

    // ---- claude6 route opening port (default off = a9): op_set=9 = turn-1 route plans built from the map (dyn_ov), verbatim claude6 (out/c7/src search.hpp)
    std::vector<OverList> dyn_ov;
    std::vector<std::string> dyn_desc;
    double rp_g = 25, rp_n = 6, rp_len = 4, rp_slack = 2, rp_static = 1, op_mmask = 0;   // claude6 rt_g / rt_n / rt_len / rt_slack / rt_static / op_mmask
    void gen_routes(const p::View& view, const p::Init& init) {
        static const char* RK[4] = {"pl_r1", "pl_r2", "pl_r3", "pl_r4"};
        const int W = init.width, NC = W * init.height;
        auto bfs = [&](int sx, int sy) {
            std::vector<int> d(NC, 999);
            std::vector<int> q{sy * W + sx};
            d[q[0]] = 0;
            for (size_t h = 0; h < q.size(); h++) {
                int c = q[h];
                static const int dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
                for (int k = 0; k < 4; k++) {
                    int x = c % W + dx[k], y = c / W + dy[k];
                    if (!init.passable(x, y) || d[y * W + x] != 999) continue;
                    d[y * W + x] = d[c] + 1;
                    q.push_back(y * W + x);
                }
            }
            return d;
        };
        auto mb = init.base(), ob = init.opp_base();
        std::vector<int> dm = bfs(mb.first, mb.second), dop = bfs(ob.first, ob.second);
        struct C { int cell; double v; };
        std::vector<C> cs;
        for (const auto& b : view.buildings) {
            if (b.owner == init.team) continue;
            int c = b.y * W + b.x;
            if (dm[c] >= 999 || dm[c] > dop[c] + rp_slack) continue;
            double sc = b.score >= 0 ? double(b.score) : prior_score(b.type);
            double tb = b.type == "ENG" ? 3.0 : b.type == "HALL" ? 2.5 : b.type == "DEPOT" ? 2.0
                      : b.type == "HOSPITAL" ? 1.5 : b.type == "STATION" ? 1.5 : b.type == "LIBRARY" ? 1.0 : 0.5;
            cs.push_back(C{c, sc + tb});
        }
        std::sort(cs.begin(), cs.end(), [&](const C& a, const C& b) { return dm[a.cell] != dm[b.cell] ? dm[a.cell] < dm[b.cell] : a.cell < b.cell; });
        std::vector<std::vector<int>> dd(cs.size());
        for (size_t i = 0; i < cs.size(); i++) dd[i] = bfs(cs[i].cell % W, cs[i].cell / W);
        dyn_ov.clear();
        dyn_desc.clear();
        dyn_ov.push_back({});
        dyn_desc.push_back("base");
        std::vector<std::vector<int>> seen;
        auto add = [&](std::vector<int> r, const char* tag) {
            if (r.empty() || std::find(seen.begin(), seen.end(), r) != seen.end()) return;
            seen.push_back(r);
            OverList o;
            std::string d = tag;
            for (size_t k = 0; k < r.size() && k < 4; k++) { o.push_back(Over{RK[k], double(cs[r[k]].cell + 1)}); d += " " + std::to_string(cs[r[k]].cell % W) + "," + std::to_string(cs[r[k]].cell / W); }
            o.push_back(Over{"pl_rg", rp_g});
            dyn_ov.push_back(o);
            dyn_desc.push_back(d);
        };
        const int L = std::max(1, std::min(4, int(rp_len)));
        // (1) greedy route from each start building: next = max value / (distance + 2)
        for (int s0 = 0; s0 < int(cs.size()) && s0 < int(rp_n); s0++) {
            std::vector<int> r{s0};
            std::vector<char> used(cs.size(), 0);
            used[s0] = 1;
            while (int(r.size()) < L) {
                int best = -1;
                double bv = -1;
                for (size_t j = 0; j < cs.size(); j++) {
                    if (used[j]) continue;
                    double v = cs[j].v / double(dd[r.back()][cs[j].cell] + 2);
                    if (v > bv) { bv = v; best = int(j); }
                }
                if (best < 0) break;
                used[best] = 1;
                r.push_back(best);
            }
            add(r, "greedy");
        }
        // (2) value density: value / (base distance + 2)
        {
            std::vector<int> ix(cs.size());
            for (size_t i = 0; i < ix.size(); i++) ix[i] = int(i);
            std::stable_sort(ix.begin(), ix.end(), [&](int a, int b) { return cs[a].v / (dm[cs[a].cell] + 2) > cs[b].v / (dm[cs[b].cell] + 2); });
            ix.resize(std::min<size_t>(ix.size(), size_t(L)));
            add(ix, "dense");
        }
        // (3) contested first: value >= 2.5, smallest opponent-minus-our distance
        {
            std::vector<int> ix;
            for (size_t i = 0; i < cs.size(); i++) if (cs[i].v >= 2.5) ix.push_back(int(i));
            std::stable_sort(ix.begin(), ix.end(), [&](int a, int b) { return dop[cs[a].cell] - dm[cs[a].cell] < dop[cs[b].cell] - dm[cs[b].cell]; });
            ix.resize(std::min<size_t>(ix.size(), size_t(L)));
            add(ix, "contest");
        }
        // (4) claude5 type plans: hospital / eng / station (OP_VARS[16], [13], [15])
        if (rp_static != 0) {
            for (int vi : {16, 13, 15}) { dyn_ov.push_back(OP_VARS[vi].over); dyn_desc.push_back(OP_VARS[vi].name); }
        }
    }

    const OverList* op_over_list() const {
        if (O2.on()) return op2_over(os_has_idx, os_idx, S.op);   // a9 open (op2.hpp)
        if (P.cl_op != 0 && os_has_idx && os_idx == CL_OPX && S.op != 0) return &cl_op_over();   // csp-claim C5 opening candidate (csp_claim_s.hpp) (default off = a8)
        if (!(os_has_idx && os_idx && S.op != 0)) return nullptr;
        int set = int(S.op_set);
        if (set == 9) return (os_idx >= int(dyn_ov.size()) || dyn_ov[os_idx].empty()) ? nullptr : &dyn_ov[os_idx];   // claude6 route opening port (default off = a9)
        if (set < 0 || set >= int(OP_SETS.size()) || os_idx >= int(OP_SETS[set].size())) return nullptr;
        const OverList* ov = &OP_VARS[OP_SETS[set][os_idx]].over;
        return ov->empty() ? nullptr : ov;
    }
    // _op_over(turn)
    const OverList* op_over(int turn) const { return turn <= S.op_T ? op_over_list() : nullptr; }

    void build_cache() {
        const OverList* ov = op_over_list();
        p_op = P;
        if (ov) pol_over(p_op, *ov);
        int nopp = std::max(0, std::min(int(S.roll_opp), int(OPP_MODELS.size())));
        p_opp.clear();
        for (int mi = 0; mi < nopp; mi++) {
            Params q = P;
            pol_over(q, OPP_MODELS[mi].over);
            p_opp.push_back(q);
        }
        int nc = std::max(0, std::min(int(S.roll_ncand), int(ROLL_VARIANTS.size())));
        p_cand.clear();
        p_cand_late.clear();
        for (int ci = 0; ci < nc; ci++) {
            Params a = p_op;      // _p_at(turn, over): P, then the opening override, then the variant
            pol_over(a, ROLL_VARIANTS[ci].over);
            p_cand.push_back(a);
            Params b = P;
            pol_over(b, ROLL_VARIANTS[ci].over);
            p_cand_late.push_back(b);
        }
        cache_ok = true;
    }

    // ================================================================ opening search (_op_search)
    int op_search(const p::View& view, const p::Init& init, Clock::time_point t0) {
        struct VfMode { int old; explicit VfMode(int m) : old(vf2_mode) { vf2_mode = m; } ~VfMode() { vf2_mode = old; } } vfm(int(S.vf2_op));   // cpp_vf (a6)
        prod::Scope pds(PD.vfp_op, PD.vfp_h, PD.vfp_rep);   // a8 prod: opening weight vfp_op (default 0 = a7)
        if (O2.on()) return op2_search(*this, view, init, t0);   // a9 open (op2.hpp)
        int set = int(S.op_set);
        std::vector<const OverList*> vars;   // claude6 route opening port (default off = a9): op_set=9 = gen_routes (dyn_ov), else OP_SETS[set]
        if (set == 9) {
            gen_routes(view, init);
            for (auto& o : dyn_ov) vars.push_back(&o);
        } else {
            for (int vi : OP_SETS.at(set)) vars.push_back(&OP_VARS[vi].over);
        }
        int nops = int(vars.size());
        if (S.op_force >= 0) return int(S.op_force) < nops ? int(S.op_force) : 0;
        int me = team_idx(init.team);
        p::Init io = opp_init(init);
        // shown ids and the score dict (id -> score, ("xy", x, y) -> score)
        std::vector<char> shown;
        std::map<int, int> sc_id, sc_xy;
        for (const auto& b : view.buildings) {
            if (b.score >= 0) {
                if (int(shown.size()) <= b.id) shown.resize(b.id + 1, 0);
                shown[b.id] = 1;
                sc_id[b.id] = b.score;
                sc_xy[b.y * 1000 + b.x] = b.score;
            }
        }
        eng::Map map;
        sim_map(map, view, init, [&](const p::Building& b) -> double {
            auto it = sc_id.find(b.id);
            if (it != sc_id.end()) return double(it->second);
            auto jt = sc_xy.find((14 - b.y) * 1000 + (14 - b.x));
            if (jt != sc_xy.end()) return double(jt->second);
            return (info::pri && b.type == "STATION") ? info::station_prior(b.x) : prior_score(b.type);   // a9 info inf_pri
        });
        uint32_t mask = shown_mask(map, shown);
        eng::State s0 = eng::sim_state_from_view(&map, view, init);
        Memory g0 = pol_fresh(init, P);
        Memory go0 = pol_fresh(io, P);
        const Params& pb = P;  // dict(P, op=0): op is not read by the base policy
        int nm = std::min(std::max(1, int(S.op_nopp)), int(OP_MODELS.size()));
        std::vector<Params> models;
        if (op_mmask > 0) {   // claude6 route opening port (default off = a9): opponent models by bit mask (1=self 2=a1 4=agg 8=turtle 16=rush 32=eco 64=flag)
            for (int k = 0; k < int(OP_MODELS.size()); k++) {
                if (!((int(op_mmask) >> k) & 1)) continue;
                Params q = pb;
                pol_over(q, OP_MODELS[k].over);
                models.push_back(q);
            }
            nm = int(models.size());
        } else {
            for (int k = 0; k < nm; k++) {
                Params q = pb;
                pol_over(q, OP_MODELS[k].over);
                models.push_back(q);
            }
        }
        if (P.op_mass != 0) {   // a8 mass (mass.hpp): mass-warrior opening model (default off = a7)
            Params q = pb;
            mass_model(q);
            models.push_back(q);
            nm = int(models.size());
        }
        int H = int(S.op_H), T = int(S.op_T);
        double budget = S.op_budget;
        int navg = std::max(1, int(S.op_avg));
        eng::Commands a1, a2;

        auto sim = [&](const Params& pv, const Params& po) -> double {
            Memory gm = g0, go = go0;
            eng::State st = s0;
            SimResult res;
            int tn = view.turn;
            std::vector<double> acc;
            while (!res_done(res) && tn <= H) {
                if (bg_over(B, t0, budget, work_op, bg_opcap(B))) throw Timeout{};   // a7: = secs_since(t0) > budget
                p::View v1 = eng::view_of(st, init, tn, mask);
                std::vector<std::string> c1 = pol_call(v1, init, gm, tn <= T ? pv : pb);
                p::View v2 = eng::view_of(st, io, tn, mask);
                std::vector<std::string> c2 = pol_call(v2, io, go, po);
                eng::parse_commands_into(c1, a1);
                eng::parse_commands_into(c2, a2);
                res = eng::run_turn(st, me == 1 ? a2 : a1, me == 1 ? a1 : a2);
                work_op++;   // a7
                tn = st.turn + 1;
                if (tn > H - navg + 1 || res_done(res)) {
                    double v = value(st, res, me);
                    log_val(v);
                    acc.push_back(v);
                }
            }
            if (acc.empty()) {
                double v = value(st, res, me);
                log_val(v);
                return v;
            }
            PySum s;
            for (double a : acc) s.add(a);
            return s.result() / double(acc.size());
        };

        int got = 0;
        try {
            std::vector<double> base_row;
            for (auto& po : models) base_row.push_back(sim(pb, po));
            os_table.clear();
            os_table.push_back(base_row);
            double marg = S.op_margin;
            if (int(S.op_mode) == 1) {
                // Pareto: better than base by >= marg against every model; largest minimum improvement wins
                int best = 0;
                bool has_best = false;
                double best_d = 0;
                for (int i = 1; i < nops; i++) {
                    Params pv = pb;
                    pol_over(pv, *vars[i]);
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
                    os_table.push_back(row);
                    if (int(row.size()) == nm && dmin >= marg && (!has_best || dmin > best_d)) {
                        best = i;
                        best_d = dmin;
                        has_best = true;
                        got = i;
                    }
                }
                if (P.cl_op != 0) cl_op_more(sim, pb, models, base_row, marg, best, has_best, best_d, got, os_table);   // csp-claim C5 opening candidate (csp_claim_s.hpp) (default off = a8)
                return best;
            }
            double rho = S.op_rule;
            for (int i = 1; i < nops; i++) {
                Params pv = pb;
                pol_over(pv, *vars[i]);
                std::vector<double> row;
                for (int k = 0; k < nm; k++) row.push_back(sim(pv, models[k]));
                os_table.push_back(row);
            }
            std::vector<double> sc;
            for (auto& r : os_table) {
                PySum s;
                for (double a : r) s.add(a);
                double mn = r[0];
                for (double a : r) if (a < mn) mn = a;
                volatile double t1 = (1.0 - rho) * (s.result() / double(r.size()));
                volatile double t2 = rho * mn;
                sc.push_back(t1 + t2);
            }
            int best = 0;
            for (int i = 1; i < nops; i++)
                if (sc[i] > sc[best]) best = i;
            if (best && sc[best] <= sc[0] + marg) best = 0;
            return best;
        } catch (const Timeout&) {
            os_abort = true;
            if ((P.c5_ops != 0 || set == 9) && int(S.op_mode) == 0 && S.op_partial != 0 && !os_table.empty()) return c5::op_pick<PySum>(os_table, S.op_rule, S.op_margin);   // c5port: claude5 op_mode=0 partial pick (default off = a7); op_set=9 always (claude6 route opening port)
            return (int(S.op_mode) == 1 && S.op_partial != 0) ? got : 0;
        }
    }

    // _open_decide: base decision with the chosen opening override (turn <= op_T)
    std::vector<std::string> open_decide(const p::View& view, const p::Init& init) {
        auto t0 = Clock::now();
        if (S.op == 0) return pol_call(view, init, G, P);
        if (!os_has_idx) {
            int idx = 0;
            try {
                idx = op_search(view, init, t0);
            } catch (...) {
                idx = 0;
            }
            os_idx = idx;
            os_has_idx = true;
            cache_ok = false;
            os_ms = secs_since(t0) * 1000.0;
        }
        if (O2.op2_re != 0) op2_react(*this, view, init);   // a9 open (op2.hpp)
        if (!cache_ok) build_cache();
        if (op_over(view.turn)) return pol_call(view, init, G, p_op);
        return pol_call(view, init, G, P);
    }

    // ================================================================ rollout policy switching
    std::vector<std::string> decide(const p::View& view, const p::Init& init) {
        auto t0 = Clock::now();
        vf2_mode = int(S.vf2_roll);   // cpp_vf (a6)
        econ::vf_eng_k = P.vf_eng;    // a7 econ (default 1 = a5)
        prod::k = PD.vfp; prod::h = PD.vfp_h; prod::rep = PD.vfp_rep;   // a8 prod (default vfp 0 = a7)
        if (P.csd != 0) { csd::root_turn = view.turn; csd::root_me = init.team.empty() ? 0 : init.team[0]; }   // csp-def (csp_def.hpp) (default off = a8)
        work = 0;                     // a7
        wcap = bg_cap(B, view);       // a7: rollout work cap of this decision (0 = none = a5)
        info::Scope ifs(I.inf_pri, I.inf_mir);   // a9 info (default off = a7)
        mapx::Scope mps(MP, init.team.empty() ? 0 : init.team[0]);   // a9 map (default off = a7)
        if (AD.ad != 0) adapt_step(*this, view, init);   // a9 adapt (default off = a7)
        en_turn(*this, view);   // a9 end (default off = a7)
        if (P.ce != 0) cspe::root(*this, view, init);   // csp-end C2 endgame plan, root solve once per turn (csp_end.hpp) (default off = a8)
        std::vector<std::string> out = roll_inner(info::view_in(*this, view, init), init, t0);
        en_post(*this, out, view, init, t0);   // a9 end en_fts / en_spend (default off = a7)
        last_ms = secs_since(t0) * 1000.0;
        return out;
    }

    // a7 (budget.hpp, roll_order): candidate evaluation order; base (index 0) first, then generation order, or
    // with roll_order=1 by past pick count (descending, stable).  C needs a .vi member (variant index).
    template <class C>
    std::vector<int> bg_order(const std::vector<C>& cands) const {
        std::vector<int> ord(cands.size());
        for (int i = 0; i < int(ord.size()); i++) ord[i] = i;
        if (B.roll_order != 0 && ord.size() > 2) {
            auto pk = [&](int i) { int k = cands[i].vi + 1; return (k >= 0 && k < fi_pkn(P)) ? st_pick[k] : 0; };   // a9 fight fi_stw (a7: < 16)
            std::stable_sort(ord.begin() + 1, ord.end(), [&](int x, int y) { return pk(x) > pk(y); });
        }
        return ord;
    }

    // a7 (roll_prune=2): opponent-model evaluation order, most frequent past minimum first (stable); else as given.
    // ids: model ids (roll_inner: opp_now index; scale_roll: pool index); returns positions into ids.
    std::vector<int> bg_morder(const std::vector<int>& ids) const {
        std::vector<int> mo(ids.size());
        for (int q = 0; q < int(mo.size()); q++) mo[q] = q;
        if (B.roll_prune >= 2 && mo.size() > 1) {
            auto cnt = [&](int q) { int k = ids[q]; return (k >= 0 && k < 16) ? st_minm[k] : 0; };
            std::stable_sort(mo.begin(), mo.end(), [&](int x, int y) { return cnt(x) > cnt(y); });
        }
        return mo;
    }

    std::vector<std::string> roll_inner(const p::View& view, const p::Init& init, Clock::time_point t0) {
        if (S.roll == 0) return open_decide(view, init);
        if (X.sc != 0) return scale_roll(*this, view, init, t0);   // cpp_scale (a6)
        bool first = pol_empty(G);
        std::optional<Memory> g_pre;
        if (!first) g_pre = G;
        std::vector<std::string> base_cmds = open_decide(view, init);
        try {
            if (!cache_ok) build_cache();
            int me = team_idx(init.team);
            for (const auto& b : view.buildings) {
                if (b.score >= 0) {
                    if (int(rs_shown.size()) <= b.id) rs_shown.resize(b.id + 1, 0);
                    rs_shown[b.id] = 1;
                    rs_score[b.id] = b.score;
                }
            }
            if (!rs_init) {
                init_o = opp_init(init);
                gopp.assign(p_opp.size(), Memory{});
                rs_init = true;
            }
            // opponent models decide from the real opponent's view every turn (keeps their memory going)
            p::View vo = view;
            std::swap(vo.my_resource, vo.opp_resource);
            vo.team = init_o.team;
            vo.opp = init_o.opp;
            for (auto& b : vo.buildings)
                if (!(b.id >= 0 && b.id < int(rs_shown.size()) && rs_shown[b.id])) b.score = -1;
            struct OppNow {
                const Params* po;
                std::vector<std::string> cm;
                Memory g;
            };
            std::vector<OppNow> opp_now;
            opp_now.reserve(gopp.size());
            for (size_t mi = 0; mi < gopp.size(); mi++) {
                std::vector<std::string> cm = pol_call(vo, init_o, gopp[mi], p_opp[mi]);
                opp_now.push_back(OppNow{&p_opp[mi], std::move(cm), gopp[mi]});
            }
            int rem = cfg::TOTAL_TURNS - view.turn;
            if (first || view.turn < S.roll_from || view.turn > S.roll_to || rem < V.rem_min()) return base_cmds;   // a8 srv2 roll_last (a7: rem < 1)
            // candidates: this turn only with variant parameters (then the base policy in the simulation)
            struct Cand {
                std::vector<std::string> cm;
                Memory g;
                bool is_base;
                int vi;
            };
            std::vector<Cand> cands;
            cands.push_back(Cand{base_cmds, Memory{}, true, -1});
            const bool early = op_over(view.turn) != nullptr;
            for (size_t ci = 0; ci < p_cand.size(); ci++) {
                Memory g = *g_pre;
                std::vector<std::string> cm = pol_call(view, init, g, early ? p_cand[ci] : p_cand_late[ci]);
                bool dup = false;
                for (auto& c : cands)
                    if (c.cm == cm) { dup = true; break; }
                if (!dup) {
                    if (ci + 1 < 16) st_distinct[ci + 1]++;
                    cands.push_back(Cand{std::move(cm), std::move(g), false, int(ci)});
                }
            }
            if (cands.size() == 1) return base_cmds;
            eng::Map map;
            sim_map(map, view, init, [&](const p::Building& b) -> double {
                auto it = rs_score.find(b.id);
                if (it != rs_score.end()) return double(it->second);
                if (b.score >= 0) return double(b.score);
                return prior_score(b.type);
            });
            uint32_t mask = shown_mask(map, rs_shown);
            eng::State s0 = eng::sim_state_from_view(&map, view, init);
            const Params& pb = P;
            int H = int(S.roll_h);
            double budget = S.roll_budget;
            eng::Commands pc_me, pc_op, a1, a2;
            // a7 (budget.hpp): vals by candidate index; evaluation order (roll_order); anytime cut (roll_any)
            std::vector<double> vals(cands.size(), 2.0);
            std::vector<char> done(cands.size(), 0);
            std::vector<int> ord = bg_order(cands);
            bool cut = false;
            double pr_best = 0;     // a7 roll_prune: best completed non-base value so far
            bool pr_has = false;
            for (int oi = 0; oi < int(ord.size()) && !cut; oi++) {
                auto& c = cands[ord[oi]];
                double worst = 2.0;
                bool pruned = false;   // a7 roll_prune
                int amin = -1;
                eng::parse_commands_into(c.cm, pc_me);
                const Memory& gc = c.is_base ? G : c.g;
                std::vector<int> mall(opp_now.size());
                for (int q = 0; q < int(mall.size()); q++) mall[q] = q;
                const std::vector<int> mo = bg_morder(mall);   // a7: model evaluation order (roll_prune=2)
                for (int q = 0; q < int(mo.size()); q++) {
                    auto& on = opp_now[mo[q]];
                    if (bg_over(B, t0, budget, work, wcap)) {   // a7: = secs_since(t0) > budget
                        st_abort++;
                        if (B.roll_any == 0) return base_cmds;
                        cut = true;
                        break;
                    }
                    eng::parse_commands_into(on.cm, pc_op);
                    eng::State st = s0;
                    SimResult res = eng::run_turn(st, me == 1 ? pc_op : pc_me, me == 1 ? pc_me : pc_op);
                    work++;   // a7
                    Memory gm = gc, go = on.g;
                    int h = 1;
                    const int navg = int(S.vf2_avg);   // cpp_vf (a6): leaf value averaged over the last navg states
                    double vacc = 0;
                    int nacc = 0;
                    if (navg > 1 && !res_done(res) && h > H - navg && h < H) { vacc += value(st, res, me); nacc++; }
                    while (!res_done(res) && h < H) {
                        if (bg_over(B, t0, budget, work, wcap)) {  // checked every simulated turn (a7: + work)
                            st_abort++;
                            if (B.roll_any == 0) return base_cmds;
                            cut = true;
                            break;
                        }
                        int tn = st.turn + 1;
                        const Params& pme = op_over(tn) ? p_op : pb;   // _p_at(tn) if tn <= op_T else pb
                        p::View v1 = eng::view_of(st, init, tn, mask);
                        std::vector<std::string> c1 = pol_call(v1, init, gm, pme);
                        p::View v2 = eng::view_of(st, init_o, tn, mask);
                        std::vector<std::string> c2 = pol_call(v2, init_o, go, *on.po);
                        eng::parse_commands_into(c1, a1);
                        eng::parse_commands_into(c2, a2);
                        res = eng::run_turn(st, me == 1 ? a2 : a1, me == 1 ? a1 : a2);
                        work++;   // a7
                        h++;
                        if (navg > 1 && !res_done(res) && h > H - navg && h < H) { vacc += value(st, res, me); nacc++; }
                    }
                    if (cut) break;   // a7
                    double v = value(st, res, me);
                    if (nacc > 0 && !res_done(res)) v = (vacc + v) / double(nacc + 1);   // cpp_vf (a6)
                    log_val(v);
                    if (amin < 0 || v < worst) amin = mo[q];
                    worst = std::min(worst, v);
                    // a7 roll_prune: exact maximin cut-off; this candidate can no longer be played
                    if (B.roll_prune != 0 && !c.is_base && done[0] &&
                        (worst <= vals[0] + S.roll_margin || (pr_has && worst < pr_best))) {
                        pruned = true;
                        break;
                    }
                }
                if (!cut && amin >= 0 && amin < 16) st_minm[amin]++;   // a7: which model gave the minimum
                if (!cut && !pruned) {
                    vals[ord[oi]] = worst;
                    done[ord[oi]] = 1;
                    if (!c.is_base && (!pr_has || worst > pr_best)) { pr_best = worst; pr_has = true; }
                }
            }
            if (!done[0]) return base_cmds;   // a7: the base itself was cut
            if (!cut) st_turns++;
            int best = 0;
            for (int i = 1; i < int(vals.size()); i++)
                if (done[i] && vals[i] > vals[best]) best = i;
            if (best != 0 && vals[best] > vals[0] + S.roll_margin) {
                st_switch++;
                if (cut) st_any++;   // a7
                if (cands[best].vi + 1 < 16) st_pick[cands[best].vi + 1]++;
                G = std::move(cands[best].g);
                return cands[best].cm;
            }
            return base_cmds;
        } catch (...) {
            st_exc++;
            return base_cmds;
        }
    }
};

}  // namespace srch
using Bot = srch::Bot;
}  // namespace a4
