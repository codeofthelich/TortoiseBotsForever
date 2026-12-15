package main

import (
	"context"
	"crypto/rand"
	"encoding/hex"
	"encoding/json"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"math"
	"net"
	"net/http"
	"net/url"
	"os"
	"os/signal"
	"path/filepath"
	"runtime"
	"strconv"
	"strings"
	"syscall"
	"time"
	_ "time/tzdata"

	"github.com/gorilla/websocket"
	"github.com/prometheus/client_golang/prometheus/promhttp"

	"tortoise-observability/internal/agentmaps"
	"tortoise-observability/internal/armory"
	"tortoise-observability/internal/auth"
	"tortoise-observability/internal/bosstactics"
	"tortoise-observability/internal/combat"
	"tortoise-observability/internal/control"
	"tortoise-observability/internal/dungeons"
	"tortoise-observability/internal/foreveritems"
	"tortoise-observability/internal/history"
	"tortoise-observability/internal/lanes"
	"tortoise-observability/internal/live"
	"tortoise-observability/internal/mapart"
	"tortoise-observability/internal/mapdir"
	"tortoise-observability/internal/mechanics"
	"tortoise-observability/internal/metrics"
	"tortoise-observability/internal/model"
	"tortoise-observability/internal/model3d"
	"tortoise-observability/internal/plans"
	"tortoise-observability/internal/ringbuf"
	"tortoise-observability/internal/scene3d"
	"tortoise-observability/internal/state"
	"tortoise-observability/internal/udp"
	"tortoise-observability/internal/underperf"
	"tortoise-observability/internal/ws"
	"tortoise-observability/web"
)

// acknowledgeStopRequest answers the worldserver's Windows stop-request handshake. The launcher passes the write end of a
// pipe here; one byte before any database or network work tells it this program reads stdin for its stop request. A
// program from before the handshake never answers, so the launcher ends it at once instead of waiting for a flush it
// cannot do. Elsewhere the variable is neither set nor read.
func acknowledgeStopRequest() {
	acknowledgeStopHandle(os.Getenv("TBDASH_READY_HANDLE"), runtime.GOOS == "windows")
}

// acknowledgeStopHandle is acknowledgeStopRequest without the platform check, so a test can exercise the parsing and the
// write. "0" and an empty value mean no handshake.
func acknowledgeStopHandle(raw string, enabled bool) {
	if !enabled || raw == "" || raw == "0" {
		return
	}
	handle, err := strconv.ParseUint(raw, 10, 64)
	if err != nil {
		log.Printf("[HTTP] ignoring TBDASH_READY_HANDLE=%q: %v", raw, err)
		return
	}
	f := os.NewFile(uintptr(handle), "tbdash-ready")
	if f == nil {
		log.Printf("[HTTP] ignoring TBDASH_READY_HANDLE=%q: not a usable handle", raw)
		return
	}
	if _, err := f.Write([]byte{1}); err != nil {
		log.Printf("[HTTP] could not answer the worldserver's stop-request handshake: %v", err)
	}
	_ = f.Close()
}

func getEnv(key, fallback string) string {
	if val := os.Getenv(key); val != "" {
		return val
	}
	return fallback
}

// flagSet reports whether the command line set a flag (an explicit empty value included).
func flagSet(name string) bool {
	set := false
	flag.Visit(func(f *flag.Flag) {
		if f.Name == name {
			set = true
		}
	})
	return set
}

// defaultHistoryDir is the history folder beside the activity state file (the writable mount); "" keeps the history off.
func defaultHistoryDir(stateFile string) string {
	if stateFile == "" {
		return ""
	}
	return filepath.Join(filepath.Dir(stateFile), "fight-history")
}

func getEnvInt(key string, fallback int) int {
	if val := os.Getenv(key); val != "" {
		if i, err := strconv.Atoi(val); err == nil {
			return i
		}
	}
	return fallback
}

// defaultIconCacheDir is per-user, not a shared temporary path: the icon cache is writable state, so every account on the
// host must not be able to see or replace it.
func defaultIconCacheDir() string {
	if dir, err := os.UserCacheDir(); err == nil {
		return filepath.Join(dir, "tortoise-observability", "icons")
	}
	return filepath.Join(os.TempDir(), "tortoise-observability", "icons")
}

// iconCacheDir returns the directory the icon cache lives in, created 0700, or "" when it is unusable. A symlink at that
// path is refused rather than followed.
func iconCacheDir() string {
	dir := getEnv("ICON_CACHE_DIR", "")
	if dir == "" {
		dir = defaultIconCacheDir()
	}
	info, err := os.Lstat(dir)
	if err == nil {
		if info.Mode()&os.ModeSymlink != 0 || !info.IsDir() {
			return ""
		}
		return dir
	}
	if !os.IsNotExist(err) || os.MkdirAll(dir, 0700) != nil {
		return ""
	}
	return dir
}

// iconFileIsRegular reports whether the cache entry is a regular file, never a symlink.
func iconFileIsRegular(path string) bool {
	info, err := os.Lstat(path)
	return err == nil && info.Mode().IsRegular()
}

// writeIconFile publishes one icon through a temporary file and a rename, so a reader never sees a half-written icon. An
// existing path that is not a regular file is refused, so a symlink in the cache never receives the bytes.
func writeIconFile(dir, name string, data []byte) bool {
	target := filepath.Join(dir, name+".jpg")
	if info, err := os.Lstat(target); err == nil && !info.Mode().IsRegular() {
		return false
	}
	tmp, err := os.CreateTemp(dir, ".icon-*.tmp")
	if err != nil {
		return false
	}
	tmpName := tmp.Name()
	if _, err := tmp.Write(data); err != nil {
		_ = tmp.Close()
		_ = os.Remove(tmpName)
		return false
	}
	if err := tmp.Close(); err != nil {
		_ = os.Remove(tmpName)
		return false
	}
	if err := os.Rename(tmpName, target); err != nil {
		_ = os.Remove(tmpName)
		return false
	}
	return true
}

