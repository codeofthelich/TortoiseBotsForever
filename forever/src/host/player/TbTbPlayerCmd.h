// Player-level `.tb` entry (TBF #1292): a PlayerScript::OnCommand hook claims `.tb` words for sessions below
// SEC_GAMEMASTER, checks the addressed bots with the `.bot` ownership rule (host/player/TbTbPlayerScopePure.h), then
// calls the existing `.tb` handler unchanged. GM and console keep the core command table path.
#pragma once

namespace TortoiseBots
{
namespace tbplayer
{
void AddScripts();
}
}
