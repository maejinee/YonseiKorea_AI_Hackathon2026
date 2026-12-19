// a4 submission entry: stdin/stdout protocol loop around a4::Bot (opening search + rollout over the base policy).
// Spec overrides ("k=v&k=v", same keys as the Python P dict plus xs=<preset>) come from, in order:
// the compiled default spec, the A4_SPEC environment variable, argv[1].
#pragma once
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>
#include <fcntl.h>
#include <unistd.h>

#include "cpp/bots/a4/search.hpp"
#include "cpp/bots/a4/mikki.hpp"

namespace a4 {

inline bool entry_read_block(std::istream& in, std::vector<std::string>& lines) {
    lines.clear();
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line == "END") return true;
        lines.push_back(line);
    }
    return false;
}

inline int entry(int argc, char** argv, const char* default_spec) {
    // claude4: 로컬 진단용. A4_ERRFILE 이 있을 때만 stderr 를 파일로 돌린다(대회 서버에는 없음)
    if (const char* ef = std::getenv("A4_ERRFILE")) { int fd = open(ef, O_WRONLY | O_CREAT | O_APPEND, 0644); if (fd >= 0) dup2(fd, 2); }
    std::ios::sync_with_stdio(false);
    // The base policy's wall-clock guards (trap/cc/gd/mf/mf_blk/bl/fp budgets, 5-120 ms) protect slow Python;
    // a C++ decision takes ~0.05 ms, so here they could only fire on an OS preemption and make the move
    // load-dependent. Off by default in the submission (= relaxed Python exactly); spec pguard=1 turns them on.
    // The rollout (roll_budget 0.15 s) and opening (op_budget 1.5 s) guards stay on.
    a4::clock_guards = false;
    Bot bot;
    if (default_spec && *default_spec) bot.apply(default_spec);
    if (const char* e = std::getenv("A4_SPEC")) bot.apply(e);
    if (argc > 1) bot.apply(argv[1]);
    Mikki mk;   // mikki1: 정찰병 미끼
    if (default_spec && *default_spec) mk.apply(default_spec);
    if (const char* e = std::getenv("A4_SPEC")) mk.apply(e);
    if (argc > 1) mk.apply(argv[1]);
    const bool timing = std::getenv("A4_TIMING") != nullptr;
    std::vector<std::string> lines;
    if (!entry_read_block(std::cin, lines)) return 0;
    p::Init init;
    try {
        init = p::parse_init(lines);
    } catch (const std::exception& e) {
        std::cerr << "a4: init parse error: " << e.what() << '\n';
        return 1;
    }
    mk.init(init);
    std::string out;
    while (entry_read_block(std::cin, lines)) {
        std::vector<std::string> cmds;
        try {
            p::View view = p::parse_turn(lines, init);
            mk.pre(view);
            cmds = bot.decide(view, init);
            mk.post(view, cmds);
            if (timing) std::cerr << "a4 turn " << view.turn << " ms " << bot.last_ms << '\n';
        } catch (const std::exception& e) {
            std::cerr << "a4: decide error: " << e.what() << '\n';
            cmds.clear();
        } catch (...) {
            cmds.clear();
        }
        out.clear();
        for (auto& c : cmds) {
            out += c;
            out += '\n';
        }
        out += "END\n";
        std::cout << out;
        std::cout.flush();
    }
    if (std::getenv("A4_STATS"))
        std::cerr << "a4 stats: rollouts=" << bot.st_turns << " switch=" << bot.st_switch << " abort=" << bot.st_abort
                  << " exc=" << bot.st_exc << " op_idx=" << bot.os_idx << " op_abort=" << bot.os_abort
                  << " op_ms=" << bot.os_ms << '\n';
    return 0;
}

}  // namespace a4