func main() {
	acknowledgeStopRequest()
	// A container restart sends SIGTERM (Ctrl+C, SIGINT), and the Windows auto-start closes this process's stdin: both
	// must be readable before the first startup step that can block, or a stop during startup is missed and ingestion
	// may accept a fight no shutdown will flush.
	ctx, stop := signal.NotifyContext(context.Background(), os.Interrupt, syscall.SIGTERM)
	defer stop()
	// Once the first stop is in, give the signals their default disposition back: a startup step stalled on a disk or a
	// database read must not become unkillable now that the handlers are armed this early.
	go func() {
		<-ctx.Done()
		stop()
	}()
	httpPort := flag.Int("http-port", getEnvInt("HTTP_PORT", 8095), "HTTP server port")
	// The worldserver's auto-start picks a free port that is none of its own (world, RA, SOAP, status) and passes it with
	// this flag: moving to a higher port here could land on a port the worldserver opens right after.
	httpPortExact := flag.Bool("http-port-exact", getEnv("TBDASH_HTTP_PORT_EXACT", "") == "1", "Listen on -http-port only and exit if it is taken, never on a higher port (the worldserver's auto-start sets it; env TBDASH_HTTP_PORT_EXACT=1)")
	// 127.0.0.1 by default: the dashboard is a management surface, so it must
	// not silently listen on all interfaces. Containers and LAN setups set
	// 0.0.0.0 (HTTP_HOST) to make the port publishable.
	httpHost := flag.String("http-host", getEnv("HTTP_HOST", "127.0.0.1"), "HTTP server bind address (127.0.0.1 = local only, 0.0.0.0 = all interfaces, for containers/LAN)")
	udpHost := flag.String("udp-host", getEnv("UDP_HOST", "127.0.0.1"), "UDP telemetry listen address")
	udpPort := flag.Int("udp-port", getEnvInt("UDP_PORT", 9195), "UDP telemetry listener port")
	forwardUDP := flag.String("forward-udp", getEnv("FORWARD_UDP", ""), "Comma-separated host:port list; every telemetry datagram is also sent to each (empty = no forwarding)")
	acceptReplay := flag.Bool("accept-replay", getEnv("TBDASH_ACCEPT_REPLAY", "") == "1", "Accept replayed telemetry (`turtle-agent dashboard-replay` marks it with \"replay\":true); off by default so a recording never shadows a live module (env TBDASH_ACCEPT_REPLAY=1)")
	uiDefault := flag.String("ui", getEnv("TBDASH_UI", "v2"), "Default dashboard skin: v2 (dark navy and gold) or v1 (classic); each viewer can switch and the choice is kept in that browser (env TBDASH_UI)")
	ui3d := flag.Bool("ui-3d", getEnv("TBDASH_UI_3D", "") == "1", "Enable the UI v2 3D model viewer (env TBDASH_UI_3D=1)")
	// The shipped module's auto-start passes -core=forever. The daemon serves
	// ForeverCore only, so the flag is a compatibility guard, not a choice.
	core := flag.String("core", getEnv("TBDASH_CORE", "forever"), "Core flavour; only \"forever\" is accepted (env TBDASH_CORE)")
	dbHost := flag.String("db-host", getEnv("DB_HOST", "127.0.0.1"), "MariaDB / MySQL host")
	dbPort := flag.Int("db-port", getEnvInt("DB_PORT", 3306), "MariaDB / MySQL port")
	dbUser := flag.String("db-user", getEnv("DB_USER", "mangos"), "MariaDB / MySQL user")
	dbPass := flag.String("db-pass", getEnv("DB_PASSWORD", "mangos"), "MariaDB / MySQL password")
	dbName := flag.String("db-name", getEnv("DB_LOGIN", "tw_logon"), "MariaDB / MySQL realmd database name")
	dbChar := flag.String("db-char", getEnv("DB_CHAR", "tw_char"), "MariaDB / MySQL characters database name")
	dbWorld := flag.String("db-world", getEnv("DB_WORLD", "tw_world"), "MariaDB / MySQL world database name")
	dbcDir := flag.String("dbc-dir", getEnv("DBC_DIR", ""), "Optional operator DBC directory (same files mangosd reads); enables talent trees when world talent mirrors are empty")
	dataDir := flag.String("data-dir", getEnv("TBDASH_DATA_DIR", ""), "Optional ForeverCore data directory containing tortoisebots-*.json (env TBDASH_DATA_DIR)")
	itemsFile := flag.String("items-file", getEnv("TBDASH_ITEMS_FILE", ""), "Optional ForeverCore item catalog JSON (tortoisebots-items.json) for item names, quality and item level (env TBDASH_ITEMS_FILE)")
	uimapsFile := flag.String("uimaps-file", getEnv("TBDASH_UIMAPS_FILE", ""), "Optional ForeverCore UiMap catalog JSON (tortoisebots-uimaps.json) for map names (env TBDASH_UIMAPS_FILE)")
	artDir := flag.String("art-dir", getEnv("TBDASH_ART_DIR", ""), "Optional ForeverCore art folder containing maps/ and icons/ (env TBDASH_ART_DIR)")
	issueMinAgeSec := flag.Int("issue-min-age-sec", getEnvInt("ISSUE_MIN_AGE_SEC", 300), "Only surface bot issues that persist at least this many seconds")
	minGMLevel := flag.Int("min-gm-level", getEnvInt("MIN_GM_LEVEL", 2), "Minimum GM rank required for dashboard login (2 = gamemaster)")
	// An optional external commander dashboard (for example turtle-agent's
	// `turtle-agent dashboard`) that the Commanders tab embeds. Unset: the tab
	// shows what the module knows and nothing else.
	commanderURLRaw := flag.String("commander-url", getEnv("TBDASH_COMMANDER_URL", ""), "Optional URL of an external commander dashboard to embed in the Commanders tab (env TBDASH_COMMANDER_URL)")
	// Optional folder of real game-map pictures (turtle-agent `minimap-extract` output) for the Commanders tab maps. Never part of the
	// repository: the owner's own extracted assets. Unset: the maps keep their plain grid.
	mapDirRaw := flag.String("map-dir", getEnv("TBDASH_MAP_DIR", ""), "Optional folder of map pictures (<id>.png + <id>.json from `turtle-agent minimap-extract`) drawn under the Commanders tab maps (env TBDASH_MAP_DIR)")
	// Optional world-map folder for the World map tab: <map id>.json manifests, their PNG tiles, world.json and the two zone files,
	// all produced by forever-agent's tools/mapart/export_mapart.py from your own client. Read-only and off by default.
	mapArtDirRaw := flag.String("map-art-dir", getEnv("TBDASH_MAP_ART_DIR", ""), "Optional folder of pre-baked world-map pictures (<map id>.json, PNG tiles, world.json, zones.json) for the World map tab (env TBDASH_MAP_ART_DIR; empty = the tab explains how to make one)")
	// The run summaries the module's run trace recorder writes (`.bot trace`, AiPlayerbot.RunTrace.Dir under LogsDir). Read-only.
	// Unset: look in the usual places (logs/traces, traces) next to where the daemon runs, and keep looking until one exists.
	traceDir := flag.String("trace-dir", getEnv("TBDASH_TRACE_DIR", ""), "Folder of run trace summaries (<run>.summary.json) for the Dungeon runs tab; the module's AiPlayerbot.RunTrace.Dir (env TBDASH_TRACE_DIR)")
	traceScanSec := flag.Int("trace-scan-sec", getEnvInt("TBDASH_TRACE_SCAN_SEC", 10), "How often the trace folder is checked for new or changed summaries, in seconds")
	// Optional folder of turtle-agent run maps (`turtle-agent map`: one SVG per run, plus the single-file HTML replay with --html).
	// Read-only and off by default: unset, the Agent maps tab is hidden and its routes 404.
	agentMapsDirRaw := flag.String("agent-maps-dir", getEnv("TBDASH_AGENT_MAPS_DIR", ""), "Optional folder of turtle-agent run maps (`turtle-agent map` .svg and .html replays) listed in the Agent maps tab (env TBDASH_AGENT_MAPS_DIR)")
	// Optional folder of 3D scene files (forever-agent `scene3d-export` output: per-map GLB tiles, placements, WMO/M2 models), generated
	// locally from the operator's own game client and served read-only under /api/view3d/assets/. Unset: the view has no ground.
	scene3dDir := flag.String("scene3d-dir", getEnv("TBDASH_SCENE3D_DIR", ""), "Optional folder of 3D scene files from `forever-agent scene3d-export` served under /api/view3d/assets/ (env TBDASH_SCENE3D_DIR)")
	// Where the 3D view's dressed character models come from: a running forever-agent dashboard that answers
	// GET /api/view3d/char?spec=... (the view forwards the request there). Unset: the scene folder's exported
	// chars/ cache is served instead, and a unit without a model falls back to its race miniature.
	view3dAgentURL := flag.String("view3d-agent-url", getEnv("TBDASH_VIEW3D_AGENT_URL", ""), "Optional URL of a forever-agent dashboard started with the server's navmesh (--mmaps-dir): the 3D view's ground (/api/view3d/scene), exported scene files and character models are forwarded there (env TBDASH_VIEW3D_AGENT_URL)")
	view3dCharURL := flag.String("view3d-char-url", getEnv("TBDASH_VIEW3D_CHAR_URL", ""), "Optional URL of a forever-agent dashboard serving /api/view3d/char, where the 3D view gets dressed character models (env TBDASH_VIEW3D_CHAR_URL)")
	// Optional folder of patrol paths for the plan layer (turtle-agent `trash-check --dash-out`, or a `patrol-record` tb-patrols file).
	// Unset: the committed internal/plans/patrols.json only.
	patrolsDir := flag.String("patrols-dir", getEnv("TBDASH_PATROLS_DIR", ""), "Optional folder of patrol path files (turtle-agent trash-check --dash-out, or a tb-patrols patrol-record file) drawn on the plan layer (env TBDASH_PATROLS_DIR)")
	// The raid control relay (task A10): an authenticated SOAP forwarder for
	// allow-listed GM run, gear and revive lines. Off unless a SOAP URL, a
	// SOAP user and a mode-0600 password file are all configured.
	soapURL := flag.String("soap-url", getEnv("TBDASH_SOAP_URL", ""), "Game server SOAP URL for the raid control relay (env TBDASH_SOAP_URL; empty = controls off)")
	soapUser := flag.String("soap-user", getEnv("TBDASH_SOAP_USER", ""), "Game server SOAP account for the relay, rank 4 on test servers (env TBDASH_SOAP_USER; empty = controls off)")
	soapPasswordFile := flag.String("soap-password-file", getEnv("TBDASH_SOAP_PASSWORD_FILE", ""), "File holding the SOAP account password, mode 0600 or stricter (env TBDASH_SOAP_PASSWORD_FILE; empty = controls off)")
	controlMinGM := flag.Int("control-min-gm", getEnvInt("TBDASH_CONTROL_MIN_GM", 3), "Minimum dashboard session rank that may use the control relay (env TBDASH_CONTROL_MIN_GM)")
	controlAudit := flag.String("control-audit", getEnv("TBDASH_CONTROL_AUDIT", ""), "Where the control relay appends its audit lines (env TBDASH_CONTROL_AUDIT; empty = next to the activity state file)")
	devNoAuth := flag.Bool("dev-no-auth", false, "Disable Game Master authentication check for local dev testing")
	// The activity rollup is in-memory, so without this a dashboard restart
	// resets every counter. The file sits in the mounted icon-cache directory
	// by default (the only writable persistent path the deployment gives the
	// daemon) and is rewritten once a minute.
	activityStateFile := flag.String("activity-state-file",
		getEnv("ACTIVITY_STATE_FILE", filepath.Join(getEnv("ICON_CACHE_DIR", defaultIconCacheDir()), "activity-state.json")),
		"Where to persist the per-bot activity counters across dashboard restarts (empty disables)")
	// The fight history sits next to the activity state file by default (the same writable mount); an empty path turns it off.
	// The default is filled after Parse: it depends on this run's -activity-state-file, which the flag package cannot see while
	// the defaults are built.
	fightHistoryDir := flag.String("fight-history-dir", getEnv("TBDASH_FIGHT_HISTORY_DIR", ""),
		"Where the fight history keeps its day files (<dir>/<commander>/<YYYY-MM-DD>.jsonl); default next to the activity state file, empty disables (env TBDASH_FIGHT_HISTORY_DIR)")
	// Client zone art is not shipped: operators generate it from their own
	// client with scripts/gen_zone_maps.py into maps/ next to the binary.
	defaultMapsDir := "maps"
	if exe, err := os.Executable(); err == nil {
		defaultMapsDir = filepath.Join(filepath.Dir(exe), "maps")
	}
	mapsDir := flag.String("maps-dir", getEnv("MAPS_DIR", defaultMapsDir),
		"Zone art generated by scripts/gen_zone_maps.py")
	// Windows has no SIGTERM; the worldserver's auto-start holds the write end of this process's stdin and closes it to
	// ask for a clean stop. Off by default, so a hand-started daemon keeps its console input.
	stopOnStdinEOF := flag.Bool("stop-on-stdin-eof", getEnv("TBDASH_STOP_ON_STDIN_EOF", "") == "1", "Treat the end of stdin as a stop request, then drain HTTP and flush queued fights (the worldserver's auto-start sets it; env TBDASH_STOP_ON_STDIN_EOF=1)")
	flag.Parse()
	// After Parse: the value carries the environment default, so an explicit -stop-on-stdin-eof wins either way. Still
	// before the first blocking startup step, and the pipe keeps its end of file until the reader starts.
	var stdinFirstRead <-chan struct{}
	if *stopOnStdinEOF {
		var stopStdin context.CancelFunc
		ctx, stopStdin, stdinFirstRead = stopOnStdinEnd(ctx, os.Stdin)
		defer stopStdin()
		// Wait (bounded) for the watcher's first read before any startup step that could block: an end of file that was
		// already there is then always seen before HTTP and ingestion come up, instead of whenever the goroutine happens
		// to be scheduled. A live pipe that is merely quiet only costs the bound once per process.
		select {
		case <-stdinFirstRead:
		case <-ctx.Done():
		case <-time.After(stdinFirstReadBound):
		}
	}
	*core = strings.ToLower(strings.TrimSpace(*core))
	if *core == "" {
		*core = "forever"
	}
	if *core != "forever" {
		log.Fatalf("The dashboard serves ForeverCore only; -core %q is not supported", *core)
	}
	*uiDefault = normalizeUI(*uiDefault)
	if *uiDefault == "" {
		*uiDefault = "v2"
	}
	if *uiDefault != "v1" && *uiDefault != "v2" {
		log.Fatalf("Unknown -ui %q (want v1 or v2)", *uiDefault)
	}
	if !flagSet("db-name") && os.Getenv("DB_LOGIN") == "" {
		*dbName = "auth"
	}
	if !flagSet("db-char") && os.Getenv("DB_CHAR") == "" {
		*dbChar = "characters"
	}
	if !flagSet("db-world") && os.Getenv("DB_WORLD") == "" {
		*dbWorld = "world"
	}
	if !flagSet("fight-history-dir") && os.Getenv("TBDASH_FIGHT_HISTORY_DIR") == "" {
		*fightHistoryDir = defaultHistoryDir(*activityStateFile)
	}
	if art, _ := filepath.Glob(filepath.Join(*mapsDir, "*.webp")); len(art) > 0 {
		log.Printf("[Map] Serving %d generated zone maps from %s", len(art), *mapsDir)
	} else {
		log.Printf("[Map] No zone maps in %s; generate them with scripts/gen_zone_maps.py (see README)", *mapsDir)
	}

	log.Println("=====================================================")
	log.Println(" ForeverCore — Bot & Server Observability Platform")
	log.Println("=====================================================")

	// 1. Authoritative state store (roster snapshots, server status, anomalies)
	anomalies := ringbuf.New(1000)
	store := state.New(state.Config{
		IssueMinAge: time.Duration(*issueMinAgeSec) * time.Second,
	}, anomalies)

	// Activity counters survive a dashboard restart: restore the last
	// snapshot, then rewrite it every minute (one small JSON file, bounded by
	// the pool; never a per-tick DB read).
	if restored, err := store.RestoreActivity(*activityStateFile); err != nil {
		log.Printf("[Activity] state restore failed (%s): %v", *activityStateFile, err)
	} else if restored > 0 {
		log.Printf("[Activity] restored counters for %d bots from %s", restored, *activityStateFile)
	}
	go func() {
		for {
			time.Sleep(time.Minute)
			if err := store.SaveActivity(*activityStateFile); err != nil {
				log.Printf("[Activity] state save failed: %v", err)
			}
		}
	}()

	// 2. Prometheus metrics
	metricsRegistry := metrics.New()

	// 3. Session cookie signing: there is no shipped default key.
	sessionSecret := getEnv("SESSION_SECRET", "")
	if sessionSecret == "" {
		key := make([]byte, 32)
		if _, err := rand.Read(key); err != nil {
			log.Fatalf("Failed to generate a random session key: %v", err)
		}
		sessionSecret = hex.EncodeToString(key)
		log.Println("[Auth] SESSION_SECRET not set: generated a random session key; dashboard sessions end on restart (set SESSION_SECRET to keep them)")
	}

	authService, err := auth.NewService(auth.Config{
		DBHost:     *dbHost,
		DBPort:     *dbPort,
		DBUser:     *dbUser,
		DBPassword: *dbPass,
		DBName:     *dbName,
		SecretKey:  sessionSecret,
		MinGMLevel: *minGMLevel,
	})
	if err != nil {
		log.Fatalf("Failed to initialize auth service: %v", err)
	}
	log.Printf("[Auth] ForeverCore MySQL authentication ready against %s:%d/%s", *dbHost, *dbPort, *dbName)

	effectiveDataDir := *dataDir
	if effectiveDataDir == "" && *itemsFile != "" {
		effectiveDataDir = filepath.Dir(*itemsFile)
	}
	resolvedItemsFile := *itemsFile
	if resolvedItemsFile == "" && effectiveDataDir != "" {
		candidate := filepath.Join(effectiveDataDir, "tortoisebots-items.json")
		if _, err := os.Stat(candidate); err == nil {
			resolvedItemsFile = candidate
		}
	}
	resolvedUimapsFile := *uimapsFile
	if resolvedUimapsFile == "" && effectiveDataDir != "" {
		candidate := filepath.Join(effectiveDataDir, "tortoisebots-uimaps.json")
		if _, err := os.Stat(candidate); err == nil {
			resolvedUimapsFile = candidate
		}
	}
	var itemCatalog *foreveritems.Store
	if resolvedItemsFile != "" {
		itemCatalog = foreveritems.New(resolvedItemsFile)
	}
	foreverLookups := foreveritems.NewLookups(effectiveDataDir, *artDir)
	foreverCatalog := armory.LoadForeverCatalog(effectiveDataDir, *artDir, foreverLookups)

	armoryService, err := armory.NewService(armory.Config{
		DBHost:      *dbHost,
		DBPort:      *dbPort,
		DBUser:      *dbUser,
		DBPassword:  *dbPass,
		CharDB:      *dbChar,
		WorldDB:     *dbWorld,
		LogonDB:     *dbName,
		DBCDir:      *dbcDir,
		Items:       itemCatalog,
		Lookups:     foreverLookups,
		DataDir:     effectiveDataDir,
		ArtDir:      *artDir,
		ForeverData: foreverCatalog,
		LiveAuras: func(guid uint32) [][]int64 {
			bs, ok := store.BotStats(guid)
			if !ok {
				return nil
			}
			return bs.Auras
		},
		LiveStats: func(guid uint32) (armory.CharacterStats, bool) {
			bs, ok := store.BotStats(guid)
			if !ok {
				return armory.CharacterStats{}, false
			}
			return armory.CharacterStats{
				Source:            "live",
				MaxHealth:         bs.MaxHealth,
				MaxPower1:         bs.MaxPower1,
				MaxPower2:         bs.MaxPower2,
				MaxPower3:         bs.MaxPower3,
				MaxPower4:         bs.MaxPower4,
				MaxPower5:         bs.MaxPower5,
				Strength:          bs.Strength,
				Agility:           bs.Agility,
				Stamina:           bs.Stamina,
				Intellect:         bs.Intellect,
				Spirit:            bs.Spirit,
				Armor:             bs.Armor,
				ResHoly:           bs.ResHoly,
				ResFire:           bs.ResFire,
				ResNature:         bs.ResNature,
				ResFrost:          bs.ResFrost,
				ResShadow:         bs.ResShadow,
				ResArcane:         bs.ResArcane,
				BlockPct:          bs.BlockPct,
				DodgePct:          bs.DodgePct,
				ParryPct:          bs.ParryPct,
				MeleeCritPct:      bs.MeleeCritPct,
				RangedCritPct:     bs.RangedCritPct,
				AttackPower:       bs.AttackPower,
				RangedAttackPower: bs.RangedAttackPower,
				MeleeDamage:       bs.MeleeDamage,
				RangedDamage:      bs.RangedDamage,
				MeleeSpeed:        bs.MeleeSpeed,
				RangedSpeed:       bs.RangedSpeed,
				CastSpeed:         bs.CastSpeed,
				MeleeHit:          bs.MeleeHit,
				RangedHit:         bs.RangedHit,
				SpellHit:          bs.SpellHit,
				SpellDamage:       bs.SpellDamage,
				HealingPower:      bs.HealingPower,
				SpellCritPct:      bs.SpellCritPct,
				ManaRegen:         bs.ManaRegen,
				SpellDmgFire:      bs.SpellDmgFire,
				SpellDmgFrost:     bs.SpellDmgFrost,
				SpellDmgShadow:    bs.SpellDmgShadow,
				SpellDmgNature:    bs.SpellDmgNature,
				SpellDmgArcane:    bs.SpellDmgArcane,
				SpellDmgHoly:      bs.SpellDmgHoly,
				ManaRegenCasting:  bs.ManaRegenCasting,
				Defense:           bs.Defense,
				DefenseMax:        bs.DefenseMax,
				BlockValue:        bs.BlockValue,
				SpellPenetration:  bs.SpellPenetration,
				Expertise:         bs.Expertise,
				Ratings:           bs.Ratings,
				RatingBonus:       bs.RatingBonus,
			}, true
		},
	})
	if err != nil {
		log.Fatalf("Failed to initialize armory service: %v", err)
	}
	log.Printf("[Armory] Service initialized for %s and %s", *dbChar, *dbWorld)

	// Guild orders: the order table is polled every 10 s and every change is
	// kept as the order's step history for the Guild orders tab.
	guildOrders := armory.NewGuildOrderTracker(armoryService, filepath.Join(filepath.Dir(*activityStateFile), "guild-order-steps.json"))
	go guildOrders.Run(10 * time.Second)

	// Background DB sweeps: runs immediately then every 5 minutes.
	// 1. Equipped-gear rollup feeding roster item-level and armory.
	// 2. Lifetime completed quests and spells backfill from character DB.
	// 3. Counters of deleted characters are forgotten.
	go func() {
		const sweepInterval = 5 * time.Minute
		for {
			stats, err := armoryService.GearRollup()
			if err != nil {
				log.Printf("[Gear] sweep failed: %v", err)
			} else {
				store.SetGear(stats)
				log.Printf("[Gear] swept %d bots", len(stats))
			}

			if existing, races, genders, err := armoryService.ExistingCharacters(); err != nil {
				log.Printf("[Activity] character sweep failed: %v", err)
			} else {
				store.SetCharacterLook(races, genders)
				if n := store.ForgetDeletedBots(existing); n > 0 {
					log.Printf("[Activity] forgot %d deleted bots", n)
				}
			}

			quests, qErr := armoryService.CompletedQuestsRollup()
			spells, sErr := armoryService.SpellsLearnedRollup()
			openQuests, oErr := armoryService.OpenQuestsRollup()
			if qErr == nil && sErr == nil && oErr == nil {
				store.BackfillActivityFromDB(quests, spells, openQuests)
				log.Printf("[Activity] backfilled lifetime quests (%d bots), spells (%d bots), open quests (%d bots) from DB", len(quests), len(spells), len(openQuests))
			} else {
				if qErr != nil {
					log.Printf("[Activity] quest backfill failed: %v", qErr)
				}
				if sErr != nil {
					log.Printf("[Activity] spell backfill failed: %v", sErr)
				}
				if oErr != nil {
					log.Printf("[Activity] open quests backfill failed: %v", oErr)
				}
			}

			time.Sleep(sweepInterval)
		}
	}()

	// The 3D view's equipped display items: one bulk query for the live roster
	// once a minute, so a gear change shows up without the frame route reading
	// the character database per unit or per poll.
	go func() {
		const appearanceInterval = time.Minute
		for {
			if guids := store.LiveGUIDs(); len(guids) > 0 {
				items, err := armoryService.EquippedItems(guids)
				if err != nil {
					log.Printf("[View3D] equipped-item sweep failed: %v", err)
				} else {
					store.SetAppearanceItems(items)
				}
			}
			time.Sleep(appearanceInterval)
		}
	}()

	commanderURL, err := state.NormalizeCommanderURL(*commanderURLRaw)
	if err != nil {
		log.Printf("[Commanders] ignoring commander URL: %v", err)
		commanderURL = ""
	} else if commanderURL != "" {
		log.Printf("[Commanders] embedding the commander dashboard at %s", commanderURL)
	}

	mapPics, err := mapdir.New(*mapDirRaw)
	if err != nil {
		log.Printf("[Commanders] ignoring the map folder %q: %v", *mapDirRaw, err)
		mapPics = nil
	} else if mapPics != nil {
		log.Printf("[Commanders] real map pictures served from %s", mapPics.Root())
	}

	// Dungeon runs tab: one pass over the trace folder now, then a cheap directory check every few seconds. Requests read the in-memory index.
	// The module writes its run summaries to <LogsDir>/runs, next to the data tables, unless told otherwise.
	if *traceDir == "" && effectiveDataDir != "" {
		*traceDir = filepath.Join(effectiveDataDir, "runs")
	}
	dungeonIndex := dungeons.NewIndex(*traceDir)
	dungeonIndex.Scan()
	if m := dungeonIndex.Meta(); m.DirFound {
		log.Printf("[Dungeons] %d dungeon runs from %s", m.Runs, m.Dir)
	} else {
		log.Printf("[Dungeons] no trace folder yet (%s); runs appear once `.bot trace` has written one (set -trace-dir / TBDASH_TRACE_DIR)", m.Dir)
	}
	if *traceScanSec < 2 {
		*traceScanSec = 2
	}
	go dungeonIndex.Loop(time.Duration(*traceScanSec)*time.Second, make(chan struct{}))

	agentMaps, err := agentmaps.New(*agentMapsDirRaw)
	if err != nil {
		log.Printf("[AgentMaps] ignoring the run-map folder %q: %v", *agentMapsDirRaw, err)
		agentMaps = nil
	} else if agentMaps != nil {
		log.Printf("[AgentMaps] run maps served from %s (at most %d files, %d MiB each)", agentMaps.Root(), agentmaps.MaxFiles, agentmaps.MaxFileSize>>20)
	}

	mapArt, err := mapart.New(*mapArtDirRaw)
	if err != nil {
		log.Printf("[WorldMap] ignoring the map art folder %q: %v", *mapArtDirRaw, err)
		mapArt = nil
	} else if mapArt != nil {
		log.Printf("[WorldMap] map art served from %s", mapArt.Root())
	}

	// 3D map: the scene folder `forever-agent scene3d-export` writes from the operator's own client. Read-only and off by
	// default; the viewer then draws the units on an empty ground.
	scene3D, err := scene3d.New(*scene3dDir)
	if err != nil {
		log.Printf("[View3D] ignoring the scene folder %q: %v", *scene3dDir, err)
		scene3D = nil
	} else if scene3D != nil {
		log.Printf("[View3D] scene files served from %s", scene3D.Root())
	} else {
		log.Printf("[View3D] no scene folder (set -scene3d-dir / TBDASH_SCENE3D_DIR to serve `forever-agent scene3d-export` output)")
	}

	// Dressed character models for the same view: forwarded to a running forever-agent dashboard when one is
	// configured, else read from the scene folder's exported chars/ cache.
	agentURL, agentErr := parseView3DCharURL(*view3dAgentURL)
	if agentErr != nil {
		log.Printf("[View3D] ignoring -view3d-agent-url %q: %v", *view3dAgentURL, agentErr)
		agentURL = nil
	} else if agentURL != nil {
		log.Printf("[View3D] ground and scene files forwarded to %s", agentURL.Redacted())
	}
	charURL, err := parseView3DCharURL(*view3dCharURL)
	if err == nil && charURL == nil {
		charURL = agentURL
	}
	if err != nil {
		log.Printf("[View3D] ignoring -view3d-char-url %q: %v", *view3dCharURL, err)
	}
	if charURL != nil {
		log.Printf("[View3D] character models forwarded to %s", charURL.Redacted())
	} else if scene3D != nil {
		log.Printf("[View3D] character models read from %s (chars/), no -view3d-char-url", scene3D.Root())
	}

	// Dungeon and raid plans (the run leader's ai_dungeon_* rows, read-only, cached) for the map's plan layer, and the boss
	// tactic rows the fight map draws: opened here so the fight history's pack lookup can read them before the telemetry
	// listener starts, and both services share the one small pool.
	plans.SetPatrolsDir(*patrolsDir)
	var planSvc *plans.Service
	var tacticSvc *bosstactics.Service
	worldDB, worldErr := plans.OpenWorld(*dbHost, *dbPort, *dbUser, *dbPass, *dbWorld)
	if worldErr != nil {
		log.Printf("[Plans] world database: %v (the plan layer and the boss tactic rows are off)", worldErr)
	} else {
		planSvc = plans.NewService(plans.NewSQLSource(worldDB))
		tacticSvc = bosstactics.NewService(bosstactics.NewSQLSource(worldDB))
	}

	// 5. WebSocket hub and UDP ingestion
	// Combat fights: the module's per-fight numbers (COMBAT_FIGHT datagrams), judged here by rules.json.
	combatRules, err := combat.LoadRules(combat.DefaultRules())
	if err != nil {
		log.Fatalf("Bad combat rules: %v", err)
	}
	combatStore := combat.NewStore(combatRules)
	// A live row is a fight only while the module's snapshot shows a hostile unit engaged with the group: buffs,
	// consumables and heals on a parked raid keep the module's book open but are not a fight.
	combatStore.SetEngaged(func(commander string) bool {
		for _, b := range store.Commanders().Commanders {
			if b.Commander == commander {
				return combat.Engaged(b)
			}
		}
		return false
	})
	hub := ws.NewHub()
	// The live stream's own fan-out: per-commander positions and fight events
	// over Server-Sent Events (GET /api/v1/live). The WebSocket above keeps
	// carrying the roster, the Commanders snapshots and the finished fights.
	liveHub := live.NewHub()

	// The fight history (C1): one JSONL file per commander per UTC day, indexed for the debugger's night picker and same-pack
	// table. The writer waits six seconds for a fight's last frames and runs off the UDP goroutine, which only enqueues.
	var historyStore *history.Store
	if *fightHistoryDir != "" {
		packOf := func(ctx context.Context, plan string, f combat.Fight) int {
			if planSvc == nil || plan == "" {
				return 0
			}
			p, err := planSvc.Get(ctx, plan)
			if err != nil || p == nil || p.Map != f.Map {
				return 0
			}
			engaged := make([]uint32, 0, len(f.Engaged))
			for _, e := range f.Engaged {
				engaged = append(engaged, e.E)
			}
			return plans.FightPack(p, f.Step, f.Boss, engaged)
		}
		lanesOf := func(commander string, f combat.Fight) (int64, int64, bool) {
			frames, _ := store.Track(commander, f.Start-state.TrackEdgeSec, f.Start+int64(f.DurMS)/1000+state.TrackEdgeSec)
			return lanes.NonTank(frames, f)
		}
		historyStore, err = history.Open(history.Config{Dir: *fightHistoryDir}, packOf, lanesOf)
		if err != nil {
			log.Printf("[History] fight history off: %v", err)
			historyStore = nil
		} else {
			historyStore.SetMetrics(metricsRegistry)
			// The fight's damage and healing series is built when the fight is written (the writer waits for the last reports) and kept
			// in its history line, so a past night's fight still draws its meters.
			historyStore.SetMeters(func(commander string, f combat.Fight) json.RawMessage { return metersJSON(store, f) })
			log.Printf("[History] fights kept in %s (at most %d days, %d MiB)", *fightHistoryDir, history.HistoryDays, history.HistoryMaxBytes>>20)
		}
	}

	udpListener := udp.NewListener(*udpHost, *udpPort, store, metricsRegistry, hub)
	udpListener.SetCombatStore(combatStore)
	udpListener.SetLiveSink(liveHub)
	if historyStore != nil {
		udpListener.SetHistory(historyStore)
	}
	udpListener.SetAcceptReplay(*acceptReplay)
	if *acceptReplay {
		log.Printf("[UDP] Accepting replayed datagrams (-accept-replay)")
	}
	var forwards []string
	for _, f := range strings.Split(*forwardUDP, ",") {
		if f = strings.TrimSpace(f); f != "" {
			forwards = append(forwards, f)
		}
	}
	if err := udpListener.SetForwards(forwards); err != nil {
		log.Fatalf("Refusing -forward-udp: %v", err)
	}
	if len(forwards) > 0 {
		log.Printf("[UDP] Forwarding every telemetry datagram to %s", strings.Join(forwards, ", "))
	}

	// The live stream's gauge and dropped counter for Prometheus; a once-a-
	// second sample is enough for a gauge and keeps the read loop free.
	go func() {
		ticker := time.NewTicker(time.Second)
		defer ticker.Stop()
		var dropped uint64
		for range ticker.C {
			metricsRegistry.SetLiveClients(liveHub.Clients())
			if d := liveHub.Dropped(); d != dropped {
				metricsRegistry.AddLiveDropped(d - dropped)
				dropped = d
			}
		}
	}()

	// 6. HTTP router
	mux := http.NewServeMux()

	// Embedded assets change with each deploy; disallow cache reuse so a
	// dashboard refresh always picks up the current UI.
	noCache := func(next http.Handler) http.Handler {
		return http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
			w.Header().Set("Cache-Control", "no-cache, must-revalidate")
			next.ServeHTTP(w, r)
		})
	}

	// On-demand icon cache: serves local cached icons, or downloads once from CDN into disk cache
	iconCache := iconCacheDir()

	mux.HandleFunc("/static/icons/", func(w http.ResponseWriter, r *http.Request) {
		name := strings.TrimPrefix(r.URL.Path, "/static/icons/")
		name = filepath.Base(name)
		if name == "" || name == "." || name == "/" {
			http.NotFound(w, r)
			return
		}
		rawName := strings.TrimSuffix(name, filepath.Ext(name))
		targetFile := filepath.Join(iconCache, rawName+".jpg")
		hasIcon := false
		if iconCache != "" {
			info, statErr := os.Lstat(targetFile)
			hasIcon = statErr == nil && info.Mode().IsRegular()
			if !hasIcon && os.IsNotExist(statErr) {
				client := &http.Client{Timeout: 8 * time.Second}
				cdnURL := fmt.Sprintf("https://wow.zamimg.com/images/wow/icons/medium/%s.jpg", strings.ToLower(rawName))
				resp, err := client.Get(cdnURL)
				if err == nil && resp.StatusCode == http.StatusOK {
					defer resp.Body.Close()
					data, err := io.ReadAll(resp.Body)
					if err == nil && len(data) > 0 {
						_ = writeIconFile(iconCache, rawName, data)
						hasIcon = iconFileIsRegular(targetFile)
					}
				}
			}
		}
		if hasIcon {
			w.Header().Set("Cache-Control", "public, max-age=31536000, immutable")
			http.ServeFile(w, r, targetFile)
			return
		}
		noCache(http.FileServer(http.FS(web.FS))).ServeHTTP(w, r)
	})

	mux.Handle("/static/", noCache(http.FileServer(http.FS(web.FS))))
	mux.Handle("/maps/", noCache(http.HandlerFunc(func(w http.ResponseWriter, r *http.Request) {
		http.ServeFile(w, r, filepath.Join(*mapsDir, filepath.Base(r.URL.Path)))
	})))
	mux.Handle("/data/", noCache(http.FileServer(http.FS(web.FS))))
	mux.Handle("/metrics", promhttp.Handler())

	mux.HandleFunc("/login", func(w http.ResponseWriter, r *http.Request) {
		loginHTML, _ := web.FS.ReadFile("login.html")
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		_, _ = w.Write(loginHTML)
	})

	// Per-IP login backoff (in-memory): 5 failed logins in a row block that
	// address for 5 minutes. Every failure — wrong password, too low a rank
	// or a blocked address — answers with the same error text.
	loginBackoff := auth.NewLoginBackoff()

	mux.HandleFunc("/api/v1/auth/login", func(w http.ResponseWriter, r *http.Request) {
		if r.Method != http.MethodPost {
			http.Error(w, "Method not allowed", http.StatusMethodNotAllowed)
			return
		}

		var req struct {
			Username string `json:"username"`
			Password string `json:"password"`
		}
		if err := json.NewDecoder(r.Body).Decode(&req); err != nil {
			http.Error(w, "Invalid JSON body", http.StatusBadRequest)
			return
		}

		ip, _, err := net.SplitHostPort(r.RemoteAddr)
		if err != nil {
			ip = r.RemoteAddr
		}
		const loginFailure = "invalid username or password"
		if !loginBackoff.Allow(ip) {
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusTooManyRequests)
			_ = json.NewEncoder(w).Encode(map[string]interface{}{"success": false, "error": loginFailure})
			return
		}

		session, err := authService.Authenticate(req.Username, req.Password)
		if err != nil {
			loginBackoff.Fail(ip)
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusUnauthorized)
			_ = json.NewEncoder(w).Encode(map[string]interface{}{"success": false, "error": loginFailure})
			return
		}
		loginBackoff.Reset(ip)

		token := authService.CreateSessionToken(session)
		authService.SetSessionCookie(w, token)

		w.Header().Set("Content-Type", "application/json")
		_ = json.NewEncoder(w).Encode(map[string]interface{}{
			"success": true,
			"user":    session.Username,
			"rank":    session.Rank,
		})
	})

	mux.HandleFunc("/api/v1/auth/logout", logoutHandler(authService))

	requireSession := func(next func(http.ResponseWriter, *http.Request, *auth.SessionData)) http.HandlerFunc {
		return sessionGate(authService, *devNoAuth, next)
	}

	requireAuth := func(next http.HandlerFunc) http.HandlerFunc {
		return requireSession(func(w http.ResponseWriter, r *http.Request, _ *auth.SessionData) {
			next(w, r)
		})
	}

	indexHTML, _ := web.FS.ReadFile("index.html")
	indexHTML = injectUIMeta(indexHTML, *uiDefault, *ui3d)
	dashboardHandler := requireAuth(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "text/html; charset=utf-8")
		// The page carries the server's skin default, so a cached copy would keep an
		// old default after a restart with a different -ui.
		w.Header().Set("Cache-Control", "no-cache, must-revalidate")
		_, _ = w.Write(indexHTML)
	})

	mux.HandleFunc("/", func(w http.ResponseWriter, r *http.Request) {
		if r.URL.Path == "/" || r.URL.Path == "/dashboard" {
			dashboardHandler(w, r)
			return
		}
		http.NotFound(w, r)
	})

	mux.HandleFunc("/api/v1/status", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.Status())
	}))

	mux.HandleFunc("GET /api/v1/ui", requireAuth(uiInfoHandler(*uiDefault, *ui3d)))

	// Optional 3D character preview (-ui-3d / TBDASH_UI_3D=1): a same-origin,
	// allowlisted cache of the Wowhead model viewer's assets and script.
	model3dProxy := model3d.New(model3d.Config{Enabled: *ui3d})
	mux.HandleFunc("GET /api/v1/model3d/asset/{path...}", requireAuth(model3dProxy.HandleAsset))
	mux.HandleFunc("GET /api/v1/model3d/viewer.js", requireAuth(model3dProxy.HandleViewer))
	mux.HandleFunc("GET /api/v1/model3d/character/{guid}", requireAuth(model3dCharacterHandler(armoryService, model3dProxy.Enabled())))

	mux.HandleFunc("/api/v1/bots", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.Snapshot().Bots)
	}))

	// The bounded map feed for a 3D viewer: one map's units, or one instance copy of it, as a capped
	// projection of the roster the module already publishes on the world thread every
	// TortoiseBots.Dashboard.IntervalMs (at least 500 ms). Serving reads that snapshot only, so a poll
	// adds no world-thread work, no database read and no per-bot computation beyond the roster scan.
	// ?map= is required, ?instance= picks one copy, ?limit= may ask for fewer rows (1..state.MaxPositionRows).
	mux.HandleFunc("GET /api/v1/map/positions", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		mapID, instance, limit, errMsg := mapPositionQuery(r.URL.Query())
		if errMsg != "" {
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusBadRequest)
			_, _ = w.Write([]byte(`{"error":"` + errMsg + `"}`))
			return
		}
		writeJSON(w, store.MapPositions(mapID, instance, limit))
	}))

	mux.Handle("/forever-art/maps/", requireAuth(noCache(serveArtSubdir(*artDir, "maps", "/forever-art/maps/")).ServeHTTP))
	mux.Handle("/forever-art/dungeons/", requireAuth(noCache(serveArtSubdir(*artDir, "dungeons", "/forever-art/dungeons/")).ServeHTTP))
	mux.Handle("/forever-art/icons/", requireAuth(noCache(serveArtSubdir(*artDir, "icons", "/forever-art/icons/")).ServeHTTP))

	// The 3D map (`web/static/view3d/`, the agent's reusable component): one live frame from the roster the module already
	// publishes, an empty scene (this dashboard has no navmesh reader), the exporter's scene folder read-only, and the
	// component's own slot picker. /api/state is that picker's contract in the agent's dashboard; a request adds no
	// world-thread work and no database read.
	mux.HandleFunc("GET /api/state", requireAuth(view3DStateHandler(store)))
	mux.HandleFunc("GET /api/view3d/live", requireAuth(view3DLiveHandler(store, combatStore)))
	mux.HandleFunc("GET /api/view3d/scene", requireAuth(view3DSceneHandler(agentURL)))
	mux.HandleFunc("GET /api/view3d/vmap", requireAuth(view3DVmapHandler(agentURL)))
	mux.HandleFunc("GET /api/view3d/records", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, map[string]any{"records": []any{}})
	}))
	mux.HandleFunc("GET /api/view3d/assets/{path...}", requireAuth(view3DAssetsHandler(scene3D, agentURL)))
	mux.HandleFunc("GET /api/view3d/char", requireAuth(view3DCharHandler(scene3D, charURL)))

	mux.HandleFunc("GET /api/v1/uimaps", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		if resolvedUimapsFile == "" {
			_, _ = w.Write([]byte(`{"maps":[]}`))
			return
		}
		data, err := os.ReadFile(resolvedUimapsFile)
		if err != nil {
			_, _ = w.Write([]byte(`{"maps":[]}`))
			return
		}
		_, _ = w.Write(data)
	}))

	mux.HandleFunc("GET /api/v1/areas", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		if foreverLookups == nil {
			writeJSON(w, map[string]interface{}{"areas": map[string]interface{}{}})
			return
		}
		writeJSON(w, map[string]interface{}{"areas": foreverLookups.Areas()})
	}))

	mux.HandleFunc("/api/v1/grinding", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.Snapshot().Grinding)
	}))

	// Chart history: the rolling in-memory samples (one per heartbeat)
	// behind the dashboard's 10-minute timelines. The page seeds its
	// charts from this on load instead of starting empty after a
	// refresh; live heartbeats then keep appending as before.
	mux.HandleFunc("GET /api/v1/history", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.History())
	}))

	// Issue episodes (active + recently resolved). The dashboard fetches this
	// on init and on Refresh to recover the issue tab/badge when a WebSocket
	// event was missed.
	mux.HandleFunc("/api/v1/issues", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.Issues())
	}))

	// Activity: per-bot counters (quests, loot, money, kills, deaths, vendor
	// trips, ...) rolled up from the BOT_EVENTS datagrams, plus the pool-wide
	// loot/quest feeds. Sampled and bounded; no per-tick DB reads.
	mux.HandleFunc("/api/v1/activity", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.Activity())
	}))

	mux.HandleFunc("/api/v1/activity/loot", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		f := state.LootFilter{
			MinQuality: qUint(q.Get("min_quality")),
			MinLevel:   qUint(q.Get("min_level")),
			MaxLevel:   qUint(q.Get("max_level")),
			Class:      q.Get("class"),
			Bot:        q.Get("bot"),
			Limit:      int(qUint(q.Get("limit"))),
		}
		if f.Limit <= 0 {
			f.Limit = 200
		}
		if f.Limit > 2000 {
			f.Limit = 2000
		}
		writeJSON(w, store.LootFeed(f))
	}))

	mux.HandleFunc("/api/v1/activity/quests", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		f := state.QuestFilter{Bot: q.Get("bot"), Limit: int(qUint(q.Get("limit")))}
		if f.Limit <= 0 {
			f.Limit = 200
		}
		if f.Limit > 2000 {
			f.Limit = 2000
		}
		writeJSON(w, store.QuestFeed(f))
	}))

	mux.HandleFunc("/api/v1/activity/pvp", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		f := state.PvpFilter{Bot: q.Get("bot"), Limit: int(qUint(q.Get("limit")))}
		if f.Limit <= 0 {
			f.Limit = 200
		}
		if f.Limit > 2000 {
			f.Limit = 2000
		}
		writeJSON(w, store.PvpFeed(f))
	}))

	// Commanders: the standing remote-commander bindings the module reports
	// (COMMANDERS datagrams), plus the embedded external dashboard's URL when
	// the operator set one. Memory only; nothing here reads a database.
	mux.HandleFunc("/api/v1/commanders", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, struct {
			model.CommandersView
			ExternalURL string `json:"external_url,omitempty"`
			RealMaps    bool   `json:"real_maps"`
		}{store.Commanders(), commanderURL, mapPics != nil})
	}))

	// The live dungeon runs (issue #895): one entry per instance copy (map +
	// instance id) of a dungeon that has bots in it, members (bots and
	// real players) included. Raid copies leave for /api/v1/raids.
	// Read-only: the tab draws, it never orders.
	mux.HandleFunc("/api/v1/dungeons", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.Dungeons())
	}))

	// The live raid runs: one entry per raid instance copy that has bots in
	// it, groups with their leaders, offline members and live combat window.
	// Read-only: the tab draws, it never orders.
	mux.HandleFunc("/api/v1/raids", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		view := store.Raids()
		combatStore.AnnotateRaids(&view) // the live rows' boss names, for the Raids list's tile ranking
		writeJSON(w, view)
	}))
	mux.HandleFunc("GET /api/v1/plans/{plan}", requireAuth(plans.Handler(planSvc)))

	// Which tabs this core feeds (the Raids and Commanders pages say so when it does not).
	mux.HandleFunc("GET /api/v1/core", requireAuth(coreHandler()))

	// The boss tactic rows the fight map draws: read-only, one cached snapshot, filtered per map on the cached copy.
	mux.HandleFunc("GET /api/v1/boss/tactics", requireAuth(bosstactics.Handler(tacticSvc)))

	// Combat fights ("a light Turtle Logs"): the module's per-fight numbers
	// (COMBAT_FIGHT datagrams), judged here by rules.json. The list is per
	// commander, newest first; each fight carries the v1 warnings with it.
	// The optional combat.ListQuery params (limit, before, since, boss, deaths, outcome) page and filter the list; without
	// them it answers as it always did. A page cut by limit answers the header X-More: 1. The run-totals route below sums one
	// run's fights per bot for the debugger's "Total" view.
	mux.HandleFunc("/api/v1/combat/fights", requireAuth(combatFightsHandler(combatStore, historyStore)))
	mux.HandleFunc("/api/v1/combat/run-totals", requireAuth(runTotalsHandler(combatStore, historyStore)))
	// The live fight's catch-up: the held events at or after a cursor, bounded by the live row's own rings.
	mux.HandleFunc("GET /api/v1/combat/live", requireAuth(combatLiveHandler(combatStore)))
	mux.HandleFunc("/api/v1/combat/fight/", requireAuth(combatFightDetailHandler(combatStore, historyStore, store)))

	// The fight history across nights: the night picker's days, one day's fights, and the same pack across runs. Fights the
	// daemon still remembers and ones only on disk answer alike; the history disabled answers the empty shapes.
	mux.HandleFunc("GET /api/v1/combat/history/days", requireAuth(history.DaysHandler(historyStore)))
	mux.HandleFunc("GET /api/v1/combat/history/commanders", requireAuth(history.CommandersHandler(historyStore)))
	mux.HandleFunc("GET /api/v1/combat/history", requireAuth(history.ListHandler(historyStore)))
	mux.HandleFunc("GET /api/v1/combat/packs", requireAuth(history.PackHandler(historyStore)))

	// The underperforming bots of a window or one of its runs: each flagged bot next to the median of its role peers,
	// the rules that fired on it and the fights that flagged it. With the history off it answers from memory only; a
	// typed-nil *history.Store inside the interface would panic, so the interface value stays nil.
	var histSource underperf.HistSource
	if historyStore != nil {
		histSource = historyStore
	}
	mux.HandleFunc("GET /api/v1/combat/underperformers", requireAuth(underperf.Handler(underperf.Sources{
		Mem: combatStore, Hist: histSource, Rules: combatStore.Rules, Specs: armoryService.SpecsFor, Now: time.Now,
	})))

	// The night's boss scorecard, one row per boss (Hakkar's dosed share at each Blood Siphon, Jin'do's Hex on the main tank and
	// Shade deaths): the same sources and window parameters as the underperforming bots above.
	mux.HandleFunc("GET /api/v1/combat/mechanics", requireAuth(mechanics.Handler(underperf.Sources{
		Mem: combatStore, Hist: histSource, Now: time.Now,
	})))

	// The bound bots' recent paths (a short bounded history kept in memory), so a page opened mid-run starts with the trails drawn:
	// {"<commander>": {"<bot guid>": {"map": 209, "pts": [[x, y, unix seconds], ...]}}}, oldest point first. A point where something
	// happened carries a fourth element: "d" the bot died here, "t" it teleported (a jump no walking explains), "r" the same while dead
	// (spirit release or resurrection), "m" it arrived on this map. A point marked t, r or m starts a new segment: draw no line from the
	// point before it.
	mux.HandleFunc("/api/v1/commanders/trails", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		type trailJSON struct {
			Map uint32  `json:"map"`
			Pts [][]any `json:"pts"`
		}
		out := map[string]map[string]trailJSON{}
		for c, bots := range store.Trails() {
			m := make(map[string]trailJSON, len(bots))
			for g, t := range bots {
				pts := make([][]any, len(t.Points))
				for i, p := range t.Points {
					pts[i] = []any{math.Round(float64(p.X)*10) / 10, math.Round(float64(p.Y)*10) / 10, p.T}
					if p.Kind != 0 {
						pts[i] = append(pts[i], string(rune(p.Kind)))
					}
				}
				m[strconv.FormatUint(uint64(g), 10)] = trailJSON{Map: t.Map, Pts: pts}
			}
			out[c] = m
		}
		writeJSON(w, out)
	}))

	// The bound bots' and nearby enemies' places over time (one frame per COMMANDERS report, the last 30 min), for the fight
	// debugger's replay and aggro lanes: ?commander=&from=&to= (unix seconds, at most 1800 s apart).
	mux.HandleFunc("GET /api/v1/commanders/track", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		c, from, to, err := state.ParseTrackWindow(r.URL.Query())
		if err != nil {
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusBadRequest)
			_, _ = w.Write([]byte(`{"error":"bad window"}`))
			return
		}
		frames, names, tracked := store.TrackWindow(c, from, to)
		if r.URL.Query().Get("x") == "1" {
			// The live view's form: dps, hps and the boss debuff ids per bot, and the window length per frame.
			writeJSON(w, state.TrackJSONX(c, frames, names, tracked))
			return
		}
		writeJSON(w, state.TrackJSON(c, frames, names, tracked))
	}))

	// The live stream (S1): Server-Sent Events for the commanders the open tab draws, so positions and fight events reach the
	// page as they happen instead of on the next report. The first frame is the state at connect (snapshot), then one frame per
	// accepted datagram. Same login and same-origin rule as the rest of the API; see tools/observability/README.md.
	initialFrames := func(commanders []string) []live.Frame {
		asked := make(map[string]bool, len(commanders))
		for _, c := range commanders {
			asked[c] = true
		}
		view := store.Commanders()
		binds := make([]model.CommanderBinding, 0, len(commanders))
		for _, b := range view.Commanders {
			if asked[b.Commander] {
				binds = append(binds, b)
			}
		}
		// Raid fight keys (G1): an open raid card asks for its group's fight
		// key, which has no COMMANDERS binding. The snapshot carries the
		// raid rows so the card's map draws positions at once.
		raids := store.RaidRows(asked)
		data, err := json.Marshal(struct {
			Commanders []model.CommanderBinding `json:"commanders"`
			Live       []combat.FightSummary    `json:"live"`
			UpdatedAt  int64                    `json:"updated_at"`
			Raids      []model.RaidGroupRow     `json:"raids,omitempty"`
		}{binds, combatStore.LiveRows(commanders), view.UpdatedAt, raids})
		if err != nil {
			return nil
		}
		return []live.Frame{{Event: "snapshot", Data: data}}
	}
	mux.HandleFunc("GET /api/v1/live", requireSession(func(w http.ResponseWriter, r *http.Request, session *auth.SessionData) {
		// The stream outlives this request's login check, so it carries the
		// signed expiry and a rank revalidation of its own.
		sess := live.Session{}
		if session != nil {
			sess = live.Session{
				ExpiresAt: time.Unix(session.ExpiresAt, 0),
				Check:     func() error { return authService.RecheckAccount(session.AccountID) },
			}
		}
		live.Handler(liveHub,
			live.Options{Heartbeat: 15 * time.Second, WriteTimeout: 10 * time.Second, Retry: 3 * time.Second, Recheck: 60 * time.Second},
			sess, initialFrames)(w, r)
	}))

	// Real map pictures for the Commanders maps: the layer list of a map id, and the .png/.json files of the TBDASH_MAP_DIR folder
	// (nothing else). Behind the same login as the rest of the API.
	if mapPics != nil {
		mux.HandleFunc(mapdir.MapsPrefix, requireAuth(mapPics.HandleLayers))
		mux.HandleFunc(mapdir.FilePrefix, requireAuth(mapPics.HandleFile))
	}

	// Dungeon runs (GET /api/v1/dungeon-runs; the live Dungeons tab is /api/v1/dungeons above): success rate, clear times, boss kill times and wipe spots from the run trace summaries. Files only; GET only.
	dungeonIndex.Register(mux, requireAuth)
	// Turtle-agent run maps (issue #1102): the list and the read-only files of --agent-maps-dir, behind the same login. The folder
	// is off by default: the list then answers 200 with enabled=false (the page hides the tab) and every file 404s.
	mux.HandleFunc(agentmaps.ListPrefix, requireAuth(agentMaps.HandleList))
	mux.HandleFunc(agentmaps.FilePrefix, requireAuth(agentMaps.HandleFile))
	// World map (--map-art-dir): the optional art manifests, their pictures and the world/zone files, behind the same login.
	// Without the folder every route answers 404 with a one-line reason and the tab explains how to make one.
	mapart.Register(mux, requireAuth, mapArt)

	mux.HandleFunc("/api/v1/server-info", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		if info := store.ServerInfo(); info != nil {
			writeJSON(w, info)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(http.StatusServiceUnavailable)
		_, _ = w.Write([]byte(`{"error":"no server info received yet"}`))
	}))
	// GET /api/v1/behaviour — the bot-vs-player behaviour tally (#278) as a projection of the latest SERVER_INFO:
	// the module sends the block once a minute, so the daemon keeps no state for it and 503s until one arrives.
	mux.HandleFunc("/api/v1/behaviour", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		if r.Method != http.MethodGet {
			http.Error(w, "Method not allowed", http.StatusMethodNotAllowed)
			return
		}
		info := store.ServerInfo()
		if info != nil && info.Behaviour != nil {
			writeJSON(w, info.Behaviour)
			return
		}
		w.Header().Set("Content-Type", "application/json")
		w.WriteHeader(http.StatusServiceUnavailable)
		_, _ = w.Write([]byte(`{"error":"no behaviour data yet"}`))
	}))
	mux.HandleFunc("/api/v1/anomalies", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		switch r.Method {
		case http.MethodDelete:
			store.Anomalies().Clear()
			w.WriteHeader(http.StatusNoContent)
		case http.MethodGet:
			limit := 1000
			if lStr := r.URL.Query().Get("limit"); lStr != "" {
				if parsed, err := strconv.Atoi(lStr); err == nil && parsed > 0 {
					limit = parsed
				}
			}
			list := store.Anomalies().GetRecent(limit,
				r.URL.Query().Get("type"), r.URL.Query().Get("severity"))
			if list == nil {
				list = []model.AnomalyPayload{}
			}
			writeJSON(w, list)
		default:
			http.Error(w, "Method not allowed", http.StatusMethodNotAllowed)
		}
	}))

	// Cumulative per-session anomaly counts. The incident feed above is a
	// rolling 1000-row window (~24 min at 500-bot BOT_DEATH rates), so a
	// whole-run count of ACTION_LOOP etc. lives here instead. Totals reset
	// with the game-server session (or a roster wipe) and are not cleared
	// by DELETE /api/v1/anomalies, which only wipes the rolling window.
	mux.HandleFunc("GET /api/v1/anomalies/totals", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		writeJSON(w, store.AnomalyTotals())
	}))
	mux.HandleFunc("GET /api/v1/armory/bots", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query().Get("q")
		bots, err := armoryService.ListBots(q)
		if err != nil {
			http.Error(w, err.Error(), http.StatusInternalServerError)
			return
		}
		writeJSON(w, bots)
	}))

	mux.HandleFunc("GET /api/v1/armory/bot/{guid}", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		guidStr := r.PathValue("guid")
		guid, err := strconv.ParseUint(guidStr, 10, 32)
		if err != nil {
			http.Error(w, "Invalid guid", http.StatusBadRequest)
			return
		}

		profile, err := armoryService.GetBotProfile(uint32(guid))
		if err != nil {
			if strings.Contains(err.Error(), "not found") {
				log.Printf("[Armory] profile guid=%d not found (deleted or non-bot account)", guid)
				http.Error(w, err.Error(), http.StatusNotFound)
			} else {
				log.Printf("[Armory] profile guid=%d failed: %v", guid, err)
				http.Error(w, err.Error(), http.StatusInternalServerError)
			}
			return
		}
		writeJSON(w, profile)
	}))

	// Read-only auction house view: one page per request, filtered and sorted
	// by the database; never touches the game server.
	mux.HandleFunc("GET /api/v1/auctions", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		q := r.URL.Query()
		quality := -1
		if v, err := strconv.Atoi(q.Get("quality")); err == nil {
			quality = v
		}
		filter := armory.AuctionFilter{
			Query:    q.Get("q"),
			Quality:  quality,
			MinLevel: qUint(q.Get("min_level")),
			MaxLevel: qUint(q.Get("max_level")),
			Seller:   q.Get("seller"),
			Kind:     q.Get("kind"),
			House:    q.Get("house"),
			Sort:     q.Get("sort"),
			Desc:     q.Get("dir") != "asc",
			Page:     qUint(q.Get("page")),
		}
		page, err := armoryService.ListAuctionsForever(filter, itemCatalog)
		if err != nil {
			log.Printf("[Auctions] list failed: %v", err)
			http.Error(w, err.Error(), http.StatusInternalServerError)
			return
		}
		writeJSON(w, page)
	}))
	// Guild orders: every order with its step history, plus each order bot's
	// recent loot, trades and deaths from the live event stream.
	mux.HandleFunc("GET /api/v1/guild-orders", requireAuth(func(w http.ResponseWriter, r *http.Request) {
		view := guildOrders.View()
		trails := map[uint32][]model.BotTrailItem{}
		for _, o := range view.Orders {
			trails[o.BotGUID] = store.BotTrail(o.BotGUID)
		}
		writeJSON(w, struct {
			armory.GuildOrdersView
			Trails map[uint32][]model.BotTrailItem `json:"trails"`
		}{view, trails})
	}))
	// The raid control relay: allow-listed GM lines forwarded to the game
	// server over SOAP. Only when a SOAP URL, user and a mode-0600 password
	// file are all configured; otherwise the route answers 404 and the log
	// names the missing setting, never the credential.
	auditPath := *controlAudit
	if auditPath == "" && *activityStateFile != "" {
		auditPath = filepath.Join(filepath.Dir(*activityStateFile), "control-audit.log")
	}
	if auditPath == "" {
		auditPath = "control-audit.log"
	}
	controlCfg, _ := control.Configure(*soapURL, *soapUser, *soapPasswordFile, uint32(*controlMinGM), auditPath, func(r *http.Request) (string, uint32, error) {
		sd, err := authService.GetSessionFromRequest(r)
		if err != nil {
			return "", 0, err
		}
		return sd.Username, sd.Rank, nil
	})
	if controlCfg.Enabled {
		mux.Handle("/api/v1/control", requireAuth(controlCfg.Relay.ServeHTTP))
		mux.HandleFunc("GET /api/v1/control", requireAuth(func(w http.ResponseWriter, r *http.Request) {
			writeJSON(w, map[string]bool{"enabled": true})
		}))
		log.Printf("[Control] relay on (min GM rank %d, audit %s)", *controlMinGM, auditPath)
	} else {
		log.Printf("[Control] %s", controlCfg.Reason)
		mux.HandleFunc("/api/v1/control", requireAuth(func(w http.ResponseWriter, r *http.Request) {
			http.NotFound(w, r)
		}))
		mux.HandleFunc("GET /api/v1/control", requireAuth(func(w http.ResponseWriter, r *http.Request) {
			writeJSON(w, map[string]bool{"enabled": false})
		}))
	}

	upgrader := websocket.Upgrader{
		// Only the dashboard's own pages may open an authenticated stream
		// (ws.SameOrigin); non-browser clients send no Origin and pass.
		CheckOrigin: ws.SameOrigin,
	}

	mux.HandleFunc("/api/v1/stream", func(w http.ResponseWriter, r *http.Request) {
		if !*devNoAuth {
			if _, err := authService.GetSessionFromRequest(r); err != nil {
				http.Error(w, "Unauthorized", http.StatusUnauthorized)
				return
			}
		}

		// Bootstrap the client from the same store the live stream uses, so
		// REST polling is no longer required for correctness.
		initial := []ws.Event{
			{Name: "snapshot", Data: store.Snapshot()},
			{Name: "status", Data: store.Status()},
			{Name: "commanders", Data: store.Commanders()},
		}
		if info := store.ServerInfo(); info != nil {
			initial = append(initial, ws.Event{Name: "server_info", Data: info})
		}
		hub.Serve(w, r, upgrader, initial...)
	})

	httpListener, port, err := listenHTTP(*httpHost, *httpPort, *httpPortExact)
	if err != nil {
		log.Fatalf("HTTP server failed: %v", err)
	}
	if stopDuringStartup(ctx, httpListener, historyStore) {
		return
	}
	if port != *httpPort {
		log.Printf("[HTTP] Port %d is used by another program; the dashboard uses port %d instead", *httpPort, port)
	}
	log.Printf("[HTTP] Dashboard & API running at http://localhost:%d/dashboard", port)
	log.Printf("[HTTP] Prometheus metrics available at http://localhost:%d/metrics", port)

	server := &http.Server{
		Addr:         httpListener.Addr().String(),
		Handler:      mux,
		ReadTimeout:  15 * time.Second,
		WriteTimeout: 15 * time.Second,
		IdleTimeout:  60 * time.Second,
	}

	// Ingestion starts last: every step above can block on the database, the icon cache or the web port, and a stop that
	// arrived during it already left through stopDuringStartup. A fight the daemon could not flush is never accepted.
	if err := udpListener.StartContext(ctx); err != nil {
		if ctx.Err() != nil {
			// The stop arrived while the socket resolved or bound, so nothing was ingested.
			stopDuringStartup(ctx, httpListener, historyStore)
			return
		}
		log.Fatalf("Failed to start UDP listener: %v", err)
	}
	if err := serve(ctx, server, httpListener, udpListener, historyStore); err != nil {
		log.Fatalf("HTTP server failed: %v", err)
	}
}

