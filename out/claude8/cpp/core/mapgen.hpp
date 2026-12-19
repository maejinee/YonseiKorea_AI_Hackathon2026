// cpp/core/mapgen.hpp — exact C++ port of kit/mapgen/generator.py + rng.py.
// The kit uses its own splitmix64 PRNG (not Python's `random`), so no MT19937 emulation is needed.
// generate(seed) -> eng::Map (terrain with B/H marks, buildings sorted by id, bases, scores).
// initial_state(&map) (engine.hpp) gives kit's to_state/new_game state (resources 10/10, all neutral).
#pragma once
#include "config.hpp"
#include "engine.hpp"
#include <cstdint>
#include <cstdlib>
#include <stdexcept>
#include <string>

namespace mapgen {

struct Rng {
    uint64_t state;
    explicit Rng(int64_t seed) : state((uint64_t)seed) {}   // seed & (2^64-1) (two's complement for negatives)
    uint64_t next() {
        state += 0x9E3779B97F4A7C15ULL;
        uint64_t z = state;
        z = (z ^ (z >> 30)) * 0xBF58476D1CE4E5B9ULL;
        z = (z ^ (z >> 27)) * 0x94D049BB133111EBULL;
        return z ^ (z >> 31);
    }
    int randint(int a, int b) { return a + (int)(next() % (uint64_t)(b - a + 1)); }
};

namespace detail {
struct Builder {
    int64_t seed;
    Rng rng;
    char terrain[eng::H][eng::W];
    bool occupied[eng::CELLS];
    eng::Map m;          // buildings accumulate here in placement order (ids ascending)
    int nb = 0;
    int bases[2][2];
    explicit Builder(int64_t s) : seed(s), rng(s) {
        for (int y = 0; y < eng::H; y++) for (int x = 0; x < eng::W; x++) terrain[y][x] = '.';
        for (int i = 0; i < eng::CELLS; i++) occupied[i] = false;
    }
    static int sym(int v) { return 14 - v; }
    bool occ(int x, int y) const { return occupied[y * eng::W + x]; }
    void add_building(int id, int x, int y, int type, int score) {
        m.bid[nb] = id; m.bx[nb] = x; m.by[nb] = y; m.btype[nb] = (uint8_t)type; m.bscore[nb] = score; nb++;
    }
    void place_plaza() {
        add_building(0, cfg::MG_CENTER_X, cfg::MG_CENTER_Y, eng::PLAZA, cfg::PLAZA_SCORE);
        occupied[cfg::MG_CENTER_Y * eng::W + cfg::MG_CENTER_X] = true;
    }
    void place_bases() {
        for (int a = 0; a < cfg::MAX_PLACE_ATTEMPTS; a++) {
            int bx = rng.randint(cfg::SINCHON_LO, cfg::SINCHON_HI);
            int by = rng.randint(0, eng::H - 1);
            int kx = sym(bx), ky = sym(by);
            if (occ(bx, by) || occ(kx, ky)) continue;
            if (bx == kx && by == ky) continue;
            if (std::abs(bx - kx) + std::abs(by - ky) < cfg::MIN_BASE_DISTANCE) continue;
            bases[0][0] = bx; bases[0][1] = by; bases[1][0] = kx; bases[1][1] = ky;
            occupied[by * eng::W + bx] = true; occupied[ky * eng::W + kx] = true;
            return;
        }
        throw std::runtime_error("base placement failed seed=" + std::to_string(seed));
    }
    int place_pair(int next_id, int type, int lo, int hi, int score, int y_lo, int y_hi) {
        for (int a = 0; a < cfg::MAX_PLACE_ATTEMPTS; a++) {
            int x = rng.randint(lo, hi);
            int y = rng.randint(y_lo, y_hi);
            int px = sym(x), py = sym(y);
            if (x == px && y == py) continue;
            if (occ(x, y) || occ(px, py)) continue;
            add_building(next_id, x, y, type, score);
            add_building(next_id + 1, px, py, type, score);
            occupied[y * eng::W + x] = true; occupied[py * eng::W + px] = true;
            return next_id + 2;
        }
        throw std::runtime_error("building placement failed seed=" + std::to_string(seed));
    }
    void place_building_pairs() {
        static const int SINCHON_TYPES[5] = {eng::HALL, eng::LIBRARY, eng::ENG, eng::HOSPITAL, eng::STATION};
        static const int CENTER_TYPES[3] = {eng::STATION, eng::WATCH, eng::DEPOT};
        int next_id = 1;
        int c_ylo = cfg::CENTRAL_Y_MARGIN, c_yhi = eng::H - 1 - cfg::CENTRAL_Y_MARGIN;
        for (int t : SINCHON_TYPES) {
            int score = rng.randint(cfg::SINCHON_SCORE_LO, cfg::SINCHON_SCORE_HI);
            next_id = place_pair(next_id, t, cfg::SINCHON_LO, cfg::SINCHON_HI, score, 0, eng::H - 1);
        }
        for (int t : CENTER_TYPES) {
            int score = rng.randint(cfg::CENTER_SCORE_LO, cfg::CENTER_SCORE_HI);
            next_id = place_pair(next_id, t, cfg::CENTER_LO, cfg::CENTER_HI, score, c_ylo, c_yhi);
        }
    }
    bool all_connected() const {
        bool seen[eng::CELLS] = {false};
        int q[eng::CELLS], qh = 0, qt = 0;
        int start = cfg::MG_CENTER_Y * eng::W + cfg::MG_CENTER_X;
        seen[start] = true; q[qt++] = start;
        while (qh < qt) {
            int c = q[qh++]; int x = c % eng::W, y = c / eng::W;
            for (int d = 0; d < 4; d++) {
                int nx = x + eng::DX[d], ny = y + eng::DY[d];
                if (nx >= 0 && nx < eng::W && ny >= 0 && ny < eng::H && !seen[ny * eng::W + nx] && terrain[ny][nx] != '#') {
                    seen[ny * eng::W + nx] = true; q[qt++] = ny * eng::W + nx;
                }
            }
        }
        for (int i = 0; i < nb; i++) if (!seen[m.by[i] * eng::W + m.bx[i]]) return false;
        for (int t = 0; t < 2; t++) if (!seen[bases[t][1] * eng::W + bases[t][0]]) return false;
        return true;
    }
    void place_obstacles() {
        int placed = 0;
        for (int a = 0; a < cfg::MAX_PLACE_ATTEMPTS; a++) {
            if (placed >= cfg::OBSTACLE_PAIRS) break;
            int x = rng.randint(0, eng::W - 1);
            int y = rng.randint(0, eng::H - 1);
            int px = sym(x), py = sym(y);
            if (x == px && y == py) continue;
            if (occ(x, y) || occ(px, py)) continue;
            if (terrain[y][x] == '#' || terrain[py][px] == '#') continue;
            terrain[y][x] = '#'; terrain[py][px] = '#';
            if (all_connected()) placed++;
            else { terrain[y][x] = '.'; terrain[py][px] = '.'; }
        }
    }
    eng::Map finalize() {
        for (int i = 0; i < nb; i++) terrain[m.by[i]][m.bx[i]] = 'B';
        for (int t = 0; t < 2; t++) terrain[bases[t][1]][bases[t][0]] = 'H';
        for (int y = 0; y < eng::H; y++) for (int x = 0; x < eng::W; x++) m.terrain[y][x] = terrain[y][x];
        m.nb = nb;
        for (int t = 0; t < 2; t++) { m.base_x[t] = bases[t][0]; m.base_y[t] = bases[t][1]; }
        m.total_turns = cfg::TOTAL_TURNS;
        m.finalize();
        return m;
    }
};
}  // namespace detail

inline eng::Map generate(int64_t seed) {
    detail::Builder b(seed);
    b.place_plaza();
    b.place_bases();
    b.place_building_pairs();
    b.place_obstacles();
    return b.finalize();
}

}  // namespace mapgen
