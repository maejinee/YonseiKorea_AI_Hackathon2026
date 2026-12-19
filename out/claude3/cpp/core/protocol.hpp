// cpp/core/protocol.hpp — namespace p: a superset of cpp_sample/protocol.hpp.
// Same p::Building / p::Unit / p::Init / p::View field names and the same parse/emit behaviour.
// Additions: View::team / View::opp (filled by parse_turn, like Python's view.team / view.opp),
// small helpers (team index, kind index), block I/O on arbitrary streams.
// Standard library only (submission-safe).
#pragma once
#include "generated.hpp"
#include <algorithm>
#include <array>
#include <functional>
#include <iostream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace p {
using namespace std;

struct Building { int id, x, y; string type, owner; int stage = 0, score = -1; };
struct Unit { string team, kind; int x, y, count; };

struct Init {
    int width = 0, height = 0; string team, opp; vector<string> terrain; vector<Building> buildings;
    array<pair<int, int>, 2> bases;
    bool passable(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height && terrain[y][x] != '#'; }
    bool in_bounds(int x, int y) const { return x >= 0 && y >= 0 && x < width && y < height; }
    pair<int, int> base() const { return bases[team == "Y" ? 0 : 1]; }
    pair<int, int> opp_base() const { return bases[team == "Y" ? 1 : 0]; }
};

struct View {
    int turn = 0, my_resource = 0, opp_resource = 0; vector<Unit> units; vector<Building> buildings;
    string team, opp;   // superset: set by parse_turn / eng::view_of (Python View.team / View.opp)
    vector<Unit> my_units(const Init& i, const string& kind) const {
        vector<Unit> out; for (auto& u : units) if (u.team == i.team && u.kind == kind) out.push_back(u); return out;
    }
    const Building* building_at(int x, int y) const { for (auto& b : buildings) if (b.x == x && b.y == y) return &b; return nullptr; }
};

inline int team_index(const string& t) { return t == "Y" ? 0 : 1; }
inline int kind_index(const string& k) { return k == "F" ? 0 : k == "W" ? 1 : 2; }
inline const string& team_name(int t) { static const string n[3] = {"Y", "K", "N"}; return n[t]; }
inline const string& kind_name(int k) { static const string n[3] = {"F", "W", "S"}; return n[k]; }

inline pair<int, int> delta(const string& d) {
    if (d == "U") return {0, -1};
    if (d == "D") return {0, 1};
    if (d == "L") return {-1, 0};
    if (d == "R") return {1, 0};
    throw runtime_error("알 수 없는 방향");
}
inline bool read_block(istream& in, vector<string>& lines) {
    lines.clear(); string line;
    while (getline(in, line)) { if (!line.empty() && line.back() == '\r') line.pop_back(); if (line == contract::END) return true; lines.push_back(line); }
    return false;
}
inline istringstream row(const vector<string>& lines, size_t index) { if (index >= lines.size()) throw runtime_error("입력 행이 부족합니다"); return istringstream(lines[index]); }
inline void require(bool valid) { if (!valid) throw runtime_error("입력 프로토콜 형식이 다릅니다"); }

inline Init parse_init(const vector<string>& lines) {
    Init i; string tag; auto head = row(lines, 0); head >> tag >> i.width >> i.height; require(bool(head) && tag == contract::INIT);
    auto team = row(lines, 1); team >> tag >> i.team; require(bool(team) && tag == contract::TEAM); i.opp = i.team == "Y" ? "K" : "Y";
    size_t index = 2;
    for (int y = 0; y < i.height; y++) { string cells; auto r = row(lines, index++); r >> tag >> cells; require(bool(r) && tag == contract::MAP && int(cells.size()) == i.width); i.terrain.push_back(cells); }
    int count; auto b = row(lines, index++); b >> tag >> count; require(bool(b) && tag == contract::BUILDINGS);
    for (int n = 0; n < count; n++) { Building v; auto r = row(lines, index++); r >> v.id >> v.x >> v.y >> v.type; require(bool(r)); i.buildings.push_back(v); }
    for (int n = 0; n < 2; n++) { string t; int x, y; auto r = row(lines, index++); r >> tag >> t >> x >> y; require(bool(r) && tag == contract::BASE); i.bases[t == "Y" ? 0 : 1] = {x, y}; }
    require(index == lines.size()); return i;
}
inline View parse_turn(const vector<string>& lines, const Init& init) {
    View v; string tag; auto h = row(lines, 0); h >> tag >> v.turn; require(bool(h) && tag == contract::TURN);
    auto r = row(lines, 1); r >> tag >> v.my_resource >> v.opp_resource; require(bool(r) && tag == contract::RESOURCE);
    size_t index = 2; int count; auto u = row(lines, index++); u >> tag >> count; require(bool(u) && tag == contract::UNITS);
    v.units.reserve(count);
    for (int n = 0; n < count; n++) { Unit a; auto q = row(lines, index++); q >> a.team >> a.kind >> a.x >> a.y >> a.count; require(bool(q)); v.units.push_back(a); }
    auto b = row(lines, index++); b >> tag >> count; require(bool(b) && tag == contract::BUILDINGS);
    v.buildings.reserve(count);
    for (int n = 0; n < count; n++) { Building a; auto q = row(lines, index++); q >> a.id >> a.x >> a.y >> a.type >> a.owner >> a.stage >> a.score; require(bool(q)); v.buildings.push_back(a); }
    require(index == lines.size());
    v.team = init.team; v.opp = init.opp;
    return v;
}
// Text-block helpers: split a kit text block ("...\nEND\n") into lines without END / empty lines.
inline vector<string> block_lines(const string& text) {
    vector<string> out; size_t s = 0;
    while (s <= text.size()) {
        size_t e = text.find('\n', s); if (e == string::npos) e = text.size();
        string ln = text.substr(s, e - s);
        if (!ln.empty() && ln != contract::END) out.push_back(ln);
        s = e + 1;
    }
    return out;
}

inline string spawn(const string& kind, int count) { return contract::CMD_SPAWN + " " + kind + " " + to_string(count); }
inline string spawn(const string& kind, int count, int x, int y) { return spawn(kind, count) + " " + to_string(x) + " " + to_string(y); }
inline string move(int x, int y, const string& kind, int count, const string& direction) { return contract::CMD_MOVE + " " + to_string(x) + " " + to_string(y) + " " + kind + " " + to_string(count) + " " + direction; }
inline string move2(int x, int y, int count, const string& a, const string& b) { return contract::CMD_MOVE2 + " " + to_string(x) + " " + to_string(y) + " S " + to_string(count) + " " + a + " " + b; }
inline string tele(int x, int y, const string& kind, int count, int tx, int ty) { return contract::CMD_TELE + " " + to_string(x) + " " + to_string(y) + " " + kind + " " + to_string(count) + " " + to_string(tx) + " " + to_string(ty); }
inline string priority(const vector<pair<int, int>>& coords) { string out = contract::CMD_PRIORITY; for (auto [x, y] : coords) out += " " + to_string(x) + " " + to_string(y); return out; }
inline void emit(const vector<string>& commands, ostream& out = cout) { for (auto& c : commands) out << c << '\n'; out << contract::END << '\n'; out.flush(); }
inline int run(const function<vector<string>(const View&, const Init&)>& decide) {
    try { vector<string> lines; if (!read_block(cin, lines)) return 0; Init i = parse_init(lines); while (read_block(cin, lines)) emit(decide(parse_turn(lines, i), i)); return 0; }
    catch (const exception& e) { cerr << "봇 입력 처리 오류: " << e.what() << '\n'; return 1; }
}
}  // namespace p
