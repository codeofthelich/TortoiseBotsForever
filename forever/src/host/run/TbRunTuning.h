#pragma once

// The run leader's live tuning (`TortoiseBots.Run.*`): the host reads the keys and hands the values to
// DungeonRun::SetTuning (runtime/DungeonRunTuning.h). The world loads them on every config load, so `.reload config`
// reaches a run that is already walking; the Turtle host never calls it and runs on the defaults.

namespace TortoiseBots
{
namespace run
{
namespace tuning
{
// Re-reads every key, clamps each to its documented range (out of range: clamped, named in one log line) and sets the
// run's tuning. World thread only (the config load runs there, as do the runs).
void LoadConfig();
} // namespace tuning
} // namespace run
} // namespace TortoiseBots
