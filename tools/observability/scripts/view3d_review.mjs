// Offline regression checks for the controls exercised in VIEW3D-REVIEW.md.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { Group } from "../web/static/view3d/three.module.min.js";
import { mountView } from "./view3d_headless.mjs";

let now = 100;
const frame = (map, x, z) => ({
  mode: "live", state: "live", map,
  units: [{ id: "1", name: "Tank", role: "tank", kind: "agent", x, y: 0, z, hp: 88, max_hp: 100 }],
  run: { plan: "temple", step: 155, leg: "entrance", steps: 4357 },
});
function mount(search = "") {
  const view = mountView({ now: () => now, epoch: () => 100000 + now, step: () => 1 / 60,
    globals: { location: { search: "?quality=low&" + search } } });
  view.key = (key, props) => view.window.fire("keydown", { key, ...props });
  view.tick = (n = 1) => { for (let i = 0; i < n; i++) { now += 1000 / 60; view.api.tick(); } };
  return view;
}
const { api, key, tick, ids, window, errors } = mount();
const { state, Core, overlay, cam } = api;
key(" ");
assert.equal(ids.get("statusPillText").textContent, "Live (Paused)");
key(" ");
assert.equal(ids.get("statusPillText").textContent, "No feed");
assert.equal(Core.feedStatus("live", "waiting", 1, now, false, true).label, "Live (Paused)");
api.applyAnswer(frame(0, 0, 83.5));
key("4");
api.applyAnswer(frame(109, 2100, -148));
tick();
assert.equal(state.cutPlaneY, -148);
assert.equal(cam.target.x, 2100);
assert.equal(state.answer.run.leg, "entrance");
assert.equal(Core.normalizeRun({ leg: 2 }).leg, 2);

const before = state.focus.clone(), wall = state.walls;
key("w");
tick();
window.fire("keyup", { key: "w" });
assert.ok(state.focus.distanceTo(before) > 0);
assert.equal(state.walls, wall);
api.setFollow("unit", "1");
assert.equal(state.camPreset, "iso");
assert.equal(ids.get("follow").checked, true);
key("w");
assert.notEqual(state.walls, wall);
tick(120);
const radius = cam.radius;
ids.get("view").fire("wheel", { deltaY: -120 });
tick(150);
assert.ok(Math.abs(cam.radius - radius * 0.88) < 0.01);
ids.get("follow").checked = false;
ids.get("follow").fire("change");
assert.equal(state.camPreset, "free");
overlay.resetViewChip.fire("click");
assert.equal(ids.get("follow").checked, true);
key("4");
api.setFollow("fight", "");
assert.equal(state.camPreset, "iso");
const shoulder = mount("view=third");
shoulder.api.applyAnswer(frame(109, 200, 5));
assert.equal(shoulder.api.state.camPreset, "shoulder");
assert.equal(shoulder.api.state.followUnitId, "1");
const party = mount("follow=party");
const pack = frame(109, 0, 1);
pack.units.push({ id: "mob", kind: "hostile", x: 12, y: 0, z: 1, target: "1", hp: 10, max_hp: 10 });
party.api.applyAnswer(pack);
party.tick();
assert.equal(party.api.state.focus.x, 0);
party.key("f");
party.tick(80);
assert.ok(party.api.state.focus.x > 0);

// Resolve a poll across Space to check the in-flight response as well as the next timer.
let release, requests = 0;
const polling = mountView({ now: () => now, epoch: () => now + 100000, step: () => 1 / 60,
  globals: { fetch: () => { requests++; return new Promise(resolve => { release = resolve; }); } } });
const answer = x => ({ ok: true, json: async () => frame(null, x, 0) });
polling.api.applyAnswer(frame(null, 0, 0));
const pending = polling.api.pollLive();
const pause = () => polling.window.fire("keydown", { key: " " });
pause();
release(answer(10));
await pending;
now += 10000;
await polling.api.pollLive();
polling.api.tick();
assert.equal(requests, 1);
assert.equal(polling.api.state.answer.units[0].x, 0);
assert.equal(polling.ids.get("statusPillText").textContent, "Live (Paused)");
pause();
const resumed = polling.api.pollLive();
release(answer(20));
await resumed;
assert.equal(polling.api.state.answer.units[0].x, 20);

