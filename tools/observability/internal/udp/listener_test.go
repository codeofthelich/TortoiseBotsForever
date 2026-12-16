package udp

import (
	"encoding/json"
	"strconv"
	"strings"
	"testing"
	"time"

	"github.com/prometheus/client_golang/prometheus"

	"tortoise-observability/internal/combat"
	"tortoise-observability/internal/live"
	"tortoise-observability/internal/metrics"
	"tortoise-observability/internal/model"
	"tortoise-observability/internal/ringbuf"
	"tortoise-observability/internal/state"
)

type recordingHub struct {
	events []string
	last   interface{}
}

func (h *recordingHub) Broadcast(event string, payload interface{}) {
	h.events = append(h.events, event)
	h.last = payload
}

// testMetrics is one registry for every listener test: metrics.New registers
// on the process-wide Prometheus registry, so a second call would panic.
var testMetrics = metrics.New()

func newTestListener() (*Listener, *state.Store, *recordingHub) {
	store := state.New(state.Config{RosterTTL: 30 * time.Second}, ringbuf.New(16))
	hub := &recordingHub{}
	return NewListener("127.0.0.1", 0, store, testMetrics, hub), store, hub
}

// The datagram text is what the module's CommanderTelemetry::BuildPayload writes
// (tools/test_commander_telemetry.cpp pins its fields).
const commandersDatagram = `{"v":9,"session":77,"seq":5,"ts":1791990010,"type":"COMMANDERS","commanders":[
 {"commander":"Zfmagea","online":true,"view":true,"group":42,"lead":"Forthur","bots":[
  {"name":"Forthur","guid":700,"class":"warrior","role":"tank","level":46,"hp":2706,"max_hp":2706,"power":40,"max_power":100,"power_type":"rage","alive":true,"lead":true,"map":209,"zone":1176,"x":1212.7,"y":842.0,"z":8.9},
  {"name":"Puvur","guid":701,"class":"priest","role":"healer","level":46,"hp":0,"max_hp":1000,"power":500,"max_power":1000,"power_type":"mana","alive":false,"lead":false,"map":209,"zone":1176,"x":1200.0,"y":830.5,"z":9.0}],
  "orders":[{"at":1791990000,"verb":"move","detail":"1517 833 9","ok":true,"result":"party 5"},
            {"at":1791990005,"verb":"attack","detail":"0xF13000","ok":false,"result":"invalid-target: No unit"}]}]}`

func TestCommandersDatagramReachesTheStoreAndTheStream(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(commandersDatagram))

	v := store.Commanders()
	if !v.Fresh || len(v.Commanders) != 1 {
		t.Fatalf("view: %+v", v)
	}
	c := v.Commanders[0]
	if c.Commander != "Zfmagea" || !c.Online || !c.View || c.Group != 42 || c.Lead != "Forthur" || len(c.Bots) != 2 || len(c.Orders) != 2 {
		t.Fatalf("binding: %+v", c)
	}
	b := c.Bots[1]
	if b.Name != "Puvur" || b.Alive || b.MapID != 209 || b.X != 1200.0 || b.Y != 830.5 || b.PowerType != "mana" || b.HP != 0 || b.MaxHP != 1000 {
		t.Fatalf("bot: %+v", b)
	}
	if o := c.Orders[1]; o.OK || o.Verb != "attack" || o.Result != "invalid-target: No unit" {
		t.Fatalf("order: %+v", o)
	}
	if len(hub.events) != 1 || hub.events[0] != "commanders" {
		t.Fatalf("stream events: %v", hub.events)
	}
	if _, ok := hub.last.(model.CommandersView); !ok {
		t.Fatalf("stream payload %T", hub.last)
	}
	if _, err := json.Marshal(hub.last); err != nil {
		t.Fatal(err)
	}
}

func TestCommandersDatagramGarbageIsIgnored(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(`{"v":9,"type":"COMMANDERS","commanders":"nope"}`))
	l.processPacket([]byte(`{"v":9,"type":"COMMANDERS","commanders":[{"bots":5}]}`))
	l.processPacket([]byte(`not json`))
	if len(hub.events) != 0 || store.Commanders().UpdatedAt != 0 {
		t.Fatalf("garbage changed state: %v %+v", hub.events, store.Commanders())
	}
}

