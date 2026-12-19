// cpp/bots/a4/params_list.hpp — every tunable of strategies/bots/a4_base3.py with its exact Python default.
// GENERATED from the Python tables: column 2 = a4_base3.P as the module leaves it (after its module-level
// P.update lines: ours26 values, trap=1, cc_flag=1, op block); column 3 = the raw literal P before those
// updates (= a1.py / a2.py table for every key they have; switches they lack are 0 = off).
// X(name, a4_base3 default, raw a1/a2 default)
#pragma once
#include "cpp/bots/a4/gar.hpp"   // a9 gar: A4_GAR_PARAMS (threat-based econ garrisons, default off = a7)
#include "cpp/bots/a4/fight.hpp"   // a9 fight: A4_FIGHT_PARAMS (combat tactics fi_*, default off = a7)
#include "cpp/bots/a4/fsafe.hpp"   // a9 fsafe: A4_FSAFE_PARAMS (flag survival fs_*, default off = a7)
#include "cpp/bots/a4/converge.hpp"   // a9 converge: A4_CV_PARAMS + cv::Mem (pre-emptive reinforcement cv_*, default off = a7)
#include "cpp/bots/a4/c5port.hpp"   // c5port: A4_C5_PARAMS (claude5 plan pl_* / st_* / egk / c5_ops, default off = a7)
#include "cpp/bots/a4/csp_claim.hpp"   // csp-claim: A4_CL_PARAMS (C3 flag assignment / C5 opening schedule cl_*, default off = a8)
#include "cpp/bots/a4/csp_def.hpp"   // csp-def: A4_CSD_PARAMS + csd::Mem (C1 multi-front triage csd_*, default off = a8)
#include "cpp/bots/a4/csp_end.hpp"   // csp-end: A4_CE_PARAMS (C2 endgame hold / take plan ce_*, default off = a8)
#define A4_PARAM_LIST(X) \
    X(f_cap_early, 7, 6) \
    X(f_cap_mid, 4, 4) \
    X(f_cap_late, 4, 3) \
    X(early_turn, 21, 25) \
    X(late_turn, 120, 120) \
    X(garrison, 1, 1) \
    X(garrison_hot, 1, 2) \
    X(gar_r, 5, 5) \
    X(gar_md, 8, 8) \
    X(econ_gar, 7, 8) \
    X(hall_gar, 7, 8) \
    X(econ_gar_r, 5, 6) \
    X(econ_gar_f, 0.16, 0.12) \
    X(danger_mult, 0.46, 0.3) \
    X(danger_k, 0.3, 0.3) \
    X(dng_r, 3, 3) \
    X(race_lose_mult, 0.79, 0.6) \
    X(t_off, 2.0, 2.0) \
    X(t_pow, 1.0, 1.0) \
    X(bold, 0.99, 1.0) \
    X(bold_add, 0, 0) \
    X(flag_joint, 1, 1) \
    X(flag_hold, 1, 1) \
    X(bold_tgt, 1.0, 1.0) \
    X(hold2, 0.0, 0.0) \
    X(final_rush, 1, 0) \
    X(esc_mult, 0.75, 1.0) \
    X(guard_mode, 1, 1) \
    X(guard_far, 0.0, 0.0) \
    X(guard_tf, 2, 4) \
    X(s_sup, 0.84, 0.8) \
    X(s_sup_r, 2, 2) \
    X(staging, 1, 1) \
    X(s_chase, 2.62, 2.0) \
    X(chase_r, 1, 1) \
    X(s_enemyb, 0.24, 0.25) \
    X(staging_b, 0, 0) \
    X(s_own_mode, 1, 1) \
    X(s_own, 0.36, 0.5) \
    X(ahead_margin, 6, 6) \
    X(leftover, 0, 0) \
    X(tele, 1, 1) \
    X(tele_save, 3, 3) \
    X(pred_model, 0.52, 0.0) \
    X(fpath, 0.0, 0.0) \
    X(adapt, 0, 0) \
    X(late_n, 40, 40) \
    X(late_att, 0.5, 1.0) \
    X(late_def, 1.09, 1.0) \
    X(eng_gain, 57.67, 50.0) \
    X(eng_deny, 32.23, 35.0) \
    X(hall_gain, 16.76, 8.0) \
    X(depot_gain, 2.66, 2.5) \
    X(econ_win, 60.0, 60.0) \
    X(keep_s, 2.0, 2.0) \
    X(sym, 1, 0) \
    X(endgame, 1, 0) \
    X(keyguard, 2, 0) \
    X(kg_tf, 2, 3) \
    X(kg_r, 3, 3) \
    X(kg_h, 5, 5) \
    X(lbattle, 0, 0) \
    X(lb_lam, 1.0, 1.0) \
    X(lb_fv, 6.0, 6.0) \
    X(lb_sweeps, 2, 2) \
    X(lb_chunk, 6, 6) \
    X(lb_budget, 0.015, 0.015) \
    X(lb_gate, 0.0, 0.0) \
    X(lb_debug, 0, 0) \
    X(sent, 0, 0) \
    X(sent_h, 7, 7) \
    X(sent_er, 2, 2) \
    X(sent_slack, 0, 0) \
    X(sent_min, 0, 0) \
    X(sent_t, 40, 40) \
    X(sent_min_k, 1, 1) \
    X(hold_r, 1, 1) \
    X(hold0, 0, 0) \
    X(icpt, 0, 0) \
    X(trap, 1, 0) \
    X(trap_m, 0, 0) \
    X(trap_hold, 0, 0) \
    X(trap_budget, 0.03, 0.03) \
    X(etrap, 0, 0) \
    X(prior2, 0, 0) \
    X(cc_val, 0, 0) \
    X(cc_kg, 0, 0) \
    X(cc_flag, 1, 0) \
    X(cc_win, 3, 3) \
    X(cc_debug, 0, 0) \
    X(cc_flagn, 0, 0) \
    X(cc_budget, 0.04, 0.04) \
    X(gd, 0, 0) \
    X(gd_tf, 4, 4) \
    X(gd_r, 2, 2) \
    X(gd_min, 3, 3) \
    X(gd_pull, 4, 4) \
    X(gd_budget, 0.03, 0.03) \
    X(gd_after, 0, 0) \
    X(blotto, 0, 0) \
    X(bl_lam, 1.0, 1.0) \
    X(bl_fv, 8.0, 8.0) \
    X(bl_eps, 0.05, 0.05) \
    X(bl_gate, 1, 1) \
    X(bl_budget, 0.12, 0.12) \
    X(bl_max, 12, 12) \
    X(bl_debug, 0, 0) \
    X(bl_resc_v, 8.0, 8.0) \
    X(bl_relax, 0, 0) \
    X(mf, 0, 0) \
    X(mf_budget, 0.02, 0.02) \
    X(mf_debug, 0, 0) \
    X(mf_max, 5, 5) \
    X(mf_blk, 0.005, 0.005) \
    X(dd, 0, 0) \
    X(lvl, 0, 0) \
    X(fp, 0, 0) \
    X(fp_r, 3, 3) \
    X(fp_k, 0.5, 0.5) \
    X(fp_th, 0, 0) \
    X(fp_on, 1, 1) \
    X(fp_budget, 0.04, 0.04) \
    X(fp_adj, 0, 0) \
    X(fp_rf, 0, 0) \
    X(fp_debug, 0, 0) \
    X(fp_dry, 0, 0) \
    X(op, 0, 0) \
    X(op_T, 30, 30) \
    X(op_H, 30, 30) \
    X(op_set, 4, 0) \
    X(op_nopp, 3, 3) \
    X(op_mode, 1, 1) \
    X(op_rule, 0.5, 0.5) \
    X(op_margin, 0.1, 0.1) \
    X(op_avg, 1, 1) \
    X(op_budget, 1.5, 2.0) \
    X(op_partial, 1, 1) \
    X(op_force, -1, -1) \
    X(op_debug, 0, 0) \
    X(hq, 0, 0) \
    X(hq_gain, 8.0, 8.0) \
    X(hq_deny, 8.0, 8.0) \
    X(hq_keep, 0.0, 0.0) \
    X(hq_tie, 1, 1) \
    X(hq_r, 5, 5) \
    X(hq_t, 160, 160) \
    X(es, 0, 0) \
    X(es_h, 5, 5) \
    X(es_x, 1, 1) \
    X(fd_t, 12, 12) \
    X(fd_m, 4, 4) \
    X(fd_c, 2, 2) \
    X(tg, 0, 0) \
    X(tg_r, 4, 4) \
    X(vf_eng, 1.0, 1.0) \
    X(ev, 0, 0) \
    X(mass, 0, 0) \
    X(mass_t, 30, 30) \
    X(mass_m, 1, 1) \
    X(mass_add, 1, 1) \
    X(mass_min, 3, 3) \
    X(mass_k, 0, 0) \
    X(mass_opp, 0, 0) \
    X(op_mass, 0, 0) \
    A4_GAR_PARAMS(X) \
    A4_FIGHT_PARAMS(X) \
    A4_FSAFE_PARAMS(X) \
    A4_CV_PARAMS(X) \
    A4_C5_PARAMS(X) \
    A4_CL_PARAMS(X) \
    A4_CSD_PARAMS(X) \
    A4_CE_PARAMS(X) \
    X(ef, 0, 0) \
    X(ef_n, 1, 1) \
    X(ef_r, 6, 6) \
    X(gf, 0, 0)       /* claude8 일반 바닥 경비 gf / gf_v / gf_R / gf_cap / gf_r */ \
    X(gf_v, 0, 0) \
    X(gf_R, 6, 6) \
    X(gf_cap, 8, 8) \
    X(gf_r, 3, 3) \
    X(ec, 0, 0)       /* claude7 hn/ec port (default off = a9): flag escort ec / ec_n / ec_r / ec_th */ \
    X(ec_n, 4, 4) \
    X(ec_r, 3, 3) \
    X(ec_th, 3, 3) \
    X(hn, 0, 0)       /* claude7 hn/ec port (default off = a9): pack hunt hn / hn_t0 / hn_r / hn_k / hn_max */ \
    X(hn_t0, 8, 8) \
    X(hn_r, 4, 4) \
    X(hn_k, 2, 2) \
    X(hn_max, 12, 12) \
    X(pl_r1, 0, 0)    /* claude6 route opening port (default off = a9): route plan pl_r1..4 (= cell + 1) / pl_rg (c5port.hpp prep) */ \
    X(pl_r2, 0, 0) \
    X(pl_r3, 0, 0) \
    X(pl_r4, 0, 0) \
    X(pl_rg, 0, 0) \
    X(dfp, 0, 0)       /* def-picket dfp (default off = a11; NOT dp = srv2 deepening): reactive picket on home ENG/HALL before ec/hn; flag within dfp_R -> eW_within(a)+1+dfp_m from W within a, all-or-nothing */ \
    X(dfp_R, 4, 4) \
    X(dfp_m, 0, 0) \
    X(dfp_cap, 6, 6)   /* per-building need cap and per-turn total cap */ \
    X(dfp_far, 0, 0)   /* only cells with D(base, cell) >= dfp_far (0 = all home) */ \
    X(dfp_tie, 0, 0)   /* 1 = tie-margin mode: only cells already holding our W, deficit <= dfp_tk, no dfp_cap */ \
    X(dfp_tk, 3, 3) \
    X(dfp_esc, -1, -1) /* >= 0: only enemy flags with eW_within(flag, 2) <= dfp_esc trigger (light raids) */ \
    X(dfp_typ, 0, 0)   /* 31 final: 0 = home ENG and HALL (def-picket), 1 = home ENG only */ \
    /* end */