polling.api.setFollow("unit", "1");
const agent = polling.ids.get("agent");
agent.value = "2";
agent.fire("change");
const roster = frame(null, 20, 0);
roster.units[0].kind = "party";
roster.units.push({ ...roster.units[0], id: "2", name: "Cleric", kind: "agent", x: 30 });
release({ ok: true, json: async () => roster });
await new Promise(resolve => setImmediate(resolve));
assert.equal(polling.api.state.selected, "2");
assert.equal(polling.api.state.followMode, "fight");
assert.equal(polling.api.state.followUnitId, "");
assert.equal(polling.ids.get("followBanner").hidden, true);
assert.equal(polling.ids.get("target").textContent, "Fight");

// Return to the same map before either the terrain or the placements have arrived.
const tile = Core.selectTiles(0, 0, 1)[0], tileKey = Core.tileKey(tile);
const terrain = [], placements = [];
const art = mountView({ now: () => now, epoch: () => now + 100000, step: () => 1 / 60,
  globals: {
    GLTFLoader: class { load(url, resolve) { terrain.push(resolve); } },
    fetch: async url => {
      if (url === Core.indexURL(0)) return new Response(JSON.stringify({ tiles: [[tile.x, tile.y]] }));
      if (url === Core.placementsURL(0, tile)) return new Promise(resolve => placements.push(resolve));
      return new Response("{}", { status: 404 });
    },
  } });
art.api.state.assetsGone = false;
for (let i = 0; i < 2; i++) {
  if (i) { art.api.setMode("replay"); art.api.setMode("live"); }
  art.api.applyAnswer(frame(0, 0, 0));
  await new Promise(resolve => setImmediate(resolve));
}
const oldTile = new Group(), newTile = new Group();
terrain[0]({ scene: oldTile });
placements[0](new Response("[]"));
await new Promise(resolve => setImmediate(resolve));
assert.ok(!oldTile.parent, "stale terrain attached to the current scene");
assert.ok(art.api.state.terrainLoading.has(tileKey));
assert.ok(art.api.state.placementLoading.has(tileKey));
assert.equal(art.api.state.placed.size, 0);
terrain[1]({ scene: newTile });
placements[1](new Response("[]"));
await new Promise(resolve => setImmediate(resolve));
assert.ok(art.api.state.terrain.get(tileKey) === newTile);
assert.ok(newTile.parent);
assert.ok(art.api.state.placed.has(tileKey));
art.api.setMode("replay");
assert.ok(!newTile.parent);

api.setMode("demo");
tick();
assert.ok(overlay.partyList.children.length);
assert.ok(state.vmapMeshes.length);
api.setMode("replay");
tick();
ids.get("play").fire("click");
ids.get("timeline").fire("input");
tick();
assert.equal(state.answer, null);
assert.equal(state.timeline.playing, false);
assert.equal(state.map, null);
assert.equal(state.vmapMeshes.length, 0);
assert.equal(overlay.partyList.children.length, 0);
assert.equal(overlay.meterPanel.hidden, true);
assert.equal(api.markers.size, 0);
assert.equal(api.routeGroup.children.length, 0);
assert.equal(api.eventStore.lines.length, 0);
assert.equal(api.sceneUnitsArr.length, 0);
const css = readFileSync(new URL("../web/static/view3d/view3d.css", import.meta.url), "utf8");
const label = css.match(/\.v3d-cam-lbl\s*\{([^}]+)\}/)[1];
assert.doesNotMatch(label, /(?:^|\s)width:/);
assert.match(label, /flex-shrink:\s*0/);
assert.deepEqual(errors, []);
console.log("PASS map change, controls, follow, pause, mode changes, leg and label sizing");

assert.equal(Core.normalizeRun({ state: "stopped" }).state, "stopped");
const rows = Core.normalizeMeters({ fight: { units: [{ id: "offmap" }, { id: "healer", name: "Cleric" }] } }).rows;
assert.equal(rows[0].id, "healer");

function children(node) {
  return [node, ...node.children.flatMap(children)];
}
const button = (el, label) => children(el).find(n => n.textContent === label && n.listeners.click);
const live = mount();
const combat = { ...frame(null, 0, 0), fight: { state: "combat" },
  meters: { window_s: 10, units: [{ id: "1", dps: 45 }] } };