func TestEmptyCommandersListEndsTheBindings(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(commandersDatagram))
	l.processPacket([]byte(`{"v":9,"session":77,"seq":6,"ts":1791990020,"type":"COMMANDERS","commanders":[]}`))
	if v := store.Commanders(); !v.Fresh || len(v.Commanders) != 0 {
		t.Fatalf("%+v", v)
	}
	if len(hub.events) != 2 {
		t.Fatalf("both datagrams must reach the stream: %v", hub.events)
	}
}

// The fields CommanderTelemetry::BuildPayload adds for the map layers (tools/test_commander_telemetry.cpp, TestMapData). The guids are
// decimal strings: a creature guid does not fit a JSON number.
const commandersMapDatagram = `{"v":9,"session":77,"seq":7,"ts":1791990030,"type":"COMMANDERS","commanders":[
 {"commander":"Zfmagea","commander_guid":4242,"online":true,"view":true,"group":42,"lead":"Forthur","bots":[
  {"name":"Forthur","guid":700,"class":"warrior","role":"tank","level":46,"hp":2706,"max_hp":2706,"power":40,"max_power":100,"power_type":"rage","alive":true,"lead":true,"map":209,"zone":1176,"x":1212.7,"y":842.0,"z":8.9,"id":"10844","target":"17379391094613082370"}],
  "commander_pos":{"map":209,"x":1100.5,"y":-50.5},
  "mobs_map":209,"mobs":[
   {"id":"17379391094613082370","entry":4863,"name":"Stonevault Rockchewer","hp":85,"x":1230.5,"y":850.0,"victim":"10844","reaction":"h"},
   {"id":"17379391094613082371","entry":4000,"name":"Rat","hp":100,"x":1240.0,"y":851.0,"reaction":"n","kind":"k"}],
  "orders":[]}]}`

func TestCommandersMapDataReachesTheStore(t *testing.T) {
	l, store, _ := newTestListener()
	l.processPacket([]byte(commandersMapDatagram))
	c := store.Commanders().Commanders[0]
	if c.CommanderPos == nil || c.CommanderPos.MapID != 209 || c.CommanderPos.X != 1100.5 || c.CommanderPos.Y != -50.5 {
		t.Fatalf("commander position: %+v", c.CommanderPos)
	}
	if c.Bots[0].ID != "10844" || c.Bots[0].Target != "17379391094613082370" {
		t.Fatalf("bot id/target: %+v", c.Bots[0])
	}
	if c.MobsMap != 209 || len(c.Mobs) != 2 {
		t.Fatalf("mobs: %+v", c.Mobs)
	}
	m := c.Mobs[0]
	if m.ID != "17379391094613082370" || m.Entry != 4863 || m.Name != "Stonevault Rockchewer" || m.HP != 85 || m.Victim != "10844" || m.Reaction != "h" || m.Kind != "" {
		t.Fatalf("mob: %+v", m)
	}
	if r := c.Mobs[1]; r.Reaction != "n" || r.Kind != "k" || r.Victim != "" {
		t.Fatalf("critter: %+v", r)
	}
	out, err := json.Marshal(store.Commanders())
	if err != nil {
		t.Fatal(err)
	}
	if !strings.Contains(string(out), `"id":"17379391094613082370"`) {
		t.Fatalf("a guid must stay a string in the REST/stream output: %s", out)
	}
}

// An older module sends none of it: the page sees mobs as null (not reported), not as an empty list.
func TestCommandersWithoutMapDataStayAbsent(t *testing.T) {
	l, store, _ := newTestListener()
	l.processPacket([]byte(commandersDatagram))
	c := store.Commanders().Commanders[0]
	if c.CommanderPos != nil || c.Mobs != nil || c.Bots[0].ID != "" || c.Bots[0].Target != "" {
		t.Fatalf("map data appeared from nowhere: %+v", c)
	}
	out, _ := json.Marshal(c)
	if strings.Contains(string(out), "commander_pos") || !strings.Contains(string(out), `"mobs":null`) {
		t.Fatalf("shape: %s", out)
	}
}

