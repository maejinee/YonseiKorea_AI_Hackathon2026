#define A4_DEFAULT_SPEC "xs=2&op_nopp=4&fp=0&sc=1&sc_cset=3&roll_ncand=32&sc_mset=1&sc_hba=1&roll_opp=4&roll_any=1&roll_order=1&roll_prune=2&roll_opp=2&roll_h=8&roll_budget=0.18&s_enemyb=0.9&f_cap_early=4&f_cap_mid=4&f_cap_late=4&danger_mult=0.3&op_set=7&op_mode=0&op_nopp=2&egk=6"
// claude5: claude4 + 맵 맞춤 오프닝 계획(op_set=7, pl_*) + 종반 경비(egk). a4 (C++): exact port of strategies/bots/a4fC.py (base policy B+fp, first-turn opening search, rollout
// policy switching). Kit submission entry; build: c++ -std=c++20 -O2 -I <root> main.cpp
#include "cpp/bots/a4/entry.hpp"

#ifndef A4_DEFAULT_SPEC
#define A4_DEFAULT_SPEC ""
#endif

int main(int argc, char** argv) { return a4::entry(argc, argv, A4_DEFAULT_SPEC); }
