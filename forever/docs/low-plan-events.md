# Low-dungeon event plan drafts

These four replacement migrations are **local drafts, not live acceptance**. Base module
`0b6ab7e902da8cf942ab9c8169c97cc1f0d0c3bc` pins core
`909a69a07dc19bec30bbe5729f566aee2a34fe3f`. Only the Classic instance implementations
were used for event dependencies. Existing applied migrations remain immutable.

Generate and check without a build, database or running server:

```sh
python3 forever/tools/low_plan_events.py --out-dir forever/sql/world
python3 -W ignore::ResourceWarning forever/tools/test_low_plan_events.py
```

The warning filter suppresses unclosed-read ResourceWarnings in the existing generic
Python checks; it does not suppress test failures. Twelve tests cover byte reproducibility,
all shipped plans' Python row/spawn checks, the original Turtle exports, original boss
and companion preservation, new row constraints, and the four event dependency graphs.
They do not execute the C++ loader, policy or host. The regular generic test runner still
builds its C++ probes; do not use it while builds are prohibited.

## Changes

- **Sunken Temple (95):** Atal'alarion uses a mandatory boss step instead of the
  inherited units hold, which stalls on preexisting corpses. Missing/despawned death
  evidence still pauses; no empty-scan success. Then both protector circuits, barrier 149431,
  Jammal'an/Ogom, then Weaver/Dreamscythe/Morphaz/Eranikus. The six protector pulls
  have NoDefer; the actual barrier must open, rather than trusting GetData(5), which
  updates on individual protector deaths. Reuse an exact shared route anchor and
  retrace existing move points to return to Jammal'an. Retain every original companion
  row once. Reverse route walkability and the altered floor transitions need live proof.
- **BRD (96):** Plugger death → wait bar door 170571 → Phalanx; Doom'rel first UI
  option (ordinal 1, menu 1947 DB option 0) → Tomb data 3/DONE → door 170577;
  two separate Flame Keeper loot/click excursions with item 11885 → Lyceum data
  4/DONE → doors 170573/170574. Move Magmus before the original route first crosses
  throne door 170575, then require that door open before crossing. The braziers use
  supported `open` (host lock check plus client-equivalent click), not unsupported
  `use_on`. The plan waits for genuine instance/door state; it does not force state.
- **LBRS (97):** required Gizrul boss row immediately after Halycon, radius 75 around
  the room and NoSkip. No invented static companion spawn. A missing/despawned summon
  pauses rather than silently declaring success. Add the shared boss-registry entry.
- **Orange Maraudon (98):** Celebras detour from the exact shared orange/purple anchor,
  then retrace that route and resume Landslide. Purple approach packs already owned
  by the orange prefix become moves; generator assertions prove their spawn membership.
  Add only Celebras's new companion and registry row. No purple-only Vyletongue.

## Required live and matching-DB checks

1. Every changed point and intervening link needs matching navmesh/floor validation;
   imported/reversed waypoints are provenance, not proof that reverse drops are walkable.
   Check bar ramp, balcony transitions, brazier floor stands and Maraudon return path.
2. Confirm Classic script/template bindings, unit_flags/npcflag, SmartAI, menu conditions
   for both teams, torch loot/lock data and consumption. `open` must activate each brazier
   once and advance the instance correctly. The draft does not port item spell execution.
3. Phalanx owns the delayed patrol-door callback after Plugger dies. Incidental party
   damage could kill him inside that ten-second window despite the explicit wait. This
   is an unresolved live risk, not an assurance of autonomous bar completion.
4. Fresh runs, partially completed instances, restart/resume, wipe/reset and dead/missing
   event NPCs need checks. Gizrul dying and despawning before his step may require a
   separately reviewed encounter-state fact in the host; this draft deliberately pauses
   when it lacks death proof. Seven failure/re-gossip and interrupted brazier completion
   are not proven by these data tests.
5. Existing unrelated route risks (e.g. Shadowforge mechanism and Maraudon water legs)
   remain outside this patch. No new HP-floor/event bypass, team override or raw forced
   door-open operation is introduced.

## Integration

Reserved filenames are `2026_12_03_95`–`98`. Picky owns `90`–`94`.
`plan_rows_forever.py` is unchanged; the separate generator calls its existing writer.
The only shared-test edit recognizes these replacement outputs in
`test_from_steps_reproduces`. Keep Picky's EVENT_BOSSES additions and high-plan writer
hook. A cherry-pick should not collide in the writer or migrations. Regenerate all four
and run the Python checks after combining branches, since a writer hook can still alter
output without a textual merge conflict. Do not replace the new ST export with the old
Turtle `--from-steps` output.

## Sunken Temple route accounting

The original export has 2,348 steps; the replacement has 4,328. The extra 1,980
are 494 reversed Dreamscythe move anchors, 496 reversed Weaver anchors (including
the shared junction), 495 forward Weaver anchors, 494 forward Dreamscythe anchors,
and one barrier check. The first two walks return from the protector circuits to
Jammal'an; the last two revisit the cleared circuits after he releases the dragons.
Atal'alarion's hold becomes a boss step one-for-one. All original combat and all
342 companion rows remain once; the retraces add neither combat nor companions.

The pinned Classic instance script at core `23275285f8e65fe69f33774242d3228e76f9ae0c`,
`classic_instance_sunken_temple.cpp:492–547`, requires all six protector deaths
before opening barrier 149431 and releasing Jammal'an/Ogom; Jammal'an's death
releases Weaver, Dreamscythe and Eranikus. That file is byte-identical to the
original audit's core `909a69a07dc19bec30bbe5729f566aee2a34fe3f`.
Thus moving complete dragon legs before Jammal'an would not fix the dependency.
This conservative retrace is deliberate, not an accidental doubled combat route.
It is not an optimized route or proof of reverse-path walkability; step counts
also do not establish elapsed run time. Floor transitions still need matching
navmesh/live validation before claiming autonomous completion.