live.api.applyAnswer(combat);
const meter = live.api.overlay;
button(meter.meterPanel, "Taken").fire("click");
assert.match(meter.meterBody.textContent, /unavailable/i);
assert.doesNotMatch(meter.meterBody.textContent, /0 taken|No damage taken yet/);
combat.meters.units[0].taken = 0;
live.api.applyAnswer(combat);
assert.match(meter.meterBody.textContent, /Last 10 s · 0 taken/);
assert.match(meter.meterBody.textContent, /No damage taken yet/);
assert.equal(button(meter.meterPanel, "10 s").hidden, false);
live.api.applyAnswer({ ...combat, meters: { fight: { units: [{ id: "1", taken: 42 }] } } });
assert.match(meter.meterBody.textContent, /42 taken/);
delete combat.meters.units[0].taken;
live.api.applyAnswer(combat);
assert.match(meter.meterBody.textContent, /unavailable/i);
const demo = mount("demo=1&layout=arena&totems=4");
demo.api.setMode("demo");
demo.tick();
const hud = demo.api.overlay;
const tab = name => button(hud.meterPanel, name).fire("click");
tab("Healing");
assert.match(hud.meterList.children[0].textContent, /Lyra/);
tab("Fight");
assert.match(hud.meterBody.textContent, /Last 10 s/);
tab("Taken");
assert.equal(button(hud.meterPanel, "Fight").disabled, true);
assert.match(hud.meterBody.textContent, / taken/);
assert.match(hud.meterList.children[0].textContent, /Aldric/);
hud.meterList.children[0].children[0].fire("click");
assert.match(hud.meterList.children[0].textContent, /No spell breakdown/);
assert.doesNotMatch(hud.meterList.children[0].textContent, /Shield Slam/);
tab("Damage");
assert.equal(button(hud.meterPanel, "10 s").disabled, false);
tab("10 s");
hud.meterList.children[0].children[0].fire("click");
assert.match(hud.meterList.children[0].textContent, /Fireball/);
console.log("PASS stopped state, unnamed ties, meter tabs, scope, totals and spell drilldown");

const one = (el, cls) => children(el).find(n => n.className?.split(" ").includes(cls));
const click = el => el.fire("click");
const set = (el, value, type = "change") => { el.value = value; el.fire(type); };
const toggle = el => { el.checked = !el.checked; el.fire("change"); };
click(hud.partyList.children[0]);
assert.equal(demo.api.state.followMode, "unit");
assert.ok(!hud.selPop.hidden);
click(one(hud.selPop, "v3d-sel-close"));
assert.ok(hud.selPop.hidden);
click(hud.partyList.children[0]);
assert.equal(demo.api.state.followMode, "fight");
const owned = one(hud.partyList, "is-totem");
owned.fire("mouseenter");
assert.ok(demo.api.state.hover);
owned.fire("mouseleave");
assert.equal(demo.api.state.hover, "");
click(owned);
assert.match(hud.selPop.textContent, /Totem/);
click(hud.bossCard);
assert.match(hud.selPop.textContent, /Mutanus/);
demo.key("b");
assert.equal(demo.api.state.followUnitId, demo.api.state.selected);
demo.key("Escape");
assert.ok(hud.selPop.hidden);
demo.key("Tab");
const first = demo.api.state.followUnitId;
demo.key("Tab");
assert.notEqual(demo.api.state.followUnitId, first);
demo.key("Tab", { shiftKey: true });
assert.equal(demo.api.state.followUnitId, first);
click(demo.ids.get("followBanner"));
assert.equal(demo.api.state.followMode, "fight");
set(one(hud.camPanel, "v3d-cam-select"), "u-mage");
assert.equal(demo.ids.get("target").textContent, "Vaelen");
click(button(hud.camPanel, "Fight"));
assert.equal(demo.api.state.followMode, "fight");
click(hud.logBtn);
assert.equal(hud.logDrawer.hidden, false);
for (const name of ["Important", "Damage", "Heals", "All"]) {
  const filter = button(hud.logDrawer, name);
  click(filter);
  assert.match(filter.className, /is-active/);
}
click(one(hud.logDrawer, "v3d-collapse-btn"));
assert.equal(hud.logDrawer.hidden, true);
const collapse = one(hud.meterPanel, "v3d-collapse-btn");
click(collapse);
assert.equal(hud.meterBody.hidden, true);
click(collapse);
assert.equal(hud.meterBody.hidden, false);
demo.key(" ");
const frozen = demo.api.state.demoSimSec;
demo.tick(10);
assert.equal(demo.api.state.demoSimSec, frozen);
demo.key(" ");
demo.tick();
assert.ok(demo.api.state.demoSimSec > frozen);
const ooc = mount("layout=arena&ooc=1");
ooc.api.setMode("demo");
assert.match(ooc.api.overlay.meterBody.textContent, /Last fight/);
console.log("PASS arena, OOC, party, owned, boss, shortcuts, selection, pause, Log and collapse");

