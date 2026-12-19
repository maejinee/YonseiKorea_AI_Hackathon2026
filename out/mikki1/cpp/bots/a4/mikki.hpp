// mikki: 정찰병 미끼("양치기 소년"). claude4 정책은 정찰병을 모르므로, 결정 전에 정찰병 몫의 자원을 떼어 두고
// 결정 뒤 정찰병 생산·이동 명령을 덧붙인다. 정찰병은 적 전투병과 거리 2 이상만 유지하면 잡히지 않는다
// (전투는 같은 칸에 겹칠 때만, 전투병 이동 1 < 정찰병 이동 2). 적 전투병 2~3칸 앞에서 우리 깃발병·건물과
// 먼 쪽(구석)으로 끌고 다닌다. spec 키는 mk_ 접두사.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <deque>
#include <string>
#include <vector>

#include "cpp/core/protocol.hpp"

namespace a4 {

struct Mikki {
    double on = 1, t0 = 4, n = 1, tot = 3, tend = 110, minres = 3;
    double lure = 3.0, away = 0.6, corner = 0.25, escape = 0.4, reveal = 0.3;
    int spawned = 0;
    bool spawn_now = false, ready = false;
    int Wd = 0, Hd = 0;
    std::vector<std::vector<int>> D;   // D[a][b]: 장애물 고려 최단거리 (도달 불가 = 999)
    const p::Init* in = nullptr;

    bool set(const std::string& k, double x) {
        if (k == "mk") on = x;
        else if (k == "mk_t0") t0 = x;
        else if (k == "mk_n") n = x;
        else if (k == "mk_tot") tot = x;
        else if (k == "mk_tend") tend = x;
        else if (k == "mk_minres") minres = x;
        else if (k == "mk_lure") lure = x;
        else if (k == "mk_away") away = x;
        else if (k == "mk_corner") corner = x;
        else if (k == "mk_escape") escape = x;
        else if (k == "mk_reveal") reveal = x;
        else return false;
        return true;
    }
    void apply(const std::string& spec) {
        size_t i = 0;
        while (i <= spec.size()) {
            size_t j = spec.find('&', i);
            if (j == std::string::npos) j = spec.size();
            std::string part = spec.substr(i, j - i);
            i = j + 1;
            size_t e = part.find('=');
            if (e == std::string::npos) continue;
            set(part.substr(0, e), std::strtod(part.substr(e + 1).c_str(), nullptr));
        }
    }

    int id(int x, int y) const { return y * Wd + x; }
    void init(const p::Init& ini) {
        in = &ini;
        Wd = ini.width; Hd = ini.height;
        int N = Wd * Hd;
        D.assign(N, std::vector<int>(N, 999));
        for (int s = 0; s < N; s++) {
            if (!ini.passable(s % Wd, s / Wd)) continue;
            std::deque<int> q{s};
            D[s][s] = 0;
            while (!q.empty()) {
                int c = q.front(); q.pop_front();
                static const int dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
                for (int k = 0; k < 4; k++) {
                    int x = c % Wd + dx[k], y = c / Wd + dy[k];
                    if (!ini.passable(x, y)) continue;
                    int t = id(x, y);
                    if (D[s][t] != 999) continue;
                    D[s][t] = D[s][c] + 1;
                    q.push_back(t);
                }
            }
        }
        ready = true;
    }

    // 결정 전: 이번 턴 정찰병을 뽑을지 정하고, 뽑는다면 정책에 넘길 자원에서 2를 뺀다.
    void pre(p::View& v) {
        spawn_now = false;
        if (on == 0 || !ready) return;
        int myS = 0;
        for (auto& u : v.units) if (u.team == v.team && u.kind == "S") myS += u.count;
        if (v.turn >= t0 && v.turn <= tend && myS < n && spawned < tot && v.my_resource >= 2 + minres) {
            spawn_now = true;
            v.my_resource -= 2;
        }
    }