// stdinFirstReadBound bounds how long startup waits for the stdin watcher's first read. An end of file that was already
// there returns at once, so a stop sent before start is seen before startup continues; a quiet, live pipe costs the bound
// once per process.
const stdinFirstReadBound = 250 * time.Millisecond

// stopOnStdinEnd cancels the returned context when in reaches its end, and the returned channel is closed once the
// watcher's first read returned (an end of file or data), so startup can wait for it. The worldserver's auto-start asks
// its dashboard child to stop this way on Windows: it holds the write end of the child's stdin and closes it, and the
// daemon then takes the same shutdown path as SIGTERM (HTTP drain, then the history flush) before the server's hard stop.
func stopOnStdinEnd(parent context.Context, in io.Reader) (context.Context, context.CancelFunc, <-chan struct{}) {
	ctx, cancel := context.WithCancel(parent)
	firstRead := make(chan struct{})
	go func() {
		buf := make([]byte, 32*1024)
		first := true
		for {
			_, err := in.Read(buf)
			if err != nil {
				log.Printf("[HTTP] Stopping on stdin end of file")
				cancel()
				if first {
					close(firstRead)
				}
				return
			}
			if first {
				close(firstRead)
				first = false
			}
		}
	}()
	return ctx, cancel, firstRead
}