// An empty list that the module read is kept as an empty list: the layers are then available.
func TestCommandersEmptyMobListIsReported(t *testing.T) {
	l, store, _ := newTestListener()
	l.processPacket([]byte(`{"v":9,"session":77,"seq":8,"ts":1791990040,"type":"COMMANDERS","commanders":[{"commander":"Z","bots":[],"mobs_map":209,"mobs":[],"orders":[]}]}`))
	out, _ := json.Marshal(store.Commanders().Commanders[0])
	if !strings.Contains(string(out), `"mobs":[]`) {
		t.Fatalf("shape: %s", out)
	}
}

// DUNGEON_MOBS (issue #1101): the type reaches the store and joins the run in
// /api/v1/dungeons, and the datagram is not pushed on the stream (the browser
// refetches the view on the snapshot broadcast). An unknown type still goes
// nowhere.
func TestDungeonMobsDatagramJoinsTheDungeonsView(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(`{"v":12,"session":77,"seq":1,"ts":1791990000,"type":"BOT_BATCH","batch_index":0,"total_batches":1,"bots":[
		{"name":"Tank","guid":1,"class":"warrior","role":"tank","level":46,"hp":100,"max_hp":100,"map":409,"instance":13,"zone":2437,"x":1,"y":2,"z":3,"state":"combat"}]}`))
	if view := store.Dungeons(); len(view.Runs) != 1 || view.Runs[0].Key != "409:13" {
		t.Fatalf("roster run: %+v", view.Runs)
	}
	events := len(hub.events)

	l.processPacket([]byte(`{"v":12,"session":77,"seq":2,"ts":1791990002,"type":"DUNGEON_MOBS","part":0,"parts":1,"runs":[
		{"map":409,"instance":13,"raid":false,"members":[{"guid":1,"id":"10844","target":"17379391094613082370"}],
		 "mobs_map":409,"mobs_total":57,"mobs":[
			{"id":"17379391094613082370","entry":4863,"name":"Stonevault Rockchewer","hp":85,"x":1230.5,"y":850,"victim":"10844","reaction":"h"},
			{"id":"17379391094613082371","entry":4000,"name":"Rat","hp":100,"x":1240,"y":851,"reaction":"n","kind":"k"}]}]}`))
	if len(hub.events) != events {
		t.Fatalf("DUNGEON_MOBS must not push a stream event: %v", hub.events)
	}
	view := store.Dungeons()
	run := view.Runs[0]
	if run.Mobs == nil || len(*run.Mobs) != 2 || run.MobsMap == nil || *run.MobsMap != 409 || run.MobsTotal != 57 {
		t.Fatalf("mobs not joined: %+v", run)
	}
	if run.Members[0].ID != "10844" || run.Members[0].Target != "17379391094613082370" {
		t.Fatalf("member id/target: %+v", run.Members[0])
	}
	if m := (*run.Mobs)[0]; m.ID != "17379391094613082370" || m.Victim != "10844" || m.Reaction != "h" {
		t.Fatalf("mob: %+v", m)
	}

	// Garbage and an unknown type change nothing and push nothing.
	l.processPacket([]byte(`{"v":12,"type":"DUNGEON_MOBS","runs":"nope"}`))
	l.processPacket([]byte(`{"v":12,"session":77,"seq":3,"type":"DUNGEON_MOBS_OLD","runs":[]}`))
	if len(hub.events) != events {
		t.Fatalf("unknown/garbage pushed: %v", hub.events)
	}
	if got := store.Dungeons().Runs[0]; got.Mobs == nil || len(*got.Mobs) != 2 {
		t.Fatalf("last good datagram lost: %+v", got)
	}
}

