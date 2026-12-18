// Run with Node 22+. Three.js builds the render lists and counts draws, without a GPU or a server.
// To measure the pre-batching viewer, pipe its view3d.js into this script with --baseline.
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { runInNewContext } from "node:vm";
import * as THREE from "../web/static/view3d/three.module.min.js";
import { GLTFLoader } from "../web/static/view3d/GLTFLoader.js";
import { mergeGeometries } from "../web/static/view3d/BufferGeometryUtils.js";
import Core from "../web/static/view3d/core.js";
import * as SceneBuild from "../web/static/view3d/scene-build.js";

import { noop, gl, ctx } from "./view3d_headless.mjs";

const element = { checked: true, addEventListener: noop, style: {}, width: 640, height: 480,
  getContext: type => type === "2d" ? ctx : gl };
const document = { getElementById: () => element, querySelector: () => null, createElement: () => ({ ...element }) };

// Stop before the UI and live poll start. Preload the model cache with deterministic fixtures.
const baseline = process.argv.includes("--baseline");
const source = readFileSync(baseline ? 0 : new URL("../web/static/view3d/view3d.js", import.meta.url), "utf8");
const api = runInNewContext(source.slice(source.indexOf("const Core ="), source.indexOf("const overlay = Overlay.createOverlay")) +
  `\n({ state, camera, renderer, propGroup, placeAll, applyModelToggle, removePlaced, applyCutaway,
     clearScene3D, markers, updateMarkers, updateRings, liveInterp, floorRay, rayMeshes, modelFloorGroup, sun,
     cam, clipThirdCamera, fadeOccluders, groundChanged, measureMini, updateShapes, shapePool, spawnCombatVFX, updateCombatVFX,
     healPool, spawnImpactFlash, flashPool, routeGroup, routeState, updateRunRoute, tickRouteArrows,
     snapRunY, clearRunRoute, vmapGroup, terrainGroup, blockedFromCamera, snapUnitY })`,
  { THREE, SceneBuild, GLTFLoader, mergeGeometries, window: { View3DCore: Core, addEventListener: noop },
    location: { search: "" }, URLSearchParams, document, getComputedStyle: () => ({}), performance, console });
const { state, camera, renderer, propGroup, markers, liveInterp } = api;
state.mode = "demo";
state.look = "model";
const scene = new THREE.Scene();
scene.add(propGroup, api.sun, api.sun.target);
// Include the whole 40 yd caster set in the shadow frustum to isolate range culling.
Object.assign(api.sun.shadow.camera, { left: -100, right: 100, top: 100, bottom: -100 });
api.sun.shadow.camera.updateProjectionMatrix();
camera.position.set(0, 240, 1);
camera.lookAt(0, 0, 0);
const box = new THREE.BoxGeometry();
const mat = new THREE.MeshStandardMaterial();
for (let id = 1; id <= 6; id++) {
  const model = new THREE.Group();
  const stem = new THREE.Group();
  stem.position.y = 0.5;
  stem.add(new THREE.Mesh(box, mat));
  if (id % 2 === 0) {
    const top = new THREE.Mesh(box, mat);
    top.position.y = 1;
    stem.add(top);
  }
  model.add(stem);
  state.models.set("m2:" + id, Promise.resolve(model));
}
const wmo = new THREE.Group();
const mats = [mat, mat.clone(), mat.clone()];
for (const i of [0, 6, 1, 7, 2, 8, 3, 9, 4, 10, 5, 11]) {
  const group = new THREE.Group();
  group.userData = { min: [0, i, 0], max: [1, i + 1, 1], interior: true };
  for (const material of mats) {
    const mesh = new THREE.Mesh(box, material);
    mesh.position.set(i, i, mats.indexOf(material));
    group.add(mesh);
  }
  wmo.add(group);
}
state.models.set("wmo:1", Promise.resolve(wmo));
const props = Array.from({ length: 186 }, (_, i) => ({
  kind: "m2", fdid: i % 6 + 1, pos: [i % 24 * 6 - 69, 0, Math.floor(i / 24) * 4 - 14],
}));
state.placements.set("global", Core.normalizePlacements([...props.slice(0, 96), {kind: "wmo", fdid: 1}]));
state.placements.set("tile", Core.normalizePlacements(props.slice(96)));
state.focus.set(0, 10, 0);
await api.placeAll("tile");
await api.placeAll("global");
function measure() {
  renderer.info.autoReset = false;
  renderer.info.reset();
  renderer.shadowMap.needsUpdate = false;
  renderer.render(scene, camera);
  const { calls, triangles } = renderer.info.render;
  renderer.info.reset();
  renderer.shadowMap.needsUpdate = true;
  renderer.render(scene, camera);
  const shadowCalls = renderer.info.render.calls - calls;
  const shadowTriangles = renderer.info.render.triangles - triangles;
  return { calls, triangles, shadowCalls, shadowTriangles };
}
function checkDraws(name, calls, boxes, shadowCalls, casters) {
  const result = measure();
  console.log(name, result);
  assert.deepEqual(result, {
    calls: baseline ? boxes : calls, triangles: boxes * 12,
    shadowCalls: baseline ? casters : shadowCalls, shadowTriangles: casters * 12,
  });
}
checkDraws("186 props + WMO", 12, 315, 12, 192);
element.checked = false;
api.applyModelToggle();
checkDraws("WMO only", 3, 36, 3, 36);
assert.equal(api.rayMeshes().fade.length, 36);
state.focus.y = 0;
api.applyCutaway();
assert.equal(api.rayMeshes().fade.length, 12);
checkDraws("lower floors", 3, 12, 3, 12);
state.focus.y = 10;
api.applyCutaway();