// stopDuringStartup reports whether a stop arrived while the daemon was still initialising and, if so, releases what
// startup had already opened: the web port and the history writer, whose Close writes what it holds. The caller then
// returns without ingesting, so a stop the launcher sent is never answered by starting to accept fights.
func stopDuringStartup(ctx context.Context, ln net.Listener, fights *history.Store) bool {
	if ctx.Err() == nil {
		return false
	}
	log.Printf("[HTTP] Stopping before ingestion: %v", ctx.Err())
	if ln != nil {
		_ = ln.Close()
	}
	deadline, cancel := context.WithTimeout(context.Background(), historyShutdownTimeout)
	defer cancel()
	fights.Close(deadline)
	return true
}

// shutdownTimeout bounds the HTTP drain (an open SSE stream may never go idle; the rest of the shutdown still runs), and
// historyShutdownTimeout bounds the history writer, whose pack lookup reads the world database: a hung read must delay the
// process by seconds, not forever.
const (
	shutdownTimeout        = 5 * time.Second
	historyShutdownTimeout = 10 * time.Second
)

// shutdown stops the daemon in the order that keeps a finished fight: the HTTP server first (no new requests), then UDP
// ingestion (and waits for its read loop, so nothing enqueues afterwards), then the history writer, whose Close writes what is
// still queued or reports what a slow lookup kept from being written. Every step tolerates a second call.
func shutdown(server *http.Server, udpListener *udp.Listener, fights *history.Store) {
	ctx, cancel := context.WithTimeout(context.Background(), shutdownTimeout)
	defer cancel()
	if err := server.Shutdown(ctx); err != nil {
		log.Printf("[HTTP] Shutdown: %v", err)
		_ = server.Close()
	}
	udpListener.Stop()
	deadline, stopWrites := context.WithTimeout(context.Background(), historyShutdownTimeout)
	defer stopWrites()
	fights.Close(deadline)
}