// RAIDS (the Raids tab): the type reaches the store and pushes one `raids`
// stream event with the joined view; unknown and garbage types stay silent.
func TestRaidsDatagramBroadcastsRaidsView(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(`{"v":12,"session":77,"seq":1,"ts":1791990000,"type":"BOT_BATCH","batch_index":0,"total_batches":1,"bots":[
		{"name":"Tank","guid":1,"class":"warrior","role":"tank","level":60,"hp":100,"max_hp":100,"map":409,"instance":7,"group":7,"raid":true,"zone":2437,"x":1,"y":2,"z":3,"state":"combat"}]}`))
	if view := store.Raids(); len(view.Runs) != 1 || view.Runs[0].Key != "409:7" {
		t.Fatalf("roster run: %+v", view.Runs)
	}
	events := len(hub.events)

	l.processPacket([]byte(`{"v":12,"session":77,"seq":2,"ts":1791990002,"type":"RAIDS","raids":[
		{"group":7,"key":"raid#7","map":409,"instance":7,"rg":true,"leader":"Celindra","leader_guid":3,
		 "members":[{"g":3,"s":0,"n":"Celindra","off":true}],
		 "combat":{"win_s":10,"fight_ms":20000,"bots":[{"g":1,"dps":500,"hps":10,"c":3,"ls":"Heroic Strike"}]}}]}`))
	if len(hub.events) != events+1 || hub.events[events] != "raids" {
		t.Fatalf("RAIDS must push one raids event: %v", hub.events)
	}
	view := store.Raids()
	if !view.Live || len(view.Runs) != 1 {
		t.Fatalf("raids view: %+v", view)
	}
	g := view.Runs[0].Groups[0]
	if !g.Observed || g.Leader != "Celindra" || g.Combat == nil || g.Combat.WinS != 10 {
		t.Fatalf("row not joined: %+v", g)
	}

	// Garbage and an unknown type change nothing and push nothing.
	l.processPacket([]byte(`{"v":12,"type":"RAIDS","raids":"nope"}`))
	l.processPacket([]byte(`{"v":12,"session":77,"seq":3,"type":"RAIDS_OLD","raids":[]}`))
	if len(hub.events) != events+1 {
		t.Fatalf("unknown/garbage pushed: %v", hub.events)
	}
	if got := store.Raids().Runs[0].Groups[0]; !got.Observed {
		t.Fatalf("last good datagram lost: %+v", got)
	}
}

// ---- realtime types (S1): COMMANDER_POS and COMBAT_EVENTS reach the live sink and never the WebSocket.

type fakeLiveSink struct {
	got []string
}

func (s *fakeLiveSink) Publish(commander, event string, _ interface{}) {
	s.got = append(s.got, commander+":"+event)
}

func (s *fakeLiveSink) has(want string) bool {
	for _, g := range s.got {
		if g == want {
			return true
		}
	}
	return false
}

const commanderPosDatagram = `{"v":12,"fmt":1,"session":77,"seq":8,"ts":1791990030,"ts_ms":1791990030500,"type":"COMMANDER_POS",
 "commander":"Zfmagea","commander_guid":12,"combat":true,
 "bots":[{"g":700,"m":209,"x":1213.5,"y":842.0,"z":8.9,"o":3.14,"hp":2706,"mhp":2706,"a":1}],
 "mobs":[{"id":"17370386927380123","x":-20.1,"y":40.2,"hp":87,"v":"700"}]}`

const combatEventsDatagram = `{"v":12,"fmt":1,"session":77,"seq":9,"ts":1791990031,"ts_ms":1791990031250,"type":"COMBAT_EVENTS",
 "commander":"Zfmagea","commander_guid":12,"group":55,"map":249,
 "fight":{"id":"55-6","start":1791990000,"start_ms":1791990000120,"plan":"onyxias_lair","leg":"2","step":24,"kind":"boss","boss":10184,"boss_name":"Onyxia","fight_ms":53130},
 "dropped":0,
 "events":[{"k":"start","t":0},{"k":"death","t":53000,"g":4021,"n":"Bot","by":"Onyxia","x":-12.3,"y":45.6}]}`

func TestRealtimeTypesReachLiveSink(t *testing.T) {
	l, store, _ := newTestListener()
	combatStore := combat.NewStore(nil)
	l.combat = combatStore
	sink := &fakeLiveSink{}
	l.SetLiveSink(sink)

	l.processPacket([]byte(commandersDatagram))
	if !sink.has("Zfmagea:commander") {
		t.Fatalf("COMMANDERS did not reach the live sink: %v", sink.got)
	}
	l.processPacket([]byte(commanderPosDatagram))
	if !sink.has("Zfmagea:pos") {
		t.Fatalf("COMMANDER_POS did not reach the live sink: %v", sink.got)
	}
	if v := store.Commanders(); v.Commanders[0].Bots[0].X != 1213.5 {
		t.Fatalf("pos not merged into the store: %+v", v.Commanders[0].Bots[0])
	}
	l.processPacket([]byte(combatEventsDatagram))
	if !sink.has("Zfmagea:events") || !sink.has("Zfmagea:fight_live") {
		t.Fatalf("COMBAT_EVENTS did not reach the live sink: %v", sink.got)
	}
	l.processPacket([]byte(strings.Replace(combatFightDatagram, `"id":"55-1"`, `"id":"55-6"`, 1)))
	if !sink.has("Zfmagea:fight") {
		t.Fatalf("COMBAT_FIGHT did not reach the live sink: %v", sink.got)
	}
	if rows := combatStore.List("Zfmagea"); len(rows) != 1 || rows[0].Live {
		t.Fatalf("the finished fight must replace the live row: %+v", rows)
	}
}

