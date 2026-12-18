#!/usr/bin/env bash
set -euo pipefail

HERE="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
ROOT_DIR="$(cd "${HERE}/.." && pwd)"
cd "${ROOT_DIR}"

echo "=== 1. Verifying Open Knowledge Format (OKF) Docs ==="
python3 tools/verify_okf.py
python3 tools/verify_manual_value_types.py
python3 tools/gen_docs_lists.py --check
echo "✓ OKF docs verified."

echo ""
echo "=== 1b. Verifying .bot Command Table Against Docs ==="
python3 tools/verify_command_docs.py
echo "✓ Command table documented."

echo ""
echo "=== 2. Verifying Slice Registry & Context ==="
python3 forever/tools/slice_gen_context.py --check
python3 forever/tools/slice_registry_check.py --quiet
python3 tools/gen_run_policy_api.py --check
echo "✓ Slice registry and context verified."

echo ""
echo "=== 3. Running Engine Unit Tests (discovered: tools/test_*.py) ==="
python3 -m unittest discover -s tools -p 'test_*.py'
echo "✓ Engine unit tests passed."

echo ""
echo "=== 3b. Running the whole forever/tools suite ==="
python3 forever/tools/run_tools_tests.py
echo "✓ Every forever/tools test ran checks and passed."

echo ""
echo "=== 4b. Running the ForeverLua test toolkit checks ==="
# forever/lua/check.sh: luac -p, luacheck when installed, and the mock test (lua5.4, no server).
if command -v lua5.4 >/dev/null 2>&1 || command -v lua >/dev/null 2>&1; then
    status=0
    bash forever/lua/check.sh || status=$?
    if [[ "${status}" -eq 0 ]]; then
        echo "✓ ForeverLua test toolkit verified (syntax, lint and mock test where the Lua 5.4 tools are installed)."
    elif [[ "${status}" -eq 2 ]]; then
        echo "⚠ ForeverLua test toolkit incomplete: every check that could run passed, but at least one was skipped"
        echo "  (needs a Lua 5.4 interpreter and luac 5.4 for the syntax and mock checks, and luacheck for the lint)."
    else
        exit "${status}"
    fi
else
    echo "ℹ Skipping the ForeverLua test toolkit checks (no lua5.4/lua on PATH)."
fi

