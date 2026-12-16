// The bot AI's death bookkeeping on ForeverCore: see host/TbHostBehaviourFeed.h. Built only with TORTOISEBOTS_SLICE1
// (CMakeLists.txt): the AI that owns the two fields does not exist in the option-OFF build.
#include "host/TbHostBehaviourFeed.h"

#include "GameTime.h"
#include "Map.h"
#include "Player.h"
#include "Unit.h"

#include "playerbot/PlayerbotAI.h"
#include "playerbot/strategy/values/AttackersValue.h"
#include "PlayerbotAIStorage.h"

#include "host/TbUnitHelpers.h"
#include "host/run/TbRunDeathCause.h"
#include "host/run/TbRunFactsPure.h"
#include "host/run/TbRunHurtLog.h"
#include "runtime/DungeonRunPolicy.h"

namespace tbhost
{
namespace botai
{

void NoteDamager(Unit* victim, Unit* attacker)
{
    // The run's hurt log (the engaged read counts a unit that hurt the party in the last few seconds as reaching its target, UnitFact::
    // reachesTarget): melee, ranged, spell or instant cast alike, as the core fires this hook after a spell's own. Nothing runs, no lock
    // is taken, unless a dungeon run is watching the victim's instance (HurtNoteWanted).
    {
        std::uint32_t const nowMs = GameTime::GetGameTimeMS();
        if (TortoiseBots::run::hurtlog::Active(nowMs) &&
            TortoiseBots::run::facts::HurtNoteWanted(true, victim && (victim->IsPlayer() || victim->IsPet()), attacker && attacker != victim,
                victim && victim->GetMap() && (victim->GetMap()->IsDungeon() || victim->GetMap()->IsRaid())))
            TortoiseBots::run::hurtlog::Note(victim->GetInstanceId(), GuidKeyCompat(attacker->GetGUID()), nowMs);
    }
    if (!victim || !victim->IsPlayer())
        return;
    if (PlayerbotAI* ai = GET_PLAYERBOT_AI(victim->ToPlayer()))
        ai->NoteDamager(attacker);
}

void NoteKiller(Unit* victim, Unit* killer)
{
    if (!victim || !victim->IsPlayer())
        return;
    PlayerbotAI* ai = GET_PLAYERBOT_AI(victim->ToPlayer());
    if (ai)
        ai->SetLastKiller(killer);
    // #809: the run's death event names the killer. The unit that dealt the blow is read here, while the core still has it; the
    // bot's own record is the fallback when the core named no unit (its guid is then unknown), and it can be the environment.
    // The hook runs on map threads, so the table is entered through its lock (host/run/TbRunDeathCause.h).
    TortoiseBots::run::DeathCause cause;
    cause.atMs = GameTime::GetGameTimeMS();
    if (killer && killer != victim)
    {
        cause.killerKnown = true;
        cause.killerIsPlayer = killer->IsPlayer();
        cause.killerName = killer->GetName();
        cause.killerEntry = killer->IsCreature() ? killer->GetEntry() : 0;
        cause.killerGuid = GuidTextCompat(killer->GetGUID());
    }
    else if (ai)
    {
        auto const& last = ai->GetLastKiller();
        cause.environment = last.isEnvironment;
        cause.killerKnown = !last.isEnvironment && !last.name.empty();
        cause.killerName = last.name;
        cause.killerEntry = last.entry;
        cause.killerIsPlayer = cause.killerKnown && last.entry == 0;
    }
    TortoiseBots::run::deathcause::Record(GuidKeyCompat(victim->GetGUID()), std::move(cause));
}

void NoteCharmedAllySpellCast(Player* attacker, Unit* target, std::uint32_t spellId)
{
    ai::AttackersValue::CharmedAllyNoteSpellCast(target, attacker, spellId);
}

void NoteCharmedAllyHitOutcome(Unit* victim, Unit* attacker, std::uint32_t spellId)
{
    ai::AttackersValue::CharmedAllyNoteHitOutcome(victim, attacker, spellId);
}

} // namespace botai
} // namespace tbhost
