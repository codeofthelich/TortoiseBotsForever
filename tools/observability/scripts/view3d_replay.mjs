// Node 22+ --expose-gc view3d_replay.mjs [snapshot directory | --demo] [--verbose] [--soak]
import assert from "node:assert/strict";
import { readFileSync, readdirSync } from "node:fs";
import { fileURLToPath } from "node:url";
import { join } from "node:path";
import { mountView, Element } from "./view3d_headless.mjs";
import * as THREE from "../web/static/view3d/three.module.min.js";

const dir = process.argv.slice(2).find(a => !a.startsWith("--")) ||
  fileURLToPath(new URL("fixtures/demo3d2-feed", import.meta.url));
const soak = process.argv.includes("--soak");
const demo = soak || process.argv.includes("--demo");
const fps = 30;
let now = 1000, epoch = 1734270000000;
const { api, window, document, ids, errors } = mountView({ now: () => now, epoch: () => epoch, step: () => 1 / fps });
const { Core, state, camera, markers, eventStore, overlay, routeState } = api;
const feed = Core.createDemoFeed({ layout: "dungeon" });
const load = file => JSON.parse(readFileSync(join(dir, file), "utf8"));
const files = demo ? [] : readdirSync(dir).filter(f => f.endsWith(".json"))
  .sort((a, b) => a.localeCompare(b, "en", { numeric: true }))
  .map(file => {
    const raw = load(file);
    return { file, at: Date.parse(raw.at) + (+raw.age_ms || 0) };
  });
if (files.length && files.every(f => Number.isFinite(f.at))) {
  files.sort((a, b) => a.at - b.at);
  epoch = files[0].at;
}
assert.ok(demo || files.length, "No snapshots. Use --demo for the built-in dungeon.");
if (demo) {
  api.buildTiles(Core.createDungeonDemoScene(), "demo");
  api.buildVmapInstances(Core.createDungeonDemoVmap(), "demo");
}
const total = demo ? feed.DURATION * (soak ? 4 : 1) : files.length;
const round = n => +n.toFixed(3);
const heap = () => { global.gc?.(); return round(process.memoryUsage().heapUsed / 1048576); };
const samples = [], frames = [], heapMiB = [], prevCamera = new THREE.Vector3(), previous = new Map();
const stats = { frames: 0, ringChecks: 0, ringMisses: 0, markers: 0, unitStep: 0, ringStep: 0, offsetStep: 0,
  cameraStep: 0, floorDelta: 0, floorChecks: 0, clipBelowParty: 0, wrongFloor: 0, groundGap: 0, routeDrift: 0,
  pins: 0, planHeights: 0, plateFrames: 0, numberFrames: 0, plateOverlapFrames: 0, numberOverlapFrames: 0,
  domPeak: 0, logPeak: 0, meterChecks: 0, meterMisses: 0, logMisses: 0, nonfinite: 0 };

