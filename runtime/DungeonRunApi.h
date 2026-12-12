#pragma once

// Split build mode: the module only (CMakeLists.txt defines TB_RUN_POLICY_SPLIT) sees the run leader's types plus the
// declarations of the functions the glue calls (runtime/DungeonRunApi.gen.h), while ONE TU compiles the body
// (host/run/TbRunPolicyBody.cpp, TB_RUN_POLICY_BODY_TU). A body function the glue calls is marked TB_RUN_FN, which is
// `inline` without the define and empty with it: after adding one, run python3 tools/gen_run_policy_api.py.

#ifdef TB_RUN_POLICY_SPLIT
#define TB_RUN_FN
#else
#define TB_RUN_FN inline
#endif

namespace TortoiseBots {
namespace DungeonRun {
}
} // namespace TortoiseBots
