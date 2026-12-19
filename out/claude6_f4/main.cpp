#define A4_DEFAULT_SPEC "xs=2&op_nopp=4&fp=0&sc=1&sc_cset=3&roll_ncand=32&sc_mset=1&sc_hba=1&roll_any=1&roll_order=1&roll_prune=2&roll_opp=2&roll_h=8&roll_budget=0.18&s_enemyb=0.9&f_cap_early=6&garrison_hot=0&econ_gar_r=4&econ_gar_f=0.11&late_att=0.4&fi_cand=1&roll_ncand=42&mp_tg=1&mp_td=1&gar=3&op_set=9&op_mode=0&op_nopp=2&op_H=45&egk=6&f_cap_early=4&f_cap_mid=4&f_cap_late=4"
// claude6_f4: claude6 + 깃발병 상한 4/4/4 (실전 확인용). claude6: a8 + 맵 경로 계획 탐색(op_set=9, 45턴 평가, 부분 선택) + 종반 경비(egk). a4 (C++): exact port of strategies/bots/a4fC.py (base policy B+fp, first-turn opening search, rollout
// policy switching). Kit submission entry; build: c++ -std=c++20 -O2 -I <root> main.cpp
#include "cpp/bots/a4/entry.hpp"
#include "cpp/bots/a4/fast_alloc.hpp"   // perf (a8_perf): replaces global operator new/delete (single-threaded submission only)

#ifndef A4_DEFAULT_SPEC
#define A4_DEFAULT_SPEC ""
#endif

int main(int argc, char** argv) { return a4::entry(argc, argv, A4_DEFAULT_SPEC); }