function auditFrame() {
  const cam = camera.position;
  if (stats.frames++) stats.cameraStep = Math.max(stats.cameraStep, cam.distanceTo(prevCamera));
  prevCamera.copy(cam);
  for (const line of api.routeGroup.children) {
    const p = line.position;
    if (![p.x, p.y, p.z, line.material.rotation ?? 0].every(Number.isFinite)) stats.nonfinite++;
  }
  if (![cam.x, cam.y, cam.z, state.cutPlaneY, api.vmapClip.constant].every(Number.isFinite)) stats.nonfinite++;
  stats.markers = Math.max(stats.markers, markers.size);
  const ys = [];
  let x = 0, z = 0;
  for (const u of api.sceneUnitsArr) {
    const r = markers.get(u.id);
    const p = r.group.position, ring = r.ring.group.position, floor = r.ring.floor;
    if (![p.x, p.y, p.z, ring.x, ring.y, ring.z, floor.offset].every(Number.isFinite)) stats.nonfinite++;
    stats.ringChecks++;
    if (Math.hypot(ring.x - p.x - r.vis.x, ring.y - p.y - floor.offset - 0.09, ring.z - p.z - r.vis.z) > 1e-5) stats.ringMisses++;
    const prev = previous.get(u.id);
    if (prev) {
      stats.unitStep = Math.max(stats.unitStep, p.distanceTo(prev.pos));
      stats.ringStep = Math.max(stats.ringStep, ring.distanceTo(prev.ring));
      stats.offsetStep = Math.max(stats.offsetStep, Math.hypot(r.sepX - prev.dx, r.sepZ - prev.dz));
    }
    const sample = prev || { pos: new THREE.Vector3(), ring: new THREE.Vector3() };
    sample.pos.copy(p);
    sample.ring.copy(ring);
    sample.dx = r.sepX;
    sample.dz = r.sepZ;
    previous.set(u.id, sample);
    if (!u.dead && (u.kind === "agent" || u.kind === "party")) {
      ys.push(u.y); x += u.x; z += u.z;
      stats.groundGap = Math.max(stats.groundGap, Math.abs(floor.offset));
    }
  }
  for (const id of previous.keys()) if (!markers.has(id)) previous.delete(id);
  if (ys.length) {
    const median = ys.sort((a, b) => a - b)[ys.length >> 1];
    stats.floorDelta = Math.max(stats.floorDelta, Math.abs(state.cutPlaneY - median));
    if (api.vmapClip.constant < median) stats.clipBelowParty++;
    const levels = state.elevInfo?.levels || [];
    const floor = levels.findIndex(l => Math.abs(l.y - median) < 1.5);
    if (levels.length > 1 && floor !== -1) {
      stats.floorChecks++;
      if (ids.get("elevVal").textContent !== "Floor " + (floor + 1) + " / " + levels.length) stats.wrongFloor++;
    }
    const path = routeState.activePath;
    if (path) stats.routeDrift = Math.max(stats.routeDrift, Math.hypot(path.getX(0) - x / ys.length, path.getZ(0) - z / ys.length));
  }
  const rects = api.fctObstacles;
  const numberStart = api.npPlaced.length + Number(!overlay.bossCard.hidden);
  if (api.npPlaced.length) stats.plateFrames++;
  if (rects.length > numberStart) stats.numberFrames++;
  let plates = false, numbers = false;
  for (let i = 1; i < rects.length; i++) for (let j = 0; j < i; j++) {
    const a = rects[i], b = rects[j];
    if (2 * Math.abs(a.sx - b.sx) < a.pw + b.pw && 2 * Math.abs(a.sy - b.sy) < a.ph + b.ph) {
      if (i < api.npPlaced.length) plates = true;
      else if (i >= numberStart) numbers = true;
    }
  }
  if (plates) stats.plateOverlapFrames++;
  if (numbers) stats.numberOverlapFrames++;
}

function auditHUD(raw) {
  stats.domPeak = Math.max(stats.domPeak, overlay.host.count);
  const log = eventStore.lines;
  stats.logPeak = Math.max(stats.logPeak, log.length);
  const newest = raw.events?.at(-1);
  if (newest && raw.state === "live" && !log.some(e => e.kind === newest.kind && Math.abs(e.t - newest.t) <= 120)) stats.logMisses++;
  const important = log.slice(0, 40).filter(e => e.important);
  if (overlay.events.children.length !== important.length ||
      important.some((e,j) => overlay.events.children[j].children[1].textContent !== e.text)) stats.logMisses++;
  const rows = raw.meters?.fight?.units;
  if (rows?.length) {
    const damage = rows.map(u => +(u.damage ?? u.dmg ?? 0)).sort((a, b) => b - a).slice(0, 5);
    if (damage[0]) {
      stats.meterChecks++;
      const shown = overlay.meterList.children.map(e => e.children[0]?.children[3]?.textContent);
      if (damage.some((n,j) => (n ? Core.formatCompactNum(n) : "—") !== shown[j])) stats.meterMisses++;
    }
  }
  if (/\b(NaN|Infinity)\b/.test(overlay.host.textContent)) stats.nonfinite++;
  const run = state.answer.run;
  const step = run?.plan_steps.find(s => !s.sk && s.i >= run.step);
  if (step && raw.state === "live") {
    stats.pins++;
    const pin = routeState.currentPin;
    assert.ok(pin && Math.hypot(pin.position.x - step.wx, pin.position.z - step.wz) < 1e-4);
    const stems = api.routeGroup.children.find(m => m.isLineSegments && !m.material.isLineDashedMaterial);
    const ground = stems.geometry.attributes.position.getY(0);
    // The dungeon boss stands on the flat chamber floor, the chest on the raised dais.
    if (demo) assert.ok(Math.abs(ground - (step.k === "loot" ? 0.9 : 0)) < 0.01, "demo pin off floor: " + ground);
    if (Number.isFinite(step.wy)) {
      stats.planHeights++;
      if (!demo) assert.ok(Math.abs(ground - step.wy) < 0.002);
    }
  }
}
const startEpoch = epoch;
const interval = demo ? 1000 : 10000;
for (let i = 0; i < total; i++) {
  const raw = demo ? feed.frameAt(i, epoch) : load(files[i].file);
  assert.ok(raw.mode === "live" || typeof raw.state === "string", "Expected a live answer at snapshot " + (i + 1));
  if (!i) state.map = raw.map;
  if (raw.state === "live") {
    state.lastFrameRecvEpoch = epoch;
    state.lastFrameAgeMs = +raw.age_ms || 0;
  }
  const start = performance.now();
  api.applyAnswer(raw);
  const apply = performance.now() - start;
  samples.push(apply);
  let peak = 0;
  // The final capture needs the full 2.5 s interpolation and 1 s extrapolation window.
  const ticks = (i === total - 1 && !demo ? 3500 : interval) / 1000 * fps;
  for (let j = 0; j < ticks; j++) {
    const t = performance.now();
    api.tick();
    const cpu = performance.now() - t;
    frames.push(cpu);
    peak = Math.max(peak, cpu);
    auditFrame();
    now = 1000 + stats.frames * 1000 / fps;
    epoch = startEpoch + Math.round(now - 1000);
  }
  auditHUD(raw);
  if (!i || i === total - 1 || i % 10 === 0) heapMiB.push(heap());
  if (process.argv.includes("--verbose")) console.log(JSON.stringify({ snapshot: i + 1,
    applyMs: round(apply), peakMs: round(peak), markers: markers.size, dom: overlay.host.count,
    log: eventStore.lines.length, floor: ids.get("elevVal").textContent, cut: round(api.vmapClip.constant) }));
}
function timing(ms) {
  const sorted = ms.slice().sort((a, b) => a - b);
  return { p50: sorted[ms.length >> 1], p95: sorted[Math.floor(ms.length * 0.95)],
    max: sorted.at(-1), worst: ms.indexOf(sorted.at(-1)) + 1 };
}
console.log(JSON.stringify({ source: demo ? "built-in dungeon" : "capture", snapshots: total, ...stats,
  domEnd: overlay.host.count, geometries: api.renderer.info.memory.geometries, nameplatePool: api.npPool.length, errors: errors.length, heapMiB,
  gc: !!global.gc, applyMs: timing(samples), frameMs: timing(frames) }, (_,v) => typeof v === "number" ? round(v) : v, 2));