// A single wall between the eye and the focus fades, even when it shares a material with eleven others.
camera.position.set(4, 4, 6);
api.cam.target.set(4, 4, 1.6);
api.fadeOccluders(1000);
assert.equal(state.faded.size, 1);
const [fadedWall] = state.faded.keys();
assert.ok(api.rayMeshes().collision.includes(fadedWall));
assert.ok(!api.rayMeshes().blockers.includes(fadedWall));
function wallMaterialAt(x) {
  const ray = new THREE.Raycaster(new THREE.Vector3(x, x, 6), new THREE.Vector3(0, 0, -1));
  const hit = ray.intersectObject(propGroup, true)[0];
  const material = hit.object.material;
  return Array.isArray(material) ? material[hit.face.materialIndex] : material;
}
assert.equal(wallMaterialAt(4).opacity, 0.22);
assert.equal(wallMaterialAt(5).opacity, 1);
assert.equal(wallMaterialAt(4).clippingPlanes[0], wallMaterialAt(5).clippingPlanes[0]);
camera.position.set(0, 240, 1);
checkDraws("one wall faded", 5, 36, 5, 36);
api.cam.target.copy(camera.position);
api.fadeOccluders(1200);
assert.equal(state.faded.size, 0);
assert.equal(wallMaterialAt(4).opacity, 1);
assert.equal(measure().calls, baseline ? 36 : 3);
element.checked = true;
state.focus.x = 120;
api.applyModelToggle();
checkDraws("moved", 9, 103, 0, 0);
state.focus.x = 0;
api.removePlaced("tile");
api.applyModelToggle();
checkDraws("tile removed", 12, 180, 12, 114);
api.removePlaced("global");
assert.equal(propGroup.children.length, 0);

