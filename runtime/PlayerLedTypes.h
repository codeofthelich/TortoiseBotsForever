#pragma once
// The player-led run's types only (PlayerLed::State and the start words): the first part of runtime/PlayerLedPolicy.h,
// without the body that needs the run leader's functions. Include this from a header that only holds a State.
#ifndef TB_RUN_POLICY_TYPES_ONLY
#define TB_RUN_POLICY_TYPES_ONLY
#define TB_RUN_POLICY_TYPES_ONLY_SET_BY_PLAYER_LED_TYPES
#endif
#include "PlayerLedPolicy.h"
#ifdef TB_RUN_POLICY_TYPES_ONLY_SET_BY_PLAYER_LED_TYPES
#undef TB_RUN_POLICY_TYPES_ONLY
#undef TB_RUN_POLICY_TYPES_ONLY_SET_BY_PLAYER_LED_TYPES
#endif