func TestNewTypesNoWebSocketBroadcast(t *testing.T) {
	l, _, hub := newTestListener()
	l.combat = combat.NewStore(nil)
	l.SetLiveSink(&fakeLiveSink{})
	before := len(hub.events)
	l.processPacket([]byte(commanderPosDatagram))
	l.processPacket([]byte(combatEventsDatagram))
	for _, e := range hub.events[before:] {
		if e == "pos" || e == "events" || e == "fight_live" {
			t.Fatalf("a realtime type reached the WebSocket: %v", hub.events)
		}
	}
}

// Without a live sink nothing panics and the store still takes the data.
func TestRealtimeTypesWithoutSink(t *testing.T) {
	l, store, _ := newTestListener()
	l.processPacket([]byte(commanderPosDatagram))
	l.processPacket([]byte(combatEventsDatagram))
	if v := store.Commanders(); len(v.Commanders) != 0 {
		t.Fatalf("a pos for no standing binding must be ignored: %+v", v)
	}
}

// drainLive takes every frame the hub queued for the client so far. Publish
// is called on this goroutine, so nothing is in flight.
func drainLive(c *live.Client) []live.Frame {
	var frames []live.Frame
	for {
		select {
		case f := <-c.Frames():
			frames = append(frames, f)
		default:
			return frames
		}
	}
}

// The live stream must carry only the datagrams ingestion accepted: a
// duplicate, a reordered one and one of an older game session are dropped by
// ApplyEvents, and the browser appends whatever an events frame carries.
func TestRejectedCombatEventsNeverReachTheStream(t *testing.T) {
	l, _, _ := newTestListener()
	l.combat = combat.NewStore(nil)
	hub := live.NewHub()
	c, err := hub.Subscribe([]string{"Zfmagea"})
	if err != nil {
		t.Fatal(err)
	}
	l.SetLiveSink(hub)

	l.processPacket([]byte(combatEventsDatagram))
	if frames := drainLive(c); len(frames) != 2 || frames[0].Event != "events" || frames[1].Event != "fight_live" {
		t.Fatalf("the first datagram must publish its events and the live row: %+v", frames)
	}

	l.processPacket([]byte(combatEventsDatagram))
	if frames := drainLive(c); len(frames) != 0 {
		t.Fatalf("a duplicate datagram reached the stream: %+v", frames)
	}

	reordered := strings.Replace(combatEventsDatagram, `"seq":9`, `"seq":8`, 1)
	l.processPacket([]byte(reordered))
	if frames := drainLive(c); len(frames) != 0 {
		t.Fatalf("a reordered datagram reached the stream: %+v", frames)
	}

	stale := strings.Replace(combatEventsDatagram, `"session":77`, `"session":76`, 1)
	l.processPacket([]byte(stale))
	if frames := drainLive(c); len(frames) != 0 {
		t.Fatalf("a stale-session datagram reached the stream: %+v", frames)
	}

	// The guard drops only what ingestion rejected: the next datagram of the
	// live session still reaches the stream.
	fresh := strings.Replace(combatEventsDatagram, `"seq":9`, `"seq":10`, 1)
	l.processPacket([]byte(fresh))
	if frames := drainLive(c); len(frames) != 1 || frames[0].Event != "events" {
		t.Fatalf("an accepted update must publish its events: %+v", frames)
	}
}