echo ""
echo "=== 5. Running Standalone Policy Tests ==="
if command -v g++ >/dev/null 2>&1; then
    JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"
    BUILD_DIR="$(mktemp -d "${TMPDIR:-/tmp}/tortoisebots-verify-tests.XXXXXX")"
    trap 'rm -rf "${BUILD_DIR}"' EXIT
    export BUILD_DIR

    # Special case: needs a writable scratch directory as its argument.
    g++ -std=c++17 -Wall -Wextra -pedantic tools/test_log_file_rotation.cpp -o "${BUILD_DIR}/test_log_file_rotation"
    "${BUILD_DIR}/test_log_file_rotation" "${TMPDIR:-/tmp}"

    # Special case: the run trace's file writer builds from its own source and needs the thread library.
    g++ -std=c++17 -Wall -Wextra tools/test_run_trace_writer.cpp runtime/RunTraceWriter.cpp -pthread -o "${BUILD_DIR}/test_run_trace_writer"
    "${BUILD_DIR}/test_run_trace_writer" "${TMPDIR:-/tmp}"

    # Special case: the combat monitor's two-thread race test needs the stub
    # config, the service TU and ThreadSanitizer (TSan on this WSL needs
    # setarch -R; without it it aborts with "unexpected memory mapping").
    g++ -std=c++17 -O1 -g -fsanitize=thread -DCOMBAT_MONITOR_TEST_CONFIG -I. -Itools/tsan_stubs \
        tools/test_combat_monitor_service_race.cpp runtime/CombatMonitorService.cpp \
        -o "${BUILD_DIR}/test_combat_monitor_service_race" -pthread
    setarch "$(uname -m)" -R "${BUILD_DIR}/test_combat_monitor_service_race"

    # Special case: the combat monitor's service test needs the stub config
    # and the service TU (same seam as the race test, no sanitizer).
    g++ -std=c++17 -Wall -Wextra -DCOMBAT_MONITOR_TEST_CONFIG -I. -Itools/tsan_stubs \
        tools/test_combat_monitor_service.cpp runtime/CombatMonitorService.cpp \
        -o "${BUILD_DIR}/test_combat_monitor_service"
    "${BUILD_DIR}/test_combat_monitor_service"

    # Special case: the decision capture's tick-time assertion (2 ms per tick)
    # is a release-build budget, so this test is built with -O2. It is enforced
    # unless TB_RELAX_TIMING=1 is set on a busy shared box (see the test's header comment).
    g++ -std=c++17 -O2 -Wall -Wextra tools/test_decision_capture_codec.cpp \
        -o "${BUILD_DIR}/test_decision_capture_codec"
    "${BUILD_DIR}/test_decision_capture_codec"

    # Special case: the decision capture's file side builds with the run trace
    # writer it queues through and needs the thread library.
    g++ -std=c++17 -O2 -Wall -Wextra tools/test_decision_capture_files.cpp \
        runtime/RunTraceWriter.cpp runtime/DecisionCaptureFiles.cpp -pthread \
        -o "${BUILD_DIR}/test_decision_capture_files"
    "${BUILD_DIR}/test_decision_capture_files"

    # Special case: the replay tool is not a discovered test. Build it and replay
    # the committed synthetic fixture through its own `run` command.
    g++ -std=c++17 -O2 -Wall -Wextra tools/replay_decisions.cpp -o "${BUILD_DIR}/replay_decisions"
    "${BUILD_DIR}/replay_decisions" run tools/fixtures/decisions/synthetic-pull.json

    # Every other standalone test: discover the sources, compile and run in parallel.
    mapfile -t CPP_TESTS < <(printf '%s\n' tools/test_*.cpp | grep -v '^tools/test_log_file_rotation\.cpp$' | grep -v '^tools/test_run_trace_writer\.cpp$' | grep -v '^tools/test_combat_monitor_service_race\.cpp$' | grep -v '^tools/test_combat_monitor_service\.cpp$' | grep -v '^tools/test_decision_capture_codec\.cpp$' | grep -v '^tools/test_decision_capture_files\.cpp$')

    compile_one() {
        local src="$1" name
        name="$(basename "${src}" .cpp)"
        if ! g++ -std=c++17 -Wall -Wextra -I. -Iforever/src "${src}" -o "${BUILD_DIR}/${name}" 2> "${BUILD_DIR}/${name}.compile.log"; then
            echo "COMPILE FAILED: ${name} (last 20 lines):"
            tail -n 20 "${BUILD_DIR}/${name}.compile.log" | sed 's/^/    /'
            return 1
        fi
        rm -f "${BUILD_DIR}/${name}.compile.log"
    }

    run_one() {
        local src="$1" name
        name="$(basename "${src}" .cpp)"
        [[ -x "${BUILD_DIR}/${name}" ]] || return 0 # compile failure already reported
        if ! "${BUILD_DIR}/${name}" > "${BUILD_DIR}/${name}.run.log" 2>&1; then
            echo "TEST FAILED: ${name} (output):"
            sed 's/^/    /' "${BUILD_DIR}/${name}.run.log"
            return 1
        fi
        rm -f "${BUILD_DIR}/${name}.run.log"
    }
    export -f compile_one run_one

    FAILED=0
    printf '%s\n' "${CPP_TESTS[@]}" | xargs -P "${JOBS}" -I{} bash -c 'compile_one "$@"' _ {} || FAILED=1
    printf '%s\n' "${CPP_TESTS[@]}" | xargs -P "${JOBS}" -I{} bash -c 'run_one "$@"' _ {} || FAILED=1

    if [[ "${FAILED}" -ne 0 ]]; then
        echo "✗ Standalone policy tests FAILED."
        exit 1
    fi
    echo "✓ $((${#CPP_TESTS[@]} + 6)) standalone policy tests verified (compiled and run in parallel, ${JOBS} jobs)."
else
    echo "ℹ Skipping standalone policy tests (no g++ on PATH)."
fi

echo ""
echo "=== 6. Running Decision Trail Self-Test ==="
python3 tools/check_decision_trail.py --self-test
echo "✓ Decision trail self-test verified."

echo ""
echo "=== 7. Verifying the Forever Config Ships Only Keys It Reads ==="
python3 forever/tools/gen_aiplayerbot_conf.py --check
echo "✓ Forever config keys verified (the rows and wiring tests run in step 3b)."

echo ""
echo "=========================================="
echo "🎉 ALL TORTOISEBOTS CHECKS PASSED CLEANLY!"
echo "=========================================="