// The half-yard translation inside the model is scaled and rotated with the placement.
state.placements.set("test", Core.normalizePlacements([
  { kind: "m2", fdid: 1, pos: [5, 0, 0], rot: [0, 0, Math.SQRT1_2, Math.SQRT1_2], scale: 2 },
  { kind: "m2", fdid: 1, pos: [60, 0, 0] }, { kind: "m2", fdid: 1, pos: [110, 0, 0] },
]));
await api.placeAll("test");
checkDraws("mixed ranges", 1, 2, 1, 1);
const ray = new THREE.Raycaster(new THREE.Vector3(3.25, 5, 0), new THREE.Vector3(0, -1, 0));
assert.ok(ray.intersectObjects(api.rayMeshes().blockers, false).length);
assert.equal(api.rayMeshes().fade.length, 0);
state.focus.x = 110;
camera.position.x = 55; // Both members of the new visible set fit the camera frustum.
api.applyModelToggle();
checkDraws("swapped casters", 1, 2, 1, 1);
assert.equal(ray.intersectObjects(api.rayMeshes().blockers, false).length, 0);
api.removePlaced("test");
const loading = api.placeAll("test");
api.removePlaced("test");
await loading;
assert.equal(propGroup.children.length, 0);
if (!baseline) {
  // A partial export covers one wall and one prop, with another of each still missing.
  function addProxy(kind, x, y, geometry = box) {
    const mesh = new THREE.Mesh(geometry, mat);
    mesh.userData = { kind, vmap: true };
    geometry.computeBoundingSphere();
    mesh.position.set(x, y, 4);
    mesh.updateMatrixWorld();
    api.vmapGroup.add(mesh);
    state.vmapMeshes.push(mesh);
    return mesh;
  }
  const wall = addProxy("wmo", 0, 0, new THREE.PlaneGeometry(4, 4)), otherWall = addProxy("wmo", 8, 0);
  wall.material = new THREE.MeshBasicMaterial({ side: THREE.DoubleSide });
  const prop = addProxy("m2", 12, 0.5), otherProp = addProxy("m2", 16, 0.5);
  const model = new THREE.Group();
  model.add(new THREE.Mesh(new THREE.PlaneGeometry(4, 4, 224, 224), wall.material));
  state.models.set("wmo:2", Promise.resolve(model));
  state.models.set("wmo:3", Promise.resolve(null));
  state.placements.set("partial", Core.normalizePlacements([
    { kind: "wmo", fdid: 2, pos: [0, 0, 4] }, { kind: "wmo", fdid: 3, pos: [8, 0, 4] },
    { kind: "m2", fdid: 1, pos: [12, 0, 4] },
  ]));
  state.focus.set(0, 0, 0);
  state.walls = "solid";
  api.vmapGroup.visible = true;
  await api.placeAll("partial");
  propGroup.updateMatrixWorld(true);
  const drawn = mesh => mesh.visible && mesh.layers.test(camera.layers);
  assert.ok(drawn(otherWall) && drawn(otherProp));
  assert.ok(!drawn(wall) && !drawn(prop));
  const previousEye = camera.position.clone();
  camera.position.set(0, 0, 10);
  api.cam.target.set(0, 0, 0);
  const detail = state.placed.get("partial").children[0].children[0];
  let detailTests = 0;
  detail.raycast = function (...args) {
    detailTests++;
    THREE.Mesh.prototype.raycast.apply(this, args);
  };
  const eye = new THREE.Vector3();
  for (let i = 0; i < 240; i++) {
    api.clipThirdCamera(api.cam.target, eye.copy(camera.position));
    assert.ok(Math.abs(eye.z - 3.6) < 1e-6);
  }
  assert.equal(detailTests, 0, "camera should only intersect the matching proxy");
  assert.ok(api.blockedFromCamera(api.cam.target));
  assert.equal(detailTests, 1);
  api.fadeOccluders(1500);
  assert.equal(state.faded.size, 1);
  detailTests = 0;
  for (let i = 0; i < 100; i++) assert.ok(!api.blockedFromCamera(api.cam.target));
  assert.equal(detailTests, 0, "faded art should not receive sight rays");
  assert.ok(api.rayMeshes().collision.includes(wall));
  assert.ok(api.rayMeshes().fade.includes(detail));
  api.cam.target.copy(camera.position);
  api.fadeOccluders(1700);
  assert.ok(api.blockedFromCamera(new THREE.Vector3()), "restored wall should block sight again");
  camera.position.copy(previousEye);
  api.removePlaced("partial");
  api.applyModelToggle();
  assert.ok(drawn(wall) && drawn(prop));
  api.vmapGroup.clear();
  state.vmapMeshes = [];
  api.groundChanged();
  const cylinder = new THREE.CylinderGeometry(1, 1, 2, 12);
  const rotated = cylinder.clone().rotateY(Math.PI / 4);
  const rotation = [0, Math.sin(Math.PI / 8), 0, Math.cos(Math.PI / 8)];
  const pillar = new THREE.Group();
  pillar.add(new THREE.Mesh(cylinder, mat));
  const wmoProxy = addProxy("wmo", 0, 0, rotated);
  const m2Proxy = addProxy("m2", 6, 0, rotated);
  state.models.set("wmo:4", Promise.resolve(pillar));
  state.models.set("m2:7", Promise.resolve(pillar));
  state.placements.set("rotated", Core.normalizePlacements([
    { kind: "wmo", fdid: 4, pos: [0, 0, 4], rot: rotation },
    { kind: "m2", fdid: 7, pos: [6, 0, 4], rot: rotation },
    { kind: "m2", fdid: 7, pos: [12, 0, 4], rot: rotation },
  ]));
  await api.placeAll("rotated");
  propGroup.updateMatrixWorld(true);
  assert.ok(!drawn(wmoProxy) && !drawn(m2Proxy), "rotated cylinders should replace both proxies");
  const cameraHits = x => {
    const ray = new THREE.Raycaster(new THREE.Vector3(x, 0, 10), new THREE.Vector3(0, 0, -1));
    ray.layers.enableAll();
    return ray.intersectObjects(api.rayMeshes().collision, false);
  };
  const matchedHits = cameraHits(6);
  assert.ok(matchedHits.length && matchedHits.every(hit => hit.object === m2Proxy));
  assert.ok(cameraHits(12).length, "unmatched member of the same batch must still collide");
  api.removePlaced("rotated");
  api.vmapGroup.clear();
  state.vmapMeshes = [];
  api.groundChanged();
  console.log("Partial and rotated exports, 240 camera updates, 100 faded sight checks and unloading passed");
}
api.clearScene3D();

