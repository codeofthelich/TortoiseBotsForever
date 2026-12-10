"""Wiring pins for the auto-started observability dashboard (issue #417): the server starts the dashboard program itself.

Proves, by reading the sources, that (1) the launcher is a host file with no database call, (2) it is off unless the module and
telemetry are on and the AutoStart key says so, (3) the program starts once, after the module's data tables are written, and is
stopped with the world, (4) a dashboard already answering on a port in the span is reused instead of a second copy, (5) the
ForeverCore settings come from the server config, (6) a GM sees the address after logging in, (7) the keys and their code
fallbacks match forever/conf/tortoisebots.conf.dist, and (8) the file is in both builds.

Run: python3 -m unittest forever/tools/test_dashboard_autostart_wiring.py
"""
import pathlib
import re
import shutil
import subprocess
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[2]
LAUNCHER_CPP = ROOT / "forever/src/host/TbDashboardLauncher.cpp"
LAUNCHER_H = ROOT / "forever/src/host/TbDashboardLauncher.h"
POLICY = ROOT / "forever/src/host/TbDashboardAutostartPure.h"
PROBE = ROOT / "forever/src/host/TbDashboardProbe.h"
SCRIPTS = ROOT / "forever/src/TbScripts.cpp"
CONF = ROOT / "forever/conf/tortoisebots.conf.dist"
DOC = ROOT / "docs/server/dashboard.md"
CMAKE = ROOT / "CMakeLists.txt"
MAIN_GO = ROOT / "tools/observability/cmd/server/main.go"


def text(path):
    return path.read_text()


def conf_value(key):
    match = re.search(r"(?m)^%s\s*=\s*(.*?)\s*$" % re.escape(key), text(CONF))
    if not match:
        raise AssertionError("%s missing from forever/conf/tortoisebots.conf.dist" % key)
    return match.group(1).strip()