    // 결정 뒤: 정찰병 생산과 이동 명령을 덧붙인다.
    void post(const p::View& v, std::vector<std::string>& cmds) {
        if (on == 0 || !ready) return;
        if (spawn_now) { cmds.push_back(p::spawn("S", 1)); spawned++; }
        const std::string& me = v.team;
        const int N = Wd * Hd;
        // 적 전투병이 이번 턴 도달할 수 있는 칸
        std::vector<int> danger(N, 0);
        auto mark = [&](int c, int w) {
            danger[c] += w;
            static const int dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
            for (int k = 0; k < 4; k++) {
                int x = c % Wd + dx[k], y = c / Wd + dy[k];
                if (in->passable(x, y)) danger[id(x, y)] += w;
            }
        };
        std::vector<std::pair<int, int>> ew;   // (cell, count)
        std::vector<int> assets;
        for (auto& u : v.units) {
            if (u.team != me && u.kind == "W") { ew.push_back({id(u.x, u.y), u.count}); mark(id(u.x, u.y), u.count); }
            if (u.team == me && u.kind == "F") assets.push_back(id(u.x, u.y));
        }
        auto ob = in->opp_base(); auto mb = in->base();
        if (v.opp_resource >= 2) mark(id(ob.first, ob.second), 1);
        assets.push_back(id(mb.first, mb.second));
        std::vector<int> op_st;
        bool op_w_on_st = false;
        for (auto& b : v.buildings) {
            int c = id(b.x, b.y);
            if (b.owner == me) assets.push_back(c);
            else if (b.owner == v.opp) {
                if (b.type == "HOSPITAL" && v.opp_resource >= 2) mark(c, 1);
                if (b.type == "STATION") op_st.push_back(c);
            }
        }
        for (auto& e : ew) for (int s : op_st) if (e.first == s) op_w_on_st = true;
        if (op_st.size() >= 2 && op_w_on_st) for (int s : op_st) danger[s] += 1;
        auto distA = [&](int c) { int m = 99; for (int a : assets) m = std::min(m, D[a][c]); return m; };
        // 위협 가중치: 우리 자산에 가까운 적 전투병 무리일수록 끌어낼 가치가 크다
        std::vector<double> thr(ew.size());
        for (size_t i = 0; i < ew.size(); i++) thr[i] = ew[i].second * (1.0 + 3.0 / (1.0 + distA(ew[i].first)));
        // 끌어낼 목표: 위협이 가장 큰 적 전투병 무리
        int tgt = -1;
        for (size_t i = 0; i < ew.size(); i++) if (tgt < 0 || thr[i] > thr[tgt]) tgt = int(i);
        bool approach = false;   // 정찰병마다 아래에서 설정
        auto score = [&](int c) -> double {
            if (danger[c] > 0) return -1000.0 - 10.0 * danger[c];
            if (approach) {
                // 접근 단계: 목표 무리에게 2칸까지 곧장 다가간다(위험 칸 제외)
                int d = D[c][ew[tgt].first];
                return -std::abs(d - 2) * 3.0 + 0.1 * std::min(distA(c), 8);
            }
            double s = 0, tw = 1e-9, lu = 0;
            for (size_t i = 0; i < ew.size(); i++) {
                int d = D[c][ew[i].first];
                // 2~3칸: 적이 쫓아오기 좋은 거리. 멀면 약하게 끌려가서 위협 무리 쪽으로 다가간다
                double g = d == 2 ? 1.0 : d == 3 ? 0.85 : d >= 999 ? 0.0 : 0.6 * 3.0 / d;
                lu += thr[i] * g;
                tw += thr[i];
            }
            s += lure * 4.0 * lu / tw;
            s += away * std::min(distA(c), 8);
            int cx = c % Wd, cy = c / Wd;
            s += corner * (std::abs(cx - Wd / 2) + std::abs(cy - Hd / 2));
            // 다음 턴 도망칠 곳: 두 칸 안에서 모든 적 전투병과 3칸 이상 떨어진 칸 수
            int esc = 0;
            for (int t = 0; t < N; t++) {
                if (D[c][t] > 2) continue;
                bool ok = true;
                for (auto& e : ew) if (D[t][e.first] < 3) { ok = false; break; }
                esc += ok;
            }
            s += escape * std::min(esc, 6);
            // 점수 미공개 건물 공개(체비쇼프 2)
            for (auto& b : v.buildings)
                if (b.score < 0 && std::max(std::abs(b.x - cx), std::abs(b.y - cy)) <= 2) s += reveal;
            if (ew.empty()) s -= 0.2 * D[c][id(Wd / 2, Hd / 2)];
            return s;
        };
        static const char* dn[4] = {"U", "D", "L", "R"};
        static const int dx[4] = {0, 0, -1, 1}, dy[4] = {-1, 1, 0, 0};
        for (auto& u : v.units) {
            if (u.team != me || u.kind != "S") continue;
            int s0 = id(u.x, u.y);
            approach = false;
            if (tgt >= 0) {
                int dmin = 999;
                for (auto& e : ew) dmin = std::min(dmin, D[s0][e.first]);
                approach = dmin > 4;
            }
            double best = score(s0);
            std::string cmd;
            for (int a = 0; a < 4; a++) {
                int x1 = u.x + dx[a], y1 = u.y + dy[a];
                if (!in->passable(x1, y1)) continue;
                double s1 = score(id(x1, y1));
                if (s1 > best + 1e-9) { best = s1; cmd = p::move(u.x, u.y, "S", u.count, dn[a]); }
                for (int b = 0; b < 4; b++) {
                    int x2 = x1 + dx[b], y2 = y1 + dy[b];
                    if (!in->passable(x2, y2) || (x2 == u.x && y2 == u.y)) continue;
                    double s2 = score(id(x2, y2));
                    if (s2 > best + 1e-9) { best = s2; cmd = p::move2(u.x, u.y, u.count, dn[a], dn[b]); }
                }
            }
            if (!cmd.empty()) cmds.push_back(cmd);
            if (std::getenv("A4_ERRFILE"))
                std::fprintf(stderr, "MK team=%s turn=%d S=(%d,%d) best=%.2f cmd=%s nW=%zu\n", me.c_str(), v.turn, u.x,
                             u.y, best, cmd.c_str(), ew.size());
        }
    }
};

}  // namespace a4
