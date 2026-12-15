#pragma once
// The run leader's types only (DungeonRun::Run, Facts, State, Phase, StartFrom, UntilArgs, the constants): the first
// part of runtime/DungeonRunPolicy.h, without its functions. Include this from a header that only holds a Run.
#ifndef TB_RUN_POLICY_TYPES_ONLY
#define TB_RUN_POLICY_TYPES_ONLY
#define TB_RUN_POLICY_TYPES_ONLY_SET_BY_DUNGEON_RUN_TYPES
#endif
#include "DungeonRunPolicy.h"
#ifdef TB_RUN_POLICY_TYPES_ONLY_SET_BY_DUNGEON_RUN_TYPES
#undef TB_RUN_POLICY_TYPES_ONLY
#undef TB_RUN_POLICY_TYPES_ONLY_SET_BY_DUNGEON_RUN_TYPES
#endif