class DashboardAutostartWiring(unittest.TestCase):
    def test_launcher_is_a_host_file(self):
        for path in (LAUNCHER_CPP, LAUNCHER_H, POLICY, PROBE):
            self.assertTrue(path.is_file(), "%s missing" % path)
        cpp = text(LAUNCHER_CPP)
        self.assertIn('#include "TbDashboardAutostartPure.h"', cpp)
        self.assertIn('#include "TbDashboardProbe.h"', cpp)
        for call in ("dashboard_autostart::LocateBinary", "dashboard_autostart::ChooseHttpPort",
                     "dashboard_autostart::EffectiveHttpHost", "dashboard_autostart::BuildLaunchPlan"):
            self.assertIn(call, cpp)

    def test_port_check_uses_the_configured_bind_address(self):
        # The dashboard can bind one specific address or IPv6; checking fixed IPv4 loopback would miss a listener
        # there and pick an occupied port.
        cpp = text(LAUNCHER_CPP)
        self.assertIn("dashboard_probe::Probe(cfg.httpHost, port)", cpp)
        probe = text(PROBE)
        self.assertIn("getaddrinfo(", probe)
        self.assertIn("dashboard_autostart::ProbeHost(bindHost)", probe)
        self.assertIn("AF_UNSPEC", probe)
        self.assertIn("inline std::string ProbeHost(", text(POLICY))

    def test_windows_child_keeps_the_server_working_directory(self):
        # A relative LogsDir or catalog setting must name the folder the module wrote to, so the child inherits the
        # server's working directory instead of the program's folder.
        cpp = text(LAUNCHER_CPP)
        call = re.search(r"CreateProcessA\((.*?)\);", cpp, re.S)
        self.assertIsNotNone(call)
        args = [arg.strip() for arg in call.group(1).split(",")]
        self.assertEqual(len(args), 10)
        self.assertEqual(args[7], "nullptr", "lpCurrentDirectory must inherit the server's folder")
        self.assertNotIn("binDir", cpp)

    def test_bind_host_is_normalized_for_the_daemon(self):
        # net.Listen takes neither "[::1]" nor "*"; the probe and the flag must get the same usable form.
        self.assertIn('"-http-host=" + NormalizeBindHost(in.httpHost)', text(POLICY))
        self.assertIn("dashboard_autostart::NormalizeBindHost(", text(LAUNCHER_CPP))

    def test_stop_lets_the_dashboard_flush_before_killing_it(self):
        # The daemon spends up to 5 s draining HTTP and 10 s flushing queued fights; a 1 s kill loses them. The
        # launcher's own wait starts at the request, before the daemon reads it, so it must outlast both budgets.
        cpp = text(LAUNCHER_CPP)
        self.assertIn("constexpr int kStopGraceMs = 20000;", cpp)
        self.assertIn("CREATE_NEW_PROCESS_GROUP", cpp)
        main_go = text(MAIN_GO)
        self.assertIn("shutdownTimeout        = 5 * time.Second", main_go)
        self.assertIn("historyShutdownTimeout = 10 * time.Second", main_go)
        grace = int(re.search(r"constexpr int kStopGraceMs = (\d+);", cpp).group(1))
        self.assertGreater(grace, 15000, "the hard stop must leave room beyond the daemon's 5 s + 10 s budgets")
        stop = re.search(r"void Stop\(\)\s*\{(.*)\n\}", cpp, re.S).group(1)  # greedy: Stop is the last function; a lazy match ends at the first inner block
        self.assertIn("g_childStdinWrite", stop)
        # Linux: SIGTERM, then up to the grace period for the daemon's own shutdown.
        self.assertIn("waited < kStopGraceMs", stop)
        self.assertIn("CreatePipe(&hChildStdin, &hStdinWrite", cpp)

    def test_windows_stop_asks_the_daemon_then_kills_it(self):
        # Windows has no SIGTERM, and a CREATE_NO_WINDOW child runs on a hidden console of its own that Ctrl+Break never
        # reaches (the Windows live check of 55e74e901). The launcher closes the child's stdin pipe instead; the daemon
        # reads it (TBDASH_STOP_ON_STDIN_EOF) and takes its normal shutdown, and the hard stop waits that budget out.
        cpp = text(LAUNCHER_CPP)
        stop = re.search(r"void Stop\(\)\s*\{(.*)\n\}", cpp, re.S).group(1)
        win = stop[stop.index("#ifdef _WIN32"):stop.index("#else")]
        self.assertNotIn("GenerateConsoleCtrlEvent(", win)
        self.assertIn("CloseHandle(static_cast<HANDLE>(g_childStdinWrite));", win)
        # The handshake decides the wait; Stop() never probes the network or guesses from timing.
        self.assertIn("PeekNamedPipe(static_cast<HANDLE>(g_childReadyRead)", win)
        self.assertIn("if (requested && (!checked || answered))", win)
        self.assertIn("WaitForSingleObject(proc, kStopGraceMs)", win)
        self.assertNotIn("dashboard_probe::Probe(", win)
        self.assertNotIn("kStopRequestConfirmMs", cpp)
        self.assertLess(win.index("CloseHandle(static_cast<HANDLE>(g_childStdinWrite))"),
                        win.index("TerminateProcess(proc, 0)"),
                        "the stop request must go out before the hard stop")
        # The daemon reads stdin only when the Windows launch plan asks it to, and never the server's own stdin when the
        # pipe could not be made.
        policy = text(POLICY)
        self.assertIn('plan.env.push_back({"TBDASH_STOP_ON_STDIN_EOF", in.windows ? "1" : "0"});', policy)
        self.assertIn('plan.env.push_back({"TBDASH_READY_HANDLE", "0"});', policy)
        self.assertIn("kv.value = \"0\";", cpp)
        self.assertIn("kv.value = std::to_string(reinterpret_cast<std::uintptr_t>(hReadyWrite));", cpp)
        main_go = text(ROOT / "tools/observability/cmd/server/main.go")
        self.assertIn('flag.Bool("stop-on-stdin-eof"', main_go)
        self.assertIn("acknowledgeStopRequest()", main_go)
        self.assertIn('os.Getenv("TBDASH_READY_HANDLE")', main_go)
        self.assertIn("stopOnStdinEnd(ctx, os.Stdin)", main_go)
        self.assertIn("firstRead := make(chan struct{})", main_go)
        self.assertIn("in.Read(buf)", main_go)
        self.assertIn("Stopping on stdin end of file", main_go)
        shutdown = text(ROOT / "tools/observability/cmd/server/shutdown_test.go")
        self.assertIn("TestStdinEndFlushesQueuedFight", shutdown)
        handshake = text(ROOT / "tools/observability/cmd/server/stoprequest_test.go")
        self.assertIn("TestAcknowledgeStopHandleWritesOneByte", handshake)
        self.assertNotIn("no stop request can reach it on Windows", text(DOC))

    def test_stop_is_armed_before_ingestion(self):
        # A stop that arrives during startup must never be missed: the signal and stdin handling are armed before the
        # blocking startup work, ingestion starts after all of it, and a stop seen before then flushes instead of ingesting.
        main_go = text(MAIN_GO)
        armed = main_go.index("signal.NotifyContext(")
        stdin_armed = main_go.index("stopOnStdinEnd(ctx, os.Stdin)")
        icon_cache = main_go.index("iconCache := iconCacheDir()")
        self.assertLess(armed, icon_cache, "the stop signal must be armed before the blocking startup work")
        self.assertLess(stdin_armed, icon_cache, "the stdin stop must be armed before the blocking startup work")
        self.assertLess(main_go.index("flag.Parse()"), stdin_armed,
                        "the stdin reader must follow the flag, or -stop-on-stdin-eof would be ignored")
        after_first_stop = main_go[armed:stdin_armed]
        self.assertIn("<-ctx.Done()", after_first_stop)
        restore = after_first_stop[after_first_stop.index("<-ctx.Done()"):]
        self.assertIn("stop()", restore, "a second stop signal must end a stalled startup")
        start = main_go.index("udpListener.StartContext(ctx)")
        gate = main_go.index("stopDuringStartup(")
        self.assertLess(main_go.index("httpListener, port, err := listenHTTP("), start,
                        "the web port is settled before ingestion can accept a fight")
        self.assertLess(gate, start, "a stop seen during startup must be handled before ingestion starts")
        self.assertLess(main_go.index("history.Open("), start)
        helper = main_go[main_go.index("func stopDuringStartup("):]
        self.assertIn("fights.Close(deadline)", helper)
        shutdown = text(ROOT / "tools/observability/cmd/server/startupstop_test.go")
        self.assertIn("TestStopDuringStartupFlushesQueuedHistory", shutdown)
        listener_go = text(ROOT / "tools/observability/internal/udp/listener.go")
        self.assertIn("func (l *Listener) StartContext(ctx context.Context) error", listener_go)
        startcontext = text(ROOT / "tools/observability/internal/udp/startcontext_test.go")
        self.assertIn("TestStartContextDoesNotOpenIngestionWhenCancelled", startcontext)

    def test_stop_aborts_the_port_scan(self):
        # Stop() joins the worker, which may sit in the ten-port probe loop; the flag check keeps the join short.
        cpp = text(LAUNCHER_CPP)
        self.assertIn("ChooseHttpPortAvoiding(cfg.httpPort, cfg.serverPorts,", cpp)
        self.assertIn("[] { return g_stopping.load(); }", cpp)
        policy = text(POLICY)
        self.assertIn("if (shouldStop())", policy)
        self.assertIn("return PortChoice{};", policy)

    def test_the_dashboard_never_takes_a_port_of_the_server(self):
        # Windows live check of 55e74e901: with WorldServerPort = 8095 (the dashboard's default port) the dashboard took
        # 8095 in OnWorldInitialized, before the world network started, and the world stopped ("Failed to initialize
        # network"). The server's own ports are read at Start() and kept out of the choice.
        cpp = text(LAUNCHER_CPP)
        ports = cpp[cpp.index("dashboard_autostart::ServerPorts ServerTcpPorts()"):cpp.index("uint16_t ConfiguredHttpPort()")]
        # The world port is the core's own loaded (clamped) value; the others go through the core's conversions
        # (review of 4238895f1: an out-of-range setting was dropped while the core still listened on it).
        self.assertIn("sWorld->getIntConfig(CONFIG_PORT_WORLD)", ports)
        self.assertIn("ServerPortsFromConfig(", ports)
        for key, default in (("Ra.Port", 3443), ("SOAP.Port", 7878), ("StatusServer.Port", 8087)):
            self.assertIn('GetIntDefault("%s", %d)' % (key, default), ports)
        self.assertNotIn("port <= 65535", ports)
        start = re.search(r"void Start\(\)\s*\{(.*?)\n\}", cpp, re.S).group(1)
        self.assertIn("cfg.serverPorts = ServerTcpPorts();", start)
        self.assertNotIn("ServerTcpPorts()", cpp[cpp.index("void Worker(LaunchConfig cfg)"):cpp.index("uint16_t HttpPort()")])
        self.assertIn("is one this server opens itself", cpp)
        # The daemon binds exactly the chosen port (review of eddc58d47): its own scan has no exclusions, so the
        # auto-start passes -http-port-exact and the daemon honours it.
        self.assertIn('plan.args.push_back("-http-port-exact");', text(ROOT / "forever/src/host/TbDashboardAutostartPure.h"))
        main_go = text(ROOT / "tools/observability/cmd/server/main.go")
        self.assertIn('flag.Bool("http-port-exact"', main_go)
        self.assertIn("listenHTTP(*httpHost, *httpPort, *httpPortExact)", main_go)
        self.assertNotIn("dashboard_autostart::ChooseHttpPort(", cpp)

    def test_child_death_clears_running(self):
        # Running() gates the GM login line; a dashboard that dies mid-run must stop advertising its URL.
        cpp = text(LAUNCHER_CPP)
        self.assertIn("MonitorChild(", cpp)
        self.assertIn("g_running.store(false);", cpp)
        stop = re.search(r"void Stop\(\)\s*\{(.*)\n\}", cpp, re.S).group(1)  # greedy: Stop is the file's last function
        self.assertIn("g_running.store(false);", stop)

    def test_catalog_filenames_are_forwarded(self):
        # The module can write its catalogs anywhere; the daemon must read those files, not fixed names in -data-dir.
        cpp = text(LAUNCHER_CPP)
        self.assertIn('GetStringDefault("TortoiseBots.Dashboard.ItemsFile", "")', cpp)
        self.assertIn('GetStringDefault("TortoiseBots.Dashboard.UiMapsFile", "")', cpp)
        policy = text(POLICY)
        self.assertIn('"-items-file=" + in.itemsFile', policy)
        self.assertIn('"-uimaps-file=" + in.uimapsFile', policy)

    def test_no_database_access(self):
        # The launcher only reads the core's config; the dashboard program talks to the databases itself.
        for path in (LAUNCHER_CPP, POLICY):
            body = text(path)
            for word in ("PreparedStatement", "->Query(", ".Query(", "SELECT ", "INSERT ", "DELETE FROM"):
                self.assertNotIn(word, body, "%s names %s" % (path.name, word))

    def test_off_unless_module_and_telemetry_and_the_key_are_on(self):
        cpp = text(LAUNCHER_CPP)
        self.assertIn('GetBoolDefault("TortoiseBots.Dashboard.Enable", true)', cpp)
        self.assertIn("BotMgr::Instance().Enabled()", cpp)
        start = re.search(r"void Start\(\)\s*\{(.*?)\n\}", cpp, re.S).group(1)
        self.assertIn("if (!Enabled())", start, "the module and the telemetry switch gate the start")
        self.assertIn('GetBoolDefault("TortoiseBots.Dashboard.AutoStart", true)', start)
        # Exactly one program per server process.
        self.assertIn("g_started.exchange(true)", start)

    def test_starts_after_the_data_tables_and_stops_with_the_world(self):
        scripts = text(SCRIPTS)
        self.assertEqual(scripts.count("dashboard_launch::Start();"), 1)
        self.assertEqual(scripts.count("dashboard_launch::Stop();"), 1)

        init = re.search(r"void OnWorldInitialized\(\) override\s*\{(.*?)\n    \}", scripts, re.S).group(1)
        self.assertIn("dashboard_launch::Start();", init)
        self.assertLess(init.index("TortoiseBots::Dashboard::WriteItemsFile();"),
                        init.index("dashboard_launch::Start();"),
                        "the dashboard must find the module's tables")

        shutdown = re.search(r"void OnShutdown\(\) override\s*\{(.*?)\n    \}", scripts, re.S).group(1)
        self.assertIn("dashboard_launch::Stop();", shutdown)
        self.assertLess(shutdown.index('BotMgr::Instance().LogoutAll("server shutdown");'),
                        shutdown.index("dashboard_launch::Stop();"),
                        "the last roster must reach the dashboard before it stops")

    def test_an_existing_dashboard_is_reused(self):
        cpp = text(LAUNCHER_CPP)
        self.assertIn("choice.alreadyRunning", cpp)
        already = cpp.index("if (choice.alreadyRunning)")
        spawn = cpp.index("posix_spawn") if "posix_spawn" in cpp else cpp.index("CreateProcessA")
        self.assertLess(already, spawn, "the reuse check must come before the program is started")

    def test_only_the_program_it_started_is_stopped(self):
        cpp = text(LAUNCHER_CPP)
        stop = re.search(r"void Stop\(\)\s*\{(.*?)\n\}", cpp, re.S).group(1)
        self.assertIn("g_childPid > 0", stop)
        self.assertIn("g_childProcess", stop)
        # A reused dashboard was never spawned, so it has no child handle and is left running.
        self.assertNotIn("kill(0", stop)

    def test_forever_settings_come_from_the_server(self):
        cpp = text(LAUNCHER_CPP)
        self.assertIn('"-core=forever"', text(POLICY))
        for key in ("LoginDatabase.Info", "CharacterDatabase.Info", "WorldDatabase.Info", "LogsDir"):
            self.assertIn(key, cpp)
        self.assertIn('GetStringDefault("TortoiseBots.Dashboard.DataDir", "")', cpp)
        self.assertIn('GetStringDefault("TortoiseBots.Dashboard.ArtDir", "")', cpp)
        self.assertIn('GetBoolDefault("TortoiseBots.Dashboard.Ui3D", true)', cpp)
        self.assertIn('GetIntDefault("TortoiseBots.Dashboard.HttpPort", kDefaultHttpPort)', cpp)
        self.assertIn("constexpr uint16_t kDefaultHttpPort = 8095;", cpp)
        self.assertIn('GetStringDefault("TortoiseBots.Dashboard.HttpHost", "")', cpp)
        self.assertIn('GetStringDefault("TortoiseBots.Dashboard.Bin", "")', cpp)

    def test_container_binds_all_interfaces(self):
        cpp = text(LAUNCHER_CPP)
        self.assertIn('"/.dockerenv"', cpp)
        self.assertIn('"/run/.containerenv"', cpp)
        policy = text(POLICY)
        self.assertIn('return inContainer ? "0.0.0.0" : "127.0.0.1";', policy)

    def test_a_gm_sees_the_address_after_logging_in(self):
        scripts = text(SCRIPTS)
        login = re.search(r"void OnLogin\(Player\* player, bool /\*firstLogin\*\/\) override", scripts)
        self.assertIsNotNone(login)
        body = scripts[login.start():]
        body = body[:body.index("void OnLevelChanged")]
        self.assertIn("dashboard_launch::HttpPort()", body)
        self.assertIn("SEC_GAMEMASTER", body)
        self.assertIn("http://localhost:%u/dashboard", body)
        self.assertIn("dashboard_launch::Enabled()", body)

    def test_code_fallbacks_match_the_shipped_conf(self):
        self.assertEqual(conf_value("TortoiseBots.Dashboard.AutoStart"), "1")
        self.assertEqual(conf_value("TortoiseBots.Dashboard.HttpPort"), "8095")
        self.assertEqual(conf_value('TortoiseBots.Dashboard.HttpHost'), '""')
        self.assertEqual(conf_value('TortoiseBots.Dashboard.Bin'), '""')
        self.assertEqual(conf_value('TortoiseBots.Dashboard.DataDir'), '""')
        self.assertEqual(conf_value('TortoiseBots.Dashboard.ArtDir'), '""')
        self.assertEqual(conf_value("TortoiseBots.Dashboard.Ui3D"), "1")

        cpp = text(LAUNCHER_CPP)
        self.assertIn('GetBoolDefault("TortoiseBots.Dashboard.AutoStart", true)', cpp)
        self.assertIn('GetIntDefault("TortoiseBots.Dashboard.HttpPort", kDefaultHttpPort)', cpp)
        self.assertIn("constexpr uint16_t kDefaultHttpPort = 8095;", cpp)
        self.assertIn('GetBoolDefault("TortoiseBots.Dashboard.Ui3D", true)', cpp)

        # Each key is documented where an operator looks for it.
        doc = text(DOC)
        for key in ("TortoiseBots.Dashboard.AutoStart", "TortoiseBots.Dashboard.HttpPort",
                    "TortoiseBots.Dashboard.HttpHost", "TortoiseBots.Dashboard.Bin",
                    "TortoiseBots.Dashboard.DataDir", "TortoiseBots.Dashboard.ArtDir",
                    "TortoiseBots.Dashboard.Ui3D"):
            self.assertIn(key, doc)

    def test_cpp_tests_build_and_pass(self):
        # The pure rules and the socket probe are separate binaries; run them here so a change that breaks either
        # fails the test suite, not only a manual command.
        if shutil.which("g++") is None:
            self.skipTest("no g++")
        build = pathlib.Path(tempfile.mkdtemp(prefix="dashboard-autostart-"))
        for source in (ROOT / "forever/tools/test_dashboard_autostart_policy.cpp",
                       ROOT / "forever/tools/test_dashboard_port_probe.cpp"):
            binary = build / source.stem
            built = subprocess.run(["g++", "-std=c++17", "-O1", "-Wall", "-Wextra", "-pthread",
                                    "-I", str(ROOT), str(source), "-o", str(binary)],
                                   capture_output=True, text=True, timeout=180)
            self.assertEqual(built.returncode, 0, "%s did not compile:\n%s%s" % (source.name, built.stdout, built.stderr))
            ran = subprocess.run([str(binary)], capture_output=True, text=True, timeout=120)
            self.assertEqual(ran.returncode, 0, "%s failed:\n%s%s" % (source.name, ran.stdout, ran.stderr))
            self.assertIn("checks passed", ran.stdout)

    def test_built_in_both_builds(self):
        # The CMake glob takes every forever/src file; only files named TbHost* (and the listed slice-only ones) are filtered.
        cmake = text(CMAKE)
        self.assertIn("${CMAKE_CURRENT_SOURCE_DIR}/forever/src/*.cpp", cmake)
        for line in cmake.splitlines():
            if "FILTER PRIVATE_SOURCES EXCLUDE" in line:
                self.assertNotIn("TbDashboardLauncher", line)

    def test_the_build_fetches_and_installs_the_program(self):
        # The build option, its release URL, the install of the program and the zone art, and the compile-time path a
        # server started from the build folder uses (TbDashboardLauncher.cpp). The configure behaviour is exercised by
        # forever/tools/test_dashboard_install.py.
        cmake = text(CMAKE)
        self.assertIn("option(TORTOISEBOTS_DASHBOARD_DOWNLOAD", cmake)
        self.assertIn("gitlab.com/tortoisebots/TortoiseBotsForever/-/releases/permalink/latest/downloads", cmake)
        self.assertIn("tortoise-observability-sha256.txt", cmake)
        self.assertIn('install(PROGRAMS "${TB_DASH_PATH}" DESTINATION "${TB_DASH_INSTALL_DIR}")', cmake)
        self.assertIn("TORTOISEBOTS_DASHBOARD_ART_DIR", cmake)
        self.assertIn('DESTINATION "${TB_DASH_INSTALL_DIR}/forever-art"', cmake)
        self.assertIn("TORTOISEBOTS_DASHBOARD_BUILD_PATH", cmake)
        self.assertIn("TORTOISEBOTS_DASHBOARD_BUILD_PATH", text(LAUNCHER_CPP))
        self.assertIn("kDownloadedDashboard", text(LAUNCHER_CPP))
        self.assertIn("dashboard_autostart::ResolveArtDir", text(LAUNCHER_CPP))


if __name__ == "__main__":
    unittest.main()
