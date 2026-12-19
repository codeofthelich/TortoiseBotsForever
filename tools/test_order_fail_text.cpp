#include "../forever/src/host/TbOrderFailTextPure.h"

#include <cstdio>
#include <cstdlib>

static int checks = 0;
#define CHECK(x) do { ++checks; if (!(x)) { std::printf("FAIL line %d: %s\n", __LINE__, #x); std::exit(1); } } while (0)

int main()
{
    using namespace TortoiseBots::orderfail;
    CHECK(CodeOf("fail:rest-in-combat:self") == "rest-in-combat");
    CHECK(DetailOf("fail:rest-in-combat:self") == "self");
    CHECK(CodeOf("fail:expired") == "expired" && DetailOf("fail:expired").empty());
    CHECK(CodeOf("ok").empty() && CodeOf("queued").empty());
    CHECK(Sentence("Valace", "rest", "rest-in-combat", "self", "Deep Pool Threshfin") ==
        "Valace can't rest: in combat with Deep Pool Threshfin.");
    CHECK(Sentence("Valace", "rest", "rest-in-combat", "member", "") == "Valace can't rest: a party member is still fighting.");
    CHECK(Sentence("Reth", "sell", "no-vendor-here", "", "") == "Reth can't sell: no vendor here.");
    CHECK(AddonLine("Valace", "rest", "rest-in-combat", "a|b") == "TBM:ORDER_FAIL|Valace|rest|rest-in-combat|a b");
    CHECK(AddonLine("Valace", "", "", "") == "TBM:ORDER_FAIL|Valace|-|-|-");
    CHECK(ShouldTell(false, 0, 5));
    CHECK(!ShouldTell(true, 1000, 1000 + kRepeatMs - 1));
    CHECK(ShouldTell(true, 1000, 1000 + kRepeatMs));
    CHECK(ShouldTell(true, 0xFFFFF000u, 0xFFFFF000u + kRepeatMs));   // wraps
    std::printf("PASS: %d order-fail-text checks\n", checks);
    return 0;
}