const dungeon = mount("view=iso&layout=dungeon");
dungeon.api.setMode("demo");
dungeon.tick(5);
const { state: room, overlay: dock } = dungeon.api;
const control = id => dungeon.ids.get(id);
for (const [label, expected] of [["1 Tac","tactical"], ["2 Iso","iso"], ["3 Shld","shoulder"], ["4 Free","free"]]) {
  click(button(dock.camPanel, label));
  assert.equal(room.camPreset, expected);
}
dungeon.key("f");
const canvas = control("view");
canvas.setPointerCapture = canvas.releasePointerCapture = () => {};
for (const mouseButton of [0, 2]) {
  const start = room.focus.clone(), angle = dungeon.api.cam.theta;
  canvas.fire("pointerdown", { button: mouseButton, clientX: 500, clientY: 300 });
  canvas.fire("pointermove", { clientX: 570, clientY: 320 });
  canvas.fire("pointerup");
  assert.equal(room.camPreset, "free");
  if (mouseButton === 0) assert.notEqual(angle, dungeon.api.cam.theta);
  else assert.ok(room.focus.distanceTo(start) > 0);
}
dungeon.key("Escape");
for (const mode of ["cut", "solid", "ghost", "floor"]) {
  control("wallsBar").fire("click", { target: { closest: () => ({ getAttribute: () => mode }) } });
  assert.equal(room.walls, mode);
  assert.equal(control("cutHeightRow").hidden, mode !== "cut");
}
dungeon.key("w");
set(control("cutHeight"), "8.5", "input");
assert.equal(control("cutHeightVal").textContent, "8.5 yd");
room.elevInfo = { minY: -4, maxY: 6, levels: [{ y: -4 }, { y: 0 }, { y: 6 }] };
set(control("elevSlider"), "0", "input");
assert.equal(control("elevVal").textContent, "Floor 2 / 3");
click(control("elevUpBtn"));
assert.equal(room.elevY, 6);
click(control("elevDownBtn"));
assert.equal(room.elevY, 0);
dungeon.key("PageDown");
assert.equal(room.elevY, -4);
dungeon.key("PageUp");
assert.equal(room.elevY, 0);
click(control("elevAutoBtn"));
assert.equal(room.elevMode, "auto");
for (const look of ["stone", "blueprint", "model"]) {
  set(control("look"), look);
  assert.equal(room.look, look);
  assert.equal(control("wallsBar").hidden, look !== "model");
}
toggle(control("walk"));
assert.ok([...room.navTiles.values()].some(mesh => mesh.visible && mesh.material.transparent));
toggle(control("models"));
toggle(control("names"));
dungeon.tick();
assert.equal(dungeon.api.npPlaced.length, 0);
for (const numbers of ["all", "off", "important"]) {
  set(control("numbers"), numbers);
  assert.equal(room.numbersMode, numbers);
}
for (const quality of ["low", "medium", "high", "auto"]) {
  set(control("quality"), quality);
  assert.equal(room.qualityPref, quality);
}
canvas.getBoundingClientRect = () => ({ left: 0, top: 0, width: 960, height: 540 });
dungeon.window.fire("resize");
assert.equal(dungeon.api.camera.aspect, 960 / 540);
click(control("viewBtn"));
click(control("helpBtn"));
assert.ok(control("viewPop").hidden && !control("helpPop").hidden);
assert.deepEqual(dungeon.errors, []);
console.log("PASS presets, orbit, pan, walls, cut, three floors, looks, visibility, quality, resize and help");

