// The passthrough `.bot` verbs over the addon channel (TBF #130 piece f-verbs): every `.bot` word the addon sends that the
// player layer already answers is passed to player::Dispatch with the reply sink set, and the captured lines become the TB
// wire reply (one Ack/Err plus the captured lines verbatim). Verbs without a player-layer handler are not registered: the
// channel answers those `unsupported` (f-chan).
#pragma once

#include <string>
#include <vector>

namespace TortoiseBots
{
namespace addonverbs
{
// Registers every word addonverbs::IsPassthroughVerb lists. World thread, startup only, after addon::AddScripts().
void RegisterAddonVerbsPassthrough();

// Appends live-config capability tokens (`downtime`, `autogear`, `upkeep`) at handshake time.
void AppendDynamicVerbCaps(std::vector<std::string>& caps);
} // namespace addonverbs
} // namespace TortoiseBots
