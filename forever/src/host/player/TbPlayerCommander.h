// The player commander (TBF #300): `.bot commander bind|unbind|status`, `.bot cmd <order>`, `.bot run <verb>`, the `.bot` surface of
// the binding the GameMaster binds with `.tb master` (host/cmd/TbCmdBinding.h). The rules without the core are
// host/player/TbPlayerCommanderPure.h; the live objects, the group shapes and the one reply builder are TbPlayerCommander.cpp (the
// binding), TbPlayerCmdOrders.cpp (the orders) and TbPlayerCmdRun.cpp (the run).
//
// Threading: world thread (a chat opcode; the addon drain also runs there).
#pragma once

#include "host/player/TbPlayerAuthPure.h"
#include "runtime/RemoteCommanderPolicy.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

class ObjectGuid;
class Player;

namespace TortoiseBots
{
namespace player
{
struct OwnerScope;
namespace cmdr
{
// The module's three switches, read once per command: every gate decision is the shared pure rule over these
// (runtime/RemoteCommanderPolicy.h).
RemoteCommander::FeatureGates Gates();
// Whether the `.bot commander|cmd|run` surface exists at all (the help rows; a binding needs its own shape's kind).
bool SurfaceOn();
// `.bot commander <bind|unbind|status> ...`; false only when the module or the engine is off (Dispatch then answers as it
// does for any unknown verb).
bool HandleCommander(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail);
// `.bot cmd <order>`: the `.tb cmd` body over a session-bound capture, read back by the pure ReadCmdReply. The per-player
// ingress bucket and the per-commander tick budget both run inside this handler (the first once the word is a known order,
// the second after the permission checks), so chat and the addon channel share them.
bool HandleCmdOrder(Player* player, Caller const& caller, OwnerScope const& scope, std::string_view tail);
// `.bot run <start|stop|pause|resume|status|events> ...`: the caller's binding's lead bot leads the run, so the GameMaster
// surface's `<leader>` word is not typed; `start [<plan>] [from ...] [lead=player [tank <Bot>]]` starts it. The run's own
// checks and the binding's ownership rule answer; the reply is one Outcome line, the events for `events`, then one ACK/ERR.
bool HandleRunCommand(Player* player, std::string_view tail);
void ResetOrderTickBudget();
void ForgetOrderBudget(std::uint64_t guidCounter);
// The addon channel's dedicated verbs (host/player/TbPlayerCommanderAddon.cpp): the same handlers with the reply sink set,
// then every captured line (the human ones and the one ACK/ERR) sent as an addon message.
void RegisterAddonVerbsCommander();

// One answer of one verb: the human lines a player reads, then one wire line. The chat path says every line; the addon path
// captures them (player::SetReplySink) and sends them as addon messages. One builder, two transports.
struct Outcome
{
    std::string intent;
    bool ok = true;
    std::string scope;
    std::uint32_t count = 0;
    std::string detail;
    std::string code;
    std::string message;
    std::vector<std::string> lines;
};

void Emit(Player* player, Outcome const& outcome);

// `.bot commander bind party [<lead>]` for another surface: `.bot run start` with no binding binds the caller's party first, and
// releases that binding again when the start is refused. BindOwnParty builds the caller and its owner scope as the `.bot`
// dispatcher does (host/player/TbPlayerCmd.cpp).
Outcome BindParty(Player* player, Caller const& caller, OwnerScope const& scope, std::string const& lead);
Outcome BindOwnParty(Player* player, std::string const& lead);
// Releases the binding a refused start made (ReleaseAutoBind): no stay or other order, each kit follows the release. Returns the line to say,
// or "" when there was no binding.
std::string ReleaseAutoBind(Player* player);
Outcome Refused(std::string intent, std::string code, std::string text);

// True on a battleground or arena map: the caller's own and (on a bind) the lead bot's.
bool InBattleground(Player const* player);
// True when the hire ledger records `hirer` as `bot`'s hirer, never the current master: a hire character lives on its own
// account, so the ledger is what makes the companion the caller's for the bind and for the orders.
bool HiredByCaller(Player const* hirer, Player const* bot);
// True when the Group Finder fill's live entry for `player` still claims `bot` for the caller's party; the fill is what
// makes the bot the caller's for the in-party bind and the orders.
bool FilledByCaller(Player const* player, Player const* bot);
}
}
}