// This dashboard has an empty records handler. Exercise the actual playback controls with a local answer.
const replay = mountView({ now: () => now, epoch: () => 100000 + now, step: () => 1 / 60,
  globals: { fetch: async url => {
    if (url === Core.recordsURL()) return { ok: true, json: async () => ({ records: [{ name: "fixture" }] }) };
    assert.equal(url, Core.replayURL("fixture"));
    return { ok: true, json: async () => ({ mode: "replay", duration: 10,
      frames: [0, 10].map(t => ({ t, units: frame(null, t, 1).units })) }) };
  } } });
const rec = id => replay.ids.get(id);
set(rec("mode"), "replay");
await new Promise(resolve => setImmediate(resolve));
set(rec("record"), "fixture");
await new Promise(resolve => setImmediate(resolve));
assert.equal(replay.api.state.timeline.duration, 10);
click(rec("play"));
set(rec("timeline"), "5", "input");
replay.api.tick();
assert.equal(rec("clock").textContent, "5.0 / 10.0 s");
assert.equal(replay.api.state.lastUnits[0].x, 5);
click(rec("play"));
for (const rate of [0.5, 1, 2, 4, 8]) {
  set(rec("speed"), String(rate));
  const t = replay.api.state.timeline.t;
  replay.api.tick();
  assert.ok(Math.abs(replay.api.state.timeline.t - t - rate / 60) < 1e-6);
}
set(rec("timeline"), "10", "input");
assert.equal(rec("play").textContent, "Play");
click(rec("play"));
assert.equal(replay.api.state.timeline.t, 0);
assert.equal(replay.api.state.timeline.playing, true);
assert.deepEqual(replay.errors, []);
console.log("PASS fixture record, play, pause, seek, clock, five speeds and restart");

const free = mount("view=free");
free.api.applyAnswer(frame(109, 0, -148));
const freeCanvas = free.ids.get("view");
freeCanvas.setPointerCapture = freeCanvas.releasePointerCapture = () => {};
for (const theta of [0, Math.PI / 4, Math.PI]) {
  free.api.cam.theta = theta;
  free.tick();
  const origin = free.api.state.focus.clone();
  const right = origin.clone().setFromMatrixColumn(free.api.camera.matrixWorld, 0);
  const travel = () => free.api.state.focus.clone().sub(origin);
  const move = direction => {
    free.key(direction);
    free.tick();
    free.window.fire("keyup", { key: direction });
  };
  move("d");
  assert.ok(travel().dot(right) > 0, "D should move screen-right");
  move("a");
  assert.ok(travel().length() < 1e-6);
  move("q");
  assert.ok(travel().y < 0);
  move("e");
  assert.ok(travel().length() < 1e-6);
  freeCanvas.fire("pointerdown", { clientX: 300, clientY: 300, button: 2 });
  freeCanvas.fire("pointermove", { clientX: 400, clientY: 300 });
  freeCanvas.fire("pointerup");
  assert.ok(travel().normalize().dot(right) < -0.999, "horizontal drag should pan along the screen axis");
}
console.log("PASS camera-relative movement and panning at three bearings");

const pick = mount();
const field = pick.ids.get("view");
field.setPointerCapture = field.releasePointerCapture = () => {};
pick.api.applyAnswer(frame(0, 10, 10));
pick.tick(10);
const position = pick.api.markers.get("1").group.position.clone();
position.y += 0.9;
position.project(pick.api.camera);
const point = { clientX: (1 + position.x) * 640, clientY: (1 - position.y) * 360, button: 0 };
field.fire("pointermove", point);
assert.equal(pick.api.state.hover, "1");
field.fire("pointerdown", point);
field.fire("pointerup", point);
assert.match(pick.api.overlay.selPop.textContent, /Tank/);
field.fire("pointerdown", { ...point, clientX: 10 });
field.fire("pointerup", { ...point, clientX: 10 });
assert.ok(pick.api.overlay.selPop.hidden);
assert.equal(dungeon.api.routeState.destination.s.k, "boss");
assert.ok(dungeon.api.routeState.currentPin.isSprite);
const finish = mount("layout=arena");
finish.api.setMode("demo");
finish.api.applyAnswer(finish.api.state.demoFeed.frameAt(41.6, 100000 + now));
assert.equal(finish.api.state.answer.fight.state, "kill");
assert.equal(finish.api.overlay.endWrap.hidden, false);
console.log("PASS hover, click, deselect, current boss pin and kill recap");
