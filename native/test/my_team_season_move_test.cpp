#include "core/career/my_team/season_move_logic.hpp"

#include <cstdio>

static int failures;

#define CHECK(cond, msg)                                                                                                         \
    do {                                                                                                                         \
        if (cond) {                                                                                                              \
            printf("ok  : %s\n", msg);                                                                                           \
        } else {                                                                                                                 \
            printf("FAIL: %s\n", msg);                                                                                           \
            failures++;                                                                                                          \
        }                                                                                                                        \
    } while (0)

using namespace career::my_team::season_move_logic;

int main()
{
    const uint32_t open = 12, closed = 486, free_agent = NO_TEAM;
    std::vector<Row> rows = {{open, 0}, {open, 1}, {closed, 2}, {closed, 3}, {free_agent, 0}, {7, NO_POSITION}};

    CHECK(has_race_seat(rows, open), "a team with a car in position 0 or 1 holds a race seat");
    CHECK(!has_race_seat(rows, closed), "a team with only reserves in positions 2 and 3 holds none");
    CHECK(has_race_seat(rows, 7), "a row with no position counts as a race seat, as the game's map builder reads it");
    CHECK(!has_race_seat(rows, free_agent), "the no-team key is never a seat");
    CHECK(!has_race_seat(rows, 99), "a team with no rows holds none");

    CHECK(skip(rows, closed << 16), "a move onto the closed team is skipped");
    CHECK(skip(rows, (closed << 16) | 0x10), "the key's low bytes do not matter");
    CHECK(!skip(rows, open << 16), "a move onto a team with a race seat goes ahead");
    CHECK(!skip(rows, NO_TEAM << 16), "a move to no team goes ahead as the game has it");
    CHECK(!skip({}, closed << 16), "an unreadable entrant list goes ahead");

    std::vector<Row> unseated;
    for (uint32_t t = 0; t < 12; ++t)
        for (int pos = 2; pos < 4; ++pos)
            unseated.push_back({t, pos});
    unseated.push_back({free_agent, 0});
    CHECK(!any_race_seat(unseated), "rows where every team sits past the race seats are not a seat table");
    CHECK(!skip(unseated, 3u << 16), "a move onto any team goes ahead when no team holds a seat");
    CHECK(!skip(unseated, 0x00000001u), "a move onto the 00000001 team goes ahead when no team holds a seat");

    std::vector<Row> teamless(48, Row{});
    CHECK(!skip(teamless, 5u << 16), "rows that all lack a team do not skip a move");

    CHECK(any_race_seat(rows), "rows with some seated team are a seat table");
    CHECK(skip(rows, closed << 16), "the closed team of the original case is still skipped");

    return failures ? 1 : 0;
}