// httpPortSpan is how many ports, starting at the configured one, the dashboard may take.
const httpPortSpan = 10

// listenHTTP opens the dashboard's web port: the configured one, or the next free one (up to httpPortSpan-1 higher) when
// another program holds it. With exact (-http-port-exact) only the configured port is tried.
func listenHTTP(host string, port int, exact bool) (net.Listener, int, error) {
	span := httpPortSpan
	if exact || port == 0 {
		span = 1
	}
	var lastErr error
	for i := 0; i < span; i++ {
		candidate := port + i
		if candidate > 65535 {
			break
		}
		ln, err := net.Listen("tcp", net.JoinHostPort(host, strconv.Itoa(candidate)))
		if err == nil {
			return ln, ln.Addr().(*net.TCPAddr).Port, nil
		}
		lastErr = err
	}
	if exact {
		return nil, 0, fmt.Errorf("port %d is in use and -http-port-exact is set, so no other port is tried: %w", port, lastErr)
	}
	return nil, 0, fmt.Errorf("ports %d-%d are all in use (set HTTP_PORT or -http-port to a free port): %w", port, port+httpPortSpan-1, lastErr)
}

// serve runs the HTTP server on ln until it fails or ctx is cancelled, then shuts everything down and returns the server's error.
func serve(ctx context.Context, server *http.Server, ln net.Listener, udpListener *udp.Listener, fights *history.Store) error {
	serveErr := make(chan error, 1)
	go func() { serveErr <- server.Serve(ln) }()
	var err error
	select {
	case err = <-serveErr:
		if errors.Is(err, http.ErrServerClosed) {
			err = nil
		}
	case <-ctx.Done():
		log.Printf("[HTTP] Stopping on %v", ctx.Err())
	}
	shutdown(server, udpListener, fights)
	return err
}