// The same horizontal spot has stacked floors. The third pin has no tile yet.
const { routeGroup, routeState, updateRunRoute, tickRouteArrows } = api;
function floorPatch(x, y, width = 4) {
  const floor = new THREE.Mesh(new THREE.PlaneGeometry(width, 5).rotateX(-Math.PI / 2), mat);
  floor.position.set(x, y, 0);
  floor.updateMatrixWorld();
  api.modelFloorGroup.add(floor);
  state.navTiles.set(x + ":" + y, floor);
  api.groundChanged();
  return floor;
}
function clearFloors() {
  api.modelFloorGroup.clear();
  state.navTiles.clear();
  api.groundChanged();
}
if (!baseline) {
  const hidden = floorPatch(0, 4);
  hidden.visible = false;
  state.partyMedianY = 8;
  const mob = { id: "approx", x: 0, y: 8, z: 0, z_approx: true };
  assert.equal(api.snapUnitY(mob), 4);
  const terrain = new THREE.Mesh(new THREE.PlaneGeometry(30, 5).rotateX(-Math.PI / 2), mat);
  terrain.position.y = 6;
  terrain.updateMatrixWorld();
  api.terrainGroup.add(terrain);
  api.groundChanged();
  assert.equal(api.snapUnitY(mob), 4, "navigation takes priority over terrain");
  assert.equal(api.snapUnitY({ ...mob, x: 10 }), 6, "terrain fills gaps between navigation tiles");
  assert.equal(api.snapUnitY({ ...mob, x: 20 }), 8, "party height when both layers miss");
  api.terrainGroup.remove(terrain);
  hidden.visible = true;
  api.groundChanged();
  assert.equal(api.snapUnitY(mob), 4);
  clearFloors();
}
floorPatch(0, 8);
floorPatch(0, -4);
floorPatch(0, -2.5);
api.updateMarkers([{ id: "lead", kind: "agent", x: 0, y: 0, z: 8 }], 1 / 60);
state.focus.set(0, 9.5, 0);
state.focusSet = true;
const route = Core.normalizeRun({ plan: "two_floors", step: 1, plan_steps: [
  { i: 1, k: "move", x: 0, y: 0, z: -3.8 },
  { i: 2, k: "move", x: 10, y: 0, z: 0 },
  { i: 3, k: "move", x: 22, y: 0, z: -7.25 },
] });
updateRunRoute(route);
const pinY = x => {
  const pin = routeGroup.children.find(m => m.isSprite && m.material.map !== routeState.arrowTex && m.position.x === x);
  assert.ok(pin, "missing pin at " + x);
  return Math.round((pin.position.y - 0.95) * 100) / 100;
};
const levels = route.plan_steps.map(s => pinY(s.wx));
console.log("Pin ground heights", levels);
if (!baseline) {
  assert.deepEqual(levels, [-4, 0, -7.25]);
  assert.equal(routeState.activePath, null, "no vertical line through stacked floors");
  const stems = routeGroup.children.find(m => m.isLineSegments && !m.material.isLineDashedMaterial);
  const points = stems.geometry.attributes.position;
  for (let i = 0; i < levels.length; i++) {
    const x = route.plan_steps[i].wx;
    const ring = routeGroup.children.find(m => m.isMesh && m.position.x === x);
    assert.ok(Math.abs(ring.position.y - (levels[i] + 0.06)) < 1e-5);
    assert.equal(points.getY(2 * i), levels[i]);
    assert.ok(Math.abs(points.getY(2 * i + 1) - (levels[i] + 0.95)) < 1e-5);
    assert.equal(points.getX(2 * i), x);
    assert.equal(points.getX(2 * i + 1), x);
  }

  // Replace one tile, keeping the scene key, tile count and current step unchanged.
  const old = routeState.currentPin;
  const upper = state.navTiles.get("0:8");
  api.modelFloorGroup.remove(upper);
  state.navTiles.delete("0:8");
  floorPatch(22, -7.5);
  tickRouteArrows(100);
  assert.notEqual(routeState.currentPin, old);
  assert.equal(pinY(22), -7.5);
  const rebuilt = routeState.currentPin;
  tickRouteArrows(110);
  updateRunRoute(route);
  assert.equal(routeState.currentPin, rebuilt);

  clearFloors();
  const collision = (height, kind, ceiling = false) => {
    const mesh = floorPatch(0, height);
    state.navTiles.delete("0:" + height);
    mesh.userData = { kind, vmap: true };
    mesh.geometry.userData.ceiling = ceiling;
    state.vmapMeshes.push(mesh);
    api.vmapGroup.add(mesh);
    return mesh;
  };
  collision(-3.8, "m2");
  collision(-3.85, "wmo", true);
  const ceiling = collision(-3.9, "wmo");
  ceiling.geometry.rotateX(Math.PI);
  ceiling.material = new THREE.MeshBasicMaterial({ side: THREE.DoubleSide });
  collision(-3.38, "wmo"); // unmarked upward-facing roof
  collision(-4.25, "wmo");
  tickRouteArrows(120);
  assert.equal(pinY(0), -4.25);
  assert.equal(api.snapRunY(0, 0, -10), -10);
  assert.equal(api.snapRunY(0, 0, 5), 5);
  assert.equal(api.snapRunY(0, 0, 2), 2, "a distant unmarked roof alone cannot confirm a floor");
  floorPatch(12, -4.25);
  tickRouteArrows(130);
  assert.equal(api.snapRunY(12, 0, 2), -4.25);
  assert.equal(api.snapRunY(12, 0, -7), -4.25);
  api.vmapGroup.clear();
  state.vmapMeshes = [];
  clearFloors();

  const legacy = { plan: "legacy", step: 1, plan_steps: [{ i: 1, k: "move", x: 0, y: 0 }] };
  updateRunRoute(Core.normalizeRun(legacy));
  assert.equal(pinY(0), 8);
  legacy.plan_steps[0].z = 0;
  updateRunRoute(Core.normalizeRun(legacy));
  assert.equal(pinY(0), 0);

  // The party and both pins stand at zero. Each leg crosses a raised section.
  for (let x = -8; x <= 8; x += 2) floorPatch(x, (4 - Math.abs(Math.abs(x) - 4)) / 2, 2);
  api.updateMarkers([{ id: "lead", kind: "agent", x: -8, y: 0, z: 0 }], 1 / 60);
  updateRunRoute(Core.normalizeRun({ plan: "ramp", step: 1, plan_steps: [
    { i: 1, k: "move", x: 0, y: 0, z: 0 },
    { i: 2, k: "move", x: 8, y: 0, z: 0 },
  ] }));
  const dashed = routeGroup.children.filter(m => m.material.isLineDashedMaterial);
  assert.equal(dashed.length, 2);
  for (const line of dashed) {
    const pos = line.geometry.attributes.position;
    assert.equal(pos.count, 8);
    assert.ok(Math.abs(pos.getY(3) - pos.getY(0) - 2) < 1e-5);
    assert.equal(line.geometry.attributes.lineDistance.count, pos.count);
  }
  assert.equal(routeState.arrows.length, 3);
  for (let frame = 0; frame < 120; frame++) {
    tickRouteArrows(frame * 1000 / 60);
    for (const { sp } of routeState.arrows) {
      const { x, y } = sp.position;
      assert.ok(Math.abs(y - (0.32 + (4 - Math.abs(x + 4)) / 2)) < 1e-5);
      assert.ok(Number.isFinite(sp.material.rotation));
    }
  }
  tickRouteArrows(0);
  const yaw = routeState.arrows[0].sp.material.rotation;
  camera.rotateZ(Math.PI);
  camera.updateMatrixWorld();
  tickRouteArrows(0);
  assert.ok(Math.cos(routeState.arrows[0].sp.material.rotation - yaw) < -0.99);
  camera.rotateZ(-Math.PI);
  camera.updateMatrixWorld();
  const pin = routeState.currentPin;
  api.updateMarkers([{ id: "lead", kind: "agent", x: -4, y: 0, z: 2 }], 1 / 60);
  tickRouteArrows(3000);
  assert.equal(routeState.currentPin, pin);
  assert.equal(routeState.activePath.getX(0), -4);
  assert.equal(routeState.arrows.length, 3);
  api.updateMarkers([], 1 / 60);
  tickRouteArrows(3200);
  assert.equal(routeState.activePath, null);
  assert.ok(routeState.arrows.every(({sp}) => !sp.visible));
  console.log("Late tile, collision filters, both dashed legs and 360 chevron positions passed");

  clearFloors();
  function slope(segments) {
    const geo = new THREE.PlaneGeometry(40, 40, segments, segments).rotateX(-Math.PI / 2);
    const p = geo.attributes.position;
    for (let i = 0; i < p.count; i++) p.setY(i, Math.sin(p.getX(i) / 4));
    return new THREE.Mesh(geo, mat);
  }
  const dense = slope(224);
  dense.userData.kind = "wmo";
  state.vmapMeshes.push(dense);
  state.navTiles.set("slope", slope(10));
  const move = x => api.updateMarkers([{ id: "lead", kind: "agent", x, y: 0, z: Math.sin(x / 4) }], 1 / 60);
  move(-20);
  updateRunRoute(Core.normalizeRun({ plan: "rolling", step: 1, plan_steps: [
    { i: 1, k: "move", x: 20, y: 0, z: Math.sin(5) },
  ] }));
  const start = performance.now();
  for (let i = 1; i <= 10; i++) {
    move(-20 + i / 2);
    tickRouteArrows(4000 + i * 160);
    const path = routeState.activePath;
    assert.equal(path.getX(0), -20 + i / 2);
    for (let j = 0; j < path.count; j++) {
      assert.ok(Math.abs(path.getY(j) - 0.18 - Math.sin(path.getX(j) / 4)) < 0.13);
    }
  }
  console.log("Moving route over 100352 collision triangles, ms/update", ((performance.now() - start) / 10).toFixed(2));
  assert.ok(routeState.wmo[0].geometry.drawRange.count < 1000 * 3);
  state.vmapMeshes = [];
}
api.updateMarkers([], 1 / 60);
clearFloors();
api.clearRunRoute();