// Exercise fallback data separately so it cannot affect the capture totals or heap samples.
function checkFallbacks() {
  const store = Core.createEventStore();
  for (let i = 0; i < 100; i++) {
    store.push([], Array.from({ length: 10 }, (_, j) => ({ id: String(i * 10 + j), name: "NPC" })));
  }
  assert.equal(store.nameCache.size, 400);
  const tracker = Core.createFightMeterTracker();
  const owner = { id: "a", kind: "agent", name: "Owner", class: "mage" };
  const units = [owner, { id: "p", kind: "pet", owner: "a" }];
  tracker.push([], units, null);
  const rolling = Core.normalizeMeters({ units: [{ ...owner, dps: 37 }] }, units, { fallbackFight: tracker.snapshot(1000) });
  assert.equal(rolling.scope, "now");
  assert.equal(rolling.rows[0].value, 37);
  const hit = { t: 1500, kind: "damage", src: "p", amount: 150 };
  tracker.push([hit, { ...hit, kind: "heal", amount: 50 }], units, { started_ms: 1000 });
  const totals = tracker.snapshot(2000).units[0];
  assert.equal(totals.damage, 150);
  assert.equal(totals.healing, 50);

  const hud = window.View3DOverlay.createOverlay(document, new Element());
  const show = id => hud.update({ units: [{ ...owner, id }], meters: { units: [{ ...owner, id, dps: 37 }] } });
  show("a");
  const card = hud.partyList.children[0], row = hud.meterList.children[0];
  show("a");
  assert.ok(hud.partyList.children[0] === card && hud.meterList.children[0] === row, "recreated active roster");
  for (let i = 0; i < 100; i++) show(String(i));
  show("a");
  assert.ok(hud.partyList.children[0] !== card && hud.meterList.children[0] !== row, "retained departed roster");
  assert.equal(hud.meterList.children[0].children[0].children[3].textContent, "37/s");
}
checkFallbacks();
assert.equal(errors.length + stats.nonfinite + stats.ringMisses + stats.meterMisses + stats.logMisses, 0);
assert.ok(stats.logPeak <= 80);
if (demo) {
  assert.ok(stats.cameraStep < 1 && stats.routeDrift < 0.8);
  assert.equal(stats.clipBelowParty + stats.wrongFloor, 0);
  assert.ok(stats.pins && stats.meterChecks && stats.ringChecks && stats.floorChecks);
  assert.ok(stats.numberFrames && stats.plateFrames);
}