// sessionGate runs next for a request with a GM session (or for every request with noAuth, the dev flag): an API path without one
// gets 401 and a JSON error, any other path a redirect to the login page.
func sessionGate(authService *auth.Service, noAuth bool, next func(http.ResponseWriter, *http.Request, *auth.SessionData)) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if noAuth {
			next(w, r, nil)
			return
		}
		session, err := authService.GetSessionFromRequest(r)
		if err != nil {
			if strings.HasPrefix(r.URL.Path, "/api/") {
				w.Header().Set("Content-Type", "application/json")
				w.WriteHeader(http.StatusUnauthorized)
				_ = json.NewEncoder(w).Encode(map[string]string{"error": "Unauthorized: GM session required"})
				return
			}
			http.Redirect(w, r, "/login", http.StatusFound)
			return
		}
		next(w, r, session)
	}
}

// logoutHandler ends the session. Logout is POST-only: a GET or HEAD must not
// clear the cookie, or a sandboxed page could log a GM out with a plain request.
// POST alone is not enough: a cross-site HTML form POST is a top-level
// navigation, so the browser would apply the clearing Set-Cookie. The request
// must also be same-origin (Origin matches the Host, as for the WebSocket
// stream); a missing, foreign or opaque (Origin: null) origin gets 403 and the
// cookie is left alone. The dashboard's button posts with fetch and navigates to
// /login itself.
func logoutHandler(authService *auth.Service) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		if r.Method != http.MethodPost {
			w.Header().Set("Allow", http.MethodPost)
			http.Error(w, "method not allowed", http.StatusMethodNotAllowed)
			return
		}
		// ws.SameOrigin lets a request with no Origin pass (the WebSocket stream
		// relies on that for non-browser clients). Logout is stricter: the
		// dashboard's button is a same-origin fetch POST, which every current
		// browser sends with Origin, so a POST without one is refused too.
		if r.Header.Get("Origin") == "" || !ws.SameOrigin(r) {
			http.Error(w, "forbidden", http.StatusForbidden)
			return
		}
		authService.ClearSessionCookie(w)
		w.WriteHeader(http.StatusNoContent)
	}
}