let probes = 0, missed = 0;
const intersect = api.floorRay.intersectObjects;
api.floorRay.intersectObjects = function (...args) { probes++; return intersect.apply(this, args); };
const unit = { id: "a", kind: "agent", role: "tank", class: "warrior", hp: 100, max_hp: 100 };
liveInterp.push([unit], 1000);
for (let frame = 0; frame < 180; frame++) {
  const now = 2000 + frame * 1000 / 60;
  if (frame % 60 === 0) {
    const step = frame / 60 + 1;
    liveInterp.push([{ ...unit, x: 6 * step, y: 2 * step, z: step }], now);
  }
  api.updateMarkers(liveInterp.sample(now), 1 / 60);
  api.updateRings(now);
  const rec = markers.get("a");
  const pos = rec.group.position, ring = rec.ring.group.position;
  if (Math.hypot(pos.x - ring.x, pos.y + 0.11 - ring.y, pos.z - ring.z) > 1e-6) missed++;
}
console.log({ frames: 180, missed, probes });
assert.equal(probes, 10);
if (baseline) process.exit(0);
assert.equal(missed, 0);
assert.equal(liveInterp.sample(5000)[0].x, 18);
assert.equal(liveInterp.sample(5500)[0].x, 21);
liveInterp.push([{ ...unit, x: 27 }], 5500);
assert.equal(liveInterp.sample(7000)[0].x, 27);
assert.equal(liveInterp.sample(7500)[0].x, 30);

