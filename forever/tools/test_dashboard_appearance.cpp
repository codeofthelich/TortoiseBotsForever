// Standalone test of the dashboard's appearance-feed rule (forever/src/dash/TbDashboardAppearancePure.h):
//   g++ -std=c++17 -O1 -Wall -Wextra -I. forever/tools/test_dashboard_appearance.cpp -o /tmp/test_dashboard_appearance && /tmp/test_dashboard_appearance
//
// The roster is sent every 2 s; the saved looks are sent only when a character's look changes. An unchanged
// look is repeated after 5 min, which repairs a lost datagram and a dashboard started late.

#include "../src/dash/TbDashboardAppearancePure.h"

#include <cstdint>
#include <cstdio>
#include <cstdlib>

namespace look = TortoiseBots::dashboard_appearance;

static int checks = 0;
#define CHECK(cond) do { \
    ++checks; \
    if (!(cond)) { std::fprintf(stderr, "FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); std::exit(1); } \
} while (0)

int main()
{
    std::vector<look::Choice> const human{{9020, 60771}, {9021, 62227}};
    std::vector<look::Choice> const other{{9020, 60771}, {9021, 62299}};

    CHECK(look::SameChoices(human, human));
    CHECK(!look::SameChoices(human, other));
    CHECK(look::SameChoices({}, {}));

    std::uint32_t const now = 600000;

    // A look never reported is due, changed or not.
    CHECK(look::Due(false, now, 0));

    // Unchanged and recent: no datagram.
    CHECK(!look::Due(false, now, now - 1000));
    CHECK(!look::Due(false, now, now - look::RefreshMs + 1));

    // Unchanged but the refresh interval has passed: repeat it.
    CHECK(look::Due(false, now, now - look::RefreshMs));

    // Any change is due at once, even right after the last datagram.
    CHECK(look::Due(true, now, now - 1000));
    CHECK(look::Due(true, now, now));

    // The clock wraps like the world's uint32 tick counter, and the subtraction still ages correctly.
    CHECK(look::Due(false, 0, 0xFFFFFFFFu - (look::RefreshMs - 1)));
    CHECK(!look::Due(false, 0, 0xFFFFFFFFu - (look::RefreshMs - 2)));

    std::printf("test_dashboard_appearance: %d checks passed\n", checks);
    return 0;
}
