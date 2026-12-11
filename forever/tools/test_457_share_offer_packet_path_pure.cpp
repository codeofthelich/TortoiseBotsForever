// Pure byte tests for the parser BotSession::SendPacket uses for the two native quest-share packets, and for the record the
// session keeps. The wire bytes are made by WritePackedGuid below, a line-by-line copy of the pinned core's serializer
// (7509ecbf src/server/game/Entities/Object/ObjectGuid.cpp:1087-1111, operator<<(ByteBuffer&, ObjectGuid const&)): a
// uint16 mask (bit i = guid byte i not zero), written low byte first, then the non-zero bytes of the 16-byte guid in order.
#include "forever/src/host/TbQuestShareOfferPure.h"

#include <cstdint>
#include <cstdio>
#include <vector>

namespace sp = tbhost::quest::share_packet;

static int g_checks = 0, g_fail = 0;
#define CHECK(cond) do { ++g_checks; if (!(cond)) { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); } } while (0)

namespace
{
struct Guid
{
    std::uint64_t low;   // ObjectGuid::_data[0]
    std::uint64_t high;  // ObjectGuid::_data[1]
};

// The core's operator<<, step by step: bytes[0..1] are the mask, the guid's bytes follow from index 2, kept only when not
// zero; the mask is written as two bytes (low, then high); the buffer gets outputByteIndex bytes.
void WritePackedGuid(std::vector<std::uint8_t>& buf, Guid const& g)
{
    std::uint8_t guidBytes[16];
    for (int i = 0; i < 8; ++i)
    {
        guidBytes[i] = std::uint8_t(g.low >> (8 * i));
        guidBytes[8 + i] = std::uint8_t(g.high >> (8 * i));
    }
    std::uint8_t bytes[2 + 16];
    std::int32_t mask = 0;
    std::int32_t outputByteIndex = 2;
    for (std::int32_t inputByteIndex = 0; inputByteIndex < 16; ++inputByteIndex)
    {
        std::uint8_t const byte = guidBytes[inputByteIndex];
        bytes[outputByteIndex] = byte;
        std::int32_t const hasByte = byte != 0 ? 1 : 0;
        mask |= hasByte << inputByteIndex;
        outputByteIndex += hasByte;
    }
    bytes[0] = std::uint8_t(mask & 0xFF);
    bytes[1] = std::uint8_t((mask >> 8) & 0xFF);
    buf.insert(buf.end(), bytes, bytes + outputByteIndex);
}

void WriteU32(std::vector<std::uint8_t>& buf, std::uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        buf.push_back(std::uint8_t(v >> (8 * i)));
}

// A real player guid of this realm (Wplace on the Waterys Island test server: 0x0801180000000000_000000000000003E) and a
// second player with a long counter, so the high mask byte and more than eight payload bytes are both exercised.
Guid const kSharer{ 0x000000000000003EULL, 0x0801180000000000ULL };
Guid const kOther{ 0x0000000123456789ULL, 0x0801180000000000ULL };
Guid const kReceiver{ 0x0000000000000031ULL, 0x0801180000000000ULL };
Guid const kEmpty{ 0, 0 };

// SMSG_QUEST_CONFIRM_ACCEPT (QuestConfirmAcceptResponse::Write): uint32 QuestID, ObjectGuid InitiatedBy, then the title.
std::vector<std::uint8_t> Confirm(std::uint32_t questId, Guid const& sharer)
{
    std::vector<std::uint8_t> b;
    WriteU32(b, questId);
    WritePackedGuid(b, sharer);
    b.push_back(0x28);          // the title's size bits and a few title bytes: anything after the guid is not read
    b.push_back(0x41);
    return b;
}

// SMSG_QUEST_GIVER_QUEST_DETAILS (QuestGiverQuestDetails::Write): ObjectGuid QuestGiverGUID, ObjectGuid InformUnit,
// int32 QuestID, ... For a hand share the core passes the receiver as the giver and the sharer as InformUnit
// (QuestHandler.cpp:729-730, GossipDef.cpp InformUnit = GetPlayerSharingQuest()).
std::vector<std::uint8_t> Details(Guid const& giver, Guid const& inform, std::uint32_t questId)
{
    std::vector<std::uint8_t> b;
    WritePackedGuid(b, giver);
    WritePackedGuid(b, inform);
    WriteU32(b, questId);
    WriteU32(b, 0);             // QuestPackageID and what follows
    return b;
}

sp::ParsedOffer P(bool details, std::vector<std::uint8_t> const& b)
{
    return sp::Parse(details, b.data(), b.size());
}

void TestTheCoreWireFormat()
{
    // The serializer copy writes a two-byte mask: 0xE001 for the sharer (bytes 0, 13, 14, 15), so a one-byte mask reader
    // reads 0x01 and is off by everything after it.
    std::vector<std::uint8_t> b;
    WritePackedGuid(b, kSharer);
    CHECK(b.size() == 2 + 4);
    CHECK(b[0] == 0x01 && b[1] == 0xE0);
    CHECK(b[2] == 0x3E && b[3] == 0x18 && b[4] == 0x01 && b[5] == 0x08);
    std::vector<std::uint8_t> e;
    WritePackedGuid(e, kEmpty);
    CHECK(e.size() == 2 && e[0] == 0 && e[1] == 0);
    // Read back as the core reads it.
    std::size_t pos = 0;
    sp::PackedGuid g;
    CHECK(sp::ReadPackedGuid(b.data(), b.size(), pos, g) && pos == b.size());
    CHECK(!g.empty && g.low == kSharer.low && g.high == kSharer.high);
    std::vector<std::uint8_t> o;
    WritePackedGuid(o, kOther);
    pos = 0;
    CHECK(sp::ReadPackedGuid(o.data(), o.size(), pos, g) && pos == o.size());
    CHECK(g.low == kOther.low && g.high == kOther.high);
    // Bit 15 clear: the core's reader calls it empty after consuming its bytes.
    std::uint8_t const noType[] = { 0x01, 0x00, 0x07 };
    pos = 0;
    CHECK(sp::ReadPackedGuid(noType, sizeof(noType), pos, g) && pos == 3 && g.empty);
}

void TestBothNativeLayouts()
{
    sp::ParsedOffer c = P(false, Confirm(0x1234, kSharer));
    CHECK(c.kind == sp::Offer::PartyConfirm && c.questId == 0x1234u);
    CHECK(c.sharer.low == kSharer.low && c.sharer.high == kSharer.high);

    sp::ParsedOffer d = P(true, Details(kReceiver, kSharer, 0x12345678u));
    CHECK(d.kind == sp::Offer::Manual && d.questId == 0x12345678u);
    CHECK(d.sharer.low == kSharer.low && d.sharer.high == kSharer.high);

    // A sharer with more than eight payload bytes (the old reader's limit).
    sp::ParsedOffer d2 = P(true, Details(kReceiver, kOther, 777));
    CHECK(d2.kind == sp::Offer::Manual && d2.questId == 777 && d2.sharer.low == kOther.low);

    // A quest giver's own details page: an NPC as giver, InformUnit empty. Well formed, not a share.
    Guid const npc{ 0x0000000000004D2AULL, 0x2C20640000000000ULL };
    sp::ParsedOffer g = P(true, Details(npc, kEmpty, 99));
    CHECK(g.kind == sp::Offer::None && !g.malformed);
}

void TestMalformedIsRefusedWithoutOverRead()
{
    std::vector<std::uint8_t> d = Details(kReceiver, kSharer, 4242);
    for (std::size_t cut = 0; cut < 2 + 4 + 2 + 4 + 4; ++cut)
    {
        sp::ParsedOffer p = sp::Parse(true, d.data(), cut);
        CHECK(p.kind == sp::Offer::None && p.malformed);
    }
    std::vector<std::uint8_t> c = Confirm(4242, kSharer);
    for (std::size_t cut = 0; cut < 4 + 2 + 4; ++cut)
    {
        sp::ParsedOffer p = sp::Parse(false, c.data(), cut);
        CHECK(p.kind == sp::Offer::None && p.malformed);
    }
    CHECK(P(false, Confirm(0, kSharer)).malformed);           // quest 0
    CHECK(P(false, Confirm(5, kEmpty)).malformed);            // no initiator
    CHECK(P(true, Details(kReceiver, kSharer, 0)).malformed); // quest 0
}

sp::Offer Answer(sp::Captured const& c, std::uint32_t quest, Guid const& sharer)
{
    return sp::Match(c, quest, sharer.low, sharer.high);
}

void TestBothOfferOrdersForTheSameQuest()
{
    // The review's case: a party confirm, then a hand share of the SAME quest by the same player. The hand share must be
    // answered as a hand share (the sharer stays the giver), never inherit the confirm's kind.
    sp::Captured rec;
    rec = sp::AfterPacket(rec, P(false, Confirm(500, kSharer)));
    CHECK(Answer(rec, 500, kSharer) == sp::Offer::PartyConfirm);
    rec = sp::AfterPacket(rec, P(true, Details(kReceiver, kSharer, 500)));
    CHECK(Answer(rec, 500, kSharer) == sp::Offer::Manual);

    // The other order: a hand share, then the party confirm of the same quest.
    sp::Captured rec2;
    rec2 = sp::AfterPacket(rec2, P(true, Details(kReceiver, kSharer, 500)));
    CHECK(Answer(rec2, 500, kSharer) == sp::Offer::Manual);
    rec2 = sp::AfterPacket(rec2, P(false, Confirm(500, kSharer)));
    CHECK(Answer(rec2, 500, kSharer) == sp::Offer::PartyConfirm);
}

void TestARecordIsBoundToItsQuestAndSharer()
{
    sp::Captured rec;
    rec = sp::AfterPacket(rec, P(false, Confirm(500, kSharer)));
    CHECK(Answer(rec, 501, kSharer) == sp::Offer::None);      // another quest
    CHECK(Answer(rec, 500, kOther) == sp::Offer::None);       // the same quest from another sharer
    CHECK(Answer(rec, 500, kSharer) == sp::Offer::PartyConfirm);
}

void TestAnUnreadableSharePacketClearsTheOldRecord()
{
    // The review: a failed capture left the previous offer, so a later share of the same quest inherited it.
    sp::Captured rec;
    rec = sp::AfterPacket(rec, P(false, Confirm(500, kSharer)));
    std::vector<std::uint8_t> cut = Details(kReceiver, kSharer, 500);
    cut.resize(5);
    rec = sp::AfterPacket(rec, sp::Parse(true, cut.data(), cut.size()));
    CHECK(rec.kind == sp::Offer::None);
    CHECK(Answer(rec, 500, kSharer) == sp::Offer::None);
    // A quest giver's own details page in between does not touch the pending share's record.
    sp::Captured rec2;
    rec2 = sp::AfterPacket(rec2, P(false, Confirm(500, kSharer)));
    Guid const npc{ 0x0000000000004D2AULL, 0x2C20640000000000ULL };
    rec2 = sp::AfterPacket(rec2, P(true, Details(npc, kEmpty, 77)));
    CHECK(Answer(rec2, 500, kSharer) == sp::Offer::PartyConfirm);
}
} // namespace

int main()
{
    TestTheCoreWireFormat();
    TestBothNativeLayouts();
    TestMalformedIsRefusedWithoutOverRead();
    TestBothOfferOrdersForTheSameQuest();
    TestARecordIsBoundToItsQuestAndSharer();
    TestAnUnreadableSharePacketClearsTheOldRecord();
    std::printf("%d checks, %d failed\n", g_checks, g_fail);
    return g_fail ? 1 : 0;
}