// On a ramp, exercise stacking, hovering a totem, cast decals and pooled heals between floor samples.
api.updateMarkers([], 1 / 60);
const ramp = new THREE.Mesh(new THREE.PlaneGeometry(100, 100).rotateX(-Math.PI / 2), mat);
ramp.rotation.z = Math.atan(1 / 6);
api.modelFloorGroup.add(ramp);
api.groundChanged();
state.hover = "totem";
const base = new THREE.Vector3();
const close = (a, b) => assert.ok(Math.abs(a - b) < 1e-5, `${a} != ${b}`);
probes = 0;
for (let frame = 0; frame < 120; frame++) {
  const now = 5000 + frame * 1000 / 60;
  const moving = { ...unit, x: frame / 10, y: 1, z: frame / 60 };
  api.updateMarkers([
    { ...moving, shape: { k: "circle", r: 2 } },
    { ...moving, id: "b", kind: "party", shape: { k: "circle", x: 7, y: 8 } },
    { ...moving, id: "totem", kind: "pet", summon: "totem" },
  ], 1 / 60);
  if (frame === 54) ramp.position.y = -0.2;
  ramp.updateMatrixWorld();
  api.updateRings(now);
  api.updateShapes(now);
  if (frame % 30 === 0) api.spawnCombatVFX([{ kind: "heal", dst: "a", amount: 10 }]);
  api.updateCombatVFX(1 / 60);
  for (const rec of markers.values()) {
    const pos = rec.group.position, ring = rec.ring.group.position;
    close(ring.x, pos.x);
    close(ring.z, pos.z);
    close(ring.y, pos.y + rec.ring.floor.offset + 0.09);
    if (rec.baseDisc) {
      rec.baseDisc.getWorldPosition(base);
      close(base.x, pos.x);
      close(base.y, pos.y);
      close(base.z, pos.z);
    }
    if (rec.totemPulse) {
      close(rec.totemPulse.position.x, pos.x);
      close(rec.totemPulse.position.y, ring.y + 0.03);
      close(rec.totemPulse.position.z, pos.z);
    }
  }
  const rec = markers.get("a"), feet = rec.ring.floor.point;
  assert.ok(rec.ring.glow.visible);
  assert.ok(markers.get("totem").totemPulse.visible);
  assert.ok(rec.sepX);
  const circle = api.shapePool[0].bgMesh.geometry.attributes.position;
  close(circle.getX(0), feet.x);
  close(circle.getY(0), feet.y + 0.08);
  close(circle.getZ(0), feet.z);
  const fixed = api.shapePool[1].bgMesh.geometry.attributes.position;
  close(fixed.getX(0), 7);
  close(fixed.getZ(0), -8);
  const heal = api.healPool.find(h => h.active);
  close(heal.halo.position.x, feet.x);
  close(heal.halo.position.z, feet.z);
  close(heal.halo.position.y, feet.y + 0.14 + heal.age / heal.dur * 1.35);
  const offset = rec.ring.floor.offset;
  if (frame === 53) close(offset, rec.sepX / 6);
  if (frame === 54) assert.ok(offset < rec.sepX / 6 && offset > rec.sepX / 6 - 0.1);
  if (frame === 119) close(offset, rec.sepX / 6 - 0.2);
}
assert.ok(probes >= 18 && probes <= 21);
console.log("Ramp and decals", { frames: 120, units: 3, probes });

