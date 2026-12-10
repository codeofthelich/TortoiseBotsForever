# Summoned Stratholme boss stands and the Gandling gap

The [review decision](https://gitlab.com/tortoisebots/TortoiseBotsForever/-/merge_requests/864)
authorizes plain tank/melee/ranged coverage for Timmy and Ramstein, without special
tactics, and retains Gandling as a visible gap. The additive migration is
`2026_12_05_91_tortoisebots_stratholme_event_stands.sql`; no applied migration changes.

## Coordinates and ordinary stand behavior

Core pin: `fed11fd51575fec66f5a15aa431d5c22491b6823`. Core paths below are relative to
`src/server/scripts/Custom/Classic/instances/stratholme/`.

| Boss | Contact anchor/seat | Source | Ranged/healer seat | Source |
|---|---|---|---|---|
| Timmy 10808 | 3614.7, -3187.64, 131.406 | `classic_boss_timmy_the_cruel.cpp:108`, summon position | 3613.030, -3176.760, 132.106 | `forever/data/plans/spawns-map329.tsv:211`, creature spawn 20053242 |
| Ramstein 10439 | 4033.009, -3404.3293, 115.3554 | `classic_instance_stratholme.cpp:1060`, scripted MovePoint destination | 4012.370, -3401.480, 116.073 | `forever/data/plans/spawns-map329.tsv:361`, creature spawn 20054050 |

Tank and melee use the exact contact point, with no invented offset or floor.
Ranged and healer use the same source-backed caster point. Each role has one slot; additional members of that role remain unseated and use
ordinary reach. The contact roles may overlap, as may the caster roles. Multiple
slots would fan out by the policy spacing onto coordinates not backed by these
sources, so these rows deliberately specify one slot. This is ordinary positioning, not a
front/back arrangement, a spread rule, or a claim that Trample cannot hit a seat.

A 3-yard anchor bounds the fixed positioning to the arrival area. Caster distances
are about 11.03 and 20.85 yards; even adding the anchor tolerance stays below 30.
The narrower anchor also avoids pinning a tank to an 8-yard drift envelope.
Existing `BossStandPolicy.h:71–79` releases a melee seat when the boss is out of
melee reach; `:280–287` rejects stands when the boss leaves the anchor. These rows
add no tank-post or aggro behavior. No new spell/cast/radius values are inferred.

The original five-man migration uses boss spawns as anchors and nearby creature
spawns/path nodes as seats (`2026_11_29_00_tortoisebots_boss_tactics_five_mans.sql:10–14`).
These two bosses are summons, so their scripted arrival positions supply the
anchors. Coordinates are provenance, not navmesh or live safety proof. The
summon/walk-in, sight lines, contact overlaps, Ramstein's threat reset, and movement
out of the anchors still require a matching live run.

## Why no special tactics

Timmy's script names Ravenous Claw 17470 and enrage **8599**, not the older
curated sheet's 8269 (`classic_boss_timmy_the_cruel.cpp:30–31`). Claw targets the
victim (`:60–64`); enrage is triggered on himself below 10% (`:69–70`). This does
not justify an invented interrupt window, frontal radius, or kill-first add row.

Ramstein casts Trample 5568 on himself (`classic_boss_ramstein_the_gorger.cpp:72–76`)
and Knockout 17307 on his victim, removing that victim's threat on success
(`:81–88`). The script does not establish cast time, interruptibility or effect
radius. The local cast-based tactics read only currently active casts
(`forever/src/slice/SliceBossTactics.cpp:122–125,315–323`); a named DoCast alone is
not proof that an avoid/interrupt window exists. Taunt-after-cast is not an enabled
five-man kind (`ai/playerbot/BossTacticsFiveManPolicy.h:26–32`). No such rows added.

## Gandling remains an explicit gap

Exact known-gap reason: **room teleport not handled: a ported member fights its
way out alone**. The Gandling plan leg and boss entry remain unchanged.

At the same core pin, `scholomance/classic_instance_scholomance.cpp:550–558`
removes portal-target threat and triggers a room portal; `:591–601` raises Risen
Guardians and registers them to the closed room gate. `:381–403` releases the gate
after its registered guardians are dead/gone. Guardian entry 11598 is in
`scholomance/classic_scholomance.h:51`; the portal scripts are bound in
`sql/custom/world/2026_10_16_11_world_classic_gandling_shadow_portal.sql:5–14`.

A Gandling-only kill-first row would not implement room isolation/rejoin and may
not even activate when Gandling is absent from the ported bot's engaged-unit scan
(`SliceBossTactics.cpp:274–313`). Ordinary kill-first excludes tanks, healers and
ordered bots (`:325–327`). A fixed stand can also conflict with a forced room
teleport. No surrogate tactic or stand is added to make coverage appear complete.
The test names only Gandling as the new gap; Timmy and Ramstein must have real
stand rows and cannot pass through that exception.