// R8: a COMMANDERS cycle split into parts reaches the store and the stream once, when the last part is in.
func TestCommandersPartsOneBroadcast(t *testing.T) {
	l, store, hub := newTestListener()
	part := func(idx int, name string) []byte {
		return []byte(`{"v":12,"session":77,"seq":30,"ts":1791990100,"type":"COMMANDERS","part":` + strconv.Itoa(idx) +
			`,"parts":2,"commanders":[{"commander":"` + name + `","online":true,"group":1,"lead":"L","bots":[],"orders":[]}]}`)
	}
	l.processPacket(part(1, "B"))
	if len(hub.events) != 0 {
		t.Fatalf("a part alone must not broadcast: %v", hub.events)
	}
	if v := store.Commanders(); len(v.Commanders) != 0 {
		t.Fatalf("a part alone changed the view: %+v", v.Commanders)
	}
	l.processPacket(part(0, "A"))
	if len(hub.events) != 1 || hub.events[0] != "commanders" {
		t.Fatalf("one part completed the cycle; events %v", hub.events)
	}
	v := store.Commanders()
	if len(v.Commanders) != 2 || v.Commanders[0].Commander != "A" || v.Commanders[1].Commander != "B" {
		t.Fatalf("assembled view: %+v", v.Commanders)
	}
}

// A replay (turtle-agent dashboard-replay marks every datagram it sends with
// "replay":true) must not mix into a dashboard's state unless the operator
// asked for replays: a recording's session is newer than a live module's, so a
// stray replay would shadow the real roster until the module restarts.
// udpDroppedCount reads tortoisebots_udp_dropped_total{reason} off the process-wide registry.
func udpDroppedCount(t *testing.T, reason string) float64 {
	t.Helper()
	families, err := prometheus.DefaultGatherer.Gather()
	if err != nil {
		t.Fatalf("gather: %v", err)
	}
	for _, fam := range families {
		if fam.GetName() != "tortoisebots_udp_dropped_total" {
			continue
		}
		for _, m := range fam.GetMetric() {
			for _, lp := range m.GetLabel() {
				if lp.GetName() == "reason" && lp.GetValue() == reason {
					return m.GetCounter().GetValue()
				}
			}
		}
	}
	return 0
}

func TestReplayDatagramsNeedAcceptReplay(t *testing.T) {
	l, store, hub := newTestListener()
	metricBefore := udpDroppedCount(t, "replay")
	replayed := strings.Replace(commandersDatagram, `{"v":9,`, `{"v":9,"replay":true,`, 1)

	l.processPacket([]byte(replayed))
	if v := store.Commanders(); v.UpdatedAt != 0 || len(v.Commanders) != 0 {
		t.Fatalf("a replayed datagram reached the store without -accept-replay: %+v", v)
	}
	if len(hub.events) != 0 {
		t.Fatalf("a dropped replay reached the stream: %v", hub.events)
	}
	if got := l.replayDropped.Load(); got != 1 {
		t.Fatalf("dropped replays = %d, want 1", got)
	}
	if got := udpDroppedCount(t, "replay"); got != metricBefore+1 {
		t.Fatalf("tortoisebots_udp_dropped_total{reason=replay} = %v, want %v", got, metricBefore+1)
	}

	l.SetAcceptReplay(true)
	l.processPacket([]byte(replayed))
	if v := store.Commanders(); !v.Fresh || len(v.Commanders) != 1 {
		t.Fatalf("with -accept-replay the replay must apply: %+v", v)
	}
	if got := l.replayDropped.Load(); got != 1 {
		t.Fatalf("an accepted datagram counted as dropped: %d", got)
	}
}

// "replay" is the only marker: a live module sends no such key, so its
// datagrams apply whether or not replays are accepted.
func TestDatagramWithoutReplayKeyAppliesEitherWay(t *testing.T) {
	l, store, _ := newTestListener()
	l.processPacket([]byte(commandersDatagram))
	if v := store.Commanders(); !v.Fresh || len(v.Commanders) != 1 {
		t.Fatalf("default: %+v", v)
	}
	l.SetAcceptReplay(true)
	l.processPacket([]byte(commandersDatagram))
	if v := store.Commanders(); !v.Fresh || len(v.Commanders) != 1 {
		t.Fatalf("accept: %+v", v)
	}
}