// A new skeletal bounds sample can shift the visible footprint independently of the unit origin.
const actor = markers.get("a");
actor.mini = new THREE.Mesh(box, mat);
actor.mini.position.set(0.5, 0, -0.25);
actor.group.add(actor.mini);
api.measureMini(actor);
api.spawnImpactFlash(0, 0, 0, "#ffffff", actor.id);
for (let frame = 0; frame < 10; frame++) {
  api.updateRings(7000 + frame * 1000 / 60);
  api.updateCombatVFX(1 / 60);
  assert.ok(actor.vis.x > 0 && actor.vis.x < 0.5);
  const ring = actor.ring.group.position, flash = api.flashPool[0].ring.position;
  close(ring.x, actor.group.position.x + actor.vis.x);
  close(ring.z, actor.group.position.z + actor.vis.z);
  close(flash.x, ring.x);
  close(flash.z, ring.z);
  close(flash.y, actor.group.position.y + 1.15);
}

// A wall four yards behind a stationary shoulder camera target.
state.walls = "solid";
const wall = new THREE.Mesh(new THREE.BoxGeometry(10, 10, 1), mat);
wall.position.z = 4;
wall.updateMatrixWorld();
api.vmapGroup.add(wall);
api.groundChanged();
const distances = [];
for (let i = 0; i < 8; i++) {
  const want = new THREE.Vector3(0, 0, 10);
  api.clipThirdCamera(new THREE.Vector3(), want);
  distances.push(want.z);
}
for (const d of distances) close(d, 3.1);
api.vmapGroup.remove(wall);
api.groundChanged();
const clear = new THREE.Vector3(0, 0, 10);
api.clipThirdCamera(new THREE.Vector3(), clear);
close(clear.z, 10);
console.log("Shoulder camera distance through eight frames", distances[0]);
api.updateMarkers([], 1 / 60);
let maxStep = 0, prev;
for (let i = 0; i < 60; i++) {
  api.updateMarkers([unit, { ...unit, id: "b", x: i > 0 && i < 30 ? 0.79 : 0.81 }], 1 / 60);
  const pos = markers.get("a").group.position;
  if (i === 29) close(pos.length(), 1.05);
  if (i === 59) close(pos.length(), 0);
  if (prev) maxStep = Math.max(maxStep, pos.distanceTo(prev));
  prev = pos.clone();
}
close(maxStep, 0.1);
console.log("Stack crossing step", maxStep.toFixed(2));
