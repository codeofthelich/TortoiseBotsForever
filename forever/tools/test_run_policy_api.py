#!/usr/bin/env python3
"""runtime/DungeonRunApi.gen.h stays in step with the run leader's TB_RUN_FN functions.

Split build mode compiles the run leader's body in one TU; every other module TU sees the declarations this file
holds. A stale file is a build error in the module and a wrong symbol in a test, so the generator's --check is a gate
step (tools/verify_all.sh, tools/gen_run_policy_api.py).
"""
import os
import subprocess
import sys
import unittest

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
BODY_TU = os.path.join(ROOT, "forever", "src", "host", "run", "TbRunPolicyBody.cpp")


class RunPolicyApiTest(unittest.TestCase):
    def test_generated_header_is_current(self):
        run = subprocess.run([sys.executable, os.path.join(ROOT, "tools", "gen_run_policy_api.py"), "--check"],
                             cwd=ROOT, capture_output=True, text=True)
        self.assertEqual(0, run.returncode, run.stdout + run.stderr)

    def test_body_tu_holds_only_the_define_and_the_include(self):
        code = []
        for line in open(BODY_TU, encoding="utf-8").read().split("\n"):
            if not line.strip() or line.lstrip().startswith("//"):
                continue
            code.append(line.strip())
        self.assertEqual(["#define TB_RUN_POLICY_BODY_TU 1", '#include "runtime/DungeonRunPolicy.h"'], code,
                         "a header included before DungeonRunPolicy.h would repeat the declared default arguments")

    def test_player_led_does_not_manually_inline_declare_dungeon_run_fns(self):
        with open(os.path.join(ROOT, "runtime", "PlayerLedPolicy.h"), encoding="utf-8") as f:
            player_led = f.read()
        self.assertNotIn("inline void ForgetLootAhead", player_led)


if __name__ == "__main__":
    unittest.main()
