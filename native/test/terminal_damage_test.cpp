// Host-native unit test for the terminal damage records past the game's 27
// (native/src/core/guards/cars/terminal_damage_logic.hpp): who keeps each record, the record the core keeps, and the
// table's rebuilds. Built and run by native/test/run_tests.sh terminal_damage.

#include "core/guards/cars/terminal_damage_logic.hpp"

#include <cstdint>
#include <cstdio>
#include <cstring>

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

namespace td = runtime::terminal_damage;

static_assert(td::RECORDS + td::GAME_RECORDS * td::RECORD == td::COUNT);
static_assert(td::RECORD_TIMER + 4 == td::RECORD);
static_assert(td::COUNT < td::SYSTEM_SIZE);

template <class T> static T at(const td::Record &r, uintptr_t off)
{
    T v;
    std::memcpy(&v, &r[off], sizeof v);
    return v;
}

static void who_keeps()
{
    using td::Append;
    using td::Driver;
    CHECK(td::append(0, 0, Driver::ai) == Append::game, "the first record is the game's");
    CHECK(td::append(26, 59, Driver::human) == Append::game, "the 27th record is the game's whoever drives it");
    CHECK(td::append(27, 27, Driver::ai) == Append::core, "the 28th, an AI car's, is the core's");
    CHECK(td::append(27, 59, Driver::ai) == Append::core, "an AI car's record past the 27th is the core's");
    CHECK(td::append(27, 59, Driver::human) == Append::refused, "a human car past the 27th gets none");
    CHECK(td::append(27, 40, Driver::unknown) == Append::refused, "a car the core cannot tell past the 27th gets none");
    CHECK(td::append(27, 64, Driver::ai) == Append::refused, "a vehicle past the core's 64 gets none");
    CHECK(td::append(40, 63, Driver::ai) == Append::core, "a count past 27 still sends AI cars to the core");
}

static void extension_total()
{
    uint64_t count = 0, total = 0;
    bool follows = true;
    for (uint8_t vehicle = 0; vehicle < 40; vehicle++) {
        td::Append a = td::append(count, vehicle, td::Driver::ai);
        total = td::total_after(a, count, total);
        if (a == td::Append::game)
            count++;
        follows = follows && total == uint64_t(vehicle) + 1;
    }
    CHECK(follows && count == td::GAME_RECORDS, "40 AI cars: the game keeps 27, the total counts all 40");
    CHECK(td::total_after(td::Append::refused, 27, 33) == 33, "a refused car leaves the total");
    CHECK(td::total_after(td::Append::game, 5, 5) == 6, "the game's append makes the total its new count");
    CHECK(td::total_after(td::Append::core, 27, 27) == 28, "the core's first append takes extension slot 27");
}

static void test_capacity()
{
    using td::Append;
    using td::Driver;
    CHECK(td::append(15, 15, Driver::ai, 16) == Append::game, "with a test capacity of 16 the 16th record is the game's");
    CHECK(td::append(16, 16, Driver::ai, 16) == Append::core, "with a test capacity of 16 the 17th, an AI car's, is the core's");
    CHECK(td::append(16, 21, Driver::human, 16) == Append::refused, "with a test capacity of 16 a human car past it gets none");
    uint64_t count = 0, total = 0;
    bool follows = true;
    for (uint8_t vehicle = 0; vehicle < 22; vehicle++) {
        td::Append a = td::append(count, vehicle, Driver::ai, 16);
        total = td::total_after(a, count, total);
        if (a == Append::game)
            count++;
        follows = follows && total == uint64_t(vehicle) + 1;
    }
    CHECK(follows && count == 16, "22 AI cars with a test capacity of 16: the game keeps 16, the total counts all 22");
}

static void messages()
{
    CHECK(td::posts_message(0) && td::posts_message(26), "vehicles 0 to 26 get their terminal damage message");
    CHECK(!td::posts_message(27) && !td::posts_message(63) && !td::posts_message(255),
          "vehicles from 27 on get none while the subscribers hold 27");
}

static void fresh_record()
{
    td::Record r = td::fresh(41, 0x1234567890ull);
    bool zero = true;
    for (uintptr_t i = 0x10; i < td::RECORD_TIMER; i++)
        zero = zero && r[i] == 0;
    const float none = -1.0f;
    uint32_t none_bits;
    std::memcpy(&none_bits, &none, 4);
    CHECK(r[td::RECORD_VEHICLE] == 41, "the record holds its vehicle id");
    CHECK(at<uint64_t>(r, td::RECORD_COMPONENT) == 0x1234567890ull, "the record holds its damage component");
    CHECK(zero, "every part state and value, and the state, start at 0");
    CHECK(at<uint32_t>(r, td::RECORD_TIMER) == none_bits && none_bits == 0xbf800000u, "the timer starts at -1");
    CHECK(at<uint64_t>(r, td::RECORD_STATE) == 0xbf80000000000000ull, "state and timer as the game's one qword store");
}

static void rebuilds()
{
    static td::Table t;
    const uint64_t sys = 0x7f0010002000ull, other = 0x7f0010009000ull;
    CHECK(!t.find(sys, 30), "an empty table holds nothing");
    t.rebuild(sys);
    t.put(sys, 30, 0xaaa0);
    t.put(sys, 59, 0xbbb0);
    t.put(other, 31, 0xccc0);
    t.put(sys, 64, 0xddd0);
    CHECK(t.held() == 2, "the table keeps the records of its own system's vehicles under 64");
    CHECK(t.find(sys, 30) && at<uint64_t>(*t.find(sys, 30), td::RECORD_COMPONENT) == 0xaaa0, "vehicle 30's record is found");
    CHECK(t.find(sys, 59) && (*t.find(sys, 59))[td::RECORD_VEHICLE] == 59, "vehicle 59's record is found");
    CHECK(!t.find(other, 30), "another system finds none");
    CHECK(!t.find(sys, 31), "a vehicle with no record finds none");
    CHECK(!t.find(0, 30), "no system finds none");
    t.rebuild(sys);
    CHECK(t.held() == 0 && !t.find(sys, 30), "a rebuild drops the last one's records");
    t.rebuild(other);
    t.put(other, 33, 0xeee0);
    CHECK(!t.find(sys, 33) && t.find(other, 33), "a rebuild for another system serves only that one");
}

int main()
{
    who_keeps();
    extension_total();
    test_capacity();
    messages();
    fresh_record();
    rebuilds();
    if (failures) {
        printf("terminal_damage_test: %d failure(s)\n", failures);
        return 1;
    }
    printf("terminal_damage_test: ok\n");
    return 0;
}
