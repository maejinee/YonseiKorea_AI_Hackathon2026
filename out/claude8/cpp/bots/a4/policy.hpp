// cpp/bots/a4/policy.hpp — namespace a4: exact C++ port of the a4 base policy
// (strategies/bots/a4_base3.py::_base_decide and every helper it uses; identical code in a4fB2/a4fC).
//
// Rule #1: for the same inputs (INIT + TURN sequence) this issues exactly the commands the Python bot issues.
// Do not "improve" anything here; improvements go in as new switches that default to off.
//
// API
//   a4::Params            every Python tunable (P) with its exact default; Params::from_spec("a4_base3?k=v&...")
//   a4::Memory            the Python global G (static part shared read-only via shared_ptr, dynamic part by value)
//   a4::base_decide(P, G, view, init)     one decision with explicit P / G (Python _call(view, init, g, p))
//   a4::Policy { P, G; decide(view, init) }  copying a Policy copies its memory (independent games)
//
// Ported switches: everything used by a4_base3 B+fp (gd, blotto incl. bl_gate=0 cover game and bl_relax, mf=1/2/3,
// fp, trap, cc_flag, keyguard 1-3) and by the a1-family specs (a1, a2?..., x11/x13/ours18/ours26: adapt, sym,
// endgame, keyguard, pred_model, tele, ...).  NOT ported (off in every spec we use): lbattle, icpt, sent, sent_min,
// hold0, prior2, etrap, cc_val, cc_kg, cc_flagn, dd, lvl, fpath, *_debug outputs, fp_dry.  Params::unsupported()
// lists any of those that a spec turns on; Policy refuses (throws) rather than silently diverge.
//
// Floating point: Python evaluates every expression in IEEE double without fused multiply-add, and builtin sum()
// of floats uses Neumaier compensated summation (CPython >= 3.12).  We disable FP contraction below and use
// py_sum() wherever the Python code calls sum() on floats.
#pragma once
#include <algorithm>
#include <array>
#include <bitset>
#include <charconv>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "cpp/core/protocol.hpp"
#include "cpp/bots/a4/params_list.hpp"
#include "cpp/bots/a4/econ.hpp"
#include "cpp/bots/a4/mass.hpp"   // a8 mass: adaptive flag cap vs mass-warrior openers (default off = a7)
#include "cpp/bots/a4/info.hpp"   // a9 info: building-score priors inf_pri (default off = a7)
#include "cpp/bots/a4/map.hpp"    // a9 map: plaza / station control mp_* (default off = a7)

#if defined(__clang__)
#pragma clang fp contract(off)
#pragma STDC FP_CONTRACT OFF
#elif defined(__GNUC__) && defined(__FP_FAST_FMA) && !defined(A4_NO_FP_PRAGMA)   // perf: only where FMA exists (x86-64 baseline has none)
#pragma GCC optimize("fp-contract=off")
#endif

namespace a4 {

// ------------------------------------------------------------------ constants (kit/config/balance.json)
constexpr int N = 15;
constexpr int NN = N * N;
constexpr int INF = 999;
constexpr int TOTAL_TURNS = 160;
constexpr int F_COST = 5;
constexpr int W_BASE = 3;
constexpr int W_FLOOR = 2;
constexpr int CAP_COST = 2;
constexpr int PLAZA_MULT = 2;
constexpr int BASE_INCOME = 10;
constexpr int HALL_BONUS = 2;

using Clock = std::chrono::steady_clock;

// Wall-clock guards (trap_budget, cc_budget, gd_budget, mf_budget / mf_blk, bl_budget, fp_budget) are real
// elapsed-time checks measured from the start of base_decide, exactly where Python checks time.perf_counter().
// The C++ decision takes ~0.1 ms, so they never fire in practice.  Set clock_guards = false to make the policy
// a pure function of (P, G, view) regardless of machine load (e.g. inside rollouts / equivalence tests).
inline bool clock_guards = true;

// building types
enum : int8_t { T_PLAZA = 0, T_HALL, T_STATION, T_LIBRARY, T_ENG, T_HOSPITAL, T_WATCH, T_DEPOT, T_OTHER };
inline int8_t btype_of(const std::string& s) {
    if (s == "PLAZA") return T_PLAZA;
    if (s == "HALL") return T_HALL;
    if (s == "STATION") return T_STATION;
    if (s == "LIBRARY") return T_LIBRARY;
    if (s == "ENG") return T_ENG;
    if (s == "HOSPITAL") return T_HOSPITAL;
    if (s == "WATCH") return T_WATCH;
    if (s == "DEPOT") return T_DEPOT;
    return T_OTHER;
}
// PRIOR = {"PLAZA": 3.0, "HALL": 1.5, "LIBRARY": 1.5, "ENG": 1.5, "HOSPITAL": 1.5, "STATION": 2.25, "WATCH": 3.0, "DEPOT": 3.0}
inline double prior_of(int t) {
    static const double v[9] = {3.0, 1.5, 2.25, 1.5, 1.5, 1.5, 3.0, 3.0, 2.0};
    return v[t];
}

// ------------------------------------------------------------------ optional branch coverage (tests only)
#ifdef A4_POLICY_COVERAGE
}  // namespace a4
#include <map>
namespace a4 {
inline std::map<std::string, long>& coverage() { static std::map<std::string, long> m; return m; }
#define A4_COV(name) (++::a4::coverage()[name])
#else
#define A4_COV(name) ((void)0)
#endif

// ------------------------------------------------------------------ Python float helpers
// builtin sum() over a sequence of floats (start = int 0), CPython >= 3.12: Neumaier compensated summation.
struct PySum {
    double f = 0.0, c = 0.0;
    bool any = false;
    void add(double x) {
        if (!any) {           // int 0 + float x  -> x   (then the float loop starts)
            f = 0.0 + x;
            any = true;
            return;
        }
        double t = f + x;
        if (std::fabs(f) >= std::fabs(x)) c += (f - t) + x;
        else c += (x - t) + f;
        f = t;
    }
    double get() const {
        if (!any) return 0.0;
        double r = f;
        if (c != 0.0 && std::isfinite(c)) r += c;
        return r;
    }
};
inline double py_min(double a, double b) { return b < a ? b : a; }   // min(a, b): first minimal
inline double py_max(double a, double b) { return b > a ? b : a; }   // max(a, b): first maximal

// ------------------------------------------------------------------ Params
struct Params {
#define A4_X(name, a4v, a2v) double name = a4v;
    A4_PARAM_LIST(A4_X)
#undef A4_X

    // raw table of a1.py / a2.py (before a3's P.update lines): base for a1 / a2?... specs
    static Params a2_raw() {
        Params p;
#define A4_X(name, a4v, a2v) p.name = a2v;
        A4_PARAM_LIST(A4_X)
#undef A4_X
        return p;
    }
    double* find(const std::string& k) {
#define A4_X(name, a4v, a2v) if (k == #name) return &name;
        A4_PARAM_LIST(A4_X)
#undef A4_X
        return nullptr;
    }
    const double* find(const std::string& k) const { return const_cast<Params*>(this)->find(k); }
    bool set(const std::string& k, double v) {
        double* p = find(k);
        if (!p) return false;
        *p = v;
        return true;
    }
    double get(const std::string& k) const {
        const double* p = find(k);
        if (!p) throw std::runtime_error("a4::Params: unknown key " + k);
        return *p;
    }
    // "k=v&k=v" (arena parse_params); unknown keys throw unless ignore_unknown
    void apply(const std::string& query, bool ignore_unknown = false) {
        size_t i = 0;
        while (i <= query.size()) {
            size_t j = query.find('&', i);
            if (j == std::string::npos) j = query.size();
            std::string part = query.substr(i, j - i);
            i = j + 1;
            if (part.empty()) continue;
            size_t e = part.find('=');
            if (e == std::string::npos) throw std::runtime_error("a4::Params: bad spec part " + part);
            std::string k = part.substr(0, e), v = part.substr(e + 1);
            while (!k.empty() && k.back() == ' ') k.pop_back();
            while (!k.empty() && k.front() == ' ') k.erase(k.begin());
            char* endp = nullptr;
            double x = std::strtod(v.c_str(), &endp);
            if (endp == v.c_str()) throw std::runtime_error("a4::Params: non-numeric value " + part);
            if (!set(k, x) && !ignore_unknown) throw std::runtime_error("a4::Params: unknown key " + k);
        }
    }
    // named presets (the bot files the specs refer to)
    //   a1, a2                      raw a1/a2 table
    //   a3_base                     a2 + ours26 values (a3_base.py)
    //   a3_diag                     a3_base + trap=1
    //   a3c_combo, a4_base3, a4_base2, a4_B, base   a3_diag + cc_flag=1 (all B switches off)
    //   B / a4fB2                   a4_base3 + gd=2&gd_r=3&gd_tf=3&gd_after=1&blotto=3&mf=1 (+op=1, ignored here)
    //   Bfp / a4fC                  B + fp=2&fp_th=1&fp_adj=1
    static Params preset(const std::string& name) {
        if (name == "a1" || name == "a2") return a2_raw();
        Params p;   // a4_base3 module defaults
        if (name == "a3_base") { p.trap = 0; p.cc_flag = 0; return p; }
        if (name == "a3_diag") { p.cc_flag = 0; return p; }
        if (name == "a3c_combo" || name == "a4_base3" || name == "a4_base2" || name == "a4_B" || name == "base") return p;
        if (name == "B" || name == "a4fB2" || name == "Bfp" || name == "a4fC") {
            p.apply("gd=2&gd_r=3&gd_tf=3&gd_after=1&blotto=3&mf=1&op=1");
            if (name == "Bfp" || name == "a4fC") p.apply("fp=2&fp_th=1&fp_adj=1");
            return p;
        }
        throw std::runtime_error("a4::Params: unknown preset " + name);
    }
    // "<preset>[?k=v&...]"; a bare "k=v&..." applies to the a4_base3 defaults
    static Params from_spec(const std::string& spec, bool ignore_unknown = false) {
        size_t q = spec.find('?');
        std::string base = spec.substr(0, q);
        if (q == std::string::npos && base.find('=') != std::string::npos) {
            Params p;
            p.apply(spec, ignore_unknown);
            return p;
        }
        Params p = preset(base);
        if (q != std::string::npos) p.apply(spec.substr(q + 1), ignore_unknown);
        return p;
    }
    // true if a switch that the C++ port does not implement is turned on
    bool has_unsupported() const {
        return lbattle != 0 || icpt != 0 || sent != 0 || sent_min != 0 || hold0 != 0 || prior2 != 0 || etrap != 0 ||
               cc_val != 0 || cc_kg != 0 || cc_flagn != 0 || dd != 0 || lvl != 0 || fpath > 0 ||
               (fp_debug != 0 && fp_dry != 0);
    }
    // names of those switches ("" = none)
    std::string unsupported() const {
        std::string s;
        auto chk = [&](const char* k, double v) { if (v != 0) { if (!s.empty()) s += ","; s += k; } };
        chk("lbattle", lbattle); chk("icpt", icpt); chk("sent", sent); chk("sent_min", sent_min);
        chk("hold0", hold0); chk("prior2", prior2); chk("etrap", etrap); chk("cc_val", cc_val);
        chk("cc_kg", cc_kg); chk("cc_flagn", cc_flagn); chk("dd", dd); chk("lvl", lvl);
        chk("fpath", fpath > 0 ? 1.0 : 0.0);
        chk("fp_dry", (fp_debug != 0 && fp_dry != 0) ? 1.0 : 0.0);
        return s;
    }
};

// ------------------------------------------------------------------ Memory (Python G)
struct Static {
    bool pas[NN];
    int8_t nbn[NN];          // neighbour count
    int16_t nbc[NN][4];      // neighbour cells, in G["nb"] order
    char nbd[NN][4];         // direction letter of each neighbour
    int16_t D[NN][NN];       // BFS distances (INF when unreachable / impassable source)
    int base, obase;
    int16_t nk[NN];          // self-base-normalised cell number
};

struct Memory {
    std::shared_ptr<const Static> st;   // pas, nb, D, base, obase, nk (shared, read-only)
    int16_t known[NN];                  // G["known"]: revealed score per cell, -1 = absent
    uint8_t claimed[NN];                // G["claimed"]
    char prev_owner[NN];                // G["prev_owner"]: 0 = absent, else 'N' / 'Y' / 'K'
    int16_t lost_t[NN];                 // G["lost_t"]: turn, -1 = absent
    double fstat[3][2];                 // G["fstat"]: cap / own / open
    int16_t n_prev_ef;                  // G["prev_ef"]
    int16_t prev_ef[NN];
    uint8_t prev_ef_cat[NN];
    std::bitset<NN> prev_warr;          // G["prev_warr"]
    int cc_n = 0, fp_n = 0, mf_n = 0;   // diagnostics counters (G["cc_n"] etc.)
    cv::Mem cvm;                        // a9 converge (converge.hpp): enemy-warrior history, fire / abandon marks
    csd::Mem csdm;                      // csp-def (csp_def.hpp): enemy-warrior history, plan marks (written only when csd != 0)

    Memory() { clear(); }
    void clear() {
        st.reset();
        for (int i = 0; i < NN; i++) { known[i] = -1; claimed[i] = 0; prev_owner[i] = 0; lost_t[i] = -1; }
        for (auto& r : fstat) r[0] = r[1] = 0.0;
        n_prev_ef = 0;
        prev_warr.reset();
        cc_n = fp_n = mf_n = 0;
    }
    bool empty() const { return !st; }