// The events frame carries the fight key and the cursor range of the datagram's events next to the datagram's own
// fields, for the commander and for each raid key.
func TestEventsFrameCarriesTheCursor(t *testing.T) {
	l, _, _ := newTestListener()
	l.combat = combat.NewStore(nil)
	hub := live.NewHub()
	c, err := hub.Subscribe([]string{"Zfmagea"})
	if err != nil {
		t.Fatal(err)
	}
	l.SetLiveSink(hub)

	l.processPacket([]byte(combatEventsDatagram))
	frames := drainLive(c)
	if len(frames) == 0 || frames[0].Event != "events" {
		t.Fatalf("no events frame: %+v", frames)
	}
	var got struct {
		Key       string            `json:"key"`
		From      *uint64           `json:"from"`
		Cur       *uint64           `json:"cur"`
		Commander string            `json:"commander"`
		Events    []json.RawMessage `json:"events"`
	}
	if err := json.Unmarshal(frames[0].Data, &got); err != nil {
		t.Fatal(err)
	}
	if got.Key != combat.Key("Zfmagea", 77, "55-6") || got.From == nil || *got.From != 0 || got.Cur == nil || *got.Cur != 2 {
		t.Fatalf("frame key/from/cur: %s", frames[0].Data)
	}
	if got.Commander != "Zfmagea" || len(got.Events) != 2 {
		t.Fatalf("the datagram's own fields must stay: %s", frames[0].Data)
	}
	next := strings.Replace(combatEventsDatagram, `"seq":9`, `"seq":10`, 1)
	l.processPacket([]byte(next))
	frames = drainLive(c)
	if len(frames) == 0 || !strings.Contains(string(frames[0].Data), `"from":2,"cur":4`) {
		t.Fatalf("the next frame must continue the cursor: %+v", frames)
	}
}

func TestProjectionUsesUIMap(t *testing.T) {
	l, store, _ := newTestListener()

	batch := `{"v":12,"session":77,"seq":1,"ts":1791990000,"type":"BOT_BATCH","batch_index":0,"total_batches":1,"bots":[` +
		`{"guid":101,"name":"Arthas","class":"paladin","level":60,"map":0,"zone":12,"x":100,"y":200,"ui_map":1429,"ui_x":42.5,"ui_y":67.25,"ui_cont":1415,"ui_cx":44.1,"ui_cy":79.2},` +
		`{"guid":102,"name":"Sylvanas","class":"hunter","level":60,"map":0,"zone":12,"x":100,"y":200,"ui_map":0,"ui_x":10,"ui_y":20}` +
		`]}`
	l.processPacket([]byte(batch))

	snap := store.Snapshot()
	if len(snap.Bots) != 2 {
		t.Fatalf("got %d bots, want 2", len(snap.Bots))
	}
	byGUID := map[uint32]model.BotSnapshot{}
	for _, b := range snap.Bots {
		byGUID[b.GUID] = b
	}
	if b := byGUID[101]; !b.Projected || b.UIMap != 1429 || b.PctX != 42.5 || b.PctY != 67.25 || b.UICont != 1415 || b.UICX != 44.1 || b.UICY != 79.2 {
		t.Fatalf("bot 101 projection = %+v", b)
	}
	if b := byGUID[102]; b.Projected || b.PctX != 0 || b.PctY != 0 {
		t.Fatalf("bot 102 without ui_map should not be projected: %+v", b)
	}
}

func TestBotStatsDatagramStored(t *testing.T) {
	pkt := `{"v":12,"session":77,"seq":5,"ts":1791990000,"type":"BOT_STATS","stats":[{"guid":3125,"source":"live","maxhealth":60,"maxpower2":100,"strength":23,"melee_damage":"5 - 6","melee_speed":1.9}]}`

	lForever, storeForever, _ := newTestListener()
	lForever.processPacket([]byte(pkt))
	st, ok := storeForever.BotStats(3125)
	if !ok || st.MaxHealth != 60 || st.MaxPower2 != 100 || st.MeleeDamage != "5 - 6" || st.MeleeSpeed != 1.9 {
		t.Fatalf("listener did not store BOT_STATS: (%+v, %v)", st, ok)
	}
	if storeForever.Anomalies().Count() != 0 {
		t.Fatalf("BOT_STATS must not be recorded as an anomaly, got %d", storeForever.Anomalies().Count())
	}
}