func writeJSON(w http.ResponseWriter, payload interface{}) {
	w.Header().Set("Content-Type", "application/json")
	_ = json.NewEncoder(w).Encode(payload)
}

// combatFightKey reads the triple (commander, session, id) from the detail
// query params. Fight ids repeat across commanders and sessions, so the
// detail route requires all three.
func combatFightKey(q map[string][]string) (string, uint64, string, bool) {
	commanders, ok := q["commander"]
	if !ok || len(commanders) == 0 || commanders[0] == "" {
		return "", 0, "", false
	}
	sessions, ok := q["session"]
	if !ok || len(sessions) == 0 || sessions[0] == "" {
		return "", 0, "", false
	}
	session, err := strconv.ParseUint(sessions[0], 10, 64)
	if err != nil {
		return "", 0, "", false
	}
	ids, ok := q["id"]
	if !ok || len(ids) == 0 || ids[0] == "" {
		return "", 0, "", false
	}
	return commanders[0], session, ids[0], true
}

// qUint parses an optional unsigned query parameter; absent or malformed
// values are 0 (the filters treat 0 as "no constraint").
func qUint(s string) uint32 {
	if s == "" {
		return 0
	}
	v, err := strconv.ParseUint(s, 10, 32)
	if err != nil {
		return 0
	}
	return uint32(v)
}

