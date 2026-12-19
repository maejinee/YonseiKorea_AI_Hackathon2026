// kit/config/balance.json (+ kit/bots/dist/starter/limits.json) as compiled-in constants.
// Values must match the kit files exactly; cpp/tests/check_config.py verifies them.
#pragma once

namespace cfg {
// grid / match
inline constexpr int W = 15;
inline constexpr int H = 15;
inline constexpr int TOTAL_TURNS = 160;
inline constexpr int FIRST_TURN_TIMEOUT_MS = 3000;
inline constexpr int TURN_TIMEOUT_MS = 300;          // limits.json
inline constexpr int MIN_BASE_DISTANCE = 12;
// tiebreaker_order = score, occupation_turns, unit_value, draw (hard-coded in engine)

// regions (x ranges, inclusive)
inline constexpr int SINCHON_LO = 0, SINCHON_HI = 4;
inline constexpr int CENTER_LO = 5, CENTER_HI = 9;
inline constexpr int ANAM_LO = 10, ANAM_HI = 14;

// units: index 0=F, 1=W, 2=S
inline constexpr int UNIT_COST[3] = {5, 3, 2};
inline constexpr int UNIT_MOVE[3] = {1, 1, 2};
inline constexpr int UNIT_POWER[3] = {0, 1, 0};
inline constexpr bool UNIT_CAN_CAPTURE[3] = {true, false, false};
inline constexpr int UNIT_VISION[3] = {0, 0, 2};

// resource
inline constexpr int BASE_INCOME = 10;
inline constexpr int HALL_BONUS = 2;
inline constexpr int RESOURCE_CAP = 40;
inline constexpr int START_RESOURCE = 10;

// capture
inline constexpr int CAPTURE_COST = 2;
inline constexpr int PLAZA_MULTIPLIER = 2;
inline constexpr int MIN_CAPTURE_COST = 1;

// buildings
inline constexpr int PLAZA_SCORE = 3;
inline constexpr int LIBRARY_DISCOUNT = 1;
inline constexpr bool LIBRARY_STACKING = false;
inline constexpr int ENG_DISCOUNT_PER = 1;
inline constexpr int ENG_COST_FLOOR = 2;
inline constexpr int DEPOT_BONUS = 15;
inline constexpr int WATCH_REVEAL_RANGE = 3;
inline constexpr int SCOUT_REVEAL_RANGE = 2;

// mapgen
inline constexpr int MG_CENTER_X = 7, MG_CENTER_Y = 7;
inline constexpr int OBSTACLE_PAIRS = 10;
inline constexpr int MAX_PLACE_ATTEMPTS = 4000;
inline constexpr int SINCHON_SCORE_LO = 1, SINCHON_SCORE_HI = 2;
inline constexpr int CENTER_SCORE_LO = 2, CENTER_SCORE_HI = 4;
inline constexpr int CENTRAL_Y_MARGIN = 2;

// tele
inline constexpr int TELE_MAX_UNITS = 5;
inline constexpr int TELE_MIN_STATIONS = 2;
inline constexpr int TELE_PER_TURN = 1;

// tiebreak unit values (F, W, S)
inline constexpr int TIEBREAK_VALUE[3] = {5, 3, 2};

// output limits (limits.json; server forfeits on excess)
inline constexpr int STDOUT_TURN_BYTES = 65536;
inline constexpr int STDOUT_TURN_LINES = 4096;
inline constexpr int STDOUT_LINE_BYTES = 1024;
inline constexpr int STDERR_GAME_BYTES = 1048576;
}  // namespace cfg
