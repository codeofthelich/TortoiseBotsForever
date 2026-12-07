// Issue #617: the world half of the bank words (see host/TbBankPure.h for the grammar and the gate). A player's whisper
// or party line claims `bank` (list, deposit, withdraw at a personal banker) and `gbank` / `gb` (the order's pending
// guild-bank work at a guild banker) before the engine's inbox. The decisions are core-free and tested by
// tools/test_bank_policy.cpp; this header stays core-free so host/chat/TbChatIn.cpp (both builds) can include it behind
// the slice guard.
//
// Claimed here means the line never joins the bot's inbox: the host answered it already. A line this file leaves alone
// (another word, an unauthorized sender, no engine brain) is unchanged for the engine.
#pragma once

#include <string>

class Creature;
class Player;

namespace tbhost
{
namespace bank
{
// World thread. `party` is a party or raid line (a whisper otherwise). True when this line belongs to the bank words: it
// was answered. The sender must be the bot's owner or a GameMaster; anyone else is left to the engine's own refusal.
bool HandleChat(Player* bot, Player* sender, bool party, std::string const& text);

// The core deliberately starts characters without a character bank tab (Player::GrantClassicFreeBankTab). Gives the
// bot the free first tab through that same public API when it stands at `banker`; true when it has a tab afterwards.
// Later tabs cost money and are never bought here.
bool EnsureCharacterBankTab(Player* bot, Creature* banker);
}
}