// mapPositionQuery reads GET /api/v1/map/positions' parameters: map is
// required, instance picks one copy (absent: every copy), limit may ask for
// fewer rows. An empty errMsg means the values are good.
func mapPositionQuery(q url.Values) (mapID uint32, instance *uint32, limit int, errMsg string) {
	rawMap := q.Get("map")
	v, err := strconv.ParseUint(rawMap, 10, 32)
	if rawMap == "" || err != nil {
		return 0, nil, 0, "bad map"
	}
	mapID = uint32(v)

	if raw := q.Get("instance"); raw != "" {
		v, err := strconv.ParseUint(raw, 10, 32)
		if err != nil {
			return 0, nil, 0, "bad instance"
		}
		inst := uint32(v)
		instance = &inst
	}

	limit = state.MaxPositionRows
	if raw := q.Get("limit"); raw != "" {
		v, err := strconv.Atoi(raw)
		if err != nil || v < 1 {
			return 0, nil, 0, "bad limit"
		}
		if v > state.MaxPositionRows {
			v = state.MaxPositionRows
		}
		limit = v
	}
	return mapID, instance, limit, ""
}

// combatLiveHandler serves GET /api/v1/combat/live?commander=<name>&since=<cursor>[&key=<fight key>]: the live row's header and the events whose
// index is at or past the cursor (from 0 when key names another fight than the live one) (the page's catch-up after a gap, a resync or a fresh open). A bad name or cursor is a 400, a
// commander with no live fight a 404.
func combatLiveHandler(combatStore *combat.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		fail := func(code int, msg string) {
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(code)
			_, _ = w.Write([]byte(`{"error":"` + msg + `"}`))
		}
		q := r.URL.Query()
		names, err := live.ParseCommanders(q)
		if err != nil || len(names) != 1 || len(q["commander"]) != 1 {
			fail(http.StatusBadRequest, "bad commander")
			return
		}
		var since uint64
		if raw := q.Get("since"); raw != "" {
			since, err = strconv.ParseUint(raw, 10, 64)
			if err != nil {
				fail(http.StatusBadRequest, "bad since")
				return
			}
		}
		// key: the fight the caller's cursor belongs to; another live fight answers from 0 (a cursor of an older fight means nothing).
		d, ok := combatStore.LiveSince(names[0], since, q.Get("key"))
		if !ok {
			fail(http.StatusNotFound, "no live fight")
			return
		}
		writeJSON(w, d)
	}
}

// combatFightsHandler serves GET /api/v1/combat/fights?commander=: the memory list, newest first, with the stored pack key and
// non-tank seconds of each row the history knows. The optional combat.ListQuery params (limit, before, since, boss, deaths,
// outcome) page and filter it; without them it answers as it always did. A page cut by its limit answers X-More: 1, and a bad
// param is a 400.
func combatFightsHandler(combatStore *combat.Store, historyStore *history.Store) http.HandlerFunc {
	return func(w http.ResponseWriter, r *http.Request) {
		lq, err := combat.ParseListQuery(r.URL.Query())
		if err != nil {
			w.Header().Set("Content-Type", "application/json")
			w.WriteHeader(http.StatusBadRequest)
			_, _ = w.Write([]byte(`{"error":"` + err.Error() + `"}`))
			return
		}
		rows, more := lq.Apply(combatStore.List(r.URL.Query().Get("commander")))
		if more {
			w.Header().Set("X-More", "1")
		}
		if historyStore != nil {
			for i := range rows {
				if row, ok := historyStore.Lookup(rows[i].Key); ok {
					rows[i].PackKey, rows[i].NonTankMs = row.PackKey, row.NonTankMs
				}
			}
		}
		writeJSON(w, rows)
	}
}

func serveArtSubdir(artDir, subdir, prefix string) http.HandlerFunc {
	base := filepath.Join(artDir, subdir)
	return func(w http.ResponseWriter, r *http.Request) {
		if artDir == "" {
			http.NotFound(w, r)
			return
		}
		name := strings.TrimPrefix(r.URL.Path, prefix)
		if name == "" || name == "." || name == ".." || strings.ContainsAny(name, `/\`) {
			http.NotFound(w, r)
			return
		}
		full := filepath.Join(base, name)
		info, err := os.Stat(full)
		if err != nil || info.IsDir() {
			http.NotFound(w, r)
			return
		}
		http.ServeFile(w, r, full)
	}
}