    // _setup(init) (depends on P["sym"])
    void setup(const p::Init& init, const Params& P) {
        auto s = std::make_shared<Static>();
        for (int y = 0; y < N; y++)
            for (int x = 0; x < N; x++) s->pas[y * N + x] = init.terrain[y][x] != '#';
        static const char DL[4] = {'U', 'D', 'L', 'R'};
        static const int DX[4] = {0, 0, -1, 1}, DY[4] = {-1, 1, 0, 0};
        auto mb = init.base();
        auto ob = init.opp_base();
        bool flip0 = P.sym != 0 && mb.first * 2 > N - 1;
        int order[4] = {0, 1, 2, 3};
        if (flip0) { order[0] = 1; order[1] = 0; order[2] = 3; order[3] = 2; }   // D, U, R, L
        for (int i = 0; i < NN; i++) {
            s->nbn[i] = 0;
            if (!s->pas[i]) continue;
            int x = i % N, y = i / N;
            for (int oi = 0; oi < 4; oi++) {
                int d = order[oi];
                int nx = x + DX[d], ny = y + DY[d];
                if (0 <= nx && nx < N && 0 <= ny && ny < N && s->pas[ny * N + nx]) {
                    s->nbc[i][s->nbn[i]] = int16_t(ny * N + nx);
                    s->nbd[i][s->nbn[i]] = DL[d];
                    s->nbn[i]++;
                }
            }
        }
        int q[NN];
        for (int src = 0; src < NN; src++) {
            int16_t* d = s->D[src];
            for (int j = 0; j < NN; j++) d[j] = INF;
            if (!s->pas[src]) continue;
            d[src] = 0;
            int qh = 0, qt = 0;
            q[qt++] = src;
            while (qh < qt) {
                int u = q[qh++];
                int du = d[u] + 1;
                for (int k = 0; k < s->nbn[u]; k++) {
                    int v = s->nbc[u][k];
                    if (d[v] > du) { d[v] = int16_t(du); q[qt++] = v; }
                }
            }
        }
        s->base = mb.second * N + mb.first;
        s->obase = ob.second * N + ob.first;
        bool flip = mb.first * 2 > N - 1;
        for (int i = 0; i < NN; i++) s->nk[i] = int16_t(flip ? (NN - 1 - i) : i);
        st = s;
        for (int i = 0; i < NN; i++) { known[i] = -1; claimed[i] = 0; }
    }
};

inline Memory fresh_memory(const p::Init& init, const Params& P) {
    Memory g;
    g.setup(init, P);
    return g;
}

// ------------------------------------------------------------------ flow helpers
namespace detail {

// _mf_mcf: min-cost flow assignment (r2_match). tasks = (cell, need, maxdist).
// Returns false (Python None) when infeasible; res = [(src, cell, n)].
struct MfTask { int cell, need; double md; };
struct Move3 { int j, cell, n; };

inline bool mf_mcf(const int* supply, const int16_t* nk, const Static& S, const std::vector<MfTask>& tasks,
                   std::vector<Move3>& res) {
    res.clear();
    long need_tot = 0;
    for (auto& t : tasks) need_tot += t.need;
    if (need_tot <= 0) return true;
    std::vector<int> srcs;
    for (int j = 0; j < NN; j++) if (supply[j] > 0) srcs.push_back(j);
    std::sort(srcs.begin(), srcs.end(), [&](int a, int b) { return nk[a] < nk[b]; });
    std::vector<std::vector<int>> reach(tasks.size());
    for (size_t ti = 0; ti < tasks.size(); ti++)
        for (int j : srcs) if (S.D[j][tasks[ti].cell] <= tasks[ti].md) reach[ti].push_back(j);
    for (size_t ti = 0; ti < tasks.size(); ti++) {
        long s = 0;
        for (int j : reach[ti]) s += supply[j];
        if (s < tasks[ti].need) return false;
    }
    std::vector<int> used_src;
    {
        std::vector<char> in(NN, 0);
        for (auto& r : reach) for (int j : r) in[j] = 1;
        for (int j = 0; j < NN; j++) if (in[j]) used_src.push_back(j);
        std::sort(used_src.begin(), used_src.end(), [&](int a, int b) { return nk[a] < nk[b]; });
    }
    long su = 0;
    for (int j : used_src) su += supply[j];
    if (su < need_tot) return false;
    std::vector<int> sidx(NN, -1);
    for (size_t a = 0; a < used_src.size(); a++) sidx[used_src[a]] = int(1 + a);
    int nS = int(used_src.size()), nT = int(tasks.size());
    int Sn = 0, Tn = nS + nT + 1, V = Tn + 1;
    struct E { int to; long cap; long cost; int rev; };
    std::vector<std::vector<E>> adj(V);
    auto add = [&](int u, int v, long cap, long cost) {
        adj[u].push_back(E{v, cap, cost, int(adj[v].size())});
        adj[v].push_back(E{u, 0, -cost, int(adj[u].size()) - 1});
    };
    for (int j : used_src) add(Sn, sidx[j], supply[j], 0);
    long big = need_tot;
    for (int ti = 0; ti < nT; ti++) {
        int tn = nS + 1 + ti;
        for (int j : reach[ti]) add(sidx[j], tn, big, S.D[j][tasks[ti].cell]);
        add(tn, Tn, tasks[ti].need, 0);
    }
    long flow = 0;
    std::vector<long> dist(V);
    std::vector<char> has(V), inq(V);
    std::vector<std::pair<int, int>> prev(V);
    std::deque<int> q;
    while (flow < need_tot) {
        std::fill(has.begin(), has.end(), 0);
        std::fill(inq.begin(), inq.end(), 0);
        dist[Sn] = 0;
        has[Sn] = 1;
        q.clear();
        q.push_back(Sn);
        while (!q.empty()) {
            int u = q.front();
            q.pop_front();
            inq[u] = 0;
            long du = dist[u];
            for (int ei = 0; ei < int(adj[u].size()); ei++) {
                const E& e = adj[u][ei];
                if (e.cap > 0) {
                    long nd = du + e.cost;
                    int v = e.to;
                    if (!has[v] || nd < dist[v]) {
                        dist[v] = nd;
                        has[v] = 1;
                        prev[v] = {u, ei};
                        if (!inq[v]) { inq[v] = 1; q.push_back(v); }
                    }
                }
            }
        }
        if (!has[Tn]) return false;
        long f = need_tot - flow;
        for (int v = Tn; v != Sn;) {
            auto [u, ei] = prev[v];
            f = std::min(f, adj[u][ei].cap);
            v = u;
        }
        for (int v = Tn; v != Sn;) {
            auto [u, ei] = prev[v];
            E& e = adj[u][ei];
            e.cap -= f;
            adj[v][e.rev].cap += f;
            v = u;
        }
        flow += f;
    }
    for (int j : used_src) {
        for (const E& e : adj[sidx[j]]) {
            int ti = e.to - nS - 1;
            if (0 <= ti && ti < nT) {
                long sent = need_tot - e.cap;
                if (sent > 0) res.push_back(Move3{j, tasks[ti].cell, int(sent)});
            }
        }
    }
    return true;
}

// _mcf: tiny min-cost max-flow (successive shortest paths, SPFA). edges [u, v, cap, cost]
struct FEdge { int u, v; long cap; double cost; };
inline long mcf(int nn, const std::vector<FEdge>& edges, int s, int t, double& tot, std::vector<long>& used) {
    struct E { int to; long cap; double cost; int rev; };
    std::vector<std::vector<int>> g(nn);
    std::vector<E> Ev;
    Ev.reserve(edges.size() * 2);
    for (const auto& ed : edges) {
        g[ed.u].push_back(int(Ev.size()));
        Ev.push_back(E{ed.v, ed.cap, ed.cost, int(Ev.size()) + 1});
        g[ed.v].push_back(int(Ev.size()));
        Ev.push_back(E{ed.u, 0, -ed.cost, int(Ev.size()) - 1});
    }
    long flow = 0;
    tot = 0.0;
    std::vector<double> dist(nn);
    std::vector<char> inq(nn);
    std::vector<int> pe(nn);
    std::deque<int> q;
    for (int it = 0; it < 200; it++) {
        std::fill(dist.begin(), dist.end(), 1e18);
        std::fill(inq.begin(), inq.end(), 0);
        std::fill(pe.begin(), pe.end(), -1);
        dist[s] = 0.0;
        q.clear();
        q.push_back(s);
        while (!q.empty()) {
            int u = q.front();
            q.pop_front();
            inq[u] = 0;
            double du = dist[u];
            for (int ei : g[u]) {
                const E& e = Ev[ei];
                if (e.cap > 0 && du + e.cost < dist[e.to] - 1e-12) {
                    dist[e.to] = du + e.cost;
                    pe[e.to] = ei;
                    if (!inq[e.to]) { inq[e.to] = 1; q.push_back(e.to); }
                }
            }
        }
        if (dist[t] >= 1e17) break;
        long f = 1000000000L;
        for (int v = t; v != s;) {
            const E& e = Ev[pe[v]];
            f = std::min(f, e.cap);
            v = Ev[e.rev].to;
        }
        for (int v = t; v != s;) {
            E& e = Ev[pe[v]];
            e.cap -= f;
            Ev[e.rev].cap += f;
            v = Ev[e.rev].to;
        }
        flow += f;
        tot += double(f) * dist[t];
    }
    used.resize(edges.size());
    for (size_t k = 0; k < edges.size(); k++) used[k] = Ev[2 * k + 1].cap;
    return flow;
}

struct Group { int src, k, n, tgt; };
struct Dem { int cell, need; };   // dict {cell: need}; kept sorted by cell (Python sorted(dem))

// _bl_fill: returns false for Python None; cost set on success
inline bool bl_fill(const Params& P, std::vector<Dem> dem, double val, std::vector<Group>& groups, int* arr,
                    const int* floor_, const Static& S, bool apply, double& cost) {
    long need_tot = 0;
    for (auto& d : dem) need_tot += d.need;
    if (need_tot <= 0) { cost = 0.0; return true; }
    double lam = P.bl_lam, eps = P.bl_eps;
    std::sort(dem.begin(), dem.end(), [](const Dem& a, const Dem& b) { return a.cell < b.cell; });
    int nd = int(dem.size());
    std::vector<long> sup(nd, 0);
    struct GL { int gi; std::vector<int> reach; };   // reach = indexes into dem
    std::vector<GL> gl;
    for (int gi = 0; gi < int(groups.size()); gi++) {
        const Group g = groups[gi];
        if (g.n <= 0 || arr[g.k] - floor_[g.k] <= 0) continue;
        std::vector<int> reach;
        for (int di = 0; di < nd; di++) {
            int d = dem[di].cell;
            if (d == g.k) continue;
            bool ok = d == g.src;
            if (!ok)
                for (int a = 0; a < S.nbn[g.src]; a++) if (S.nbc[g.src][a] == d) { ok = true; break; }
            if (ok) reach.push_back(di);
        }
        if (!reach.empty()) {
            long m = std::min<long>(g.n, arr[g.k] - floor_[g.k]);
            for (int di : reach) sup[di] += m;
            gl.push_back(GL{gi, std::move(reach)});
        }
    }
    if (gl.empty()) return false;
    for (int di = 0; di < nd; di++) if (sup[di] < dem[di].need) return false;
    std::vector<int> pools;
    for (auto& x : gl) pools.push_back(groups[x.gi].k);
    std::sort(pools.begin(), pools.end());
    pools.erase(std::unique(pools.begin(), pools.end()), pools.end());
    auto pid = [&](int k) { return 2 + int(std::lower_bound(pools.begin(), pools.end(), k) - pools.begin()); };
    int np = int(pools.size()), ng = int(gl.size());
    int nn = 2 + np + ng + nd;
    std::vector<FEdge> edges;
    for (int k : pools) edges.push_back(FEdge{0, pid(k), long(arr[k] - floor_[k]), 0.0});
    struct GE { int ei, gi, d; };
    std::vector<GE> ge;
    for (int x = 0; x < ng; x++) {
        const Group g = groups[gl[x].gi];
        int gid = 2 + np + x;
        edges.push_back(FEdge{pid(g.k), gid, long(g.n), 0.0});
        for (int di : gl[x].reach) {
            int d = dem[di].cell;
            int dd = int(S.D[d][g.tgt]) - int(S.D[g.k][g.tgt]);
            double h = lam * double(dd > 0 ? dd : 0);         // tgt is never None in our groups
            h = h + eps;
            ge.push_back(GE{int(edges.size()), gl[x].gi, d});
            edges.push_back(FEdge{gid, 2 + np + ng + di, long(g.n), h});
        }
    }
    for (int di = 0; di < nd; di++) edges.push_back(FEdge{2 + np + ng + di, 1, long(dem[di].need), 0.0});
    double c = 0.0;
    std::vector<long> used;
    long flow = mcf(nn, edges, 0, 1, c, used);
    if (flow < need_tot || c >= val) return false;
    cost = c;
    if (!apply) return true;
    for (const auto& x : ge) {
        long u = used[x.ei];
        if (u <= 0) continue;
        Group g = groups[x.gi];
        groups[x.gi].n -= int(u);
        groups.push_back(Group{g.src, x.d, int(u), g.tgt});
        arr[g.k] -= int(u);
        arr[x.d] += int(u);
    }
    return true;
}

// _bl_cover_br: covering matrix game; returns the chosen cover set S* (empty = None)
inline std::vector<int> bl_cover_br(const Params& P, const std::vector<int>& cells, const std::vector<Dem>& dem_in,
                                    double V, std::vector<Group>& groups, int* arr, const int* floor_,
                                    const Static& S, int iters = 120) {
    std::vector<Dem> U = dem_in;
    std::sort(U.begin(), U.end(), [](const Dem& a, const Dem& b) { return a.cell < b.cell; });
    int nu = int(U.size());
    if (nu > 4) return {};
    struct Row { std::vector<int> S; double c; };
    std::vector<Row> rows;
    rows.push_back(Row{{}, 0.0});
    for (int mask = 1; mask < (1 << nu); mask++) {
        std::vector<Dem> sub;
        std::vector<int> Sset;
        for (int b = 0; b < nu; b++)
            if (mask >> b & 1) { Sset.push_back(U[b].cell); sub.push_back(U[b]); }
        double c = 0.0;
        if (bl_fill(P, sub, V, groups, arr, floor_, S, false, c)) rows.push_back(Row{Sset, c});
    }
    if (rows.size() == 1) return {};
    int nc = int(cells.size()), nr = int(rows.size());
    auto in_dem = [&](int q) { for (auto& d : dem_in) if (d.cell == q) return true; return false; };
    std::vector<std::vector<double>> A(nr, std::vector<double>(nc));
    for (int i = 0; i < nr; i++)
        for (int j = 0; j < nc; j++) {
            int q = cells[j];
            bool cov = !in_dem(q) || std::find(rows[i].S.begin(), rows[i].S.end(), q) != rows[i].S.end();
            A[i][j] = (cov ? V : 0.0) - rows[i].c;
        }
    std::vector<double> rr(nr, 0.0), rc(nc, 0.0), sc(nc, 0.0), x(nr), y(nc), ur(nr), uc(nc);
    for (int it = 1; it <= iters; it++) {
        PySum trs;
        for (double v : rr) trs.add(v);
        double tr = trs.get();
        if (tr > 0) for (int i = 0; i < nr; i++) x[i] = rr[i] / tr;
        else for (int i = 0; i < nr; i++) x[i] = 1.0 / nr;
        PySum tcs;
        for (double v : rc) tcs.add(v);
        double tc = tcs.get();
        if (tc > 0) for (int j = 0; j < nc; j++) y[j] = rc[j] / tc;
        else for (int j = 0; j < nc; j++) y[j] = 1.0 / nc;
        for (int i = 0; i < nr; i++) {
            PySum s;
            for (int j = 0; j < nc; j++) { double t = A[i][j] * y[j]; s.add(t); }
            ur[i] = s.get();
        }
        for (int j = 0; j < nc; j++) {
            PySum s;
            for (int i = 0; i < nr; i++) { double t = A[i][j] * x[i]; s.add(t); }
            uc[j] = s.get();
        }
        PySum vs;
        for (int i = 0; i < nr; i++) { double t = x[i] * ur[i]; vs.add(t); }
        double vr = vs.get();
        for (int i = 0; i < nr; i++) { double t = rr[i] + ur[i]; t = t - vr; rr[i] = py_max(0.0, t); }
        for (int j = 0; j < nc; j++) { double t = rc[j] + vr; t = t - uc[j]; rc[j] = py_max(0.0, t); }
        for (int j = 0; j < nc; j++) { double t = double(it) * y[j]; sc[j] += t; }
    }
    PySum tss;
    for (double v : sc) tss.add(v);
    double ts = tss.get();
    std::vector<double> sig(nc);
    for (int j = 0; j < nc; j++) sig[j] = sc[j] / ts;
    int best = -1;
    double bv = 0.0;
    for (int i = 0; i < nr; i++) {
        PySum s;
        for (int j = 0; j < nc; j++) { double t = A[i][j] * sig[j]; s.add(t); }
        double v = s.get();
        if (best < 0 || v > bv + 1e-9) { best = i; bv = v; }
    }
    PySum bs;
    for (int j = 0; j < nc; j++) { double t = A[0][j] * sig[j]; bs.add(t); }
    double base_v = bs.get();
    if (best < 0 || best == 0 || bv <= base_v + 1e-6) return {};
    return rows[best].S;
}

}  // namespace detail

// ------------------------------------------------------------------ the decision (_base_decide)
std::vector<std::string> base_decide(const Params& P, Memory& G, const p::View& view, const p::Init& init);

struct Policy {
    Params P;
    Memory G;
    Policy() = default;
    explicit Policy(const Params& p) : P(p) {}
    static Policy from_spec(const std::string& spec) { return Policy(Params::from_spec(spec)); }
    std::vector<std::string> decide(const p::View& view, const p::Init& init) { return base_decide(P, G, view, init); }
};

#ifdef A4_POLICY_DEBUG
inline int debug_turn = -1;   // set by a test tool: dump internals of this turn to stderr
#endif

namespace detail {
inline std::string xy_str(int i) { return std::to_string(i % N) + " " + std::to_string(i / N); }
inline void app_int(std::string& s, int v) {
    char buf[16];
    auto r = std::to_chars(buf, buf + sizeof(buf), v);
    s.append(buf, r.ptr);
}
// == p::move(x, y, kind, n, dir) byte for byte ("MOVE x y K n D"), without the temporaries
inline std::string fmt_move(int x, int y, char kind, int n, char dir) {
    std::string s;   // perf: no reserve(24) -> commands of <= 15 chars stay in the SSO buffer (no heap)
    s += "MOVE ";
    app_int(s, x);
    s += ' ';
    app_int(s, y);
    s += ' ';
    s += kind;
    s += ' ';
    app_int(s, n);
    s += ' ';
    s += dir;
    return s;
}
inline int dir_index(char d) { return d == 'D' ? 0 : d == 'L' ? 1 : d == 'R' ? 2 : 3; }   // sorted() order of "D","L","R","U"
static const char DIR_BY_INDEX[4] = {'D', 'L', 'R', 'U'};
}  // namespace detail

inline std::vector<std::string> base_decide(const Params& P, Memory& G, const p::View& view, const p::Init& init) {
    using namespace detail;
    const auto t_dec0 = Clock::now();
    auto elapsed = [&]() { return clock_guards ? std::chrono::duration<double>(Clock::now() - t_dec0).count() : 0.0; };
    if (P.has_unsupported()) throw std::runtime_error("a4::base_decide: switches not ported: " + P.unsupported());
    if (G.empty()) G.setup(init, P);
    const Static& S = *G.st;
    const char me = init.team[0];
    const char opc = init.opp[0];
    const int turn = view.turn;
    const int rem = TOTAL_TURNS - turn;
    const int base = S.base, obase = S.obase;
    const int16_t* nk = S.nk;
    const bool sym = P.sym != 0;
    auto ordk = [&](int i) { return sym ? int(nk[i]) : i; };
    auto D = [&](int a, int b) -> int { return S.D[a][b]; };
    auto nbn = [&](int i) { return int(S.nbn[i]); };
    auto nbc = [&](int i, int k) { return int(S.nbc[i][k]); };
    auto dir_of = [&](int c, int j) -> char {
        for (int k = 0; k < S.nbn[c]; k++) if (S.nbc[c][k] == j) return S.nbd[c][k];
        return 0;
    };
    auto steps = [&](int c, int t, int* out) -> int {   // _steps
        if (c == t) { out[0] = c; return 1; }
        int d0 = S.D[c][t];
        int n = 0;
        for (int k = 0; k < S.nbn[c]; k++) {
            int j = S.nbc[c][k];
            if (S.D[j][t] == d0 - 1) out[n++] = j;
        }
        if (n == 0) { out[0] = c; n = 1; }
        return n;
    };
    auto need_of = [&](int e) -> int {   // _need
        if (e <= 0) return 0;
        double v = double(e) * P.bold;
        v = v + P.bold_add;
        v = v + 0.999;
        return int(v);
    };

    // ---------------- units
    int myF[NN] = {}, myW[NN] = {}, eF[NN] = {}, eW[NN] = {};
    std::vector<int> myW_cells, eW_cells, eF_cells_raw;
    for (const auto& u : view.units) {
        int i = u.y * N + u.x;
        char k = u.kind[0];
        if (u.team[0] == me) {
            if (k == 'F') myF[i] += u.count;
            else if (k == 'W') { if (!myW[i]) myW_cells.push_back(i); myW[i] += u.count; }
        } else {
            if (k == 'F') { if (!eF[i]) eF_cells_raw.push_back(i); eF[i] += u.count; }
            else if (k == 'W') { if (!eW[i]) eW_cells.push_back(i); eW[i] += u.count; }
        }
    }

    // ---------------- buildings
    struct B { int cell; int8_t type; char owner; };
    std::vector<B> blist;
    blist.reserve(view.buildings.size());
    int bidx[NN];
    for (int i = 0; i < NN; i++) bidx[i] = -1;
    for (const auto& b : view.buildings) {
        int i = b.y * N + b.x;
        B r{i, btype_of(b.type), b.owner[0]};
        if (bidx[i] >= 0) blist[bidx[i]] = r;   // dict overwrite keeps the first insertion position
        else { bidx[i] = int(blist.size()); blist.push_back(r); }
        if (b.score >= 0) {
            G.known[i] = int16_t(b.score);
            G.known[(N - 1 - b.y) * N + (N - 1 - b.x)] = int16_t(b.score);
        }
        if (b.owner[0] == me && r.type == T_DEPOT) G.claimed[i] = 1;
    }
    auto isb = [&](int i) { return bidx[i] >= 0; };
    auto own = [&](int i) { return blist[bidx[i]].owner; };
    auto typ = [&](int i) { return int(blist[bidx[i]].type); };

    bool recent_lost[NN] = {};
    if (P.cc_val != 0 || P.cc_kg != 0 || P.cc_flag != 0) {
        for (const auto& b : blist) {
            if (b.owner == 'N' && G.prev_owner[b.cell] == me) G.lost_t[b.cell] = int16_t(turn);
            else if (b.owner != 'N') G.lost_t[b.cell] = -1;
        }
        for (int i = 0; i < NN; i++) G.prev_owner[i] = 0;
        for (const auto& b : blist) G.prev_owner[b.cell] = b.owner;
        A4_COV("cc_memory");
        for (int i = 0; i < NN; i++)
            if (G.lost_t[i] >= 0 && double(turn - G.lost_t[i]) <= P.cc_win) recent_lost[i] = true;
    }

    auto est = [&](int i) -> double {
        int v = G.known[i];
        if (v >= 0) return double(v);
        return (info::pri && typ(i) == T_STATION) ? info::station_prior(i % N) : prior_of(typ(i));   // a9 info inf_pri
    };

    int my_eng = 0, op_eng = 0, my_hall = 0;
    bool my_lib = false;
    for (const auto& b : blist) {
        if (b.type == T_ENG && b.owner == me) my_eng++;
        if (b.type == T_ENG && b.owner == opc) op_eng++;
        if (b.type == T_HALL && b.owner == me) my_hall++;
        if (b.type == T_LIBRARY && b.owner == me) my_lib = true;
    }
    const int wc_me = std::max(W_FLOOR, W_BASE - my_eng);
    const int wc_op = std::max(W_FLOOR, W_BASE - op_eng);
    const int income = BASE_INCOME + HALL_BONUS * my_hall;
    const mapx::MapSP* MPp = mapx::active(me); int mp_n[2] = {0, 0}; if (MPp) mapx::count_st(blist, me, opc, T_STATION, mp_n);   // a9 map (off = a7)

    auto sort_ordk = [&](std::vector<int>& v) { std::sort(v.begin(), v.end(), [&](int a, int b) { return ordk(a) < ordk(b); }); };
    auto sort_nk = [&](std::vector<int>& v) { std::sort(v.begin(), v.end(), [&](int a, int b) { return nk[a] < nk[b]; }); };

    std::vector<int> my_spawns{base}, op_spawns{obase};
    {
        std::vector<int> h1, h2;
        for (const auto& b : blist) {
            if (b.type == T_HOSPITAL && b.owner == me) h1.push_back(b.cell);
            if (b.type == T_HOSPITAL && b.owner == opc) h2.push_back(b.cell);
        }
        sort_ordk(h1);
        sort_ordk(h2);
        my_spawns.insert(my_spawns.end(), h1.begin(), h1.end());
        op_spawns.insert(op_spawns.end(), h2.begin(), h2.end());
    }

    auto cap_cost = [&](int i) {
        int c = CAP_COST * (typ(i) == T_PLAZA ? PLAZA_MULT : 1);
        if (my_lib) c -= 1;
        return std::max(1, c);
    };

    // ---------------- threat maps
    const int op_spawn_w = view.opp_resource / wc_op;
    int eW1[NN] = {};
    for (int i : eW_cells) {
        int c = eW[i];
        eW1[i] += c;
        for (int k = 0; k < nbn(i); k++) eW1[nbc(i, k)] += c;
    }
    if (op_spawn_w) {
        for (int s : op_spawns) {
            eW1[s] += op_spawn_w;
            for (int k = 0; k < nbn(s); k++) eW1[nbc(s, k)] += op_spawn_w;
        }
    }
    std::vector<int> op_st;
    for (const auto& b : blist) if (b.type == T_STATION && b.owner == opc) op_st.push_back(b.cell);
    if (op_st.size() >= 2) {
        for (int s2 : op_st) {
            int src = -1;
            bool first = true;
            for (int s1 : op_st) {
                if (s1 == s2) continue;
                int v = eW[s1];
                if (first || v > src) { src = v; first = false; }
            }
            eW1[s2] += std::min(5, src);
        }
    }

    auto eW_within = [&](int i, double r) -> int {
        const int16_t* di = S.D[i];
        int tot = 0;
        for (int j : eW_cells) if (di[j] <= r) tot += eW[j];
        if (op_spawn_w && r >= 1) {
            for (int s : op_spawns) {
                if (di[s] <= r - 1 + 1) { tot += op_spawn_w; break; }
            }
        }
        return tot;
    };
    auto myW_within = [&](int i, double r) -> int {
        const int16_t* di = S.D[i];
        int tot = 0;
        for (int j : myW_cells) if (di[j] <= r) tot += myW[j];
        return tot;
    };

    int total_eW = 0, total_myW = 0;
    for (int j : eW_cells) total_eW += eW[j];
    for (int j : myW_cells) total_myW += myW[j];

    // ---------------- building values
    double econ_scale;
    {
        double x = double(rem) / P.econ_win;
        econ_scale = py_min(1.0, x);
    }
    auto claimed = [&](int i) { return G.claimed[i] != 0; };
    // cpp_diag `hq` (default off): our-side hospital (BFS closer to our base) = the opponent's forward spawn if lost.
    bool hq_side[NN] = {}, hq_hot[NN] = {};
    if (P.hq != 0) {
        for (const auto& b : blist) {
            if (b.type != T_HOSPITAL) continue;
            int dm = D(base, b.cell), dop = D(obase, b.cell);
            if (dm < dop || (P.hq_tie != 0 && dm == dop)) hq_side[b.cell] = true;
            for (int p : eF_cells_raw) if (D(p, b.cell) <= P.hq_r) { hq_hot[b.cell] = true; break; }
        }
    }
    double c5_pb[NN]; int c5_st[2] = {0, 0}; const bool c5_on = c5::prep(P, turn, blist, me, opc, T_STATION, base, obase, D, INF, NN, c5_pb, c5_st);   // c5port plan pl_* / st_* (c5port.hpp) (default off = a7)
    auto bval = [&](int i) -> double {
        char o = own(i);
        int t = typ(i);
        double s = est(i);
        double bonus = 0.0;
        if (t == T_ENG) {
            if (my_eng == 0) bonus += P.eng_gain;
            if (o == opc && op_eng == 1) bonus += P.eng_deny;
            else if (o == 'N' && op_eng == 0) { double z = P.eng_deny * 0.6; bonus += z; }
        } else if (t == T_HALL) {
            bonus += P.hall_gain;
            if (o == opc) { double z = P.hall_gain * 0.5; bonus += z; }
        } else if (t == T_DEPOT) {
            if (!claimed(i)) bonus += P.depot_gain;
        } else if (t == T_HOSPITAL) {
            bonus += 0.7;
            if (P.hq != 0 && hq_side[i]) {
                if (o == opc) bonus += P.hq_deny;
                else if (o == 'N' && turn <= P.hq_t && (P.hq == 1 || hq_hot[i])) bonus += P.hq_gain;
            }
        } else if (t == T_LIBRARY) {
            bonus += 0.5;
        } else if (t == T_STATION || t == T_WATCH) {
            bonus += 0.3;
        }
        if (c5_on) c5::st_bval(P, bonus, t, o, opc, c5_st, T_STATION);   // c5port st_gain / st_deny (default off = a7)
        if (MPp) bonus += mapx::gain(*MPp, t, o, opc, mp_n, T_STATION, T_PLAZA) + (MPp->mp_sg != 0 && t == T_STATION ? mapx::geo(*MPp, i, o, me, opc, T_STATION, blist, D) : 0.0);   // a9 map (off = a7)
        bonus *= econ_scale;
        if (c5_on) bonus += c5_pb[i];   // c5port plan pl_* (default off = a7)
        if (o == opc) { double z = 2.0 * s; return z + bonus; }
        return s + bonus;
    };
    auto keep_val = [&](int i) -> double {
        int t = typ(i);
        double s = est(i);
        double bonus = 0.0;
        if (t == T_ENG) {
            if (my_eng == 1) bonus += P.eng_gain;
            if (op_eng == 0) { double z = P.eng_deny * 0.6; bonus += z; }
        } else if (t == T_HALL) {
            bonus += P.hall_gain;
        } else if (t == T_HOSPITAL) {
            bonus += 0.5;
            if (P.hq != 0 && hq_side[i]) bonus += P.hq_keep;
        }
        if (c5_on && t == T_STATION && c5_st[0] == 2) bonus += P.st_keep;   // c5port st_keep (default off = a7)
        if (MPp) bonus += mapx::keep(*MPp, t, mp_n, T_STATION, T_PLAZA) + (MPp->mp_sg != 0 && t == T_STATION ? mapx::geo(*MPp, i, me, me, opc, T_STATION, blist, D) : 0.0);   // a9 map (off = a7)
        double a = P.keep_s * s;
        double b2 = bonus * econ_scale;
        if (c5_on) b2 += 0.5 * c5_pb[i];   // c5port plan pl_* (default off = a7)
        return a + b2;
    };

    std::vector<int> targets, owned;
    for (const auto& b : blist) {
        if (b.owner != me) targets.push_back(b.cell);
        else owned.push_back(b.cell);
    }
    sort_ordk(targets);
    sort_ordk(owned);
    double my_sc, op_sc;
    {
        PySum a, b;
        for (int i : owned) a.add(est(i));
        for (const auto& bb : blist) if (bb.owner == opc) b.add(est(bb.cell));
        my_sc = a.get();
        op_sc = b.get();
    }
    double att_m = 1.0, def_m = 1.0;
    if (rem <= P.late_n) {
        if (my_sc <= op_sc) att_m = P.late_att;
        else def_m = P.late_def;
    }
    std::vector<int> ef_cells = eF_cells_raw;
    sort_ordk(ef_cells);

    const bool op_can_f = view.opp_resource >= F_COST;
    auto t_enemy = [&](int i) {
        int best = INF;
        for (int p : ef_cells) if (D(p, i) < best) best = D(p, i);
        if (op_can_f)
            for (int s : op_spawns) if (D(s, i) < best) best = D(s, i);
        return best;
    };

    // ---------------- spawn
    const int R = view.my_resource;
    std::vector<std::string> cmds;
    cmds.reserve(48);
    int nflags = 0;
    for (int i = 0; i < NN; i++) nflags += myF[i];

    int exp_cap = 0;
    for (int i = 0; i < NN; i++) {
        if (!myF[i]) continue;
        if (isb(i) && own(i) != me && !eF[i]) {
            exp_cap += cap_cost(i);
        } else {
            for (int k = 0; k < nbn(i); k++) {
                int j = nbc(i, k);
                if (isb(j) && own(j) != me) { exp_cap += cap_cost(j); break; }
            }
        }
    }
    int budget = R;
    int over = exp_cap - income;
    if (over > 0) budget = std::max(0, R - over);

    int f_cap;
    if (turn <= P.early_turn) f_cap = int(P.f_cap_early);
    else if (turn <= P.late_turn) f_cap = int(P.f_cap_mid);
    else f_cap = int(P.f_cap_late);
    int safe_targets = 0;
    for (int t : targets) if (eW_within(t, 2) <= myW_within(t, 3) + 1) safe_targets++;
    int want_f = std::min(f_cap, int(targets.size()));
    // a7 econ: flag discipline when out-built in warriors; fd_t/fd_m/fd_c defaults (12, 4, 2) = a5
    if (double(total_eW) > double(total_myW) + P.fd_m && double(turn) > P.fd_t) want_f = std::min(want_f, int(P.fd_c));
    if (P.mass != 0) {   // a8 mass (mass.hpp): flag cap follows the enemy's flags while it leads in warriors
        int ef_tot = 0;
        for (int i : eF_cells_raw) ef_tot += eF[i];
        want_f = mass_want_f(P, want_f, turn, ef_tot, total_eW, total_myW, nflags);
    }
    want_f = std::min(want_f, safe_targets + 1);
    if (rem < 4) want_f = 0;

    int spawn_w_at = base;
    if (my_spawns.size() > 1) {
        std::vector<int> ref;
        if (!owned.empty()) {
            for (int p : ef_cells) {
                int m = INF + 1;
                bool first = true;
                for (int o : owned) { int d = D(p, o); if (first || d < m) { m = d; first = false; } }
                if (m <= 4) ref.push_back(p);
            }
        }
        if (ref.empty()) {
            if (!ef_cells.empty()) ref = ef_cells;
            else ref = {obase};
        }
        bool have = false;
        int bd = 0, bs = base;
        for (int s : my_spawns) {
            int dd = 0;
            bool first = true;
            for (int r : ref) { int d = D(s, r); if (first || d < dd) { dd = d; first = false; } }
            if (!have || dd < bd) { bd = dd; bs = s; have = true; }
        }
        spawn_w_at = bs;
    }
    int spawn_f_at = base;
    if (my_spawns.size() > 1 && !targets.empty()) {
        bool have = false;
        int bd = 0, bs = base;
        for (int s : my_spawns) {
            if (eW1[s] > 0) continue;
            int dd = 0;
            bool first = true;
            for (int t : targets) { int d = D(s, t); if (first || d < dd) { dd = d; first = false; } }
            if (!have || dd < bd) { bd = dd; bs = s; have = true; }
        }
        if (have) spawn_f_at = bs;
    }

    bool f_ok = eW1[spawn_f_at] == 0;
    for (int k = 0; k < nbn(spawn_f_at) && !f_ok; k++) if (eW1[nbc(spawn_f_at, k)] == 0) f_ok = true;
    int new_f = f_ok ? std::max(0, std::min(want_f - nflags, budget / F_COST)) : 0;
    budget -= new_f * F_COST;
    int new_w = budget / wc_me;
    budget -= new_w * wc_me;

    auto sp = [&](const char* kind, int n, int at) {
        if (n <= 0) return;
        if (at == base) cmds.push_back(p::spawn(kind, n));
        else cmds.push_back(p::spawn(kind, n, at % N, at / N)); 
        if (at != base) A4_COV("spawn_at_hospital");
    };
    sp("F", new_f, spawn_f_at);
    sp("W", new_w, spawn_w_at);
    if (new_f) myF[spawn_f_at] += new_f;
    if (new_w) {
        if (!myW[spawn_w_at]) myW_cells.push_back(spawn_w_at);
        myW[spawn_w_at] += new_w;
        total_myW += new_w;
    }

    // ---------------- flag planning
    std::vector<int> flag_agents;
    {
        std::vector<int> fc;
        for (int i = 0; i < NN; i++) if (myF[i]) fc.push_back(i);   // dict keys (count may be > 0 only)
        sort_ordk(fc);
        for (int i : fc) for (int k = 0; k < myF[i]; k++) flag_agents.push_back(i);
    }
    const int nfa = int(flag_agents.size());

    double tvals[NN];
    int tdanger[NN], tenemy[NN];
    for (int t : targets) {
        tvals[t] = bval(t);
        tdanger[t] = eW_within(t, P.dng_r) - myW_within(t, P.dng_r);
        tenemy[t] = t_enemy(t);
    }
    const int fi_q = P.fi_cvab != 0 ? fight::cv_q(P, G.cvm, turn, me, opc, blist, eW, eW_cells, flag_agents, [&](int c) { return cv::abandoned(G.cvm, c, turn); }, D, bval, eW_within, myW_within, tvals) : -1;   // a9 fight converge counter target (fight.hpp) (default off = a7)
    auto tvals_get = [&](int i, double dflt) { return (isb(i) && own(i) != me) ? tvals[i] : dflt; };

    struct Pair { double u; int fi, t; };
    std::vector<Pair> pairs;
    pairs.reserve(size_t(nfa) * targets.size());
    const int eg = P.endgame != 0 ? 1 : 0;
    for (int fi = 0; fi < nfa; fi++) {
        int c = flag_agents[fi];
        for (int t : targets) {
            int d = D(c, t);
            if (d >= INF || d > rem + eg) continue;
            bool own_op = own(t) == opc;
            double v = tvals[t];
            if (own_op && d + 1 > rem + eg) v = est(t);
            int turns = d + (own_op ? 1 : 0);
            double den = std::pow(double(turns) + P.t_off, P.t_pow);
            double u = v / den;
            if (tdanger[t] > 0) {
                double m1 = P.danger_mult * att_m;
                double a = py_min(1.0, m1);
                double b = P.danger_k * double(tdanger[t]);
                b = b / att_m;
                b = 1.0 + b;
                u *= a / b;
            }
            if (!own_op && tenemy[t] < d) u *= P.race_lose_mult;
            if (eF[t] && !own_op) u *= 0.5;
            pairs.push_back(Pair{u, fi, t});
        }
    }
    std::sort(pairs.begin(), pairs.end(), [&](const Pair& a, const Pair& b) {
        if (a.u != b.u) return a.u > b.u;
        if (a.fi != b.fi) return a.fi < b.fi;
        return nk[a.t] < nk[b.t];
    });
    std::vector<int> f_target(nfa, -1);
    {
        bool t_taken[NN] = {};
        for (const auto& pr : pairs) {
            if (f_target[pr.fi] >= 0 || t_taken[pr.t]) continue;
            f_target[pr.fi] = pr.t;
            t_taken[pr.t] = true;
        }
    }
    if (P.cl_c3 != 0 || P.cl_c5 != 0) cl::assign(P, turn, rem, eg, me, opc, S, flag_agents, f_target, targets, tvals, tenemy, eW, eW_cells, myW, myW_cells, ef_cells, op_spawns, op_spawn_w, view.opp_resource, want_f, spawn_f_at, F_COST, [&](int i) { return own(i); });   // csp-claim C3 / C5 flag assignment (csp_claim.hpp) (default off = a8)
    if (P.ce_use != 0) cspe::apply_f(turn, me, G.st.get(), flag_agents, f_target);   // csp-end C2 endgame plan: take flags (csp_end.hpp) (default off = a8)

    int myW1[NN] = {};
    for (int i : myW_cells) {
        int c = myW[i];
        myW1[i] += c;
        for (int k = 0; k < nbn(i); k++) myW1[nbc(i, k)] += c;
    }
    auto defendable = [&](int k) { return eW1[k] == 0 || myW1[k] >= need_of(eW1[k]); };

    auto opts_of = [&](int c, int* out) -> int {
        int n = 0;
        out[n++] = c;
        for (int k = 0; k < nbn(c); k++) out[n++] = nbc(c, k);
        return n;
    };
    // first element of a stable sort by key (all keys here end with nk -> total order)
    auto best_by = [](const int* a, int n, auto key) {
        int b = a[0];
        auto kb = key(b);
        for (int x = 1; x < n; x++) {
            auto kx = key(a[x]);
            if (kx < kb) { kb = kx; b = a[x]; }
        }
        return b;
    };

    std::vector<int> f_next(nfa, -1);
    bool held[NN] = {};
    for (int fi = 0; fi < nfa; fi++) {
        int c = flag_agents[fi];
        int t = f_target[fi];
        int opts[5];
        if (t < 0) {
            int no = opts_of(c, opts);
            int good[5], ng = 0;
            for (int x = 0; x < no; x++) {
                int k = opts[x];
                if (defendable(k) && !(isb(k) && own(k) == me && eW1[k] > 0)) good[ng++] = k;
            }
            A4_COV("flag_no_target");
            if (eW1[c] == 0 || ng == 0) f_next[fi] = c;
            else f_next[fi] = best_by(good, ng, [&](int k) { return std::array<int, 3>{eW1[k], D(k, base), nk[k]}; });
            continue;
        }
        if (P.flag_hold != 0 && isb(c) && own(c) == me && defendable(c) && !held[c]) {
            bool trig = false;
            for (int k = 0; k < nbn(c); k++) if (eF[nbc(c, k)]) { trig = true; break; }
            if (!trig && P.hold_r > 1 && (typ(c) == T_ENG || typ(c) == T_HALL)) {
                for (int p : ef_cells) if (D(p, c) <= P.hold_r) { trig = true; break; }
            }
            if (trig) {
                held[c] = true;
                A4_COV("flag_hold");
                f_next[fi] = c;
                continue;
            }
        }
        int j;
        {
            int cands[4];
            int nc = steps(c, t, cands);
            j = best_by(cands, nc, [&](int k) { return std::array<int, 2>{eW1[k] - myW1[k], nk[k]}; });
        }
        if (!defendable(j) && P.flag_joint != 0) {
            A4_COV("flag_joint");
            int no = opts_of(c, opts);
            int good[5], ng = 0;
            for (int x = 0; x < no; x++) if (defendable(opts[x])) good[ng++] = opts[x];
            if (ng) j = best_by(good, ng, [&](int k) { return std::array<int, 3>{D(k, t), eW1[k], nk[k]}; });
            else j = best_by(opts, no, [&](int k) { return std::array<int, 3>{eW1[k] - myW1[k], D(k, base), nk[k]}; });
        }
        if (P.hold2 != 0 && j == t && j != c && own(t) == opc && rem > 1) {
            if (double(eW_within(t, 2)) > double(myW_within(t, 2)) * P.hold2) j = defendable(c) ? c : j;
            A4_COV("hold2");
        }
        if (P.fi_fret != 0) j = fight::fret(P, c, j, t, base, nk, opts_of, eW_within, myW_within, D);   // a9 fight (fight.hpp) (default off = a7)
        f_next[fi] = j;
    }

#ifdef A4_POLICY_DEBUG
    if (turn == debug_turn) {
        auto pv = [](const char* n, const std::vector<int>& v) { std::fprintf(stderr, "%s =", n); for (int x : v) std::fprintf(stderr, " %d", x); std::fprintf(stderr, "\n"); };
        pv("flag_agents", flag_agents); pv("f_target", f_target); pv("f_next", f_next); pv("targets", targets);
        std::fprintf(stderr, "pairs[:12] =");
        for (size_t x = 0; x < pairs.size() && x < 12; x++) std::fprintf(stderr, " (%.17g,%d,%d)", pairs[x].u, pairs[x].fi, pairs[x].t);
        std::fprintf(stderr, "\n");
    }
#endif
    // ---------------- warrior planning
    int avail[NN];
    std::memcpy(avail, myW, sizeof(avail));
    std::vector<Move3> w_moves;
    w_moves.reserve(64);
    int committed[NN] = {};

    auto take_near = [&](int cell, int need, double maxdist, bool partial) -> int {
        const int16_t* dc = S.D[cell];
        int cand[NN];
        int ncand = 0;
        int tot = 0;
        for (int j : myW_cells) if (avail[j] > 0 && dc[j] <= maxdist) { cand[ncand++] = j; }
        std::sort(cand, cand + ncand, [&](int a, int b) {
            if (dc[a] != dc[b]) return dc[a] < dc[b];
            return nk[a] < nk[b];
        });
        for (int x = 0; x < ncand; x++) tot += avail[cand[x]];
        if (tot < need && !partial) return 0;
        int left = need, got = 0;
        for (int x = 0; x < ncand; x++) {
            if (left <= 0) break;
            int j = cand[x];
            int n = std::min(avail[j], left);
            avail[j] -= n;
            left -= n;
            got += n;
            w_moves.push_back(Move3{j, cell, n});
        }
        committed[cell] += got;
        return got;
    };

    // opponent flag target model
    int op_tgt[NN];
    for (int i = 0; i < NN; i++) op_tgt[i] = -1;
    if (P.pred_model > 0 && !ef_cells.empty()) {
        A4_COV("pred_model");
        std::vector<int> op_targets;
        for (const auto& b : blist) if (b.owner != opc) op_targets.push_back(b.cell);
        struct OP { double u; int p, t; };
        std::vector<OP> opairs;
        for (int p : ef_cells) {
            for (int t : op_targets) {
                int d = D(p, t);
                if (d >= INF) continue;
                double v = est(t);
                if (typ(t) == T_ENG && op_eng == 0) v += P.eng_gain;
                else if (typ(t) == T_HALL) v += P.hall_gain;
                if (own(t) == me) { v = 2.0 * v; d += 1; }
                opairs.push_back(OP{v / (double(d) + 2.0), p, t});
            }
        }
        std::sort(opairs.begin(), opairs.end(), [&](const OP& a, const OP& b) {
            if (a.u != b.u) return a.u > b.u;
            if (nk[a.p] != nk[b.p]) return nk[a.p] < nk[b.p];
            return nk[a.t] < nk[b.t];
        });
        bool used_t[NN] = {};
        for (const auto& q : opairs) {
            if (op_tgt[q.p] >= 0 || used_t[q.t]) continue;
            op_tgt[q.p] = q.t;
            used_t[q.t] = true;
        }
    }

    // fstat (enemy flag stay statistics)
    const double prior_cat[3] = {0.9, 0.35, 0.1};   // cap, own, open
    auto fcat = [&](int p) -> int {
        if (isb(p) && own(p) != opc) return 0;
        if (isb(p)) return 1;
        return 2;
    };
    for (int x = 0; x < G.n_prev_ef; x++) {
        int p = G.prev_ef[x], cat = G.prev_ef_cat[x];
        if (G.prev_warr.test(p)) continue;
        A4_COV("fstat_update");
        G.fstat[cat][1] += 1.0;
        if (eF[p]) G.fstat[cat][0] += 1.0;
    }

    struct PD { int cell; double pr; };
    auto enemy_flag_pred = [&](int p, std::vector<PD>& dist) {
        dist.clear();
        auto addp = [&](int q, double v) {
            for (auto& e : dist) if (e.cell == q) { e.pr = e.pr + v; return; }
            dist.push_back(PD{q, 0 + v});
        };
        int cat = fcat(p);
        double pstay;
        if (P.adapt != 0) {
            A4_COV("adapt");
            double a = P.adapt;
            double num = a * prior_cat[cat];
            num = G.fstat[cat][0] + num;
            double den = G.fstat[cat][1] + a;
            pstay = num / den;
        } else {
            pstay = prior_cat[cat];
        }
        int bd = 0, bi = -1;
        for (const auto& bb : blist) {
            if (bb.owner == opc) continue;
            int i = bb.cell;
            int d = D(p, i);
            if (bi < 0 || d < bd || (d == bd && (sym ? nk[i] < nk[bi] : i < bi))) { bd = d; bi = i; }
        }
        dist.push_back(PD{p, pstay});
        if (bi >= 0 && bd > 0) {
            int st[4];
            int ns = steps(p, bi, st);
            double wmodel = op_tgt[p] >= 0 ? P.pred_model : 0.0;
            double share = (1.0 - pstay) * (1.0 - wmodel);
            share = share / double(ns);
            for (int x = 0; x < ns; x++) addp(st[x], share);
            if (wmodel > 0) {
                A4_COV(op_tgt[p] != p ? "wmodel_step" : "wmodel_stay");
                int t2 = op_tgt[p];
                double z = (1.0 - pstay) * wmodel;
                if (t2 != p) {
                    int s2[4];
                    int n2 = steps(p, t2, s2);
                    int k2 = best_by(s2, n2, [&](int k) { return std::array<int, 2>{myW1[k], nk[k]}; });
                    addp(k2, z);
                } else {
                    addp(p, z);
                }
            }
        } else {
            dist[0].pr = 1.0;
            A4_COV("pred_at_target");
        }
    };

    struct Urg { double val; int cell, need; double md; };
    std::vector<Urg> urgent;
    urgent.reserve(64);
    {
        std::vector<PD> pred;
        for (int p : ef_cells) {
            int k = eF[p];
            enemy_flag_pred(p, pred);
            for (const auto& e : pred) {
                int q = e.cell;
                double pr = e.pr;
                if (pr < 0.15) continue;
                double extra = 0.0;
                if (isb(q)) {
                    if (own(q) == me) extra = keep_val(q);
                    else if (own(q) == opc && q == p) extra = 2.0 * est(q);
                    else extra = est(q);
                }
                double inner = double(F_COST * k) + extra;
                urgent.push_back(Urg{pr * inner, q, eW1[q] + 1, 1});
            }
        }
    }

    struct GN { int cell; double gv; int gn; };
    std::vector<GN> guard_need;
    for (int i : owned) {
        if (ef_cells.empty()) break;
        int tF = INF + 1;
        { bool first = true; for (int p : ef_cells) { int d = D(p, i); if (first || d < tF) { tF = d; first = false; } } }
        if (tF > P.guard_tf) continue;
        static const double WT[5] = {1.0, 1.0, 0.7, 0.45, 0.3};
        if (tF < 0 || tF > 4) throw std::runtime_error("a4: guard weight index out of range (Python IndexError)");
        double w = WT[tF];
        if (P.guard_mode == 0) {
            A4_COV("guard_mode0");
            int r = std::max(1, tF);
            int need = eW_within(i, r) + 1;
            urgent.push_back(Urg{keep_val(i) * w, i, need, double(r)});
        } else {
            int need = eW1[i] + 1;
            double v = keep_val(i) * w;
            v = v * def_m;
            urgent.push_back(Urg{v, i, need, 1});
            if (tF >= 2) {
                A4_COV("guard_need");
                bool found = false;
                for (auto& g : guard_need) if (g.cell == i) { g.gv = keep_val(i) * w; g.gn = eW_within(i, tF) + 1; found = true; }
                if (!found) guard_need.push_back(GN{i, keep_val(i) * w, eW_within(i, tF) + 1});
            }
        }
    }

    for (int fi = 0; fi < nfa; fi++) {
        int j = f_next[fi];
        if (eW1[j] > 0) {
            int t = f_target[fi];
            double inner = double(F_COST + 0);                 // F_COST + 0 (t is None)
            if (t >= 0) { double z = 0.5 * tvals[t]; inner = double(F_COST) + z; }
            urgent.push_back(Urg{P.esc_mult * inner, j, P.fs_q > 0 ? fsafe::fneed(P.fs_q, eW1[j]) : need_of(eW1[j]), 1});   // a9 fsafe fs_q (0 = a7)
        }
    }
    if (P.cl_c3 != 0 || P.cl_c5 != 0) cl::esc(P, [&](int c, double v, int n, double md) { urgent.push_back(Urg{v, c, n, md}); });   // csp-claim C3 escort tasks (csp_claim.hpp) (default off = a8)

    if (P.cv != 0)   // a9 converge (converge.hpp): pre-emptive reinforcement tasks + hold lock (default off = a7)
        cv::stage(P, G.cvm, turn, me, opc, blist, T_ENG, T_HALL, T_STATION, eW, eW_cells, ef_cells, myW_cells, avail, op_spawns, view.opp_resource, wc_op, total_myW, D, keep_val, take_near, [&](int c, double v, int n, double md) { urgent.push_back(Urg{v, c, n, md}); });
    if (P.csd != 0) csd::stage(P, G.csdm, turn, me, T_ENG, T_HALL, blist, eW, eW_cells, ef_cells, myW, myW_cells, avail, op_spawns, view.opp_resource, wc_op, opc, total_myW, D, keep_val, [&](int c, double v, int n, double md) { urgent.push_back(Urg{v, c, n, md}); });   // csp-def C1 triage (csp_def.hpp) (default off = a8)

    // merge by cell (insertion order), then sort by (-val, nk)
    {
        std::vector<Urg> merged;
        int midx[NN];
        for (int i = 0; i < NN; i++) midx[i] = -1;
        for (const auto& u : urgent) {
            int m = midx[u.cell];
            if (m < 0) { midx[u.cell] = int(merged.size()); merged.push_back(u); }
            else {
                merged[m].val = merged[m].val + u.val;
                merged[m].need = std::max(merged[m].need, u.need);
                merged[m].md = py_max(merged[m].md, u.md);
            }
        }
        std::sort(merged.begin(), merged.end(), [&](const Urg& a, const Urg& b) {
            if (a.val != b.val) return a.val > b.val;
            return nk[a.cell] < nk[b.cell];
        });
        urgent.swap(merged);
    }

    // a7 econ shield (cpp/bots/a4/econ.hpp; es=0 = off)
    if (P.es != 0)
        econ::shield(int(P.es), int(P.es_h), int(P.es_x), owned, nk, committed, T_ENG, T_HALL, typ, t_enemy, eW_within,
                     take_near, keep_val);
    if (P.fi_def != 0 || P.fi_att != 0)   // a9 fight (fight.hpp): pre-urgent concentration / strike (default off = a7)
        fight::pre(P, me, opc, blist, eF, nk, committed, T_ENG, T_HALL, F_COST, typ, keep_val, bval, eW_within, myW_within, take_near);
    if (P.fi_cvab != 0) fight::cvab(P, G.cvm, turn, me, blist, fi_q, eF, eW1, eW, eW_cells, myW_cells, avail, committed, w_moves, nk, eW_within, take_near, opts_of, D);   // a9 fight converge abandon -> counter (fight.hpp) (default off = a7)
    if (P.ce_use != 0) cspe::apply_w(turn, me, G.st.get(), avail, committed, [&](int j, int c, int n) { w_moves.push_back(Move3{j, c, n}); });   // csp-end C2 endgame plan: hold / take warriors (csp_end.hpp) (default off = a8)
    if (P.keyguard != 0 && !ef_cells.empty()) {
        const bool eng_only = P.keyguard == 1;
        struct KG { int tF; double nv; int nkv, i; };
        std::vector<KG> kg;
        double trig = P.keyguard >= 3 ? P.kg_h : P.kg_tf;
        for (int i : owned) {
            int t = typ(i);
            if (!(t == T_ENG || (!eng_only && t == T_HALL))) continue;
            int tF = 0;
            { bool first = true; for (int p : ef_cells) { int d = D(p, i); if (first || d < tF) { tF = d; first = false; } } }
            if (tF <= trig) kg.push_back(KG{tF, -keep_val(i), nk[i], i});
        }
        std::sort(kg.begin(), kg.end(), [](const KG& a, const KG& b) {
            if (a.tF != b.tF) return a.tF < b.tF;
            if (a.nv != b.nv) return a.nv < b.nv;
            return a.nkv < b.nkv;
        });
        for (const auto& e : kg) {
            int i = e.i;
            if (e.tF <= 1) take_near(i, eW1[i] + 1, 1, true);
            A4_COV("keyguard");
            if (P.keyguard >= 3) {
                int H = e.tF + 1;
                int need1 = eW_within(i, H) + 1 - committed[i];
                if (need1 > 0) take_near(i, need1, H, true);
                continue;
            }
            int need1 = eW_within(i, 2) + 1 - committed[i];
            if (need1 > 0) take_near(i, need1, P.kg_r, true);
        }
    }
    if (P.egk != 0) c5::egk(P, rem, owned, ef_cells, est, D, nk, eW1, committed, take_near, eW_within, INF);   // c5port egk endgame guard (c5port.hpp) (default off = a7)

    // def-picket dfp (default off = a11; renamed from dp: srv2.hpp owns the search key dp): reactive picket before ec/hn.  Home = our ENG/HALL with D(i, base) < D(i, obase)
    // and D(i, base) >= dfp_far.  a = BFS distance of the nearest enemy flag; trigger a <= dfp_R (dfp_Rm for cells in the dg
    // raid memory).  req = eW_within(i, a) + 1 + dp_m on the cell, from our W within a (W on the cell first, base spawns
    // count), all-or-nothing.  dp_tie = 0: req <= dp_cap and the per-turn total <= dp_cap.  dp_tie = 1: only cells that
    // already hold our W, deficit req - myW <= dp_tk, no cap.  Stateless: released as soon as the trigger is gone.
    if (P.dfp != 0 && !ef_cells.empty()) {
        struct DPk { int a; double nv; int nkv, i; };
        std::vector<DPk> dpl;
        for (int i : owned) {
            int t = typ(i);
            if (t != T_ENG && t != T_HALL) continue;
            if (P.dfp_typ == 1 && t != T_ENG) continue;   // 31 final: ENG-only picket (default 0 = def-picket)
            if (!(D(i, base) < D(i, obase))) continue;
            if (P.dfp_far > 0 && D(i, base) < P.dfp_far) continue;
            if (P.dfp_tie != 0 && myW[i] <= 0) continue;
            double R = P.dfp_R;
            int a = INF;
            for (int p : ef_cells) {
                int d = int(D(p, i));
                if (d >= a) continue;
                if (P.dfp_esc >= 0 && double(eW_within(p, 2)) > P.dfp_esc) continue;
                a = d;
            }
            if (double(a) > R) continue;
            dpl.push_back(DPk{std::max(1, a), -keep_val(i), nk[i], i});
        }
        std::sort(dpl.begin(), dpl.end(), [](const DPk& x, const DPk& y) {
            if (x.a != y.a) return x.a < y.a;
            if (x.nv != y.nv) return x.nv < y.nv;
            return x.nkv < y.nkv;
        });
        int used = 0;
        for (const auto& g : dpl) {
            int req = eW_within(g.i, g.a) + 1 + int(P.dfp_m);
            int need = req - committed[g.i];
            if (need <= 0) continue;
            if (P.dfp_tie != 0) {
                if (req - myW[g.i] > P.dfp_tk || req <= myW[g.i]) continue;
            } else {
                if (double(req) > P.dfp_cap || double(used + need) > P.dfp_cap) continue;
            }
            int got = take_near(g.i, need, g.a, false);
            if (got > 0) { used += got; A4_COV("dfp_picket"); }
        }
    }

    // claude7 hn/ec port (default off = a9): verbatim from others/claude7.zip policy.hpp (after its egk block, before
    // run_gd; claude7's fw block between ec and hn is not ported).
    // ec = flag escort: for every flag agent whose next cell f_next has an enemy W within ec_th, pull
    // min(ec_n, enemy W within 2 of that cell + 1) warriors onto that cell (take_near radius ec_r).
    if (P.ec != 0) {
        for (int fi = 0; fi < nfa; fi++) {
            int j = f_next[fi];
            if (j < 0 || eW_within(j, P.ec_th) == 0) continue;
            if (isb(j) && own(j) == me && flag_agents[fi] == j) continue;
            int need = std::min(int(P.ec_n), eW_within(j, 2) + 1) - committed[j];
            if (need > 0) { take_near(j, need, P.ec_r, true); A4_COV("c7_escort"); }
        }
    }
    // hn = pack hunt: an enemy flag (not on its base) with our W within hn_r >= hn_k * (enemy W within 2 + 1) gets
    // (enemy W that can reach the cell + 1) warriors on its predicted next cell (one step toward op_tgt), its current
    // cell and its most-central escape cell, from turn hn_t0, at most hn_max warriors per turn.
    if (P.hn != 0 && turn >= P.hn_t0 && !ef_cells.empty()) {
        struct HT { double pr; int p; };
        std::vector<HT> hs;
        for (int p : ef_cells) {
            if (p == obase) continue;
            int e2 = eW_within(p, 2), mine = myW_within(p, P.hn_r);
            if (double(mine) >= P.hn_k * double(e2 + 1)) hs.push_back(HT{-double(mine) / double(e2 + 1), p});
        }
        std::sort(hs.begin(), hs.end(), [&](const HT& a, const HT& b) { return a.pr != b.pr ? a.pr < b.pr : nk[a.p] < nk[b.p]; });
        int used = 0;
        auto edge_d = [&](int c) { int x = c % N, y = c / N; return std::min(std::min(x, y), std::min(N - 1 - x, N - 1 - y)); };
        for (const auto& h : hs) {
            if (used >= P.hn_max) break;
            int p = h.p, t = op_tgt[p], nxt = p, cut = -1;
            if (t >= 0 && t != p)
                for (int k = 0; k < nbn(p); k++) { int q = nbc(p, k); if (D(q, t) < D(p, t)) { nxt = q; break; } }
            for (int k = 0; k < nbn(p); k++) {
                int q = nbc(p, k);
                if (q == nxt) continue;
                if (cut < 0 || edge_d(q) > edge_d(cut)) cut = q;
            }
            int cells[3] = {nxt, p == nxt ? -1 : p, cut};
            for (int c : cells) {
                if (c < 0 || used >= P.hn_max) continue;
                int need = eW1[c] + 1 - committed[c];
                if (need <= 0) continue;
                used += take_near(c, std::min(need, int(P.hn_max) - used), P.hn_r, true);
            }
            A4_COV("hunt");
        }
    }

    // claude7 경제 건물 바닥 경비(ef, 기본 꺼짐): 우리 학생회관(ef>=2 이면 공학관도) 위 전투병이 ef_n 명보다 적으면 ef_r 칸 안에서 채운다.
    if (P.ef != 0) {
        for (int i : owned) {
            int t = typ(i);
            if (!(t == T_HALL || (P.ef >= 2 && t == T_ENG))) continue;
            int need = int(P.ef_n) - myW[i] - committed[i];
            if (need > 0) take_near(i, need, P.ef_r, true);
        }
    }
    // claude8 일반 바닥 경비(gf, 기본 꺼짐): 건물 종류를 가리지 않고, 우리 건물 중 지킬 가치 keep_val >= gf_v 인 곳에
    // 적 깃발병이 gf_R 칸 안으로 오면 (그 거리 안 적 W + 1) 명을 붙인다(가까운 순, 가치 높은 순, 턴당 gf_cap 명까지).
    // 학생회관(10/1 오전)·공학관(10/1 오후)처럼 특정 건물만 막으면 다른 건물이 뚫리는 문제를 일반 원칙으로 막는다.
    if (P.gf != 0 && !ef_cells.empty()) {
        struct GF { int a; double nv; int nkv, i; };
        std::vector<GF> gl;
        for (int i : owned) {
            double kv = keep_val(i);
            if (kv < P.gf_v) continue;
            int a = INF;
            for (int p : ef_cells) a = std::min(a, int(D(p, i)));
            if (double(a) > P.gf_R) continue;
            gl.push_back(GF{std::max(1, a), -kv, nk[i], i});
        }
        std::sort(gl.begin(), gl.end(), [](const GF& x, const GF& y) {
            if (x.a != y.a) return x.a < y.a;
            if (x.nv != y.nv) return x.nv < y.nv;
            return x.nkv < y.nkv;
        });
        int used = 0;
        for (const auto& g : gl) {
            int need = eW_within(g.i, g.a) + 1 - committed[g.i];
            if (need <= 0) continue;
            if (double(used + need) > P.gf_cap) continue;
            used += take_near(g.i, need, std::max(double(g.a), P.gf_r), false);
        }
    }

    auto run_gd = [&]() {
        if (!(P.gd != 0 && !ef_cells.empty() && elapsed() < P.gd_budget)) return;
        const bool eng_only = P.gd == 1;
        struct GL { int tF; double nv; int nkv, i, e; };
        std::vector<GL> gl;
        for (int i : owned) {
            int t = typ(i);
            if (!(t == T_ENG || (!eng_only && t == T_HALL))) continue;
            int tF = 0;
            { bool first = true; for (int p : ef_cells) { int d = D(p, i); if (first || d < tF) { tF = d; first = false; } } }
            if (tF > P.gd_tf) continue;
            int e = eW_within(i, P.gd_r);
            if (e < P.gd_min || e < myW_within(i, 1)) continue;
            gl.push_back(GL{tF, -keep_val(i), nk[i], i, e});
        }
        std::sort(gl.begin(), gl.end(), [](const GL& a, const GL& b) {
            if (a.tF != b.tF) return a.tF < b.tF;
            if (a.nv != b.nv) return a.nv < b.nv;
            return a.nkv < b.nkv;
        });
        for (const auto& g : gl) {
            int need1 = g.e + 1 - committed[g.i];
            if (need1 > 0) take_near(g.i, need1, P.gd_pull, true);
            if (need1 > 0) A4_COV("gd_take");
        }
    };

    if (P.gd_after == 0) run_gd();

    if (P.mf != 0 || P.lvl != 0) {
        int mf_avail0[NN];
        std::memcpy(mf_avail0, avail, sizeof(mf_avail0));
        int mf_comm0[NN];
        std::memcpy(mf_comm0, committed, sizeof(mf_comm0));
        const size_t mf_wm0 = w_moves.size();
        std::vector<MfTask> mf_acc;
        int mf_calls = 0;
        const auto mf_t0 = Clock::now();
        std::vector<Move3> sol;
        auto apply_sol = [&]() {
            w_moves.resize(mf_wm0);
            std::memcpy(avail, mf_avail0, sizeof(avail));
            std::memcpy(committed, mf_comm0, sizeof(committed));
            for (const auto& m : sol) {
                avail[m.j] -= m.n;
                committed[m.cell] += m.n;
                w_moves.push_back(m);
            }
        };
        auto mf_try = [&](int cell, int need, double md) -> bool {
            if (take_near(cell, need, md, false)) {
                mf_acc.push_back(MfTask{cell, need, md});
                return true;
            }
            if (!(P.mf == 1 || P.mf == 2)) return false;
            const int16_t* dcell = S.D[cell];
            int s = 0;
            for (int j : myW_cells) if (mf_avail0[j] > 0 && dcell[j] <= md) s += mf_avail0[j];
            if (s < need) return false;
            double t_all = 0.0, t_blk = 0.0;
            if (clock_guards) {
                auto now = Clock::now();
                t_all = std::chrono::duration<double>(now - t_dec0).count();
                t_blk = std::chrono::duration<double>(now - mf_t0).count();
            }
            if (mf_calls >= P.mf_max || t_all > P.mf_budget || t_blk > P.mf_blk) return false;
            mf_calls++;
            std::vector<MfTask> tasks = mf_acc;
            tasks.push_back(MfTask{cell, need, md});
            if (!mf_mcf(mf_avail0, nk, S, tasks, sol)) return false;
            A4_COV("mf_flow_try");
            mf_acc.push_back(MfTask{cell, need, md});
            apply_sol();
            A4_COV("mf_flow_accept");
            G.mf_n++;
            return true;
        };
        for (const auto& u : urgent) {
            if (u.val < 0.5) continue;
            if (mf_try(u.cell, u.need, u.md)) continue;
        }
        if (P.mf >= 2 && !mf_acc.empty() && elapsed() <= P.mf_budget) {
            if (mf_mcf(mf_avail0, nk, S, mf_acc, sol)) apply_sol();
        }
    } else {
        for (const auto& u : urgent) {
            if (u.val < 0.5) continue;
            take_near(u.cell, u.need, u.md, false);
        }
    }
    if (P.gd_after != 0) run_gd();

    // garrison: minimum per owned building
    int expo[NN];
    for (int i : owned) {
        int dd = 0;
        { bool first = true; for (int s : op_spawns) { int d = D(i, s); if (first || d < dd) { dd = d; first = false; } } }
        if (!ef_cells.empty()) {
            int m = 0;
            bool first = true;
            for (int p : ef_cells) { int d = D(i, p); if (first || d < m) { m = d; first = false; } }
            dd = std::min(dd, m + 1);
        }
        expo[i] = dd;
    }
    {
        struct GA { double v; int i, g; };
        std::vector<GA> gar;
        for (int i : owned) {
            int g = expo[i] <= P.gar_r ? int(P.garrison) : 0;
            if (expo[i] <= 5 && keep_val(i) >= 4) g = int(P.garrison_hot);
            int t = typ(i);
            if ((t == T_ENG || t == T_HALL) && expo[i] <= P.econ_gar_r) {
                int egv = t == T_ENG ? int(P.econ_gar) : int(P.hall_gar);
                int fz = int(P.econ_gar_f * double(total_eW));
                if (P.gar != 0) egv = fz = gar_econ(P, std::max(egv, fz), t_enemy(i), eW_within(i, P.gar_tr));   // a9 gar (gar.hpp) (default off = a7)
                g = std::max(g, std::max(egv, fz));
                // a7 econ threat garrison (tg=0 off): match the enemy warriors within tg_r (+ spawn reach) + 1
                if (P.tg != 0 && (t == T_ENG || P.tg >= 2)) g = std::max(g, eW_within(i, P.tg_r) + 1);
            }
            if ((int(P.fi_cvab) & 1) && fight::cv_held(G.cvm, i, turn)) g = 0;   // a9 fight converge hold: no garrison onto an abandoned building (default off = a7)
            g -= committed[i];
            if (g > 0) {
                double den = 0.2 * double(expo[i]);
                den = 1.0 + den;
                gar.push_back(GA{keep_val(i) / den, i, g});
            }
        }
        std::sort(gar.begin(), gar.end(), [&](const GA& a, const GA& b) {
            if (a.v != b.v) return a.v > b.v;
            return nk[a.i] < nk[b.i];
        });
        for (const auto& e : gar) take_near(e.i, e.g, P.gar_md, true);
    }

    // field army
    const bool ahead = double(total_myW) >= double(total_eW) + P.ahead_margin;
    double strat_v[NN];
    int strat_need[NN];
    bool has_strat[NN] = {};
    std::vector<int> strat_cells;
    auto add_s = [&](int cell, double v, int need) {
        if (!has_strat[cell]) {
            has_strat[cell] = true;
            strat_v[cell] = v;
            strat_need[cell] = need;
            strat_cells.push_back(cell);
        } else {
            strat_v[cell] = strat_v[cell] + v;
            strat_need[cell] = std::max(strat_need[cell], need);
        }
    };
    for (int fi = 0; fi < nfa; fi++) {
        int c = flag_agents[fi];
        int t = f_target[fi];
        if (t < 0) continue;
        int need_t = (P.s_sup_r > 1 ? eW_within(t, P.s_sup_r) : eW1[t]) + 1;
        int cell_t = t;
        if (P.staging != 0 && eW[t] > 0 && myW1[t] < need_t) {
            A4_COV("staging");
            if (nbn(t) > 0) {
                int nbs[4];
                for (int k = 0; k < nbn(t); k++) nbs[k] = nbc(t, k);
                cell_t = best_by(nbs, nbn(t), [&](int k) { return std::array<int, 3>{eW1[k] - myW1[k], D(k, c), nk[k]}; });
            }
        }
        double v = P.s_sup * att_m;
        v = v * tvals[t];
        add_s(cell_t, v, need_t);
    }
    for (int p : ef_cells) {
        int q = p;
        double cv = P.s_chase * double(F_COST);
        cv = cv * double(eF[p]);
        add_s(q, cv, eW_within(q, P.chase_r) + 1);
    }
    for (const auto& g : guard_need) {
        if (P.guard_far > 0) add_s(g.cell, g.gv * P.guard_far, g.gn);
    }
    for (const auto& b : blist) {
        int i = b.cell;
        if (b.owner == opc) {
            if (P.s_enemyb > 0) {
                int need_i = eW_within(i, 2) + 2;
                int cell_i = i;
                if (P.staging_b != 0 && eW[i] > 0 && myW1[i] < need_i && nbn(i) > 0) {
                    int nbs[4];
                    for (int k = 0; k < nbn(i); k++) nbs[k] = nbc(i, k);
                    cell_i = best_by(nbs, nbn(i), [&](int k) { return std::array<int, 3>{eW1[k] - myW1[k], D(k, base), nk[k]}; });
                }
                add_s(cell_i, P.s_enemyb * bval(i), need_i);
            }
        } else if (b.owner == me) {
            double den = double(expo[i]) * 0.5;
            den = 1.0 + den;
            double ex = 1.0 / den;
            if (P.s_own_mode == 0) {
                double v = keep_val(i) * ex;
                v = v * P.s_own;
                int w3 = eW_within(i, 3);
                add_s(i, v, 2 + w3 / 2);
            } else {
                double v = keep_val(i) * ex;
                v = v * P.s_own;
                v = v * def_m;
                add_s(i, v, eW1[i] + 1);
            }
        }
    }
    // a7 econ evict (ev=0 off): enemy warrior stacks parked on our buildings draw the field army (need eW1 + 1)
    if (P.ev != 0)
        for (int i : owned)
            if (eW[i] > 0) add_s(i, P.ev * keep_val(i), eW1[i] + 1);
    if (ahead) {
        A4_COV("ahead");
        for (int j : eW_cells) add_s(j, 0.3 * double(eW[j]), eW[j] + 1);
    }
    if (MPp) mapx::anchor(*MPp, turn, blist, me, T_PLAZA, eW_within, myW_cells, avail, committed, D, add_s);   // a9 map (off = a7)

    if (MPp && mapx::strat_tele(*MPp, blist, me, T_STATION, myW_cells, avail, strat_cells, strat_v, strat_need, committed, D, nk, P.tele_save, w_moves)) {}   // a9 map mp_tg (off = a7)
    else {
        int remaining[NN];
        for (int cell : strat_cells) remaining[cell] = strat_need[cell] - committed[cell];
        // Python: spairs = [(strat[cell] / (D[j][cell] + 1.0), j, cell) for j with avail > 0 for cell with remaining > 0];
        // spairs.sort(key=(-score, nk[j], nk[cell])); then one greedy pass skipping exhausted j / cell.
        // Exact equivalent without the sort: the key is a strict total order and validity only ever turns off, and a
        // processed pair always exhausts its j or its cell.  So the pass processes, step by step, the smallest pair
        // that is still valid.  Keep for every source j its best valid sink ("head") and take the best head.
        int js[NN], cs[NN];
        int nJ = 0, nC = 0;
        for (int j : myW_cells) if (avail[j] > 0) js[nJ++] = j;
        for (int cell : strat_cells) if (remaining[cell] > 0) cs[nC++] = cell;
        if (nJ > 0 && nC > 0) {
            std::vector<double> sc(size_t(nJ) * nC);
            for (int a = 0; a < nJ; a++)
                for (int b = 0; b < nC; b++) {
                    double den = double(D(js[a], cs[b])) + 1.0;
                    sc[size_t(a) * nC + b] = strat_v[cs[b]] / den;
                }
            std::vector<int> head(nJ, -1);
            auto recompute = [&](int a) {   // best valid sink of source a: higher score, then smaller nk[cell]
                int hb = -1;
                const double* row = &sc[size_t(a) * nC];
                for (int b = 0; b < nC; b++) {
                    if (remaining[cs[b]] <= 0) continue;
                    if (hb < 0 || row[b] > row[hb] || (row[b] == row[hb] && nk[cs[b]] < nk[cs[hb]])) hb = b;
                }
                head[a] = hb;
            };
            for (int a = 0; a < nJ; a++) recompute(a);
            while (true) {
                int ba = -1;
                for (int a = 0; a < nJ; a++) {
                    if (avail[js[a]] <= 0 || head[a] < 0) continue;
                    if (ba < 0) { ba = a; continue; }
                    double x = sc[size_t(a) * nC + head[a]], y = sc[size_t(ba) * nC + head[ba]];
                    if (x > y || (x == y && (nk[js[a]] < nk[js[ba]] ||
                                             (nk[js[a]] == nk[js[ba]] && nk[cs[head[a]]] < nk[cs[head[ba]]]))))
                        ba = a;
                }
                if (ba < 0) break;
                int j = js[ba], b = head[ba], cell = cs[b];
                int n = std::min(avail[j], remaining[cell]);
                avail[j] -= n;
                remaining[cell] -= n;
                w_moves.push_back(Move3{j, cell, n});
                if (remaining[cell] <= 0)
                    for (int a = 0; a < nJ; a++)
                        if (head[a] == b && avail[js[a]] > 0) recompute(a);
            }
        }
    }
    {
        std::vector<int> front = targets;
        if (front.empty()) front.push_back(obase);
        int lo = int(P.leftover);
        if (lo == 1 && !owned.empty()) {
            int mexp = 0;
            { bool first = true; for (int i : owned) if (first || expo[i] < mexp) { mexp = expo[i]; first = false; } }
            front.clear();
            for (int i : owned) if (expo[i] <= mexp + 2) front.push_back(i);
        }
        std::vector<int> av = myW_cells;
        sort_nk(av);
        for (int j : av) {
            int c = avail[j];
            if (c <= 0) continue;
            int t;
            if (lo == 2) t = j;
            else t = best_by(front.data(), int(front.size()), [&](int f) { return std::array<int, 2>{D(j, f), nk[f]}; });
            w_moves.push_back(Move3{j, t, c});
            avail[j] = 0;
        }
    }

    // station teleport
    struct Tele { char kind; int src, dst, k; };
    bool has_tele = false;
    Tele tele_cmd{'W', 0, 0, 0};
    std::vector<int> my_st;
    for (const auto& b : blist) if (b.type == T_STATION && b.owner == me) my_st.push_back(b.cell);
    sort_nk(my_st);
    if (P.tele != 0 && my_st.size() >= 2) {
        bool have_best = false;
        int b_sc = 0, b_gi = 0, b_sA = 0, b_sB = 0;
        std::vector<Move3> new_moves;
        new_moves.reserve(w_moves.size());
        for (const auto& m : w_moves) {
            int j = m.j, cell = m.cell, n = m.n;
            if (n <= 0 || j == cell) { new_moves.push_back(m); continue; }
            int d0 = D(j, cell);
            bool hv = false;
            int bdv = 0, bsA = 0, bsB = 0;
            for (int sA : my_st) {
                int dA = D(j, sA);
                if (dA >= d0) continue;
                for (int sB : my_st) {
                    if (sB == sA) continue;
                    int dv = dA + 1 + D(sB, cell);
                    if (!hv || dv < bdv) { bdv = dv; bsA = sA; bsB = sB; hv = true; }
                }
            }
            if (!hv || double(bdv) > double(d0) - P.tele_save) { new_moves.push_back(m); continue; }
            if (j == bsA) {
                int sc = (d0 - bdv) * std::min(n, 5);
                if (!have_best || sc > b_sc) { have_best = true; b_sc = sc; b_gi = int(new_moves.size()); b_sA = bsA; b_sB = bsB; }
                new_moves.push_back(m);
            } else {
                new_moves.push_back(Move3{j, bsA, n});
                A4_COV("tele_reroute");
            }
        }
        w_moves.swap(new_moves);
        if (have_best) {
            Move3& m = w_moves[b_gi];
            A4_COV("tele_W");
            int k = std::min(m.n, 5);
            m.n -= k;
            has_tele = true;
            tele_cmd = Tele{'W', b_sA, b_sB, k};
        }
    }
    if (MPp && !has_tele) { int ts = 0, td = 0, tk = 0; if (mapx::tele_def(*MPp, my_st, w_moves, eW1, myW, ef_cells, D, keep_val, ts, td, tk)) { has_tele = true; tele_cmd = Tele{'W', ts, td, tk}; } }   // a9 map mp_td (off = a7)
    int w_arr[NN] = {};
    if (has_tele) w_arr[tele_cmd.dst] += tele_cmd.k;
    int move_cnt[NN][4] = {};
    std::vector<Group> wgroups;
    wgroups.reserve(w_moves.size());
    for (const auto& m : w_moves) {
        int j = m.j, cell = m.cell, n = m.n;
        if (n <= 0) continue;
        if (j == cell) {
            w_arr[j] += n;
            wgroups.push_back(Group{j, j, n, j});
            continue;
        }
        int cands[4];
        int nc = steps(j, cell, cands);
        int k = best_by(cands, nc, [&](int q) { return std::array<int, 3>{-eF[q], eW1[q], nk[q]}; });
        if (k == j) {
            w_arr[j] += n;
            wgroups.push_back(Group{j, j, n, cell});
            continue;
        }
        wgroups.push_back(Group{j, k, n, cell});
        w_arr[k] += n;
        move_cnt[j][dir_index(dir_of(j, k))] += n;
    }

    // ---------------- flag finalize (safety)
    int f_moves[NN][4] = {};
    int f_final[NN] = {};
    const bool final_turn = rem <= P.final_rush;
    auto safe = [&](int k) { return w_arr[k] >= (P.fs_q > 0 ? fsafe::fneed(P.fs_q, eW1[k]) : need_of(eW1[k])); };   // a9 fsafe fs_q (0 = a7)
    int8_t trap_cache[NN];
    std::memset(trap_cache, -1, sizeof(trap_cache));
    auto trapped = [&](int k) -> bool {
        if (trap_cache[k] >= 0) return trap_cache[k] != 0;
        bool r = true;
        int o[5];
        int no = opts_of(k, o);
        for (int x = 0; x < no; x++) {
            if (double(eW_within(o[x], 2)) <= double(myW_within(o[x], 2)) + P.trap_m) { r = false; break; }
        }
        trap_cache[k] = r ? 1 : 0;
        return r;
    };
    auto is_my_st = [&](int c) { return std::find(my_st.begin(), my_st.end(), c) != my_st.end(); };

    int f_tele_fi = -1, f_tele_dst = -1;
    if (P.tele != 0 && !has_tele && my_st.size() >= 2 && !(rem <= P.final_rush)) {
        bool hb = false;
        int bsave = 0, bfi = 0, bs2 = 0;
        for (int fi = 0; fi < nfa; fi++) {
            int c = flag_agents[fi];
            int t = f_target[fi];
            if (t < 0 || !is_my_st(c)) continue;
            for (int s2 : my_st) {
                if (s2 == c || !safe(s2)) continue;
                int save = (D(c, t) - 1) - D(s2, t);
                if (save >= 2 && (!hb || save > bsave)) { hb = true; bsave = save; bfi = fi; bs2 = s2; }
            }
        }
        if (hb) {
            f_tele_fi = bfi;
            A4_COV("tele_F");
            f_tele_dst = bs2;
            has_tele = true;
            tele_cmd = Tele{'F', flag_agents[bfi], bs2, 1};
        }
    }

    std::vector<int> f_dest(nfa, -1);
    for (int fi = 0; fi < nfa; fi++) {
        int c = flag_agents[fi];
        int j = f_next[fi];
        int t = f_target[fi];
        if (f_tele_fi == fi) {
            f_final[f_tele_dst] += 1;
            continue;
        }
        int opts[5];
        if (final_turn) {
            int no = opts_of(c, opts);
            A4_COV("final_turn");
            int bo[5], nbo = 0;
            for (int x = 0; x < no; x++) {
                int k = opts[x];
                if (isb(k) && own(k) != me && f_final[k] == 0) bo[nbo++] = k;
            }
            if (nbo) j = best_by(bo, nbo, [&](int k) { return std::make_pair(-tvals_get(k, 0.0), int(nk[k])); });
            else if (!safe(j)) j = c;
        } else if (!safe(j) && !(P.bold_tgt < 1.0 && j == t && j != c && double(w_arr[j]) >= double(eW1[j]) * P.bold_tgt)) {
            int no = opts_of(c, opts);
            int good[5], ng = 0;
            for (int x = 0; x < no; x++) if (safe(opts[x])) good[ng++] = opts[x];
            if (ng) {
                A4_COV("unsafe_good");
                if (t >= 0) j = best_by(good, ng, [&](int k) { return std::array<int, 2>{D(k, t), nk[k]}; });
                else j = best_by(good, ng, [&](int k) { return std::array<int, 2>{D(k, base), nk[k]}; });
            } else {
                j = P.fs_occ != 0 ? fsafe::pick_trapped(P, opts, no, base, eW, eW1, w_arr, nk, D)   // a9 fsafe (default off = a7)
                                  : best_by(opts, no, [&](int k) { return std::array<int, 3>{eW1[k] - w_arr[k], D(k, base), nk[k]}; });
                A4_COV("unsafe_none");
            }
        }
        if (P.trap != 0 && !final_turn &&
            !(j == t && (P.trap == 1 || (P.trap == 3 && own(t) != opc))) &&
            !(P.trap_hold != 0 && j == c && held[c]) &&
            elapsed() < P.trap_budget && trapped(j)) {
            int no = opts_of(c, opts);
            int good[5], ng = 0;
            for (int x = 0; x < no; x++) if (safe(opts[x]) && !trapped(opts[x])) good[ng++] = opts[x];
            if (ng) {
                A4_COV("trap_switch");
                if (t >= 0) j = best_by(good, ng, [&](int k) { return std::array<int, 2>{D(k, t), nk[k]}; });
                else j = best_by(good, ng, [&](int k) { return std::array<int, 2>{D(k, base), nk[k]}; });
            }
        }
        f_final[j] += 1;
        f_dest[fi] = j;
        if (j != c) f_moves[c][dir_index(dir_of(c, j))] += 1;
    }

    bool any_eF = !ef_cells.empty();
    bool cc_at[NN] = {};
    if (P.cc_flag != 0 && any_eF && nfa > 0 && !final_turn && elapsed() < P.cc_budget) {
        struct KC { double nv; int nkv, i; };
        std::vector<KC> kc;
        for (const auto& b : blist) {
            int i = b.cell;
            char o = b.owner;
            double v;
            if (o == me) {
                if (P.cc_flag == 1 && !(b.type == T_ENG || b.type == T_HALL)) continue;
                if (w_arr[i] >= eW1[i] + 1) continue;
                v = keep_val(i);
            } else if (o == 'N' && recent_lost[i]) {
                if (P.cc_flag == 1 && !(b.type == T_ENG || b.type == T_HALL)) continue;
                v = bval(i);
            } else {
                continue;
            }
            if (f_final[i] || !safe(i)) continue;
            bool near = eF[i] != 0;
            for (int k = 0; k < nbn(i) && !near; k++) if (eF[nbc(i, k)]) near = true;
            if (!near) continue;
            kc.push_back(KC{-v, nk[i], i});
        }
        std::sort(kc.begin(), kc.end(), [](const KC& a, const KC& b) {
            if (a.nv != b.nv) return a.nv < b.nv;
            if (a.nkv != b.nkv) return a.nkv < b.nkv;
            return a.i < b.i;
        });
        std::vector<char> used(nfa, 0);
        for (const auto& e : kc) {
            int i = e.i;
            bool hb = false;
            double bcost = 0.0;
            int bnk = 0, bfi = -1;
            for (int fi = 0; fi < nfa; fi++) {
                int c = flag_agents[fi];
                int j = f_dest[fi];
                if (j < 0 || used[fi] || j == i) continue;
                if (c != i) {
                    bool adj = false;
                    for (int k = 0; k < nbn(c); k++) if (nbc(c, k) == i) { adj = true; break; }
                    if (!adj) continue;
                }
                if (f_final[j] <= 0) continue;
                int t = f_target[fi];
                double cost = t >= 0 ? tvals_get(t, 0.0) : -1.0;
                if (isb(j) && own(j) != me) cost += tvals_get(j, bval(j));
                if (cost >= -e.nv) continue;
                if (!hb || cost < bcost || (cost == bcost && nk[c] < bnk)) { hb = true; bcost = cost; bnk = nk[c]; bfi = fi; }
            }
            if (!hb) continue;
            int fi = bfi;
            int c = flag_agents[fi], j = f_dest[fi];
            used[fi] = 1;
            f_final[j] -= 1;
            f_final[i] += 1;
            f_dest[fi] = i;
            if (j != c) f_moves[c][dir_index(dir_of(c, j))] -= 1;
            if (i != c) f_moves[c][dir_index(dir_of(c, i))] += 1;
            G.cc_n++;
            A4_COV("cc_flag_apply");
            cc_at[i] = true;
        }
    }

    if (P.fp != 0 && any_eF && nfa > 0 && !final_turn && elapsed() < P.fp_budget) {
        const bool eng_only = P.fp == 1;
        struct FL { int dF; double nv; int nkv, i; };
        std::vector<FL> fl;
        for (int i : owned) {
            int t = typ(i);
            if (!(t == T_ENG || (!eng_only && t == T_HALL))) continue;
            int dF = 0;
            { bool first = true; for (int p : ef_cells) { int d = D(p, i); if (first || d < dF) { dF = d; first = false; } } }
            if (dF > P.fp_r || (dF < 2 && P.fp_adj == 0)) continue;
            if (P.fp_th == 1 && myW_within(i, 1) >= eW_within(i, dF + 1) + 1) continue;
            if (P.fp_th == 2 && myW_within(i, dF + 1) >= eW_within(i, dF + 1) + 1) continue;
            if (P.fp_rf != 0 && myW_within(i, dF + 2) < eW_within(i, dF + 2)) continue;
            fl.push_back(FL{dF, -keep_val(i), nk[i], i});
        }
        std::sort(fl.begin(), fl.end(), [](const FL& a, const FL& b) {
            if (a.dF != b.dF) return a.dF < b.dF;
            if (a.nv != b.nv) return a.nv < b.nv;
            return a.nkv < b.nkv;
        });
        std::vector<char> fp_used(nfa, 0);
        const bool use_trap = P.trap != 0 && elapsed() < P.trap_budget;
        for (const auto& e : fl) {
            int i = e.i;
            int reach = std::max(1, e.dF - 1);
            bool done = false;
            for (int fi = 0; fi < nfa; fi++) {
                int j = f_dest[fi];
                if (j >= 0 && D(j, i) <= reach) { done = true; break; }
            }
            if (done) continue;
            double kv = keep_val(i);
            bool hb = false;
            // key = (cost, D[c][i], dk, nk[k], nk[c])
            double b_cost = 0.0;
            int b_dci = 0, b_dk = 0, b_nkk = 0, b_nkc = 0, b_fi = -1, b_k = -1;
            for (int fi = 0; fi < nfa; fi++) {
                int c = flag_agents[fi];
                int j = f_dest[fi];
                if (j < 0 || fp_used[fi] || D(c, i) > reach + 1 || cc_at[j]) continue;
                if (j == c && held[c]) continue;
                int t = f_target[fi];
                if (t >= 0 && tvals[t] >= kv) continue;
                int dj = t >= 0 ? D(j, t) : 0;
                double give = 0.0;
                if (isb(j) && own(j) != me) give = tvals_get(j, bval(j));
                int o[5];
                int no = opts_of(c, o);
                for (int x = 0; x < no; x++) {
                    int k = o[x];
                    if (D(k, i) > reach || (k == i && P.fp_on == 0) || !safe(k)) continue;
                    if (use_trap && trapped(k)) continue;
                    int dk = t >= 0 ? D(k, t) : 0;
                    double a = k != j ? give : 0.0;
                    double b2 = 0.0;
                    if (t >= 0) {
                        int dd = dk - dj;
                        b2 = double(dd > 0 ? dd : 0) * tvals[t];
                        b2 = b2 / (double(dj) + 2.0);
                    }
                    double cost = a + b2;
                    int dci = D(c, i);
                    bool better;
                    if (!hb) better = true;
                    else if (cost != b_cost) better = cost < b_cost;
                    else if (dci != b_dci) better = dci < b_dci;
                    else if (dk != b_dk) better = dk < b_dk;
                    else if (nk[k] != b_nkk) better = nk[k] < b_nkk;
                    else better = nk[c] < b_nkc;
                    if (better) {
                        hb = true; b_cost = cost; b_dci = dci; b_dk = dk; b_nkk = nk[k]; b_nkc = nk[c]; b_fi = fi; b_k = k;
                    }
                }
            }
            if (!hb) continue;
            double thr = P.fp_k * kv;
            if (b_cost >= thr) continue;
            int fi = b_fi, k = b_k;
            int c = flag_agents[fi], j = f_dest[fi];
            fp_used[fi] = 1;
            if (k != j) {
                f_final[j] -= 1;
                f_final[k] += 1;
                f_dest[fi] = k;
                if (j != c) f_moves[c][dir_index(dir_of(c, j))] -= 1;
                if (k != c) f_moves[c][dir_index(dir_of(c, k))] += 1;
            }
            G.fp_n++;
            A4_COV(k != j ? "fp_apply_move" : "fp_apply_keep");
        }
    }

    if (P.blotto != 0 && !wgroups.empty() && !final_turn && elapsed() < P.bl_budget) {
        // _blotto(mode, wgroups, w_arr, f_final, eF, eW1, bld, me, op, nb, D, nk, turn, t0)
        const int mode = int(P.blotto);
        std::vector<Group> groups = wgroups;
        int arr[NN];
        std::memcpy(arr, w_arr, sizeof(arr));
        int floor_[NN] = {};
        for (int i = 0; i < NN; i++)
            if (f_final[i] > 0) floor_[i] = std::max(floor_[i], std::min(arr[i], need_of(eW1[i])));
        for (const auto& b : blist) {
            if (b.owner != me) continue;
            int i = b.cell;
            if ((b.type == T_ENG || b.type == T_HALL) && P.bl_relax == 0) floor_[i] = std::max(floor_[i], arr[i]);
            else if (eW1[i] > 0) floor_[i] = std::max(floor_[i], std::min(arr[i], eW1[i] + 1));
        }
        std::vector<int> efs = eF_cells_raw;
        sort_nk(efs);
        auto nbhd = [&](int p) {
            std::vector<int> v;
            v.reserve(5);   // perf: one allocation (was {p} + growth)
            v.push_back(p);
            for (int k = 0; k < nbn(p); k++) v.push_back(nbc(p, k));
            return v;
        };
        for (int p : efs)
            for (int q : nbhd(p))
                if (arr[q] >= eW1[q] + 1) floor_[q] = std::max(floor_[q], eW1[q] + 1);
        bool changed = false;
        if (mode & 2) {
            std::vector<int> ff;
            for (int i = 0; i < NN; i++) if (f_final[i] > 0) ff.push_back(i);
            sort_nk(ff);
            for (int a : ff) {
                int need = need_of(eW1[a]);
                if (f_final[a] <= 0 || arr[a] >= need) continue;
                double cst;
                if (bl_fill(P, {Dem{a, need - arr[a]}}, P.bl_resc_v * double(f_final[a]), groups, arr, floor_, S, true, cst)) {
                    A4_COV("blotto_rescue");
                    floor_[a] = need;
                    changed = true;
                }
            }
        }
        if (mode & 1) {
            int tries = 0;
            std::vector<int> order = efs;
            std::sort(order.begin(), order.end(), [&](int a, int b) {
                if (eF[a] != eF[b]) return eF[a] > eF[b];
                return nk[a] < nk[b];
            });
            for (int p : order) {
                if (elapsed() > P.bl_budget || tries >= P.bl_max) break;
                if (std::find(op_st.begin(), op_st.end(), p) != op_st.end() && op_st.size() >= 2) continue;
                std::vector<int> cells = nbhd(p);
                std::vector<Dem> dem;
                for (int q : cells) if (arr[q] < eW1[q] + 1) dem.push_back(Dem{q, eW1[q] + 1 - arr[q]});
                if (dem.empty()) continue;
                tries++;
                std::vector<int> old;
                old.reserve(cells.size());   // perf
                for (int q : cells) old.push_back(floor_[q]);
                for (int q : cells) floor_[q] = std::max(floor_[q], std::min(arr[q], eW1[q] + 1));
                double V = P.bl_fv * double(eF[p]);
                double cst;
                bool ok = bl_fill(P, dem, V, groups, arr, floor_, S, true, cst);
                if (!ok && P.bl_gate == 0 && dem.size() <= 4) {
                    A4_COV("blotto_cover_try");
                    std::vector<int> Sset = bl_cover_br(P, cells, dem, V, groups, arr, floor_, S);
                    if (!Sset.empty()) {
                        std::vector<Dem> sub;
                        for (int q : Sset) for (auto& d : dem) if (d.cell == q) sub.push_back(d);
                        if (bl_fill(P, sub, V, groups, arr, floor_, S, true, cst)) {
                            A4_COV("blotto_cover_apply");
                            for (int q : Sset) {
                                int oq = old[std::find(cells.begin(), cells.end(), q) - cells.begin()];
                                floor_[q] = std::max(oq, eW1[q] + 1);
                            }
                            changed = true;
                            continue;
                        }
                    }
                }
                if (!ok) {
                    for (size_t x = 0; x < cells.size(); x++) floor_[cells[x]] = old[x];
                    continue;
                }
                for (size_t x = 0; x < cells.size(); x++) floor_[cells[x]] = std::max(old[x], eW1[cells[x]] + 1);
                changed = true;
                A4_COV("blotto_net");
            }
        }
        if (changed) {
            int mc2[NN][4] = {};
            int wa2[NN] = {};
            if (has_tele && tele_cmd.kind == 'W') wa2[tele_cmd.dst] += tele_cmd.k;
            bool bad = false;
            for (const auto& g : groups) {
                if (g.n <= 0) continue;
                wa2[g.k] += g.n;
                if (g.k != g.src) {
                    char dk = dir_of(g.src, g.k);
                    if (!dk) { bad = true; break; }
                    A4_COV("blotto_move");
                    mc2[g.src][dir_index(dk)] += g.n;
                }
            }
            if (!bad) {
                std::memcpy(move_cnt, mc2, sizeof(mc2));
                A4_COV("blotto_changed");
                std::memcpy(w_arr, wa2, sizeof(wa2));
                std::vector<Group> out;
                for (const auto& g : groups) if (g.n > 0) out.push_back(g);
                wgroups.swap(out);
            }
        }
    }

#ifdef A4_POLICY_DEBUG
    if (turn == debug_turn) {
        std::fprintf(stderr, "f_dest ="); for (int x : f_dest) std::fprintf(stderr, " %d", x); std::fprintf(stderr, "\n");
        std::fprintf(stderr, "f_final ="); for (int i = 0; i < NN; i++) if (f_final[i]) std::fprintf(stderr, " %d:%d", i, f_final[i]); std::fprintf(stderr, "\n");
        std::fprintf(stderr, "w_arr ="); for (int i = 0; i < NN; i++) if (w_arr[i]) std::fprintf(stderr, " %d:%d", i, w_arr[i]); std::fprintf(stderr, "\n");
        std::fprintf(stderr, "eW1 ="); for (int i = 0; i < NN; i++) if (eW1[i]) std::fprintf(stderr, " %d:%d", i, eW1[i]); std::fprintf(stderr, "\n");
        std::fprintf(stderr, "urgent ="); for (auto& u : urgent) std::fprintf(stderr, " (%.17g,%d,%d,%g)", u.val, u.cell, u.need, u.md); std::fprintf(stderr, "\n");
        std::fprintf(stderr, "w_moves ="); for (auto& m : w_moves) std::fprintf(stderr, " (%d,%d,%d)", m.j, m.cell, m.n); std::fprintf(stderr, "\n");
    }
#endif
    // ---------------- commands
    if (has_tele) {
        cmds.push_back(p::tele(tele_cmd.src % N, tele_cmd.src / N, std::string(1, tele_cmd.kind), tele_cmd.k,
                               tele_cmd.dst % N, tele_cmd.dst / N));
    }
    for (int c = 0; c < NN; c++)
        for (int d = 0; d < 4; d++)
            if (move_cnt[c][d] > 0) cmds.push_back(fmt_move(c % N, c / N, 'W', move_cnt[c][d], DIR_BY_INDEX[d]));
    for (int c = 0; c < NN; c++)
        for (int d = 0; d < 4; d++)
            if (f_moves[c][d] > 0) cmds.push_back(fmt_move(c % N, c / N, 'F', f_moves[c][d], DIR_BY_INDEX[d]));

    G.n_prev_ef = 0;
    for (int p : ef_cells) {
        G.prev_ef[G.n_prev_ef] = int16_t(p);
        G.prev_ef_cat[G.n_prev_ef] = uint8_t(fcat(p));
        G.n_prev_ef++;
    }
    G.prev_warr.reset();
    for (int k = 0; k < NN; k++) if (w_arr[k] > 0) G.prev_warr.set(k);

    struct PR { double nv; int i; };
    std::vector<PR> pr;
    for (int i = 0; i < NN; i++) {
        if (f_final[i] <= 0) continue;
        if (isb(i) && own(i) != me) pr.push_back(PR{-tvals_get(i, 0.0), i});
    }
    std::sort(pr.begin(), pr.end(), [&](const PR& a, const PR& b) {
        if (a.nv != b.nv) return a.nv < b.nv;
        return ordk(a.i) < ordk(b.i);
    });
    if (!pr.empty()) {
        A4_COV("priority");
        std::vector<std::pair<int, int>> xy;
        for (const auto& e : pr) xy.push_back({e.i % N, e.i / N});
        cmds.push_back(p::priority(xy));
    }
    return cmds;
}

}  // namespace a4