func TestBotStatsClassicSheetFieldsRoundTrip(t *testing.T) {
	pkt := `{"v":12,"session":78,"seq":6,"ts":1791990001,"type":"BOT_STATS","stats":[{"guid":3128,"source":"live","maxhealth":3500,"maxpower2":1000,"mana_regen":12,"mana_regen_casting":4,"defense":300,"defense_max":300,"block_value":85,"spell_penetration":18,"expertise":1.5,"ratings":{"1":40,"5":20,"23":10},"rating_bonus":{"1":16,"5":1.3,"23":1.5}}]}`

	lForever, storeForever, _ := newTestListener()
	lForever.processPacket([]byte(pkt))
	st, ok := storeForever.BotStats(3128)
	if !ok {
		t.Fatal("listener did not store BOT_STATS")
	}
	if st.ManaRegenCasting != 4 || st.Defense != 300 || st.DefenseMax != 300 || st.BlockValue != 85 || st.SpellPenetration != 18 || st.Expertise != 1.5 {
		t.Fatalf("unexpected sheet fields: %+v", st)
	}
	if st.Ratings["1"] != 40 || st.Ratings["5"] != 20 || st.Ratings["23"] != 10 {
		t.Fatalf("unexpected ratings: %+v", st.Ratings)
	}
	if st.RatingBonus["1"] != 16 || st.RatingBonus["5"] != 1.3 || st.RatingBonus["23"] != 1.5 {
		t.Fatalf("unexpected rating_bonus: %+v", st.RatingBonus)
	}
}

// A SERVER_INFO older than the one already held is refused by the store and must not be broadcast: the panel
// listens for this event alone, so a stale datagram would put the old block back in the UI.
func TestStaleServerInfoIsNotStoredOrBroadcast(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(`{"v":12,"session":7,"seq":6,"type":"SERVER_INFO","module_version":"new"}`))
	l.processPacket([]byte(`{"v":12,"session":7,"seq":5,"type":"SERVER_INFO","module_version":"old","behaviour":{"enabled":1}}`))

	if n := len(hub.events); n != 1 {
		t.Fatalf("the refused server info was broadcast: %v", hub.events)
	}
	info := store.ServerInfo()
	if info == nil || info.Seq != 6 || info.Behaviour != nil {
		t.Fatalf("the stale payload reached the store: %+v", info)
	}
}

// BOT_APPEARANCE (saved looks): the type reaches the store and the 3D frame
// carries the choices; it pushes no stream event, and a garbage one changes
// nothing.
func TestAppearanceDatagramJoinsTheView3DFrame(t *testing.T) {
	l, store, hub := newTestListener()
	l.processPacket([]byte(`{"v":13,"session":77,"seq":1,"ts":1791990000,"type":"BOT_BATCH","batch_index":0,"total_batches":1,"bots":[
		{"name":"Tank","guid":1,"class":"warrior","level":46,"hp":100,"max_hp":100,"map":409,"instance":13,"x":1,"y":2,"z":3,"state":"idle"}]}`))
	events := len(hub.events)

	l.processPacket([]byte(`{"v":13,"session":77,"seq":1,"ts":1791990000,"type":"BOT_APPEARANCE","bots":[
		{"guid":1,"race":2,"gender":0,"class":1,"customizations":[{"optionId":9020,"choiceId":62227}]}]}`))
	if len(hub.events) != events {
		t.Fatalf("BOT_APPEARANCE must not push a stream event: %v", hub.events)
	}
	frame := store.View3DFrame(409, 13, 1, 200)
	if len(frame.Units) != 1 || frame.Units[0].Appearance == nil {
		t.Fatalf("frame: %+v", frame.Units)
	}
	app := frame.Units[0].Appearance
	if app.Race != 2 || app.Class != 1 || len(app.Customizations) != 1 || app.Customizations[0].ChoiceID != 62227 {
		t.Fatalf("appearance: %+v", app)
	}
	if frame.Units[0].Race == nil || *frame.Units[0].Race != 2 {
		t.Fatalf("unit race must follow the reported look: %+v", frame.Units[0])
	}

	l.processPacket([]byte(`{"v":13,"session":77,"seq":1,"type":"BOT_APPEARANCE","bots":"nope"}`))
	if got := store.View3DFrame(409, 13, 1, 200).Units[0].Appearance; got == nil || len(got.Customizations) != 1 {
		t.Fatalf("garbage datagram replaced the look: %+v", got)
	}
}
