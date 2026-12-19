// cpp/bots/a4/adapt.hpp — a9 track `adapt`: in-game opponent-style detection and profile switching.
// Included by search.hpp (after evo.hpp, before scale.hpp).  All switches default OFF: the bot is then exactly a7.
//
// The enemy's units and money are fully visible (RULES.md §7).  Every turn Bot::decide calls adapt_step() first:
//   1. classify the opponent from the visible counts (rules below, priority MASS > FLAG > RAIDER > TURTLE);
//   2. a style seen ad_h turns in a row is LATCHED for the rest of the game (hysteresis: styles do not flip back);
//   3. on the switch the whole parameter profile AD_PROF[style][ad_p<style>] is applied on top of the start
//      parameters P0 (bot.P; the opening override p_op and the rollout candidates are rebuilt from it), and with
//      ad_opp=1 a style model (AD_MODEL[style]) joins the HBA rollout opponent pool (generalises mass_opp: it gets the
//      best model's error so it is simulated at once; the HBA error EMA then keeps or drops it).
//
// Styles (visible counts; eF/eW enemy flags / warriors, myF/myW ours; "our half" = closer to our base, Manhattan):
//   1 MASS    turn 3..ad_mt: eF <= ad_mf, eF < myF and eW >= myW + ad_mw      (warriors instead of flags)
//   2 FLAG    turn 4..30:    eF >= max(ad_ff, myF + 2)                          (flag-heavy expansion)
//   3 TURTLE  turn 25..60:   eW >= 10 and <= 10% of eW in our half, eF <= myF   (sits at home)
//   4 RAIDER  turn 8..40:    eW >= 8 and >= 60% of eW in our half               (lives in our territory)
//
// Switches (Bot::apply "k=v"):
//   ad=1          detection + profile switch
//   ad_pm/ad_pf/ad_pt/ad_pr  profile index for MASS / FLAG / TURTLE / RAIDER (0 = no parameter change); defaults 1/0/0/0
//   ad_opp=1      style model in the rollout pool on the switch
//   ad_h, ad_m0, ad_mt, ad_mf, ad_mw, ad_ff   hysteresis turns (2), MASS window start (3) / end (20), MASS max enemy flags (5), MASS
//                 warrior lead (2), FLAG min enemy flags (8)
//   ad_force=S    DEV: no detection, style S from turn ad_ft (oracle profile value on a bucket of known style)
//   ad_dbg=1      stderr line on every switch ("AD t=.. style=..") and a final line per game with the style
//   ad_det=D      MASS detector: 1 (default) the rule above; 2 track open's (turns 2-6: eW >= 3 and eF <= 4; use ad_h=1);
//                 3 either
//   ad_shadow=1   detect and log only (no profile, no pool model): the game stays a7 until the would-be switch,
//                 so a candidate can only change the games where the shadow run logs a switch (exact shortcut)
//   ad_st=M       bitmask of the styles that may be detected (1 MASS, 2 FLAG, 4 TURTLE, 8 RAIDER); default 1 = MASS only
//                 (detection diag 650900-909: TURTLE as defined fires on most beaten a7-like / a1-family opponents)
#pragma once
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace a4 {
namespace srch {

struct AdaptSP {
    double ad = 0, ad_pm = 1, ad_pf = 0, ad_pt = 0, ad_pr = 0, ad_opp = 0, ad_h = 2, ad_mt = 20, ad_mf = 5, ad_mw = 2,
           ad_ff = 8, ad_force = 0, ad_ft = 2, ad_dbg = 0, ad_st = 1, ad_shadow = 0, ad_m0 = 3, ad_det = 1;
    bool set(const std::string& k, double v) {
#define A4_AD(name) \
    if (k == #name) { name = v; return true; }
        A4_AD(ad) A4_AD(ad_pm) A4_AD(ad_pf) A4_AD(ad_pt) A4_AD(ad_pr) A4_AD(ad_opp) A4_AD(ad_h) A4_AD(ad_mt) A4_AD(ad_mf)
        A4_AD(ad_mw) A4_AD(ad_ff) A4_AD(ad_force) A4_AD(ad_ft) A4_AD(ad_dbg) A4_AD(ad_st) A4_AD(ad_shadow) A4_AD(ad_m0) A4_AD(ad_det)
#undef A4_AD
        return false;
    }
};

struct AdaptState {
    bool p0 = false;
    Params P0;              // parameters at the first decision (the profile base)
    int style = 0;          // latched style (0 = none / a7-like)
    int cand = 0, cnt = 0;  // current candidate style and its run length
    int sw_turn = 0;        // turn of the switch
    int slot = -1;          // pool index of the style model (ad_opp)
};

enum : int { AD_NONE = 0, AD_MASS, AD_FLAG, AD_TURTLE, AD_RAIDER, AD_NSTYLE };
inline const char* ad_name(int s) {
    static const char* n[AD_NSTYLE] = {"none", "mass", "flag", "turtle", "raider"};
    return (s >= 0 && s < AD_NSTYLE) ? n[s] : "?";
}

// profiles per style (index = ad_p<style>); applied on top of P0
inline const std::vector<std::vector<OverList>>& ad_profiles() {
    static const std::vector<std::vector<OverList>> T = {
        {{}},   // none
        {       // MASS
            {},
            {{"mass", 1}, {"mass_t", 160}},                                                            // 1 flag cap follows the enemy
            {{"mass", 1}, {"mass_t", 160}, {"garrison_hot", 0}, {"econ_gar_r", 4}, {"econ_gar_f", 0.11}, {"late_att", 0.4}},   // 2 + mobile (REG6)
            {{"mass", 1}, {"mass_t", 160}, {"eng_gain", 80.0}, {"eng_deny", 50.0}, {"econ_gar", 9}, {"hall_gar", 9}},   // 3 + hold ENG / HALL
            {{"mass", 1}, {"mass_t", 160}, {"s_chase", 3.5}, {"chase_r", 2}},                          // 4 + hunt their few flags
            {{"mass", 1}, {"mass_t", 160}, {"f_cap_mid", 3}, {"f_cap_late", 3}, {"danger_mult", 0.8}},  // 5 + concentrate
            {{"mass", 1}, {"mass_t", 160}, {"keyguard", 3}, {"garrison_hot", 2}},                       // 6 + guard key buildings
            {{"mass", 1}, {"mass_t", 160}, {"s_enemyb", 0.6}, {"late_att", 0.4}, {"late_def", 1.4}},   // 7 + less chasing, defend late
            {{"mass", 1}, {"mass_t", 160}, {"garrison_hot", 0}, {"econ_gar_r", 4}, {"econ_gar_f", 0.11}, {"late_att", 0.4},
             {"s_chase", 3.5}, {"chase_r", 2}},                                                         // 8 = 2 + 4
            {{"garrison_hot", 0}, {"econ_gar_r", 4}, {"econ_gar_f", 0.11}, {"late_att", 0.4}},         // 9 mobile only (no flag cap)
            {{"mass", 1}, {"mass_t", 160}, {"garrison_hot", 0}, {"econ_gar_r", 4}, {"econ_gar_f", 0.05}, {"econ_gar", 4},
             {"hall_gar", 4}, {"late_att", 0.4}},                                                       // 10 = 2, even thinner garrisons
            {{"mass", 1}, {"mass_t", 160}, {"tg", 1}},                                                 // 11 + ENG threat garrison (enemy W near + 1)
            {{"mass", 1}, {"mass_t", 160}, {"tg", 2}, {"tg_r", 5}},                                    // 12 + ENG and HALL threat garrison, wider
            {{"mass", 1}, {"mass_t", 160}, {"tg", 1}, {"garrison_hot", 0}, {"late_att", 0.4}},         // 13 = 11 + mobile rest
            {{"tg", 1}},                                                                               // 14 ENG threat garrison only
            {{"pred_model", 0.53}},                                                                    // 15 PLACEBO (a7 0.52): chance baseline
        },
        {       // FLAG
            {},
            {{"s_chase", 3.5}, {"chase_r", 2}},                                                         // 1 hunt flags
            {{"f_cap_mid", 6}, {"f_cap_late", 5}},                                                      // 2 match expansion
        },
        {       // TURTLE
            {},
            {{"f_cap_mid", 6}, {"f_cap_late", 5}, {"econ_gar", 4}, {"hall_gar", 4}},                   // 1 out-expand
        },
        {       // RAIDER
            {},
            {{"keyguard", 3}, {"garrison_hot", 2}, {"econ_gar", 9}, {"hall_gar", 9}},                  // 1 guard
        },
    };
    return T;
}
// rollout pool style models (ad_opp), on top of P0
inline const std::vector<OverList>& ad_models() {
    static const std::vector<OverList> M = {
        {},
        {{"f_cap_early", 4}, {"f_cap_mid", 3}, {"f_cap_late", 3}, {"early_turn", 14}, {"s_enemyb", 0.9}, {"s_chase", 3.5},
         {"late_att", 1.0}, {"econ_gar", 5}, {"hall_gar", 5}, {"eng_gain", 80.0}, {"eng_deny", 45.0}, {"mass", 0}},   // MASS
        {{"f_cap_early", 9}, {"f_cap_mid", 6}, {"f_cap_late", 6}},                                                    // FLAG
        {{"econ_gar", 12}, {"hall_gar", 12}, {"s_enemyb", 0.1}, {"s_chase", 1.5}, {"late_att", 0.3}},                  // TURTLE
        {{"s_enemyb", 0.9}, {"s_chase", 4.0}, {"late_att", 1.5}, {"econ_gar", 3}, {"hall_gar", 3}},                    // RAIDER
    };
    return M;
}

// classification of one observation (0 = none)
inline int ad_classify(const AdaptSP& A, const p::View& view, const p::Init& init) {
    const int t = view.turn;
    int eF = 0, eW = 0, mF = 0, mW = 0, eWh = 0;
    const auto mb = init.base(), ob = init.opp_base();
    for (const auto& u : view.units) {
        if (u.kind.empty()) continue;
        const char k = u.kind[0];
        if (u.team == init.team) {
            if (k == 'F') mF += u.count;
            else if (k == 'W') mW += u.count;
        } else {
            if (k == 'F') eF += u.count;
            else if (k == 'W') {
                eW += u.count;
                const int dm = std::abs(u.x - mb.first) + std::abs(u.y - mb.second);
                const int dop = std::abs(u.x - ob.first) + std::abs(u.y - ob.second);
                if (dm < dop) eWh += u.count;
            }
        }
    }
    const int st = int(A.ad_st);   // enabled styles: bit 0 MASS, 1 FLAG, 2 TURTLE, 3 RAIDER
    if (A.ad_det == 2) {   // track open's detector (relayed 02:45): enemy W >= 3 and enemy F <= 4 on turns 2-6
        if ((st & 1) && t >= 2 && t <= 6 && eW >= 3 && eF <= 4) return AD_MASS;
    } else if (A.ad_det == 3) {   // either detector
        if ((st & 1) && ((t >= 2 && t <= 6 && eW >= 3 && eF <= 4) ||
                         (t >= A.ad_m0 && t <= A.ad_mt && eF <= A.ad_mf && eF < mF && eW >= mW + A.ad_mw))) return AD_MASS;
    } else if ((st & 1) && t >= A.ad_m0 && t <= A.ad_mt && eF <= A.ad_mf && eF < mF && eW >= mW + A.ad_mw) return AD_MASS;
    if ((st & 2) && t >= 4 && t <= 30 && eF >= std::max(int(A.ad_ff), mF + 2)) return AD_FLAG;
    if ((st & 8) && t >= 8 && t <= 40 && eW >= 8 && eWh * 10 >= eW * 6) return AD_RAIDER;
    if ((st & 4) && t >= 25 && t <= 60 && eW >= 10 && eWh * 10 <= eW && eF <= mF) return AD_TURTLE;
    return AD_NONE;
}

template <class B>
void ad_pool_add(B& bot, int style) {
    auto& XS = bot.XS;
    AdaptState& S = bot.ADS;
    if (!XS.inited || XS.m_par.empty() || XS.err.size() != XS.m_par.size() || XS.gopp.size() != XS.m_par.size()) return;
    Params q = S.P0;
    if (style > 0 && style < int(ad_models().size())) pol_over(q, ad_models()[size_t(style)]);
    size_t best = 0;
    for (size_t i = 1; i < XS.err.size(); i++)
        if (XS.err[i] < XS.err[best]) best = i;
    if (S.slot < 0) {
        S.slot = int(XS.m_par.size());
        XS.pool.push_back(14);
        XS.m_par.push_back(q);
        XS.gopp.push_back(Memory{});
        XS.err.push_back(std::max(0.0, XS.err[best] - 1e-3));
        if (XS.has_pred && XS.pred.size() + 1 == XS.m_par.size()) XS.pred.push_back(XS.pred[best]);
    } else {
        XS.m_par[size_t(S.slot)] = q;
    }
}

template <class B>
void ad_switch(B& bot, int style, int turn) {
    AdaptState& S = bot.ADS;
    const AdaptSP& A = bot.AD;
    S.style = style;
    S.sw_turn = turn;
    if (A.ad_shadow != 0) {   // detection only: play stays exactly a7 (used to find the games a profile can change)
        if (A.ad_dbg != 0) std::fprintf(stderr, "AD t=%d style=%s shadow\n", turn, ad_name(style));
        return;
    }
    const double pidx[AD_NSTYLE] = {0, A.ad_pm, A.ad_pf, A.ad_pt, A.ad_pr};
    const auto& T = ad_profiles();
    Params q = S.P0;
    const int pi = int(pidx[style]);
    if (style > 0 && style < int(T.size()) && pi > 0 && pi < int(T[size_t(style)].size())) pol_over(q, T[size_t(style)][size_t(pi)]);
    bot.P = q;
    bot.cache_ok = false;
    bot.XS.built = false;
    if (A.ad_opp != 0) ad_pool_add(bot, style);
    if (A.ad_dbg != 0) std::fprintf(stderr, "AD t=%d style=%s prof=%d\n", turn, ad_name(style), pi);
}

// called by Bot::decide before the search (ad=1)
template <class B>
void adapt_step(B& bot, const p::View& view, const p::Init& init) {
    AdaptState& S = bot.ADS;
    const AdaptSP& A = bot.AD;
    if (!S.p0) {
        S.P0 = bot.P;
        S.p0 = true;
    }
    if (A.ad_dbg != 0 && view.turn == 159) std::fprintf(stderr, "AD end style=%s sw=%d\n", ad_name(S.style), S.sw_turn);
    if (S.style != AD_NONE) return;   // latched
    if (A.ad_force > 0) {
        if (view.turn >= A.ad_ft) ad_switch(bot, std::min(int(A.ad_force), AD_NSTYLE - 1), view.turn);
        return;
    }
    const int c = ad_classify(A, view, init);
    if (c == S.cand) S.cnt++;
    else {
        S.cand = c;
        S.cnt = 1;
    }
    if (c != AD_NONE && S.cnt >= int(A.ad_h)) ad_switch(bot, c, view.turn);
}

}  // namespace srch
}  // namespace a4
