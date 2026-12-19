#define A4_DEFAULT_SPEC "xs=2&op_nopp=4&fp=0&sc=1&sc_cset=3&roll_ncand=32&sc_mset=1&sc_hba=1&roll_any=1&roll_order=1&roll_prune=2&roll_opp=2&roll_h=8&roll_budget=0.18&s_enemyb=0.9&f_cap_early=6&garrison_hot=0&econ_gar_r=4&econ_gar_f=0.11&late_att=0.4&fi_cand=1&roll_ncand=42&mp_tg=1&mp_td=1&gar=3&cl_cand=6&roll_ncand=42&cl_op=1&cl_lam=2&hn=1&ec=1&op_set=9&op_mode=0&op_nopp=2&op_H=45&roll_budget=0.15&dfp=1&dfp_R=8&dfp_far=8&dfp_typ=1&roll_budget=0.165&ef=1"
// a12 = a11 (F3s) + home-ENG picket (dfp=1&dfp_R=8&dfp_far=8&dfp_typ=1, strategies/31 "본진 공학관 경계"). F3s = F3 + roll_budget=0.15 (server response-time margin, strategies/30 "속도 안전"). f3 = a10 + claude6 turn-1 route opening (op_set=9). a10 = a9 + claude7 flag escort (ec) + pack hunt (hn). a4 (C++): exact port of strategies/bots/a4fC.py (base policy B+fp, first-turn opening search, rollout
// policy switching). Kit submission entry; build: c++ -std=c++20 -O2 -I <root> main.cpp
// claude8: a12 + 학생회관 바닥 경비(ef=1) + 계산 시간 0.165초. 일반 바닥 경비(gf)는 코드만 있고 꺼져 있음.
#include "cpp/bots/a4/entry.hpp"
#include "cpp/bots/a4/fast_alloc.hpp"   // perf: replaces global operator new/delete (single-threaded submission only)

#ifndef A4_DEFAULT_SPEC
#define A4_DEFAULT_SPEC ""
#endif

int main(int argc, char** argv) { return a4::entry(argc, argv, A4_DEFAULT_SPEC); }
