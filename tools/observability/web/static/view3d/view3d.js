// The 3D view: the walkable mesh around the agent as a shaded surface and, when the folder
// `forever-agent scene3d-export` wrote exists for the map, the terrain, buildings and dungeon walls generated from
// the user's own game client on top of it. Every unit stands in a ground ring decal with a mini or a capsule on it;
// an orbit camera follows the agent. Two modes feed it: live (the dashboard's own poll of a serve slot) and replay (a
// recorded run, with a timeline). The data contract is in docs/manual/developers/view3d-data-format.md; core.js
// holds the pure model, overlay.js the HTML overlay.
import * as THREE from "./three.module.min.js";
import { GLTFLoader } from "./GLTFLoader.js";
import { clone as cloneSkeleton } from "./SkeletonUtils.js";
import { mergeGeometries } from "./BufferGeometryUtils.js";

const Core = window.View3DCore;
const Overlay = window.View3DOverlay;
const $ = (id) => document.getElementById(id);
const POLL_MS = 2000; // the live poll: the dashboard answers from its own cache, this is its read rate
const FOLLOW_RADIUS = 9, FOLLOW_PHI = 0.95, OVERLOOK_RADIUS = 30, OVERLOOK_PHI = 0.7, TOP_PHI = 0.06;

const wantLayoutInit = new URLSearchParams(location.search).get("layout") || "";
const wantLookInit = new URLSearchParams(location.search).get("look") || "";
const wantOocInit = new URLSearchParams(location.search).get("ooc") === "1";
const state = {
  mode: "live", agent: "", record: "", answer: null, scene: null, map: null, sceneKey: "",
  timeline: Core.newTimeline(0), replayFrames: [], lastPoll: 0, lastFrameMs: 0, lastFrameEpochMs: 0,
  fightEndAtMs: 0, fightEndState: "",
  focus: new THREE.Vector3(), focusSet: false, followMode: "party", paused: false,
  selected: "", popoverUnitId: "",
  agentUnit: null, polling: false, ctrl: null,
  hover: "", index: null, indexMap: null, navTiles: new Map(), navWalls: [], terrain: new Map(), terrainLoading: new Set(), terrainMissing: new Set(),
  placements: new Map(), placementLoading: new Set(), placementMissing: new Set(), placed: new Map(), models: new Map(),
  cutGroups: [],
  keys: new Set(), navmeshGone: false, assetsGone: false, vmapGone: false, vmapMap: null, vmapMeshes: [], vmapEdges: [], vmapKey: "",
  faded: new Map(), lastZoom: 0,
  demoLayout: wantLayoutInit === "dungeon" ? "dungeon" : "arena",
  demoOoc: wantOocInit,
  demoFeed: Core.createDemoFeed({ layout: wantLayoutInit === "dungeon" ? "dungeon" : "arena", ooc: wantOocInit }), demoSimSec: 9.5, lastDemoEmit: 0,
  look: wantLookInit === "stone" ? "stone" : (wantLookInit === "model" ? "model" : "blueprint"),
  lookManual: !!wantLookInit,
  numbersMode: "important",
  showNames: true,
  bpLevels: [], bpEdgeMeshes: [], bpWalls: [], bpConnectors: null, bpLastPartyX: NaN, bpLastPartyZ: NaN,
  partyMedianY: 0,
};
const liveInterp = Core.createLiveInterpolator();
const eventStore = Core.createEventStore(80);
const castTimeline = Core.createCastTimeline(8);
const fightMeterTracker = Core.createFightMeterTracker();
const zSnapCache = new Map(); // unitId -> { x, z, y }

// ---------------------------------------------------------------- renderer, camera, lights

const canvas = $("view");
const renderer = new THREE.WebGLRenderer({ canvas, antialias: true });
renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, 2));
renderer.outputColorSpace = THREE.SRGBColorSpace;
renderer.toneMapping = THREE.NoToneMapping;
renderer.shadowMap.enabled = true;
renderer.shadowMap.type = THREE.PCFSoftShadowMap;
renderer.localClippingEnabled = true;

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x070913);
// Exponential atmospheric fog keeps far dungeon corridors moody in deep navy while foreground stays crisp.
scene.fog = new THREE.FogExp2(0x070913, 0.0042);

const camera = new THREE.PerspectiveCamera(45, 1, 0.5, 4000);
const cam = { radius: OVERLOOK_RADIUS, theta: Math.PI * 0.25, phi: OVERLOOK_PHI, yawOffset: 0, target: new THREE.Vector3() };

// Soft hemisphere + warm key sun with shadows + subtle cool rim fill so stone floors and silhouettes read cleanly.
scene.add(new THREE.AmbientLight(0xdbeafe, 0.55));
const sun = new THREE.DirectionalLight(0xfff1d6, 1.45);
sun.position.set(-30, 80, 40);
sun.castShadow = true;
sun.shadow.mapSize.set(2048, 2048);
sun.shadow.camera.left = -70;
sun.shadow.camera.right = 70;
sun.shadow.camera.top = 70;
sun.shadow.camera.bottom = -70;
sun.shadow.camera.near = 1;
sun.shadow.camera.far = 300;
sun.shadow.bias = -0.0006;
sun.shadow.normalBias = 0.04;
scene.add(sun, sun.target);
const rimLight = new THREE.DirectionalLight(0x60a5fa, 0.42);
rimLight.position.set(45, 36, -40);
scene.add(rimLight);
scene.add(new THREE.HemisphereLight(0xffecc8, 0x15192b, 1.0));

const tileGroup = new THREE.Group();    // the navmesh fallback (stage 1) and the walkable overlay
const wallGroup = new THREE.Group();    // extruded navmesh boundary walls for dungeon readability
const bpGroup = new THREE.Group();      // Blueprint architectural view (grid, pale-blue plates, glassy walls, connectors)
const vmapGroup = new THREE.Group();    // Clay dungeon/world geometry decoded from /api/view3d/vmap
const vmapEdgeGroup = new THREE.Group();// Crisp 35-deg EdgesGeometry outlines over vmap clay meshes
const routeGroup = new THREE.Group();   // Live run route paths, arrows, and pins
const terrainGroup = new THREE.Group(); // the terrain GLBs of the generated scene
const propGroup = new THREE.Group();    // the WMO and M2 placements on them
const markerGroup = new THREE.Group();
const lineGroup = new THREE.Group();
const fxGroup = new THREE.Group();      // pooled combat text, cast arcs, ground shapes
scene.add(bpGroup, vmapGroup, vmapEdgeGroup, tileGroup, wallGroup, terrainGroup, propGroup, routeGroup, markerGroup, lineGroup, fxGroup);

// Interior WMO/vmap geometry is clipped ~6 yd above the party's floor, so roofs and upper stories slice cleanly
// away like a dollhouse diorama without hiding units or stacked tiers below.
const wmoClip = new THREE.Plane(new THREE.Vector3(0, -1, 0), 60);
const vmapClip = new THREE.Plane(new THREE.Vector3(0, -1, 0), 60);

const targetLine = makeDashedLine("#e8c46a");
const pathLine = makeLine("#55d078", 0.9);
lineGroup.add(targetLine, pathLine);

function makeLine(color, width) {
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.BufferAttribute(new Float32Array(6), 3));
  const m = new THREE.LineBasicMaterial({ color, transparent: true, opacity: 0.85, linewidth: width });
  const l = new THREE.Line(g, m);
  l.visible = false;
  return l;
}

function makeDashedLine(color) {
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.BufferAttribute(new Float32Array(6), 3));
  const m = new THREE.LineDashedMaterial({ color, dashSize: 1.4, gapSize: 0.9, transparent: true, opacity: 0.9 });
  const l = new THREE.Line(g, m);
  l.visible = false;
  return l;
}

function resize() {
  const w = canvas.clientWidth || 640, h = canvas.clientHeight || 400;
  renderer.setSize(w, h, false);
  camera.aspect = w / Math.max(1, h);
  camera.updateProjectionMatrix();
}
window.addEventListener("resize", resize);

// ---------------------------------------------------------------- orbit controls (mouse and touch)

let drag = null;
canvas.addEventListener("pointerdown", (e) => {
  drag = { x: e.clientX, y: e.clientY, button: e.button, moved: 0, pointer: e.pointerId };
  canvas.setPointerCapture(e.pointerId);
  if (state.hover) { state.hover = ""; updateLabels(); }
});
canvas.addEventListener("pointerup", (e) => {
  const click = drag && drag.button === 0 && drag.moved < 5;
  drag = null;
  try { canvas.releasePointerCapture(e.pointerId); } catch (_) { /* already released */ }
  if (click) pickUnit(e);
});
canvas.addEventListener("pointerleave", () => {
  if (state.hover) { state.hover = ""; updateLabels(); }
});
canvas.addEventListener("pointermove", (e) => {
  if (!drag) {
    const id = unitAt(e) || "";
    if (id !== state.hover) { state.hover = id; updateLabels(); }
    return;
  }
  const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
  drag.x = e.clientX;
  drag.y = e.clientY;
  drag.moved += Math.abs(dx) + Math.abs(dy);
  if (drag.button === 0) {
    if (state.camera === "free") {
      state.freeYaw -= dx * 0.005;
      state.freePitch = Math.max(-1.45, Math.min(1.45, state.freePitch - dy * 0.005));
    } else if (state.camera === "third") {
      cam.yawOffset -= dx * 0.006;
      cam.phi = Math.max(0.2, Math.min(1.45, cam.phi - dy * 0.005));
    } else {
      cam.theta -= dx * 0.006;
      cam.phi = Math.max(0.12, Math.min(1.52, cam.phi - dy * 0.005));
    }
  } else if (state.camera !== "free") {
    // The right button pans the focus over the ground. With Follow on the selected unit pulls it back; with Follow
    // off the camera stays where it was put.
    const k = cam.radius * 0.0016;
    state.focus.x -= Math.cos(cam.theta) * dx * k + Math.sin(cam.theta) * dy * k;
    state.focus.z += Math.sin(cam.theta) * dx * k - Math.cos(cam.theta) * dy * k;
    state.focusSet = true;
  }
});
canvas.addEventListener("wheel", (e) => {
  e.preventDefault();
  const step = Math.sign(e.deltaY);
  if (state.camera === "free") {
    state.flySpeed = Math.max(6, Math.min(320, state.flySpeed * (1 + step * 0.15)));
  } else {
    const lo = state.camera === "overlook" ? 15 : state.camera === "third" ? 3 : 12;
    const hi = state.camera === "overlook" ? 250 : state.camera === "third" ? 120 : 1500;
    cam.radius = Math.max(lo, Math.min(hi, cam.radius * (1 + step * 0.12)));
    state.lastZoom = performance.now();
  }
}, { passive: false });
canvas.addEventListener("contextmenu", (e) => e.preventDefault());

// Keyboard: F follow party, 1-5 pick party member, B focus boss, Space pause, Esc free orbit, Tab cycle, WASD/QE fly.
function togglePause() {
  if (state.mode === "replay") {
    state.timeline = Core.playPause(state.timeline);
    $("play").textContent = state.timeline.playing ? "Pause" : "Play";
    state.paused = !state.timeline.playing;
  } else {
    state.paused = !state.paused;
  }
}

window.addEventListener("keydown", (e) => {
  const tag = e.target && e.target.tagName;
  if (tag === "INPUT" || tag === "SELECT" || tag === "TEXTAREA") return;
  if (e.key === "Tab") {
    e.preventDefault();
    const n = Core.nextUnit([...state.unitsById.values()], state.selected, e.shiftKey ? -1 : 1);
    if (n) { selectUnit(n.id); state.followMode = "unit"; }
    return;
  }
  if (e.code === "Space" || e.key === " ") {
    e.preventDefault();
    togglePause();
    return;
  }
  if (e.key === "Escape") {
    closeHeaderPopovers();
    state.popoverUnitId = "";
    $("follow").checked = false;
    refreshOverlay([...state.unitsById.values()], performance.now());
    return;
  }
  if (e.key >= "1" && e.key <= "5") {
    const idx = Number(e.key) - 1;
    const party = [...state.unitsById.values()].filter((u) => u.kind === "agent" || u.kind === "party");
    if (party[idx]) {
      selectUnit(party[idx].id);
      state.followMode = "unit";
    }
    return;
  }
  const k = e.key.toLowerCase();
  if (k === "f") {
    state.followMode = "party";
    $("follow").checked = true;
    state.focusSet = false;
    if (state.camera === "free") setCameraMode("overlook");
    return;
  }
  if (k === "b") {
    const boss = Core.pickBoss([...state.unitsById.values()], state.selected);
    if (boss) {
      selectUnit(boss.id);
      state.followMode = "unit";
      $("follow").checked = true;
    }
    return;
  }
  if (k === "shift" || "wasdqe".includes(k)) {
    state.keys.add(k === "shift" ? "shift" : k);
    if (state.camera === "free") e.preventDefault();
  }
});
window.addEventListener("keyup", (e) => state.keys.delete(e.key.toLowerCase()));
window.addEventListener("blur", () => state.keys.clear());

// ---------------------------------------------------------------- tiles & extruded dungeon walls

const heightLow = new THREE.Color(0x25334e), heightMid = new THREE.Color(0x3a4b6c), heightHigh = new THREE.Color(0x7c715b);
const slopeWarm = new THREE.Color(0x9a7f52);

let floorContourTexture = null;
function floorContourMap() {
  if (floorContourTexture) return floorContourTexture;
  const c = document.createElement("canvas");
  c.width = c.height = 256;
  const g = c.getContext("2d");
  g.fillStyle = "#e6e8ef";
  g.fillRect(0, 0, 256, 256);
  g.strokeStyle = "rgba(15, 23, 42, 0.22)";
  g.lineWidth = 2;
  for (let i = 0; i <= 256; i += 64) {
    g.beginPath(); g.moveTo(i, 0); g.lineTo(i, 256); g.stroke();
    g.beginPath(); g.moveTo(0, i); g.lineTo(256, i); g.stroke();
  }
  g.strokeStyle = "rgba(232, 196, 106, 0.14)";
  g.lineWidth = 1;
  for (let i = 32; i < 256; i += 64) {
    g.beginPath(); g.moveTo(i, 0); g.lineTo(i, 256); g.stroke();
    g.beginPath(); g.moveTo(0, i); g.lineTo(256, i); g.stroke();
  }
  floorContourTexture = new THREE.CanvasTexture(c);
  floorContourTexture.wrapS = floorContourTexture.wrapT = THREE.RepeatWrapping;
  floorContourTexture.colorSpace = THREE.SRGBColorSpace;
  return floorContourTexture;
}

let wallGradientTexture = null;
function wallGradientMap() {
  if (wallGradientTexture) return wallGradientTexture;
  const c = document.createElement("canvas");
  c.width = 16; c.height = 128;
  const g = c.getContext("2d");
  const grad = g.createLinearGradient(0, 128, 0, 0); // uv.y=0 at bottom -> 1 at top
  grad.addColorStop(0.0, "rgba(28, 36, 58, 0.78)");
  grad.addColorStop(0.32, "rgba(44, 56, 86, 0.62)");
  grad.addColorStop(0.75, "rgba(66, 82, 120, 0.34)");
  grad.addColorStop(0.92, "rgba(210, 178, 108, 0.28)");
  grad.addColorStop(1.0, "rgba(84, 98, 136, 0.04)");
  g.fillStyle = grad;
  g.fillRect(0, 0, 16, 128);
  wallGradientTexture = new THREE.CanvasTexture(c);
  wallGradientTexture.colorSpace = THREE.SRGBColorSpace;
  return wallGradientTexture;
}

let bpGridTexture = null;
function bpGridMap() {
  if (bpGridTexture) return bpGridTexture;
  const c = document.createElement("canvas");
  c.width = c.height = 256;
  const g = c.getContext("2d");
  g.clearRect(0, 0, 256, 256);
  g.strokeStyle = "rgba(56, 189, 248, 0.08)";
  g.lineWidth = 1;
  for (let i = 0; i < 256; i += 64) {
    g.beginPath(); g.moveTo(i, 0); g.lineTo(i, 256); g.stroke();
    g.beginPath(); g.moveTo(0, i); g.lineTo(256, i); g.stroke();
  }
  g.strokeStyle = "rgba(56, 189, 248, 0.22)";
  g.lineWidth = 2;
  g.beginPath(); g.moveTo(0, 0); g.lineTo(0, 256); g.moveTo(0, 0); g.lineTo(256, 0); g.stroke();
  bpGridTexture = new THREE.CanvasTexture(c);
  bpGridTexture.wrapS = bpGridTexture.wrapT = THREE.RepeatWrapping;
  bpGridTexture.repeat.set(36, 36);
  bpGridTexture.colorSpace = THREE.SRGBColorSpace;
  return bpGridTexture;
}

const bpGridPlane = new THREE.Mesh(
  new THREE.PlaneGeometry(360, 360),
  new THREE.MeshBasicMaterial({ map: bpGridMap(), transparent: true, opacity: 0.9, depthWrite: false, side: THREE.DoubleSide }),
);
bpGridPlane.rotation.x = -Math.PI / 2;
bpGridPlane.position.y = -0.6;
bpGridPlane.renderOrder = -2;
bpGroup.add(bpGridPlane);

const BP_EDGE_ICE = new THREE.Color(0x6eb8f0);
const BP_EDGE_FAINT = new THREE.Color(0x274772);
const BP_EDGE_GOLD = new THREE.Color(0xfbbf24);

function clearNavTiles() {
  for (const mesh of state.navTiles.values()) {
    tileGroup.remove(mesh);
    mesh.geometry.dispose();
    mesh.material.dispose();
  }
  state.navTiles.clear();
  for (const w of state.navWalls) {
    wallGroup.remove(w);
    w.geometry.dispose();
    w.material.dispose();
  }
  state.navWalls = [];
  for (const m of state.bpLevels) { bpGroup.remove(m); m.geometry.dispose(); m.material.dispose(); }
  state.bpLevels = [];
  for (const m of state.bpEdgeMeshes) { bpGroup.remove(m); m.geometry.dispose(); m.material.dispose(); }
  state.bpEdgeMeshes = [];
  for (const m of state.bpWalls) { bpGroup.remove(m); m.geometry.dispose(); m.material.dispose(); }
  state.bpWalls = [];
  if (state.bpConnectors) { bpGroup.remove(state.bpConnectors); state.bpConnectors.geometry.dispose(); state.bpConnectors.material.dispose(); state.bpConnectors = null; }
  state.bpLastPartyX = NaN;
  state.bpLastPartyZ = NaN;
  zSnapCache.clear();
}

function distToSeg2D(px, pz, x0, z0, x1, z1) {
  const dx = x1 - x0, dz = z1 - z0;
  const l2 = dx * dx + dz * dz;
  if (l2 < 1e-6) return Math.hypot(px - x0, pz - z0);
  const t = Math.max(0, Math.min(1, ((px - x0) * dx + (pz - z0) * dz) / l2));
  return Math.hypot(px - (x0 + t * dx), pz - (z0 + t * dz));
}

function buildNavWalls(edges) {
  if (!edges.length) return;
  // Spatial chunking (12 yd cells) so fadeOccluders only fades walls between the camera and the party.
  const chunks = new Map();
  const CELL = 12;
  for (const e of edges) {
    const mx = (e.x0 + e.x1) * 0.5, mz = (e.z0 + e.z1) * 0.5;
    const key = Math.floor(mx / CELL) + ":" + Math.floor(mz / CELL);
    let arr = chunks.get(key);
    if (!arr) { arr = []; chunks.set(key, arr); }
    arr.push(e);
  }
  const WALL_H = 2.0;
  const tex = wallGradientMap();
  for (const [key, list] of chunks) {
    const pos = new Float32Array(list.length * 18);
    const uv = new Float32Array(list.length * 12);
    let pi = 0, ui = 0, sx = 0, sz = 0;
    for (const e of list) {
      sx += (e.x0 + e.x1) * 0.5;
      sz += (e.z0 + e.z1) * 0.5;
      const y0Top = e.y0 + WALL_H, y1Top = e.y1 + WALL_H;
      pos[pi++] = e.x0; pos[pi++] = e.y0; pos[pi++] = e.z0;
      pos[pi++] = e.x1; pos[pi++] = e.y1; pos[pi++] = e.z1;
      pos[pi++] = e.x1; pos[pi++] = y1Top; pos[pi++] = e.z1;
      pos[pi++] = e.x0; pos[pi++] = e.y0; pos[pi++] = e.z0;
      pos[pi++] = e.x1; pos[pi++] = y1Top; pos[pi++] = e.z1;
      pos[pi++] = e.x0; pos[pi++] = y0Top; pos[pi++] = e.z0;
      uv[ui++] = 0; uv[ui++] = 0;
      uv[ui++] = 1; uv[ui++] = 0;
      uv[ui++] = 1; uv[ui++] = 1;
      uv[ui++] = 0; uv[ui++] = 0;
      uv[ui++] = 1; uv[ui++] = 1;
      uv[ui++] = 0; uv[ui++] = 1;
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(pos, 3));
    geo.setAttribute("uv", new THREE.BufferAttribute(uv, 2));
    geo.computeVertexNormals();
    const mat = new THREE.MeshStandardMaterial({
      map: tex, transparent: true, opacity: 0.82, depthWrite: false, side: THREE.DoubleSide, roughness: 0.88, metalness: 0.08,
    });
    const mesh = new THREE.Mesh(geo, mat);
    mesh.name = "wall " + key;
    mesh.userData.wmo = true;
    mesh.userData.navWall = true;
    mesh.userData.cx = sx / list.length;
    mesh.userData.cz = sz / list.length;
    mesh.renderOrder = 1;
    state.navWalls.push(mesh);
    wallGroup.add(mesh);
  }
}

function buildTiles(json, url) {
  clearNavTiles();
  const sc = Core.normalizeScene(json);
  state.scene = sc;
  const span = Math.max(1, sc.high - sc.low);
  const edges = Core.extractBoundaryEdges(sc.tiles);
  const edgeGrid = new Map();
  const GRID = 4;
  for (const e of edges) {
    const x0 = Math.floor(Math.min(e.x0, e.x1) / GRID), x1 = Math.floor(Math.max(e.x0, e.x1) / GRID);
    const z0 = Math.floor(Math.min(e.z0, e.z1) / GRID), z1 = Math.floor(Math.max(e.z0, e.z1) / GRID);
    for (let gx = x0; gx <= x1; gx++) {
      for (let gz = z0; gz <= z1; gz++) {
        const k = gx + ":" + gz;
        let arr = edgeGrid.get(k);
        if (!arr) { arr = []; edgeGrid.set(k, arr); }
        arr.push(e);
      }
    }
  }
  const nearWallDist = (px, pz) => {
    const gx = Math.floor(px / GRID), gz = Math.floor(pz / GRID);
    let best = 4.0;
    for (let dx = -1; dx <= 1; dx++) {
      for (let dz = -1; dz <= 1; dz++) {
        const arr = edgeGrid.get((gx + dx) + ":" + (gz + dz));
        if (!arr) continue;
        for (const e of arr) {
          const d = distToSeg2D(px, pz, e.x0, e.z0, e.x1, e.z1);
          if (d < best) best = d;
        }
      }
    }
    return best;
  };

  const floorTex = floorContourMap();
  for (const t of sc.tiles) {
    if (t.missing || !t.vertices.length || !t.indices.length) continue;
    const n = t.vertices.length / 3;
    const pos = new Float32Array(n * 3), col = new Float32Array(n * 3), uv = new Float32Array(n * 2);
    for (let i = 0; i < n; i++) {
      const p = Core.worldPos(t.vertices[i * 3], t.vertices[i * 3 + 1], t.vertices[i * 3 + 2]);
      pos[i * 3] = p.x; pos[i * 3 + 1] = p.y; pos[i * 3 + 2] = p.z;
      uv[i * 2] = p.x * 0.125; uv[i * 2 + 1] = p.z * 0.125;
    }
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(pos, 3));
    geo.setAttribute("uv", new THREE.BufferAttribute(uv, 2));
    geo.setIndex(t.indices);
    geo.computeVertexNormals();
    const norm = geo.attributes.normal;
    const tmp = new THREE.Color();
    for (let i = 0; i < n; i++) {
      const k = Math.max(0, Math.min(1, (t.vertices[i * 3 + 2] - sc.low) / span));
      if (k < 0.5) tmp.copy(heightLow).lerp(heightMid, k * 2);
      else tmp.copy(heightMid).lerp(heightHigh, (k - 0.5) * 2);
      const ny = Math.abs(norm.getY(i));
      if (ny < 0.94) tmp.lerp(slopeWarm, Math.min(0.48, (0.94 - ny) * 2.2));
      const wd = nearWallDist(pos[i * 3], pos[i * 3 + 2]);
      const ao = 0.55 + 0.45 * Math.min(1, wd / 2.2);
      const contour = 0.93 + 0.07 * Math.sin(pos[i * 3 + 1] * 2.4);
      col[i * 3] = tmp.r * ao * contour;
      col[i * 3 + 1] = tmp.g * ao * contour;
      col[i * 3 + 2] = tmp.b * ao * contour;
    }
    geo.setAttribute("color", new THREE.BufferAttribute(col, 3));
    const key = Core.tileKey(t);
    const mesh = new THREE.Mesh(
      geo,
      new THREE.MeshStandardMaterial({ vertexColors: true, map: floorTex, roughness: 0.92, metalness: 0.06, side: THREE.DoubleSide }),
    );
    mesh.name = "tile " + key;
    mesh.userData.key = key;
    mesh.receiveShadow = true;
    state.navTiles.set(key, mesh);
    tileGroup.add(mesh);
  }
  buildNavWalls(edges);
  buildBlueprintScene(sc, edges);
  state.sceneKey = url;
  applyTileVisibility();
  if (sc.note || sc.truncated) setStatus(sc.note || "The mesh was cut to its tile or triangle budget around you.", true);
}

function buildBlueprintScene(sc, edges) {
  const vert = Core.extractVerticalLevels(sc.tiles, 6);
  const levels = vert.levels.length ? vert.levels : [{ index: 0, minY: sc.low, maxY: sc.high, midY: (sc.low + sc.high) * 0.5 }];

  // Group walkable triangles by vertical level cluster. depthWrite=true with uniform opacity eliminates stacked moire.
  const levelVerts = levels.map(() => []);
  for (const t of sc.tiles) {
    if (t.missing || !t.vertices.length || !t.indices.length) continue;
    const v = t.vertices, idx = t.indices;
    for (let i = 0; i + 2 < idx.length; i += 3) {
      const i0 = idx[i] * 3, i1 = idx[i + 1] * 3, i2 = idx[i + 2] * 3;
      if (i0 + 2 >= v.length || i1 + 2 >= v.length || i2 + 2 >= v.length) continue;
      const p0 = Core.worldPos(v[i0], v[i0 + 1], v[i0 + 2]);
      const p1 = Core.worldPos(v[i1], v[i1 + 1], v[i1 + 2]);
      const p2 = Core.worldPos(v[i2], v[i2 + 1], v[i2 + 2]);
      const cy = (p0.y + p1.y + p2.y) / 3;
      let bestLi = 0, bestDist = Infinity;
      for (let li = 0; li < levels.length; li++) {
        const d = Math.abs(cy - levels[li].midY);
        if (d < bestDist) { bestDist = d; bestLi = li; }
      }
      levelVerts[bestLi].push(p0.x, p0.y + 0.015, p0.z, p1.x, p1.y + 0.015, p1.z, p2.x, p2.y + 0.015, p2.z);
    }
  }
  for (let li = 0; li < levels.length; li++) {
    const arr = levelVerts[li];
    if (!arr.length) continue;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(arr), 3));
    geo.computeVertexNormals();
    const mat = new THREE.MeshBasicMaterial({
      color: 0x16396b, transparent: true, opacity: 0.42, depthWrite: true, side: THREE.DoubleSide,
    });
    const mesh = new THREE.Mesh(geo, mat);
    mesh.userData.midY = levels[li].midY;
    mesh.renderOrder = 0;
    state.bpLevels.push(mesh);
    bpGroup.add(mesh);
  }

  // Merge collinear wall boundaries and drop < 1.0 yd segments so Blueprint outlines read calmly.
  const bpEdges = Core.mergeCollinearEdges(edges, 1.0);
  if (bpEdges.length) {
    const WALL_H_BP = 1.15;
    // Spatial-vertical chunking (16 yd XZ x 4 yd Y) so walls render ONLY on the party's current floor +-4 yd.
    const wChunks = new Map();
    const ePos = new Float32Array(bpEdges.length * 12);
    const eCol = new Float32Array(bpEdges.length * 12);
    const eMeta = [];
    let ei = 0;
    for (const e of bpEdges) {
      const mx = (e.x0 + e.x1) * 0.5, my = (e.y0 + e.y1) * 0.5, mz = (e.z0 + e.z1) * 0.5;
      const ck = Math.floor(mx / 16) + ":" + Math.floor(my / 4) + ":" + Math.floor(mz / 16);
      let list = wChunks.get(ck);
      if (!list) { list = []; wChunks.set(ck, list); }
      list.push(e);

      const y0Top = e.y0 + WALL_H_BP, y1Top = e.y1 + WALL_H_BP;
      ePos[ei] = e.x0; ePos[ei + 1] = e.y0 + 0.03; ePos[ei + 2] = e.z0;
      ePos[ei + 3] = e.x1; ePos[ei + 4] = e.y1 + 0.03; ePos[ei + 5] = e.z1;
      ePos[ei + 6] = e.x0; ePos[ei + 7] = y0Top; ePos[ei + 8] = e.z0;
      ePos[ei + 9] = e.x1; ePos[ei + 10] = y1Top; ePos[ei + 11] = e.z1;
      for (let k = 0; k < 4; k++) {
        eCol[ei + k * 3] = BP_EDGE_ICE.r;
        eCol[ei + k * 3 + 1] = BP_EDGE_ICE.g;
        eCol[ei + k * 3 + 2] = BP_EDGE_ICE.b;
      }
      ei += 12;
      eMeta.push({ mx, mz, my });
    }
    for (const list of wChunks.values()) {
      const wPos = new Float32Array(list.length * 18);
      let wi = 0, sx = 0, sy = 0, sz = 0;
      for (const e of list) {
        sx += (e.x0 + e.x1) * 0.5; sy += (e.y0 + e.y1) * 0.5; sz += (e.z0 + e.z1) * 0.5;
        const y0Top = e.y0 + WALL_H_BP, y1Top = e.y1 + WALL_H_BP;
        wPos[wi++] = e.x0; wPos[wi++] = e.y0; wPos[wi++] = e.z0;
        wPos[wi++] = e.x1; wPos[wi++] = e.y1; wPos[wi++] = e.z1;
        wPos[wi++] = e.x1; wPos[wi++] = y1Top; wPos[wi++] = e.z1;
        wPos[wi++] = e.x0; wPos[wi++] = e.y0; wPos[wi++] = e.z0;
        wPos[wi++] = e.x1; wPos[wi++] = y1Top; wPos[wi++] = e.z1;
        wPos[wi++] = e.x0; wPos[wi++] = y0Top; wPos[wi++] = e.z0;
      }
      const wGeo = new THREE.BufferGeometry();
      wGeo.setAttribute("position", new THREE.BufferAttribute(wPos, 3));
      const wMat = new THREE.MeshBasicMaterial({
        color: 0x3b82f6, transparent: true, opacity: 0.24, depthWrite: false, side: THREE.DoubleSide,
      });
      const wMesh = new THREE.Mesh(wGeo, wMat);
      wMesh.userData.cx = sx / list.length;
      wMesh.userData.cy = sy / list.length;
      wMesh.userData.cz = sz / list.length;
      wMesh.renderOrder = 1;
      state.bpWalls.push(wMesh);
      bpGroup.add(wMesh);
    }

    const eGeo = new THREE.BufferGeometry();
    eGeo.setAttribute("position", new THREE.BufferAttribute(ePos, 3));
    eGeo.setAttribute("color", new THREE.BufferAttribute(eCol, 3));
    const eMat = new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.85 });
    const eLines = new THREE.LineSegments(eGeo, eMat);
    eLines.userData.eMeta = eMeta;
    eLines.renderOrder = 2;
    state.bpEdgeMeshes.push(eLines);
    bpGroup.add(eLines);
  }

  // Dashed vertical gold connectors between vertical dungeon levels at ramps/stairs
  if (vert.connectors.length) {
    const cPos = new Float32Array(vert.connectors.length * 6);
    for (let i = 0; i < vert.connectors.length; i++) {
      const c = vert.connectors[i];
      cPos[i * 6] = c.x; cPos[i * 6 + 1] = c.y0 + 0.1; cPos[i * 6 + 2] = c.z;
      cPos[i * 6 + 3] = c.x; cPos[i * 6 + 4] = c.y1 + 0.1; cPos[i * 6 + 5] = c.z;
    }
    const cGeo = new THREE.BufferGeometry();
    cGeo.setAttribute("position", new THREE.BufferAttribute(cPos, 3));
    const cMat = new THREE.LineDashedMaterial({ color: 0xfbbf24, dashSize: 0.75, gapSize: 0.45, transparent: true, opacity: 0.9 });
    const cLines = new THREE.LineSegments(cGeo, cMat);
    cLines.computeLineDistances();
    cLines.renderOrder = 3;
    state.bpConnectors = cLines;
    bpGroup.add(cLines);
  }
  bpGridPlane.position.y = sc.low - 0.65;
}

// Clay "Model" look materials (shared across vmap instances: warm limestone floors/walls + muted slate M2 props).
const clayWmoMat = new THREE.MeshStandardMaterial({
  vertexColors: true, roughness: 0.90, metalness: 0.04, side: THREE.DoubleSide,
  clippingPlanes: [vmapClip], clipShadows: true,
});
const clayM2Mat = new THREE.MeshStandardMaterial({
  vertexColors: true, roughness: 0.82, metalness: 0.12, side: THREE.DoubleSide,
  clippingPlanes: [vmapClip], clipShadows: true,
});
const vmapEdgeWmoMat = new THREE.LineBasicMaterial({
  color: 0x3b352c, transparent: true, opacity: 0.55, clippingPlanes: [vmapClip],
});
const vmapEdgeM2Mat = new THREE.LineBasicMaterial({
  color: 0x242c3a, transparent: true, opacity: 0.50, clippingPlanes: [vmapClip],
});
const vmapFloorLight = new THREE.Color(0xdcd0bc);
const vmapWallMid = new THREE.Color(0x9a8d7a);
const vmapCeilDark = new THREE.Color(0x6e6456);
const vmapM2Light = new THREE.Color(0xb2bac6);
const vmapM2Dark = new THREE.Color(0x76808f);

function clearVmap() {
  restoreAllFades();
  for (const m of state.vmapMeshes) {
    vmapGroup.remove(m);
    m.geometry.dispose();
  }
  for (const l of state.vmapEdges) {
    vmapEdgeGroup.remove(l);
    l.geometry.dispose();
  }
  state.vmapMeshes = [];
  state.vmapEdges = [];
  state.vmapKey = "";
  zSnapCache.clear();
}

function buildVmapInstances(raw, key) {
  clearVmap();
  const dec = Core.decodeVmapAnswer(raw);
  if (!dec.instances.length) return;
  const tmpCol = new THREE.Color();
  for (const inst of dec.instances) {
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(inst.positions, 3));
    geo.setIndex(new THREE.BufferAttribute(inst.indices, 1));
    geo.computeVertexNormals();
    const norm = geo.attributes.normal;
    const nVert = inst.positions.length / 3;
    const cols = new Float32Array(nVert * 3);
    const isM2 = inst.kind === "m2";
    for (let i = 0; i < nVert; i++) {
      const ny = norm ? norm.getY(i) : 0;
      // Upward floor/top faces brightest (sunlit limestone), walls medium warm umber, undersides darker AO
      if (isM2) {
        tmpCol.copy(ny > 0.35 ? vmapM2Light : vmapM2Dark);
      } else if (ny >= 0.45) {
        tmpCol.copy(vmapWallMid).lerp(vmapFloorLight, Math.min(1, ny));
      } else if (ny <= -0.35) {
        tmpCol.copy(vmapCeilDark);
      } else {
        tmpCol.copy(vmapWallMid);
      }
      cols[i * 3] = tmpCol.r; cols[i * 3 + 1] = tmpCol.g; cols[i * 3 + 2] = tmpCol.b;
    }
    geo.setAttribute("color", new THREE.BufferAttribute(cols, 3));
    geo.computeBoundingSphere();

    const mesh = new THREE.Mesh(geo, isM2 ? clayM2Mat : clayWmoMat);
    mesh.name = "vmap " + (inst.name || inst.id);
    mesh.userData.wmo = true;
    mesh.userData.vmap = true;
    mesh.userData.kind = inst.kind;
    mesh.castShadow = true;
    mesh.receiveShadow = true;
    mesh.frustumCulled = true;
    vmapGroup.add(mesh);
    state.vmapMeshes.push(mesh);

    const eGeo = new THREE.EdgesGeometry(geo, 35);
    const eLines = new THREE.LineSegments(eGeo, isM2 ? vmapEdgeM2Mat : vmapEdgeWmoMat);
    eLines.userData.kind = inst.kind;
    eLines.renderOrder = 1;
    eLines.frustumCulled = true;
    vmapEdgeGroup.add(eLines);
    state.vmapEdges.push(eLines);
  }
  state.vmapKey = key || "vmap";
  if (!state.lookManual) {
    state.look = "model";
    if ($("look")) $("look").value = "model";
  }
  applyLook();
}

async function loadVmap(map) {
  if (map == null || state.vmapMap === map || state.vmapGone) return;
  state.vmapMap = map;
  try {
    const json = await getJSON(Core.vmapURL(map));
    if (state.vmapMap !== map) return;
    if (json && Array.isArray(json.instances) && json.instances.length) {
      buildVmapInstances(json, "vmap:" + map);
    } else {
      state.vmapGone = true;
    }
  } catch (err) {
    if (state.vmapMap !== map) return;
    if (err && (err.status === 404 || err.status === 503)) state.vmapGone = true;
  }
}

function applyLook() {
  const isModel = state.look === "model" && state.vmapMeshes.length > 0;
  const isBP = state.look === "blueprint" || (state.look === "model" && !isModel);
  const bg = isBP ? 0x0b1a33 : (isModel ? 0x161922 : 0x070913);
  scene.background.setHex(bg);
  if (scene.fog) {
    scene.fog.color.setHex(bg);
    scene.fog.density = isBP ? 0.0024 : (isModel ? 0.0022 : 0.0042);
  }
  applyTileVisibility();
  updateArenaLook();
}

// A navmesh tile is the ground where the generated scene has no terrain GLB for that cell; the overlay turns it on
// everywhere, transparent, so the walkable surface can be read through the art.
function applyTileVisibility() {
  const overlay = $("walk").checked;
  const showModels = $("models").checked;
  const shell = !!(state.index && (state.index.global || (state.index.tiles.length === 0 && state.index.wmo.length > 0)));
  const hasVmap = state.vmapMeshes.length > 0;
  const isModel = state.look === "model" && hasVmap;
  const isBP = state.look === "blueprint" || (state.look === "model" && !isModel);
  const showFallback = !shell && state.terrain.size === 0 && !isModel;

  vmapGroup.visible = isModel;
  vmapEdgeGroup.visible = isModel;
  if (isModel) {
    for (const m of state.vmapMeshes) m.visible = showModels || m.userData.kind !== "m2";
    for (const l of state.vmapEdges) l.visible = showModels || l.userData.kind !== "m2";
  }

  bpGroup.visible = isBP && (showFallback || !!demoArenaGroup);
  bpGridPlane.visible = isBP;
  const showStone = !isBP && !isModel && showFallback;
  for (const w of state.navWalls) w.visible = showStone;
  for (const [key, mesh] of state.navTiles) {
    mesh.visible = overlay || (!isBP && !isModel && !shell && !state.terrain.has(key));
    if (mesh.material.transparent !== overlay) {
      mesh.material.transparent = overlay;
      mesh.material.depthWrite = !overlay;
      mesh.material.needsUpdate = true;
    }
    mesh.material.opacity = overlay ? (isModel ? 0.28 : 0.42) : 1;
    mesh.material.color.set(overlay ? 0x63e6be : 0xffffff);
  }
}

async function loadScene(focus) {
  if (state.map == null || state.navmeshGone) return;
  const tiles = Core.selectTiles(focus.x, -focus.z, Core.MAX_TILES);
  const url = Core.sceneURL(state.map, tiles);
  if (url === state.sceneKey) return;
  state.sceneKey = url;
  try {
    const json = await getJSON(url);
    if (state.sceneKey !== url) return; // a newer scene was asked for while this one was in flight
    state.navmeshGone = false;
    buildTiles(json, url);
  } catch (err) {
    if (state.sceneKey !== url) return; // a newer scene was asked for while this one was in flight
    state.sceneKey = "";
    state.navmeshGone = true; // no walkable mesh here: the generated art is the ground
    if (!state.index) setStatus(String(err.message || err), true);
  }
}

// ---------------------------------------------------------------- the generated scene (`forever-agent scene3d-export`)

const gltfLoader = new GLTFLoader(); // one manager for every file: the loader is stateless and safe to share

function loadGLTF(url) {
  if (state.assetsGone) return Promise.reject(new Error("assets unavailable"));
  return new Promise((resolve, reject) => {
    gltfLoader.load(url, resolve, undefined, (err) => {
      if (err && ((err.response && err.response.status === 503) || String(err).includes("503"))) {
        state.assetsGone = true;
      }
      reject(err);
    });
  });
}

function loadGLB(url) {
  return loadGLTF(url).then((g) => g.scene);
}

function disposeTree(obj) {
  obj.traverse((o) => {
    if (!o.isMesh) return;
    o.geometry.dispose();
    for (const m of Array.isArray(o.material) ? o.material : [o.material]) {
      if (!m) continue;
      for (const k of ["map", "normalMap", "emissiveMap", "roughnessMap", "metalnessMap", "aoMap"]) if (m[k]) m[k].dispose();
      m.dispose();
    }
  });
}

// clearScene3D drops one map's art: the terrain tiles, the placed WMOs/M2s and the parsed files. Called on a map
// change only; a changed tile set keeps what is still around the focus.
function clearScene3D() {
  for (const key of [...state.terrain.keys()]) removeTerrain(key);
  for (const key of [...state.placed.keys()]) removePlaced(key);
  for (const p of state.models.values()) p.then((o) => { if (o) disposeTree(o); }, () => {});
  state.models.clear();
  state.placements.clear();
  state.placementLoading.clear();
  state.placementMissing.clear();
  state.terrainLoading.clear();
  state.terrainMissing.clear();
  restoreAllFades();
  state.cutGroups = [];
  state.navmeshGone = false;
  state.index = null;
  state.indexMap = null;
}

// loadScene3D asks for the map's index.json once. A map with no export (404) simply keeps the navmesh; a dashboard
// started without --scene3d-dir (503) keeps it too and says why once.
async function loadScene3D(map) {
  if (map == null || state.indexMap === map || state.assetsGone) return;
  clearScene3D();
  state.indexMap = map;
  try {
    const json = await getJSON(Core.indexURL(map));
    if (state.indexMap !== map) return;
    state.index = Core.normalizeIndex(json);
    refreshScene3D();
  } catch (err) {
    if (state.indexMap !== map) return;
    if (err && err.status === 503) state.assetsGone = true;
    else if (err && err.status !== 404) setStatus("Scene art: " + String(err.message || err), true);
  }
}

function refreshScene3D() {
  const index = state.index;
  if (!index || state.indexMap !== state.map) return;
  const selected = Core.selectTiles(state.focus.x, -state.focus.z, Core.MAX_TILES);
  const exported = Core.availableTiles(index, selected);
  const keep = new Set(exported.map(Core.tileKey));
  for (const key of [...state.terrain.keys()]) if (!keep.has(key)) removeTerrain(key);
  for (const t of exported) {
    loadTerrain(t);
    loadPlacements(Core.tileKey(t));
  }
  if (index.global) loadPlacements("global");
  for (const key of [...state.placed.keys()]) {
    if (key !== "global" && !keep.has(key)) removePlaced(key);
  }
  applyTileVisibility();
  applyModelToggle();
}

function loadTerrain(t) {
  const key = Core.tileKey(t);
  if (state.terrain.has(key) || state.terrainLoading.has(key) || state.terrainMissing.has(key)) return;
  const map = state.map;
  state.terrainLoading.add(key);
  loadGLB(Core.terrainURL(map, t)).then((obj) => {
    state.terrainLoading.delete(key);
    if (state.indexMap !== map) return;
    obj.name = "terrain " + key;
    obj.traverse((o) => {
      if (!o.isMesh) return;
      o.frustumCulled = true;
      o.receiveShadow = true;
      o.castShadow = false;
      // A terrain tile is a ground sheet: drawn from both sides so an exporter's winding can never hide the ground
      // the page is standing on.
      for (const m of Array.isArray(o.material) ? o.material : [o.material]) if (m) m.side = THREE.DoubleSide;
    });
    terrainGroup.add(obj);
    state.terrain.set(key, obj);
    applyTileVisibility();
  }).catch(() => {
    state.terrainLoading.delete(key);
    if (state.indexMap === map) state.terrainMissing.add(key); // the navmesh stays for this cell
  });
}

function removeTerrain(key) {
  const obj = state.terrain.get(key);
  if (!obj) return;
  terrainGroup.remove(obj);
  disposeTree(obj);
  state.terrain.delete(key);
}

function loadPlacements(key) {
  if (state.placed.has(key) || state.placementLoading.has(key) || state.placementMissing.has(key)) return;
  if (state.placements.has(key)) {
    placeAll(key);
    return;
  }
  const map = state.map;
  const url = key === "global" ? Core.globalPlacementsURL(map) : Core.placementsURL(map, Core.tileOfKey(key));
  state.placementLoading.add(key);
  getJSON(url).then((json) => {
    state.placementLoading.delete(key);
    if (state.indexMap !== map) return;
    state.placements.set(key, Core.normalizePlacements(json));
    placeAll(key);
  }).catch((err) => {
    state.placementLoading.delete(key);
    if (state.indexMap === map && err && err.status === 404) state.placementMissing.add(key);
  });
}

// modelFor caches one decoded GLB per file data id: every placement of that WMO or M2 is a clone of it, so the
// geometry and textures live once. A failed load stays cached as null (the file will not appear again mid-session).
function modelFor(kind, fdid) {
  const key = kind + ":" + fdid;
  let p = state.models.get(key);
  if (!p) {
    const map = state.map;
    p = loadGLB(Core.modelURL(map, kind, fdid)).catch(() => null);
    state.models.set(key, p);
  }
  return p;
}

async function placeAll(key) {
  const list = state.placements.get(key) || [];
  const group = new THREE.Group();
  group.name = "placements " + key;
  state.placed.set(key, group);
  propGroup.add(group);
  for (const p of list) {
    const model = await modelFor(p.kind, p.fdid);
    if (!model) continue;
    if (state.placed.get(key) !== group) return; // the tile left the focus while its models loaded
    const obj = model.clone(true); // the clone shares the cached geometry and materials
    obj.position.set(p.pos[0], p.pos[1], p.pos[2]);
    obj.quaternion.set(p.rot[0], p.rot[1], p.rot[2], p.rot[3]);
    obj.scale.setScalar(p.scale);
    obj.userData.kind = p.kind;
    if (p.kind === "wmo") {
      // The exporter tags each group node with its bounds and each primitive with whether it is a ceiling. Hide the
      // ceilings always, and an upper floor while the focus is below it, so the top-down camera sees into the room.
      const groups = [];
      obj.traverse((o) => {
        if (o.isMesh) {
          o.userData.wmo = true;
          o.castShadow = true;
          o.receiveShadow = true;
          if (o.geometry && o.geometry.userData && o.geometry.userData.ceiling) o.visible = false;
        }
        if (Array.isArray(o.userData.min) && Array.isArray(o.userData.max)) groups.push(o);
      });
      // Interior groups get the horizontal clip, so the roof above the focus never blocks the view; exterior
      // groups (a building's outside shell) are left whole.
      for (const g of groups) {
        state.cutGroups.push({ obj: g, baseY: p.pos[1], minY: Number(g.userData.min[1]) || 0, interior: !!g.userData.interior });
        if (g.userData.interior === false) continue;
        g.traverse((m) => {
          if (!m.isMesh || m.userData.clipped) return;
          m.userData.clipped = true;
          const mats = (Array.isArray(m.material) ? m.material : [m.material]).map((mat) => {
            const c = mat.clone();
            c.clippingPlanes = [wmoClip];
            c.clipShadows = true;
            c.needsUpdate = true;
            return c;
          });
          m.material = Array.isArray(m.material) ? mats : mats[0];
        });
      }
    } else {
      obj.traverse((o) => { if (o.isMesh) { o.castShadow = true; o.receiveShadow = true; } });
    }
    group.add(obj);
  }
  applyModelToggle();
  applyCutaway();
}

// applyCutaway hides the dungeon groups whose lowest point is above the focus plus a margin: the party's floor and
// everything below stay, an upper floor or a roof slab goes, so the elevated camera looks into the room.
function applyCutaway() {
  if (!state.cutGroups.length) return;
  const y = state.focus.y + 3;
  for (const g of state.cutGroups) g.obj.visible = g.baseY + g.minY <= y;
}

// fadeOccluders makes any WMO primitive between the camera and the focus almost transparent (0.15), so a wall that
// survives the clip plane cannot hide the party. Meshes that leave the segment get their material back.
const occluderRay = new THREE.Raycaster();
let nextOcclusion = 0;

function fadeMesh(mesh) {
  if (state.faded.has(mesh)) return;
  const arr = Array.isArray(mesh.material);
  const orig = arr ? mesh.material.slice() : [mesh.material];
  const faded = orig.map((m) => {
    const c = m.clone();
    c.transparent = true;
    c.opacity = 0.15;
    c.depthWrite = false;
    c.needsUpdate = true;
    return c;
  });
  state.faded.set(mesh, { orig, arr });
  mesh.material = arr ? faded : faded[0];
}

function restoreFade(mesh) {
  const saved = state.faded.get(mesh);
  if (!saved) return;
  const now = Array.isArray(mesh.material) ? mesh.material : [mesh.material];
  for (const m of now) m.dispose();
  mesh.material = saved.arr ? saved.orig : saved.orig[0];
  state.faded.delete(mesh);
}

function restoreAllFades() {
  for (const mesh of [...state.faded.keys()]) restoreFade(mesh);
}

const scratchDir = new THREE.Vector3();
const scratchN = new THREE.Vector3();
const scratchNorth = new THREE.Vector3();
const scratchEast = new THREE.Vector3();
const scratchDir2 = new THREE.Vector3();

function fadeOccluders(now) {
  if (now < nextOcclusion) return;
  nextOcclusion = now + 150;
  const isBP = state.look === "blueprint";
  const showFallback = state.terrain.size === 0 && !(state.index && (state.index.global || (state.index.tiles.length === 0 && state.index.wmo.length > 0)));

  // Update dollhouse clip plane (~6 yd above party's median vertical floor) and compute party centroid
  let px = state.focus.x, py = state.focus.y - 1.5, pz = state.focus.z, pn = 0, sx = 0, sz = 0;
  const partyYs = [];
  for (let i = 0; i < sceneUnitsArr.length; i++) {
    const u = sceneUnitsArr[i];
    if (u.kind === "agent" || u.kind === "party") {
      sx += u.x; sz += u.z; pn++;
      partyYs.push(u.y);
    }
  }
  if (pn > 0) {
    px = sx / pn; pz = sz / pn;
    partyYs.sort((a, b) => a - b);
    py = partyYs[Math.floor(partyYs.length * 0.5)];
    state.partyMedianY = py;
  } else {
    state.partyMedianY = state.focus.y - 1.5;
  }
  vmapClip.constant = state.partyMedianY + 6.0;

  if (isBP) {
    bpGridPlane.position.x = Math.round(state.focus.x / 10) * 10;
    bpGridPlane.position.z = Math.round(state.focus.z / 10) * 10;
    if (state.scene) bpGridPlane.position.y = Math.min(state.scene.low - 0.65, state.focus.y - 4);

    for (const m of state.bpLevels) {
      m.visible = Math.abs(m.userData.midY - py) <= 5.5;
    }
    for (const w of state.bpWalls) {
      const dh = Math.abs(w.userData.cy - py);
      const dd = Math.hypot(w.userData.cx - px, w.userData.cz - pz);
      w.visible = dh <= 4.0 && dd <= 55;
    }
    if (Number.isNaN(state.bpLastPartyX) || Math.hypot(px - state.bpLastPartyX, pz - state.bpLastPartyZ) > 1.2) {
      state.bpLastPartyX = px; state.bpLastPartyZ = pz;
      for (const eLines of state.bpEdgeMeshes) {
        const meta = eLines.userData.eMeta;
        const col = eLines.geometry.attributes.color;
        if (!meta || !col) continue;
        for (let i = 0; i < meta.length; i++) {
          const sameLvl = Math.abs(meta[i].my - py) <= 4.0;
          const d2 = Math.hypot(meta[i].mx - px, meta[i].mz - pz);
          const c = (sameLvl && d2 <= 20) ? BP_EDGE_GOLD : (sameLvl && d2 <= 55 ? BP_EDGE_ICE : BP_EDGE_FAINT);
          const vi = i * 4;
          for (let k = 0; k < 4; k++) col.setXYZ(vi + k, c.r, c.g, c.b);
        }
        col.needsUpdate = true;
      }
    }
  }

  // Cull stone navmesh walls > 60 yd from focus and soften near-focus walls so units stay legible.
  const isModel = state.look === "model" && state.vmapMeshes.length > 0;
  const showWalls = !isBP && !isModel && showFallback;
  for (const w of state.navWalls) {
    if (!showWalls) { w.visible = false; continue; }
    const d = Math.hypot(w.userData.cx - state.focus.x, w.userData.cz - state.focus.z);
    w.visible = d <= 60;
    if (w.visible && !state.faded.has(w)) {
      w.material.opacity = d < 16 ? 0.52 : 0.78;
    }
  }
  if (state.camera === "free") return;
  const from = camera.position, to = cam.target;
  scratchDir.subVectors(to, from);
  const dist = scratchDir.length();
  if (dist < 1) return;
  occluderRay.set(from, scratchDir.divideScalar(dist));
  occluderRay.far = dist;
  const hit = new Set();
  for (const h of occluderRay.intersectObjects([propGroup, wallGroup, vmapGroup], true)) {
    if (h.object.isMesh && h.object.userData.wmo && h.object.visible) hit.add(h.object);
  }
  for (const mesh of [...state.faded.keys()]) if (!hit.has(mesh)) restoreFade(mesh);
  for (const mesh of hit) fadeMesh(mesh);
}

function removePlaced(key) {
  const group = state.placed.get(key);
  if (!group) return;
  restoreAllFades();
  propGroup.remove(group);
  state.placed.delete(key);
}

// The M2 toggle hides the small models (doodads, props) and keeps the WMOs: a dungeon's walls stay, its clutter can
// go when the machine is slow.
function applyModelToggle() {
  const show = $("models").checked;
  for (const group of state.placed.values()) {
    for (const obj of group.children) obj.visible = show || obj.userData.kind !== "m2";
  }
  if (vmapGroup.visible) {
    for (const m of state.vmapMeshes) m.visible = show || m.userData.kind !== "m2";
    for (const l of state.vmapEdges) l.visible = show || l.userData.kind !== "m2";
  }
}

// ---------------------------------------------------------------- markers

const labels = new Map(); // "<kind>|<name>" -> SpriteMaterial
const markers = new Map(); // guid -> marker
const minis = new Map(); // model URL -> Promise<{scene, animations}|null>
const miniMissing = new Set(); // a URL the folder does not hold: not asked again this session

// Our unit ring, in the dashboard's navy + gold language: one ground decal lies flat on the floor at the unit's
// feet (turned to the floor normal), sized to the model's footprint. It carries health (outer arc, clockwise from
// world north), resource (inner arc), the role pip at 12, the facing notch in the class colour and the cast marker.
// The decal is depth-tested, so the model's legs and walls cover it; a faint depth-test-off copy appears only while
// the unit is fully hidden.
const TOKEN = { radius: 0.85, top: 2.2 };
const ICON_PX = [24, 40], NAME_PX = [60, 130];
const NAVY = "#0b0c16", NAVY_SOFT = "rgba(7,9,19,0.88)", GOLD = "#e8c46a", GOLD_LIGHT = "#fff3cc", GOLD_INK = "#2a1a06";
// The body every token gets when its unit has no mini: a neutral capsule at a small creature's height. It is
// depth-tested like a unit, so a wall hides the body while the faint hidden ring still marks it.
const bodyGeo = new THREE.CapsuleGeometry(0.48, 1.35, 4, 12);

// Low-poly tabletop miniature kit (merged static geometries + shared materials for 60+ fps, 1 unit = 1 yard, +X forward).
let miniKit = null;
const TMP_MAT4 = new THREE.Matrix4();
const TMP_POS = new THREE.Vector3();
const TMP_EULER = new THREE.Euler();
const TMP_QUAT = new THREE.Quaternion();
const TMP_SCALE = new THREE.Vector3();

function bakePart(geo, x = 0, y = 0, z = 0, rx = 0, ry = 0, rz = 0, sx = 1, sy = 1, sz = 1) {
  const g = geo.index ? geo.toNonIndexed() : geo.clone();
  if (g.attributes.uv) g.deleteAttribute("uv");
  TMP_POS.set(x, y, z);
  TMP_EULER.set(rx, ry, rz);
  TMP_QUAT.setFromEuler(TMP_EULER);
  TMP_SCALE.set(sx, sy, sz);
  TMP_MAT4.compose(TMP_POS, TMP_QUAT, TMP_SCALE);
  g.applyMatrix4(TMP_MAT4);
  geo.dispose();
  return g;
}

function buildMiniKit() {
  if (miniKit) return miniKit;
  const baseGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.60, 0.72, 0.14, 16), 0, 0.07, 0),
    bakePart(new THREE.CylinderGeometry(0.48, 0.56, 0.06, 16), 0, 0.17, 0),
  ], false);

  const humanoidGeo = mergeGeometries([
    // Boots / legs
    bakePart(new THREE.CylinderGeometry(0.14, 0.16, 0.56, 7), 0.02, 0.44, -0.18),
    bakePart(new THREE.CylinderGeometry(0.14, 0.16, 0.56, 7), 0.02, 0.44, 0.18),
    // Torso / tunic + chestplate
    bakePart(new THREE.CylinderGeometry(0.32, 0.25, 0.72, 8), 0, 1.04, 0),
    bakePart(new THREE.BoxGeometry(0.36, 0.36, 0.54), 0.04, 1.24, 0),
    // Pauldrons / shoulders
    bakePart(new THREE.IcosahedronGeometry(0.20, 0), 0.02, 1.40, -0.36, 0, 0, 0, 1.05, 0.85, 1.05),
    bakePart(new THREE.IcosahedronGeometry(0.20, 0), 0.02, 1.40, 0.36, 0, 0, 0, 1.05, 0.85, 1.05),
    // Arms angled slightly forward (+X)
    bakePart(new THREE.CylinderGeometry(0.10, 0.09, 0.48, 6), 0.16, 1.15, -0.38, 0.2, 0, 0.55),
    bakePart(new THREE.CylinderGeometry(0.10, 0.09, 0.48, 6), 0.16, 1.15, 0.38, -0.2, 0, 0.55),
    // Head + forward brow/visor (makes facing unmistakable)
    bakePart(new THREE.IcosahedronGeometry(0.25, 1), 0.02, 1.66, 0),
    bakePart(new THREE.BoxGeometry(0.18, 0.10, 0.24), 0.21, 1.66, 0),
  ], false);

  const beastGeo = mergeGeometries([
    // Barrel torso + chest ruff
    bakePart(new THREE.BoxGeometry(1.12, 0.46, 0.52), -0.02, 0.72, 0),
    bakePart(new THREE.IcosahedronGeometry(0.32, 0), 0.36, 0.80, 0, 0, 0, 0, 1.0, 0.92, 0.95),
    // Head + pointed snout + twin ears pointing +X
    bakePart(new THREE.BoxGeometry(0.42, 0.34, 0.36), 0.66, 0.96, 0),
    bakePart(new THREE.ConeGeometry(0.16, 0.40, 6), 0.98, 0.92, 0, 0, 0, -Math.PI / 2),
    bakePart(new THREE.ConeGeometry(0.08, 0.22, 4), 0.64, 1.20, -0.13, -0.15, 0, -0.25),
    bakePart(new THREE.ConeGeometry(0.08, 0.22, 4), 0.64, 1.20, 0.13, 0.15, 0, -0.25),
    // Four sturdy legs
    bakePart(new THREE.CylinderGeometry(0.10, 0.08, 0.52, 6), 0.34, 0.38, -0.22),
    bakePart(new THREE.CylinderGeometry(0.10, 0.08, 0.52, 6), 0.34, 0.38, 0.22),
    bakePart(new THREE.CylinderGeometry(0.10, 0.08, 0.52, 6), -0.40, 0.38, -0.22),
    bakePart(new THREE.CylinderGeometry(0.10, 0.08, 0.52, 6), -0.40, 0.38, 0.22),
    // Tail
    bakePart(new THREE.ConeGeometry(0.09, 0.52, 5), -0.74, 0.88, 0, 0, 0, 1.05),
  ], false);

  const propShieldSwordGeo = mergeGeometries([
    // Kite/heater shield on left arm (-Z) facing forward-left
    bakePart(new THREE.BoxGeometry(0.12, 0.72, 0.52), 0.32, 1.08, -0.48, 0, 0.32, 0),
    bakePart(new THREE.ConeGeometry(0.14, 0.10, 6), 0.40, 1.12, -0.50, 0, 0, -Math.PI / 2),
    // Broadsword on right hand (+Z)
    bakePart(new THREE.BoxGeometry(0.10, 0.86, 0.08), 0.38, 1.38, 0.46, 0, 0, -0.55),
    bakePart(new THREE.BoxGeometry(0.08, 0.08, 0.32), 0.24, 1.06, 0.46, 0, 0, -0.55),
  ], false);

  const propStaffGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.045, 0.045, 1.88, 6), 0.36, 1.12, 0.44, 0, 0, -0.16),
    bakePart(new THREE.OctahedronGeometry(0.17, 0), 0.52, 2.08, 0.44),
  ], false);

  const propBowGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.035, 0.035, 0.96, 6), 0.44, 1.24, -0.42, 0, 0, -0.22),
    bakePart(new THREE.BoxGeometry(0.70, 0.04, 0.04), 0.46, 1.24, -0.32),
  ], false);

  const propBladesGeo = mergeGeometries([
    bakePart(new THREE.ConeGeometry(0.08, 0.62, 4), 0.42, 1.24, -0.44, 0, 0, -0.95),
    bakePart(new THREE.ConeGeometry(0.08, 0.62, 4), 0.42, 1.24, 0.44, 0, 0, -0.95),
  ], false);

  const propAxeGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.045, 0.045, 1.05, 6), 0.34, 1.20, 0.46, 0, 0, -0.48),
    bakePart(new THREE.BoxGeometry(0.28, 0.34, 0.08), 0.54, 1.56, 0.46, 0, 0, -0.48),
  ], false);

  miniKit = {
    baseGeo, humanoidGeo, beastGeo,
    propShieldSwordGeo, propStaffGeo, propBowGeo, propBladesGeo, propAxeGeo,
    baseMats: {
      tank: new THREE.MeshStandardMaterial({ color: 0x3b82f6, emissive: 0x1d4ed8, emissiveIntensity: 0.35, roughness: 0.45, metalness: 0.35 }),
      heal: new THREE.MeshStandardMaterial({ color: 0x22c55e, emissive: 0x15803d, emissiveIntensity: 0.35, roughness: 0.45, metalness: 0.35 }),
      dps: new THREE.MeshStandardMaterial({ color: 0xf97316, emissive: 0xc2410c, emissiveIntensity: 0.32, roughness: 0.45, metalness: 0.35 }),
      hostile: new THREE.MeshStandardMaterial({ color: 0xdc2626, emissive: 0x7f1d1d, emissiveIntensity: 0.32, roughness: 0.50, metalness: 0.25 }),
      boss: new THREE.MeshStandardMaterial({ color: 0xf59e0b, emissive: 0x991b1b, emissiveIntensity: 0.45, roughness: 0.38, metalness: 0.55 }),
      neutral: new THREE.MeshStandardMaterial({ color: 0x64748b, roughness: 0.65, metalness: 0.15 }),
    },
    propMats: {
      steel: new THREE.MeshStandardMaterial({ color: 0xd8dee9, emissive: 0x475569, emissiveIntensity: 0.18, roughness: 0.35, metalness: 0.65 }),
      arcane: new THREE.MeshStandardMaterial({ color: 0xfbbf24, emissive: 0xd97706, emissiveIntensity: 0.42, roughness: 0.35, metalness: 0.45 }),
      wood: new THREE.MeshStandardMaterial({ color: 0xb47b44, emissive: 0x451a03, emissiveIntensity: 0.12, roughness: 0.65, metalness: 0.1 }),
    },
  };
  return miniKit;
}

let shadowTexture = null;

function shadowMap() {
  if (shadowTexture) return shadowTexture;
  const c = document.createElement("canvas");
  c.width = c.height = 128;
  const g = c.getContext("2d");
  const grad = g.createRadialGradient(64, 64, 4, 64, 64, 62);
  grad.addColorStop(0, "rgba(0,0,0,0.55)");
  grad.addColorStop(0.65, "rgba(0,0,0,0.28)");
  grad.addColorStop(1, "rgba(0,0,0,0)");
  g.fillStyle = grad;
  g.fillRect(0, 0, 128, 128);
  shadowTexture = new THREE.CanvasTexture(c);
  return shadowTexture;
}

// The soft additive blob under a ring: it lifts the floor a little instead of drawing a painted circle.
let glowTexture = null;
function glowMap() {
  if (glowTexture) return glowTexture;
  const c = document.createElement("canvas");
  c.width = c.height = 128;
  const g = c.getContext("2d");
  const grad = g.createRadialGradient(64, 64, 2, 64, 64, 62);
  grad.addColorStop(0, "rgba(255,243,204,0.55)");
  grad.addColorStop(0.45, "rgba(232,196,106,0.22)");
  grad.addColorStop(1, "rgba(232,196,106,0)");
  g.fillStyle = grad;
  g.fillRect(0, 0, 128, 128);
  glowTexture = new THREE.CanvasTexture(c);
  return glowTexture;
}

function labelMaterial(name, color) {
  const key = color + "|" + name;
  let m = labels.get(key);
  if (m) return m;
  const c = document.createElement("canvas");
  c.width = 512; c.height = 72;
  const g = c.getContext("2d");
  g.font = "600 30px " + getComputedStyle(document.body).fontFamily;
  g.textAlign = "center";
  g.textBaseline = "middle";
  const text = name.length > 32 ? name.slice(0, 31) + "…" : name;
  g.lineWidth = 6;
  g.strokeStyle = "rgba(7,9,19,0.92)";
  g.strokeText(text, 256, 38);
  g.fillStyle = color;
  g.fillText(text, 256, 38);
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  m = new THREE.SpriteMaterial({ map: tex, depthTest: false, transparent: true });
  labels.set(key, m);
  if (labels.size > 400) labels.delete(labels.keys().next().value); // bounded: names are untrusted
  return m;
}

// The ground decal: one 256 px canvas per unit, redrawn only when a value, the role, the selection, the cast or the
// floor-tangent facing moves. It is a plane in the floor, so the arcs foreshorten with the view.
function makeRingDecal() {
  const canvas = document.createElement("canvas");
  canvas.width = canvas.height = 256;
  const tex = new THREE.CanvasTexture(canvas);
  tex.colorSpace = THREE.SRGBColorSpace;
  tex.generateMipmaps = false; // the thin arcs must stay crisp at a distance, not average into the floor
  tex.minFilter = THREE.LinearFilter;
  const geom = new THREE.PlaneGeometry(1, 1);
  const mat = new THREE.MeshBasicMaterial({
    map: tex, transparent: true, depthWrite: false, depthTest: true, side: THREE.DoubleSide,
    polygonOffset: true, polygonOffsetFactor: -4, polygonOffsetUnits: -4,
  });
  const mesh = new THREE.Mesh(geom, mat);
  mesh.renderOrder = 2;
  const ghostMat = mat.clone();
  ghostMat.depthTest = false;
  ghostMat.opacity = 0.24;
  const ghost = new THREE.Mesh(geom, ghostMat);
  ghost.renderOrder = 9;
  ghost.visible = false;
  const glow = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshBasicMaterial({
    map: glowMap(), color: GOLD, transparent: true, opacity: 0.18, depthWrite: false,
    blending: THREE.AdditiveBlending, side: THREE.DoubleSide,
  }));
  glow.position.z = -0.008;
  glow.renderOrder = 1;
  // The soft contact shadow belongs to the floor too; it is depth-tested so a body or a wall covers it.
  const shadow = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshBasicMaterial({
    map: shadowMap(), transparent: true, opacity: 0.5, depthWrite: false, depthTest: true,
    side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -1, polygonOffsetUnits: -1,
  }));
  shadow.position.z = -0.012;
  shadow.renderOrder = 0;
  const group = new THREE.Group();
  group.add(shadow, glow, mesh, ghost);
  return {
    group, mesh, ghost, glow, shadow, geom, canvas, ctx: canvas.getContext("2d"), tex, radius: 0.62,
    normal: new THREE.Vector3(0, 1, 0), floor: null,
    hp: -1, pw: -1, cast: -1, role: "", sel: false, dead: false, notch: 99, color: "", boost: -1,
  };
}

function roleGlyph(g, role) {
  g.strokeStyle = GOLD;
  g.fillStyle = GOLD;
  g.lineWidth = 4;
  if (role === "tank") {
    g.beginPath();
    g.moveTo(0, -11);
    g.lineTo(10, -6);
    g.lineTo(10, 3);
    g.lineTo(0, 11);
    g.lineTo(-10, 3);
    g.lineTo(-10, -6);
    g.closePath();
    g.fill();
  } else if (role === "heal") {
    g.fillRect(-4, -11, 8, 22);
    g.fillRect(-11, -4, 22, 8);
  } else {
    g.beginPath();
    g.moveTo(-9, 9);
    g.lineTo(9, -9);
    g.lineTo(3, -9);
    g.lineTo(9, -9);
    g.lineTo(9, -3);
    g.stroke();
    g.beginPath();
    g.arc(0, 0, 3, 0, Math.PI * 2);
    g.fill();
  }
}

function drawRingDecal(rec, m, now) {
  const p = rec.ring;
  // A floor decal foreshortens with distance; from the overlook the arcs shrink to a few pixels. Boost the stroke
  // weights and the additive glow with camera distance so the ring keeps reading, without turning it into a
  // screen-space sticker.
  const dist = camera.position.distanceTo(p.group.position);
  const boost = Math.min(1, Math.max(0, (dist - 15) / 60));
  const hp = Core.fraction(m.hp, m.max_hp);
  const pw = Core.fraction(m.power, m.max_power);
  const cast = m.cast ? Core.castProgress(m.cast, Date.now(), state.lastFrameEpochMs) : 0;
  const sel = m.id === state.selected;
  const role = m.role_kind || "dps";
  const color = m.dead ? "#6f6857" : Core.unitClassColor(m.kind, m.class);
  // The notch points where the unit faces on the floor: the facing direction projected on the floor plane, measured
  // from the north tangent. Canvas up is north, canvas right is east.
  scratchNorth.set(1, 0, 0).projectOnPlane(p.normal);
  if (scratchNorth.lengthSq() < 1e-6) scratchNorth.set(0, 0, 1); else scratchNorth.normalize();
  scratchEast.crossVectors(scratchNorth, p.normal).normalize();
  scratchDir2.set(m.dirX, 0, m.dirZ).projectOnPlane(p.normal);
  const notch = scratchDir2.lengthSq() > 1e-6 ? Math.atan2(scratchDir2.dot(scratchEast), scratchDir2.dot(scratchNorth)) : 0;
  if (p.hp >= 0 && Math.abs(p.hp - hp) < 0.01 && Math.abs(p.pw - pw) < 0.02 && Math.abs(p.cast - cast) < 0.01 &&
      p.role === role && p.sel === sel && p.dead === !!m.dead && Math.abs(p.notch - notch) < 0.04 && p.color === color &&
      Math.abs(p.boost - boost) < 0.05) {
    return;
  }
  p.hp = hp; p.pw = pw; p.cast = cast; p.role = role; p.sel = sel; p.dead = !!m.dead; p.notch = notch; p.color = color;
  p.boost = boost;
  p.glow.material.opacity = 0.22 + 0.38 * boost;
  p.ghost.material.opacity = 0.30 + 0.35 * boost;
  const g = p.ctx, S = 256, c = 128, R = 100;
  g.clearRect(0, 0, S, S);
  // A soft navy track and a thin gold rim, no dark outline.
  g.beginPath(); g.arc(c, c, R, 0, Math.PI * 2);
  g.strokeStyle = "rgba(11,12,22," + (0.55 + 0.30 * boost).toFixed(2) + ")"; g.lineWidth = 16 + 6 * boost; g.stroke();
  g.beginPath(); g.arc(c, c, R + 8, 0, Math.PI * 2);
  g.strokeStyle = "rgba(232,196,106,0.90)"; g.lineWidth = 2 + 1.4 * boost; g.stroke();
  // A soft gold halo outside the rim, stronger with distance: the additive floor glow already does part of this,
  // this keeps the arc itself from thinning out at the overlook camera.
  if (boost > 0.01) {
    g.beginPath(); g.arc(c, c, R + 20, 0, Math.PI * 2);
    g.strokeStyle = "rgba(232,196,106," + (0.14 + 0.30 * boost).toFixed(2) + ")";
    g.lineWidth = 10 + 12 * boost; g.stroke();
  }
  // Health, clockwise from north; the soft shadow makes the arc glow on the floor.
  if (hp > 0.002) {
    const hc = m.dead ? "#6f6857" : Core.hpColor(hp);
    g.save(); g.shadowColor = hc; g.shadowBlur = 6 + 6 * boost;
    g.beginPath(); g.arc(c, c, R, -Math.PI / 2, -Math.PI / 2 + hp * Math.PI * 2);
    g.strokeStyle = hc; g.lineWidth = 13 + 4 * boost; g.stroke(); g.restore();
  }
  // Resource, thin, same start.
  if (m.max_power > 0 && pw > 0.002) {
    const pc = Core.powerColor(m.power_type);
    g.save(); g.shadowColor = pc; g.shadowBlur = 4 + 3 * boost;
    g.beginPath(); g.arc(c, c, R - 13, -Math.PI / 2, -Math.PI / 2 + pw * Math.PI * 2);
    g.strokeStyle = pc; g.lineWidth = 6 + 2 * boost; g.stroke(); g.restore();
  }
  // Facing notch in the class colour (enemy red, neutral dim), on the rim, glow instead of a hard stroke.
  g.save(); g.translate(c, c); g.rotate(notch);
  g.beginPath(); g.moveTo(R - 2, -8); g.lineTo(R + 13, 0); g.lineTo(R - 2, 8); g.closePath();
  g.fillStyle = color; g.shadowColor = color; g.shadowBlur = 6; g.fill();
  g.restore();
  // Role pip at 12 o'clock: a gold glyph over the rim; a creature carries no role.
  if (m.kind === "agent" || m.kind === "party") {
    const rRole = m.dead ? "dps" : role;
    const badgeCol = rRole === "tank" ? "#60a5fa" : (rRole === "heal" ? "#4ade80" : "#f87171");
    g.save(); g.translate(c, c - R);
    g.fillStyle = "rgba(8, 12, 26, 0.94)";
    g.strokeStyle = badgeCol;
    g.lineWidth = 3.2;
    g.shadowColor = badgeCol; g.shadowBlur = 7;
    g.beginPath(); g.arc(0, 0, 17, 0, Math.PI * 2); g.fill(); g.stroke();
    g.scale(1.22, 1.22);
    g.shadowBlur = 2;
    roleGlyph(g, rRole);
    g.restore();
  }
  // Cast marker travelling round the rim.
  if (m.cast && !m.dead) {
    const a = -Math.PI / 2 + cast * Math.PI * 2;
    const x = c + Math.cos(a) * R, y = c + Math.sin(a) * R;
    const sc = Core.schoolColor(m.cast.school, GOLD_LIGHT);
    g.save(); g.shadowColor = sc; g.shadowBlur = 8;
    g.beginPath(); g.arc(x, y, 5.5, 0, Math.PI * 2);
    g.fillStyle = sc; g.fill(); g.restore();
  }
  // Selection: one thin gold-light circle just outside the rim.
  if (sel) {
    g.beginPath(); g.arc(c, c, R + 13, 0, Math.PI * 2);
    g.strokeStyle = "rgba(255,243,204,0.9)"; g.lineWidth = 1.5; g.stroke();
  }
  p.tex.needsUpdate = true;
}

// A downward ray finds the floor under the unit; the first visible up-facing hit is the floor (a wall is skipped).
const floorRay = new THREE.Raycaster();
const viewRay = new THREE.Raycaster();
const WORLD_UP = new THREE.Vector3(0, 1, 0);
const floorBasis = new THREE.Matrix4();
const floorOrigin = new THREE.Vector3();
const floorDir = new THREE.Vector3(0, -1, 0);
const scratchFloorNorm = new THREE.Vector3();
const floorHits = [];

function floorAt(x, y, z, outPoint, outNormal) {
  floorOrigin.set(x, y + 0.9, z);
  floorRay.set(floorOrigin, floorDir);
  floorRay.far = 8;
  floorHits.length = 0;
  floorRay.intersectObjects([terrainGroup, propGroup, vmapGroup, tileGroup], true, floorHits);
  for (let i = 0; i < floorHits.length; i++) {
    const h = floorHits[i];
    if (!h.object.visible) continue;
    if (h.face) scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
    else scratchFloorNorm.copy(WORLD_UP);
    if (scratchFloorNorm.y < 0.25) continue;
    outPoint.copy(h.point);
    outNormal.copy(scratchFloorNorm).normalize();
    return;
  }
  outPoint.set(x, y + 0.02, z);
  outNormal.copy(WORLD_UP);
}

// Ground snap for units with z_approx: true (server sent party lead's Z). Raycast down from (x, y+8, z) onto
// the loaded walkable mesh and pick the floor hit nearest the given Z; cached per unit and re-snapped on >0.5 yd move.
function snapUnitY(m) {
  const hasGround = tileGroup.children.length || vmapGroup.children.length;
  if (!m || !m.z_approx || !hasGround) return m ? m.y : 0;
  const c = zSnapCache.get(m.id);
  if (c && Math.hypot(m.x - c.x, m.z - c.z) <= 0.5) return c.y;
  floorOrigin.set(m.x, m.y + 8, m.z);
  floorRay.set(floorOrigin, floorDir);
  floorRay.far = 32;
  floorHits.length = 0;
  const targets = tileGroup.children.length ? tileGroup.children : vmapGroup.children;
  floorRay.intersectObjects(targets, true, floorHits);
  let bestY = m.y, bestDist = Infinity;
  for (let i = 0; i < floorHits.length; i++) {
    const h = floorHits[i];
    if (h.face) scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
    else scratchFloorNorm.copy(WORLD_UP);
    if (scratchFloorNorm.y < 0.25) continue;
    const d = Math.abs(h.point.y - m.y);
    if (d < bestDist) { bestDist = d; bestY = h.point.y; }
  }
  if (c) { c.x = m.x; c.z = m.z; c.y = bestY; }
  else zSnapCache.set(m.id, { x: m.x, z: m.z, y: bestY });
  return bestY;
}

// placeRing puts the decal in the floor plane at the unit's feet: the floor hit gives the point and normal, the model
// footprint gives the radius. The ray is throttled: a unit that stands still costs four rays a second.
function placeRing(rec, m, now) {
  const p = rec.ring;
  const ox = m.x + rec.vis.x, oz = m.z + rec.vis.z;
  const moved = !rec.floorRefValid || Math.abs(ox - rec.floorRefX) + Math.abs(oz - rec.floorRefZ) > 0.15;
  if (now >= (rec.nextFloor || 0) && (moved || now >= (rec.lastFloor || 0) + 1000)) {
    rec.nextFloor = now + 300;
    rec.lastFloor = now;
    rec.floorRefValid = true;
    rec.floorRefX = ox;
    rec.floorRefZ = oz;
    if (!p.floor) p.floor = { point: new THREE.Vector3(), normal: new THREE.Vector3(0, 1, 0) };
    floorAt(ox, m.y, oz, p.floor.point, p.floor.normal);
    p.normal.copy(p.floor.normal);
  }
  const fl = p.floor;
  if (!fl) return;
  scratchNorth.set(1, 0, 0).projectOnPlane(fl.normal);
  if (scratchNorth.lengthSq() < 1e-6) scratchNorth.set(0, 0, 1); else scratchNorth.normalize();
  scratchEast.crossVectors(scratchNorth, fl.normal).normalize();
  floorBasis.makeBasis(scratchEast, scratchNorth, fl.normal);
  p.group.position.copy(fl.point).addScaledVector(fl.normal, 0.06);
  p.group.quaternion.setFromRotationMatrix(floorBasis);
  const s = p.radius * 2.55;
  p.mesh.scale.set(s, s, 1);
  p.ghost.scale.set(s, s, 1);
  p.glow.scale.set(p.radius * 3.4, p.radius * 3.4, 1);
  p.shadow.scale.set(p.radius * 2.2, p.radius * 2.2, 1);
}

// A unit is fully hidden when both its body centre and its head are behind geometry; a faded wall does not count.
function blockedFromCamera(target) {
  const origin = camera.position;
  scratchDir.subVectors(target, origin);
  const dist = scratchDir.length();
  if (dist < 0.6) return false;
  scratchDir.divideScalar(dist);
  viewRay.set(origin, scratchDir);
  viewRay.far = dist - 0.35;
  const hits = viewRay.intersectObjects([terrainGroup, propGroup, wallGroup, vmapGroup], true);
  for (const h of hits) {
    if (!h.object.visible || state.faded.has(h.object)) continue;
    return true;
  }
  return false;
}

const occCentre = new THREE.Vector3();
const occHead = new THREE.Vector3();
function hiddenFromCamera(rec, m) {
  const hx = m.x + rec.vis.x, hz = m.z + rec.vis.z;
  const top = Math.max(rec.top, rec.height || 0);
  occCentre.set(hx, m.y + Math.min(1.4, Math.max(0.6, top * 0.5)), hz);
  occHead.set(hx, m.y + top * 0.9, hz);
  return blockedFromCamera(occCentre) && blockedFromCamera(occHead);
}

// updateRings refreshes the decals: the style draw at 10 Hz (the cast marker moves even without a new frame), the
// floor ray at 4 Hz, the hidden test at 4 Hz. A hidden unit shows only the faint depth-test-off ring.
let nextRingDraw = 0;
function updateRings(now) {
  const draw = now >= nextRingDraw;
  if (draw) nextRingDraw = now + 100;
  for (const [id, rec] of markers) {
    const m = state.unitsById.get(id);
    if (!m) continue;
    placeRing(rec, m, now);
    if (draw) drawRingDecal(rec, m, now);
    if (now >= (rec.occAt || 0)) {
      rec.occAt = now + 300;
      rec.hidden = hiddenFromCamera(rec, m);
    }
    const hidden = !!rec.hidden;
    rec.ring.ghost.visible = hidden;
    rec.ring.glow.visible = !hidden;
    if (hidden) {
      rec.icon.visible = false;
      rec.label.visible = false;
      rec.skull.visible = false;
      if (rec.roleSprite) rec.roleSprite.visible = false;
    } else {
      rec.icon.visible = !!(m.cast && !m.dead && (m.rank === "boss" || m.rank === "elite"));
      rec.label.visible = m.id === state.hover && !!m.dead;
      rec.skull.visible = !!m.dead;
      if (rec.roleSprite) {
        const camD = camera.position.distanceTo(rec.group.position);
        rec.roleSprite.visible = !m.dead && (m.kind === "agent" || m.kind === "party") && (m.role_kind === "tank" || m.role_kind === "heal") && camD < 40;
      }
    }
    if (rec.crown) {
      rec.crown.visible = !m.dead;
    }
    if (rec.castDisc) {
      const activeCast = !!(m.cast && !m.dead && !hidden);
      rec.castDisc.visible = activeCast;
      if (activeCast) {
        rec.castDisc.position.copy(rec.ring.group.position);
        rec.castDisc.position.y += 0.02;
        rec.castDisc.quaternion.copy(rec.ring.group.quaternion);
        const isBoss = m.rank === "boss";
        const pulse = 1 + (isBoss ? 0.14 : 0.08) * Math.sin(now * (isBoss ? 0.012 : 0.008));
        const ds = rec.ring.radius * (isBoss ? 3.5 : 3.1) * pulse;
        rec.castDisc.scale.set(ds, ds, 1);
        rec.castDisc.material.color.set(isBoss ? "#ef4444" : Core.schoolColor(m.cast.school, GOLD));
        rec.castDisc.material.opacity = (isBoss ? 0.58 : 0.42) + 0.2 * Math.sin(now * 0.009);
      }
    }
  }
}

function roundRect(g, x, y, w, h, r) {
  g.beginPath();
  g.moveTo(x + r, y);
  g.arcTo(x + w, y, x + w, y + h, r);
  g.arcTo(x + w, y + h, x, y + h, r);
  g.arcTo(x, y + h, x, y, r);
  g.arcTo(x, y, x + w, y, r);
  g.closePath();
}

// Spell icons in a rounded gold frame, to the side of the unit's head; the frame is ours, the picture is the
// client's icon (a neutral gold diamond when the icon is missing).
const framedIcons = new Map();
const iconPending = new Set();
const textureLoader = new THREE.TextureLoader();
let fallbackFrame = null;

function fallbackIconFrame() {
  if (fallbackFrame) return fallbackFrame;
  const c = document.createElement("canvas");
  c.width = c.height = 128;
  const g = c.getContext("2d");
  g.fillStyle = NAVY; roundRect(g, 4, 4, 120, 120, 22); g.fill();
  g.strokeStyle = GOLD; g.lineWidth = 6; roundRect(g, 4, 4, 120, 120, 22); g.stroke();
  g.save(); g.translate(64, 64); g.rotate(Math.PI / 4);
  g.fillStyle = GOLD; g.fillRect(-14, -14, 28, 28);
  g.restore();
  fallbackFrame = new THREE.CanvasTexture(c);
  fallbackFrame.colorSpace = THREE.SRGBColorSpace;
  return fallbackFrame;
}

let skullTexture = null;
function skullMap() {
  if (skullTexture) return skullTexture;
  const c = document.createElement("canvas");
  c.width = c.height = 128;
  const g = c.getContext("2d");
  g.fillStyle = "rgba(18, 10, 14, 0.92)";
  g.beginPath(); g.arc(64, 64, 54, 0, Math.PI * 2); g.fill();
  g.strokeStyle = "#e5534b"; g.lineWidth = 6; g.stroke();
  g.fillStyle = "#f1e8d6";
  g.beginPath(); g.arc(64, 56, 26, Math.PI * 0.85, Math.PI * 2.15); g.lineTo(80, 82); g.lineTo(48, 82); g.closePath(); g.fill();
  g.fillRect(51, 82, 26, 12);
  g.fillStyle = "#120a0e";
  g.beginPath(); g.arc(54, 56, 6, 0, Math.PI * 2); g.arc(74, 56, 6, 0, Math.PI * 2); g.fill();
  g.beginPath(); g.moveTo(64, 64); g.lineTo(59, 73); g.lineTo(69, 73); g.closePath(); g.fill();
  g.strokeStyle = "#120a0e"; g.lineWidth = 3;
  g.beginPath(); g.moveTo(58, 82); g.lineTo(58, 94); g.moveTo(64, 82); g.lineTo(64, 94); g.moveTo(70, 82); g.lineTo(70, 94); g.stroke();
  skullTexture = new THREE.CanvasTexture(c);
  skullTexture.colorSpace = THREE.SRGBColorSpace;
  return skullTexture;
}

let castDiscTex = null;
function castDiscMap() {
  if (castDiscTex) return castDiscTex;
  const c = document.createElement("canvas");
  c.width = c.height = 128;
  const g = c.getContext("2d");
  const grad = g.createRadialGradient(64, 64, 24, 64, 64, 62);
  grad.addColorStop(0, "rgba(255,255,255,0)");
  grad.addColorStop(0.55, "rgba(255,255,255,0.22)");
  grad.addColorStop(0.82, "rgba(255,255,255,0.75)");
  grad.addColorStop(1, "rgba(255,255,255,0)");
  g.fillStyle = grad;
  g.fillRect(0, 0, 128, 128);
  castDiscTex = new THREE.CanvasTexture(c);
  return castDiscTex;
}

let orbTex = null;
function orbMap() {
  if (orbTex) return orbTex;
  const c = document.createElement("canvas");
  c.width = c.height = 64;
  const g = c.getContext("2d");
  const grad = g.createRadialGradient(32, 32, 2, 32, 32, 30);
  grad.addColorStop(0, "rgba(255,255,255,1)");
  grad.addColorStop(0.35, "rgba(255,255,255,0.7)");
  grad.addColorStop(1, "rgba(255,255,255,0)");
  g.fillStyle = grad;
  g.fillRect(0, 0, 64, 64);
  orbTex = new THREE.CanvasTexture(c);
  return orbTex;
}

let iconFailCount = 0;
function framedIconTexture(id, onLoad) {
  if (!(id > 0) || state.mode === "demo" || state.assetsGone) return fallbackIconFrame();
  const have = framedIcons.get(id);
  if (have) return have;
  if (iconPending.has(id)) return fallbackIconFrame();
  iconPending.add(id);
  textureLoader.load(Core.iconURL(state.map, id), (tex) => {
    iconFailCount = 0;
    const c = document.createElement("canvas");
    c.width = c.height = 128;
    const g = c.getContext("2d");
    g.fillStyle = NAVY; roundRect(g, 4, 4, 120, 120, 22); g.fill();
    const img = tex.image;
    if (img) {
      g.save(); roundRect(g, 12, 12, 104, 104, 16); g.clip();
      g.drawImage(img, 12, 12, 104, 104);
      g.restore();
    }
    g.strokeStyle = GOLD; g.lineWidth = 6; roundRect(g, 4, 4, 120, 120, 22); g.stroke();
    const framed = new THREE.CanvasTexture(c);
    framed.colorSpace = THREE.SRGBColorSpace;
    tex.dispose();
    framedIcons.set(id, framed);
    iconPending.delete(id);
    if (onLoad) onLoad(framed);
  }, undefined, () => {
    framedIcons.set(id, fallbackIconFrame());
    iconPending.delete(id);
    if (!state.index && ++iconFailCount >= 3) state.assetsGone = true;
  });
  return fallbackIconFrame();
}

const roleTextures = new Map();
function roleGlyphTex(role) {
  const k = role === "tank" || role === "heal" ? role : "dps";
  if (roleTextures.has(k)) return roleTextures.get(k);
  const c = document.createElement("canvas");
  c.width = c.height = 96;
  const g = c.getContext("2d");
  g.fillStyle = "rgba(8, 10, 20, 0.88)";
  g.beginPath(); g.arc(48, 48, 38, 0, Math.PI * 2); g.fill();
  const col = k === "tank" ? "#e8c46a" : (k === "heal" ? "#55d078" : "#f87171");
  g.strokeStyle = col; g.fillStyle = col; g.lineWidth = 5; g.stroke();
  g.save(); g.translate(48, 48);
  if (k === "tank") {
    g.beginPath();
    g.moveTo(0, -18); g.lineTo(16, -10); g.lineTo(15, 5); g.lineTo(0, 20); g.lineTo(-15, 5); g.lineTo(-16, -10);
    g.closePath(); g.fill();
  } else if (k === "heal") {
    g.fillRect(-6, -18, 12, 36);
    g.fillRect(-18, -6, 36, 12);
  } else {
    g.lineWidth = 6; g.lineCap = "round";
    g.beginPath(); g.moveTo(-14, 14); g.lineTo(14, -14); g.moveTo(4, -14); g.lineTo(14, -14); g.lineTo(14, -4); g.stroke();
    g.beginPath(); g.moveTo(-14, -14); g.lineTo(14, 14); g.stroke();
  }
  g.restore();
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  roleTextures.set(k, tex);
  return tex;
}

const crownRingGeo = new THREE.TorusGeometry(0.42, 0.055, 8, 20);
const crownSpikeGeo = new THREE.ConeGeometry(0.09, 0.28, 4);
const crownGoldMat = new THREE.MeshStandardMaterial({ color: 0xfbbf24, emissive: 0x7c2d12, emissiveIntensity: 0.45, roughness: 0.35, metalness: 0.6 });
const crownRedMat = new THREE.MeshStandardMaterial({ color: 0xef4444, emissive: 0x991b1b, emissiveIntensity: 0.55, roughness: 0.4, metalness: 0.3 });

function makeBossCrown(topY) {
  const crown = new THREE.Group();
  crown.position.y = topY + 0.18;
  const ring = new THREE.Mesh(crownRingGeo, crownGoldMat);
  ring.rotation.x = Math.PI / 2;
  crown.add(ring);
  for (let i = 0; i < 6; i++) {
    const a = (i / 6) * Math.PI * 2;
    const sp = new THREE.Mesh(crownSpikeGeo, i % 2 === 0 ? crownGoldMat : crownRedMat);
    sp.position.set(Math.cos(a) * 0.42, 0.15, Math.sin(a) * 0.42);
    crown.add(sp);
  }
  return crown;
}

function drawNameplate(rec, m, nowEpoch) {
  const np = rec.plate;
  if (!np) return;
  const isParty = m.kind === "agent" || m.kind === "party";
  const hpFrac = Core.fraction(m.hp, m.max_hp);
  const hpPct = isParty ? 100 : Math.round(hpFrac * 100);
  const sel = m.id === state.selected ? 1 : 0;
  const key = `${m.name}|${m.kind}|${m.rank}|${hpPct}|${sel}`;
  if (np.key === key) return;
  np.key = key;

  const g = np.ctx, W = 256, H = 78;
  g.clearRect(0, 0, W, H);
  const isBoss = m.rank === "boss";
  const fam = getComputedStyle(document.body).fontFamily;

  if (isParty) {
    // Calm party nameplate: small crisp white name + class colour dot only (left HUD owns HP & cast bars).
    const title = Core.cleanText(m.name, 20);
    g.font = "700 22px " + fam;
    g.textAlign = "center";
    g.textBaseline = "middle";
    const tw = g.measureText(title).width;
    const dotX = W / 2 - tw * 0.5 - 12;
    g.lineWidth = 6;
    g.strokeStyle = "rgba(8, 11, 18, 0.94)";
    g.strokeText(title, W / 2 + 5, 36);
    g.fillStyle = "#ffffff";
    g.fillText(title, W / 2 + 5, 36);
    g.beginPath();
    g.arc(Math.max(16, dotX), 36, 5.5, 0, Math.PI * 2);
    g.fillStyle = Core.classColor(m.class, m.kind);
    g.fill();
    np.tex.needsUpdate = true;
    return;
  }

  // Hostile engaged boss/elite: clean name + thin crimson HP bar (#c0394b), no HP numbers.
  const title = Core.cleanText(m.name, 24);
  const namePx = isBoss ? (title.length > 18 ? 19 : 22) : 19;
  g.font = "700 " + namePx + "px " + fam;
  g.textAlign = "center";
  g.textBaseline = "middle";
  g.lineWidth = 6;
  g.strokeStyle = "rgba(8, 11, 18, 0.94)";
  g.strokeText(title, W / 2, 24);
  g.fillStyle = isBoss ? "#ffe4e6" : "#fecaca";
  g.fillText(title, W / 2, 24);

  const bx = 42, bw = W - 84, by = 42, bh = isBoss ? 10 : 7;
  g.fillStyle = "rgba(8, 11, 18, 0.88)";
  roundRect(g, bx - 1, by - 1, bw + 2, bh + 2, 3);
  g.fill();
  g.strokeStyle = sel ? "#e6b450" : "rgba(255, 255, 255, 0.16)";
  g.lineWidth = sel ? 2 : 1;
  roundRect(g, bx - 1, by - 1, bw + 2, bh + 2, 3);
  g.stroke();
  if (hpFrac > 0.005) {
    g.fillStyle = "#c0394b";
    roundRect(g, bx, by, Math.max(3, bw * hpFrac), bh, 2);
    g.fill();
  }
  np.tex.needsUpdate = true;
}

function miniPropSpec(m, kit) {
  if (m.kind === "neutral") return null;
  if (m.kind === "hostile") return { geo: kit.propAxeGeo, mat: kit.propMats.steel };
  const cls = String(m.class || "").toUpperCase();
  if (m.role_kind === "tank" || cls === "WARRIOR") return { geo: kit.propShieldSwordGeo, mat: kit.propMats.steel };
  if (m.role_kind === "heal" || cls === "PRIEST" || cls === "DRUID" || cls === "MAGE" || cls === "WARLOCK" || cls === "SHAMAN") {
    return { geo: kit.propStaffGeo, mat: kit.propMats.arcane };
  }
  if (cls === "HUNTER") return { geo: kit.propBowGeo, mat: kit.propMats.wood };
  return { geo: kit.propBladesGeo, mat: kit.propMats.steel };
}

function makeMarker(m) {
  const group = new THREE.Group();
  group.userData.uid = m.id;
  const isBoss = m.rank === "boss";
  const isElite = m.rank === "elite";
  const isParty = m.kind === "agent" || m.kind === "party";
  const isBeast = m.kind === "hostile" && Core.isBeastName(m.name);
  const scale = isBoss ? 1.55 : (isElite ? 1.18 : 1.0);
  // The ring is a ground decal in the marker group, not a child of the unit: it lies in the floor plane, which the
  // model does not share. The floor ray, the normal and the hidden test live on the ring record.
  const ring = makeRingDecal();
  ring.radius = Core.ringRadius(1.15 * scale);
  markerGroup.add(ring.group);
  // Glowing cast disc on the floor under the caster while casting.
  const castDisc = new THREE.Mesh(
    new THREE.PlaneGeometry(1, 1),
    new THREE.MeshBasicMaterial({
      map: castDiscMap(), color: GOLD, transparent: true, opacity: 0.5,
      depthWrite: false, blending: THREE.AdditiveBlending, side: THREE.DoubleSide,
    }),
  );
  castDisc.renderOrder = 3;
  castDisc.visible = false;
  markerGroup.add(castDisc);

  // Soft additive party glow under friendly miniatures so the squad pops cleanly off dark dungeon tiles.
  let partyGlow = null;
  if (isParty) {
    const classHex = Core.classColor(m.class, m.kind);
    partyGlow = new THREE.Mesh(
      new THREE.PlaneGeometry(1, 1),
      new THREE.MeshBasicMaterial({
        map: glowMap(), color: classHex, transparent: true, opacity: m.kind === "agent" ? 0.52 : 0.40,
        depthWrite: false, blending: THREE.AdditiveBlending, side: THREE.DoubleSide,
      }),
    );
    partyGlow.rotation.x = -Math.PI / 2;
    partyGlow.position.y = 0.04;
    partyGlow.scale.setScalar(2.9 * scale);
    partyGlow.renderOrder = 1;
    group.add(partyGlow);
  }

  // Procedural low-poly tabletop miniature: role/hostile base disc + class/faction body + beast/class weapon silhouette.
  const kit = buildMiniKit();
  const fig = new THREE.Group();
  fig.scale.setScalar(scale);

  const baseKey = isBoss ? "boss" : (m.kind === "hostile" ? "hostile" : (isParty ? (m.role_kind === "tank" || m.role_kind === "heal" ? m.role_kind : "dps") : "neutral"));
  const baseDisc = new THREE.Mesh(kit.baseGeo, kit.baseMats[baseKey]);
  baseDisc.castShadow = true;
  baseDisc.receiveShadow = true;
  fig.add(baseDisc);

  const bodyBase = m.kind === "hostile"
    ? (isBoss ? "#a82424" : (isBeast ? "#9e3b2e" : "#c83232"))
    : (m.kind === "neutral" ? "#64748b" : Core.mixHex(Core.classColor(m.class, m.kind), "#ffffff", 0.14));
  const body = new THREE.Mesh(isBeast ? kit.beastGeo : kit.humanoidGeo, new THREE.MeshStandardMaterial({
    color: bodyBase,
    emissive: m.kind === "neutral" ? "#000000" : bodyBase,
    emissiveIntensity: isParty ? 0.24 : (m.kind === "hostile" ? 0.20 : 0.05),
    roughness: isBoss ? 0.42 : 0.65,
    metalness: isBoss ? 0.28 : 0.08,
  }));
  body.castShadow = true;
  body.receiveShadow = true;
  fig.add(body);

  let propMesh = null;
  if (!isBeast) {
    const spec = miniPropSpec(m, kit);
    if (spec) {
      propMesh = new THREE.Mesh(spec.geo, spec.mat);
      propMesh.castShadow = true;
      fig.add(propMesh);
    }
  }

  let crown = null;
  if (isBoss) {
    crown = makeBossCrown(isBeast ? 1.28 : 1.72);
    fig.add(crown);
  }

  let roleSprite = null;
  if (isParty) {
    roleSprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: roleGlyphTex(m.role_kind), transparent: true, depthTest: false }));
    roleSprite.renderOrder = 8;
    group.add(roleSprite);
  }

  // World nameplate canvas per unit (party/hostile/boss; hidden for neutral)
  const npCanvas = document.createElement("canvas");
  npCanvas.width = 256; npCanvas.height = 78;
  const npTex = new THREE.CanvasTexture(npCanvas);
  npTex.colorSpace = THREE.SRGBColorSpace;
  const npMat = new THREE.SpriteMaterial({ map: npTex, transparent: true, depthTest: false });
  const plateSprite = new THREE.Sprite(npMat);
  plateSprite.renderOrder = 7;
  plateSprite.visible = false;
  const plate = { sprite: plateSprite, canvas: npCanvas, ctx: npCanvas.getContext("2d"), tex: npTex, key: "" };

  const unitTop = (isBeast ? 1.45 : TOKEN.top) * scale;
  const label = new THREE.Sprite(labelMaterial(m.name, GOLD_LIGHT));
  label.scale.set(4.2, 0.63, 1);
  label.position.y = unitTop + 1.55;
  label.renderOrder = 5;
  label.visible = false;
  // The cast icon floats next to the head in world space and is depth-tested, so a wall hides it with the unit.
  const icon = new THREE.Sprite(new THREE.SpriteMaterial({ map: fallbackIconFrame(), transparent: true }));
  icon.scale.set(0.8, 0.8, 1);
  icon.position.set(0.9, unitTop + 0.55, 0);
  icon.renderOrder = 6;
  icon.visible = false;
  // Skull marker shown above a dead unit.
  const skull = new THREE.Sprite(new THREE.SpriteMaterial({ map: skullMap(), transparent: true, depthTest: false }));
  skull.scale.set(0.9, 0.9, 1);
  skull.position.set(0, 1.8, 0);
  skull.renderOrder = 10;
  skull.visible = false;
  group.add(fig, icon, label, skull, plateSprite);
  markerGroup.add(group);
  const rec = {
    group, ring, castDisc, partyGlow, fig, baseDisc, body, propMesh, crown, roleSprite, plate, icon, label, skull,
    scale, fallT: m.dead ? 1 : 0, bodyBase,
    floorRefValid: false, floorRefX: 0, floorRefZ: 0,
    name: m.name, kind: m.kind, class: m.class, role_kind: m.role_kind, rank: m.rank || "", id: m.id, iconId: 0,
    top: unitTop, height: unitTop,
    vis: { x: 0, z: 0, top: unitTop },
    mini: null, mixer: null, actions: {}, clip: "", deadDone: false, prev: { x: m.x, y: m.y, z: m.z }, prevAt: 0,
  };
  markers.set(m.id, rec);
  return rec;
}

// A miniature from the scene folder: minis/<displayId>.glb, else minis/race-<race>-<gender>.glb. A skinned model is
// cloned with SkeletonUtils (a plain clone shares the skeleton and would move every placement together) and gets its
// own mixer. When every file is missing the procedural tabletop miniature stays.
function attachMini(rec, m) {
  if (rec.miniTried || state.mode === "demo" || state.assetsGone) {
    rec.miniTried = true;
    return;
  }
  const urls = Core.miniPaths(m, state.map).map((p) => "/api/view3d/assets/" + p);
  if (!urls.length) return;
  rec.miniTried = true;
  const tryNext = (i) => {
    if (i >= urls.length || state.assetsGone) return;
    const url = urls[i];
    if (miniMissing.has(url)) return tryNext(i + 1);
    let p = minis.get(url);
    if (!p) {
      p = loadGLTF(url).catch(() => null);
      minis.set(url, p);
    }
    p.then((g) => {
      if (!g) {
        miniMissing.add(url);
        return tryNext(i + 1);
      }
      if (markers.get(m.id) !== rec || rec.mini) return;
      applyMini(rec, g);
    });
  };
  tryNext(0);
}

// applyMini turns one decoded mini into this unit's own animated copy and moves the overhead UI over its head.
function applyMini(rec, g) {
  const obj = cloneSkeleton(g.scene);
  obj.traverse((o) => { if (o.isMesh) o.frustumCulled = true; });
  rec.mixer = new THREE.AnimationMixer(obj);
  rec.actions = {};
  for (const clip of g.animations || []) rec.actions[clip.name] = rec.mixer.clipAction(clip);
  const death = Object.keys(rec.actions).find((n) => n.toLowerCase().startsWith("death"));
  rec.mixer.addEventListener("finished", (e) => {
    if (death && e.action === rec.actions[death]) {
      rec.deadDone = true;
      playClip(rec, "Dead");
    }
  });
  // Measure the model before it joins the group (a world-space Box3 would include the group's map position).
  const box = new THREE.Box3().setFromObject(obj);
  const size = new THREE.Vector3();
  box.getSize(size);
  const top = Math.max(1.6, box.max.y - Math.min(0, box.min.y));
  rec.mini = obj;
  rec.group.add(obj);
  obj.traverse((o) => { if (o.isMesh) { o.castShadow = true; o.receiveShadow = true; } });
  rec.fig.visible = false;
  // The ground ring and the contact shadow follow the model footprint: slightly wider than the body.
  rec.ring.radius = Core.ringRadius(Math.min(size.x, size.z));
  rec.top = top;
  rec.height = top;
  playClip(rec, "Stand");
}

// measureMini reads the posed skinned bounds. The exported animation can move the visible body away from the group
// origin, so the ring, the overheads and the hidden test follow the body the viewer actually sees, not the bind pose.
function measureMini(rec) {
  if (!rec.mini) return;
  rec.group.updateWorldMatrix(true, true);
  const box = new THREE.Box3();
  let any = false;
  rec.mini.traverse((o) => {
    if (!o.isMesh || !o.visible) return;
    if (o.isSkinnedMesh) {
      o.computeBoundingBox();
      if (!o.boundingBox) return;
      box.union(o.boundingBox.clone().applyMatrix4(o.matrixWorld));
    } else {
      box.expandByObject(o);
    }
    any = true;
  });
  if (!any || box.isEmpty()) return;
  const gp = rec.group.position;
  rec.vis = {
    x: (box.min.x + box.max.x) / 2 - gp.x,
    z: (box.min.z + box.max.z) / 2 - gp.z,
    top: Math.max(1.5, box.max.y - gp.y),
  };
  rec.top = rec.vis.top;
  const width = Math.max(0.3, Math.min(box.max.x - box.min.x, box.max.z - box.min.z));
  const want = Core.ringRadius(width);
  rec.ring.radius += (want - rec.ring.radius) * 0.2;
}

// playClip switches a mini's animation: the exporter's names first, then a case-insensitive prefix (a clip called
// "Stand02" is a Stand), with a short crossfade. Death plays once and clamps; Dead loops.
function playClip(rec, name) {
  if (!rec.mixer || !name || rec.clip === name) return;
  let action = rec.actions[name];
  if (!action) {
    const key = Object.keys(rec.actions).find((n) => n.toLowerCase().startsWith(name.toLowerCase()));
    if (!key) return;
    action = rec.actions[key];
  }
  const prev = rec.clip ? rec.actions[rec.clip] : null;
  action.reset();
  if (name === "Death") {
    action.setLoop(THREE.LoopOnce, 1);
    action.clampWhenFinished = true;
  } else {
    action.setLoop(THREE.LoopRepeat, Infinity);
  }
  action.play();
  if (prev && prev !== action) prev.crossFadeTo(action, 0.2, false);
  rec.clip = name;
}

const seenIds = new Set();
const sceneUnitsArr = [];

function updateMarkers(units, dt) {
  const models = Core.markerModel(units);
  sceneUnitsArr.length = 0;
  state.unitsById.clear();
  for (let i = 0; i < models.length; i++) {
    const m = models[i];
    if (m.z_approx) m.y = snapUnitY(m);
    sceneUnitsArr.push(m);
    state.unitsById.set(m.id, m);
  }
  seenIds.clear();
  let agent = null;
  const now = performance.now();
  const epochNow = Date.now();
  const stepDt = Math.min(0.1, dt || 0.016);
  for (let i = 0; i < models.length; i++) {
    const m = models[i];
    seenIds.add(m.id);
    let rec = markers.get(m.id);
    if (!rec || rec.name !== m.name || rec.kind !== m.kind || rec.class !== m.class || rec.rank !== (m.rank || "") || rec.role_kind !== m.role_kind) {
      if (rec) removeMarker(m.id);
      rec = makeMarker(m);
    }
    rec.group.position.set(m.x, m.y, m.z);
    rec.body.material.color.set(m.dead ? "#4b5563" : rec.bodyBase);
    rec.body.material.emissiveIntensity = m.dead ? 0 : (m.kind === "hostile" ? 0.20 : 0.24);
    if (rec.partyGlow) {
      rec.partyGlow.visible = !m.dead;
      rec.partyGlow.material.opacity = m.kind === "agent" ? 0.55 : 0.42;
    }
    rec.fallT = m.dead ? Math.min(1, rec.fallT + stepDt * 4.5) : 0;
    rec.fig.rotation.y = m.facing || 0;
    rec.fig.rotation.z = rec.fallT * (Math.PI * 0.46);
    rec.fig.position.y = rec.fallT * (0.34 * rec.scale);
    drawNameplate(rec, m, epochNow);
    const cast = m.cast;
    rec.icon.visible = !!(cast && !m.dead);
    if (cast && rec.iconId !== cast.id) {
      rec.iconId = cast.id;
      rec.icon.material.map = framedIconTexture(cast.id, (t) => {
        if (rec.iconId === cast.id) {
          rec.icon.material.map = t;
          rec.icon.material.needsUpdate = true;
        }
      });
      rec.icon.material.needsUpdate = true;
    }
    const speed = Core.speedOf(rec.prev, m, (now - rec.prevAt) / 1000);
    rec.prev.x = m.x; rec.prev.y = m.y; rec.prev.z = m.z;
    rec.prevAt = now;
    attachMini(rec, m);
    if (rec.mini) {
      if (!m.dead) rec.deadDone = false;
      let clip = Core.miniClip(m, speed);
      if (clip === "Death" && rec.deadDone) clip = "Dead";
      playClip(rec, clip);
    }
    if (m.kind === "agent") agent = m;
  }
  for (const id of markers.keys()) if (!seenIds.has(id)) removeMarker(id);
  if (state.selected && !state.unitsById.has(state.selected)) state.selected = "";
  if (!state.selected && agent) state.selected = agent.id;
  updateLabels();
  updateTargetLabel();
  return agent;
}

// updateLabels shows a name on hover only for dead units (living party/hostile/boss use world nameplates).
function updateLabels() {
  for (const [id, rec] of markers) {
    const m = state.unitsById.get(id);
    rec.label.visible = id === state.hover && !!(m && m.dead);
  }
}

const projVec = new THREE.Vector3();
const engPartyIds = new Set();
const engPartyTargets = new Set();
const npList = [];
const npPool = [];
const npPlaced = [];

function rectOverlap(ax, ay, aw, ah, bx, by, bw, bh) {
  return Math.abs(ax - bx) < (aw + bw) * 0.44 && Math.abs(ay - by) < (ah + bh) * 0.44;
}

function sizeOverheads() {
  const rect = canvas.getBoundingClientRect();
  const w = rect.width || canvas.clientWidth || 700;
  const h = rect.height || canvas.clientHeight || 700;
  const perYard = h / (2 * Math.tan((camera.fov * Math.PI) / 360));
  const bossEl = overlay && overlay.bossCard && !overlay.bossCard.hidden ? overlay.bossCard : null;
  const bossRect = bossEl ? bossEl.getBoundingClientRect() : null;
  camera.updateMatrixWorld();

  // Compute party centroid and engaged targets once per frame so distant unengaged mobs stay quiet.
  let pxSum = 0, pzSum = 0, pCount = 0;
  engPartyIds.clear();
  engPartyTargets.clear();
  for (let i = 0; i < sceneUnitsArr.length; i++) {
    const u = sceneUnitsArr[i];
    if (u.kind !== "agent" && u.kind !== "party") continue;
    engPartyIds.add(u.id);
    if (u.target && !u.dead) engPartyTargets.add(String(u.target));
    if (!u.dead) {
      pxSum += u.x; pzSum += u.z; pCount++;
    }
  }
  const hasCentroid = pCount > 0;
  const partyCx = hasCentroid ? pxSum / pCount : 0;
  const partyCz = hasCentroid ? pzSum / pCount : 0;

  npList.length = 0;
  let poolIdx = 0;

  for (const rec of markers.values()) {
    const d = Math.max(1, camera.position.distanceTo(rec.group.position));
    const ppy = perYard / d;
    const iconPx = Math.max(ICON_PX[0], Math.min(ICON_PX[1], 0.8 * ppy));
    const iconW = iconPx / ppy;
    rec.icon.scale.set(iconW, iconW, 1);
    const m = state.unitsById.get(rec.id);
    const dx = m ? m.dirX : 1, dz = m ? m.dirZ : 0;
    const side = rec.ring.radius * 0.55 + iconW * 0.55;
    const hx = rec.vis.x, hz = rec.vis.z;
    const uiTop = Math.max(rec.top, rec.height || 0);
    rec.icon.position.set(hx - dz * side, uiTop + 0.15, hz + dx * side);

    let roleW = 0;
    if (rec.roleSprite) {
      const rolePx = Math.max(18, Math.min(26, 0.64 * ppy));
      roleW = rolePx / ppy;
      rec.roleSprite.scale.set(roleW, roleW, 1);
      rec.roleSprite.position.set(hx, uiTop + 0.12 + roleW * 0.5, hz);
    }

    if (rec.plate) {
      let showPlate = !!(state.showNames && m && !m.dead && m.kind !== "neutral" && !rec.hidden && d < 95);
      if (showPlate && m.kind === "hostile") {
        const engaged = Core.isHostileEngaged(m, sceneUnitsArr, state.unitsById, engPartyIds, engPartyTargets);
        const isNamed = m.rank === "boss" || m.rank === "elite";
        if (!engaged || !isNamed) showPlate = false;
      }
      if (!showPlate) {
        rec.plate.sprite.visible = false;
      } else {
        const isBoss = m.rank === "boss";
        const platePx = isBoss ? Math.max(132, Math.min(186, 5.8 * ppy)) : Math.max(96, Math.min(138, 4.2 * ppy));
        const plateW = platePx / ppy;
        const plateH = plateW * (78 / 256);
        const py = uiTop + (rec.roleSprite ? (roleW + 0.36) : (isBoss ? 0.72 : 0.36)) + plateH * 0.5;
        rec.plate.sprite.scale.set(plateW, plateH, 1);
        projVec.set(m.x + hx, m.y + py, m.z + hz).project(camera);
        if (projVec.z < -1 || projVec.z > 1) {
          rec.plate.sprite.visible = false;
        } else {
          const sx = rect.left + (projVec.x * 0.5 + 0.5) * w;
          const sy = rect.top + (-projVec.y * 0.5 + 0.5) * h;
          const prio = (isBoss ? 1000 : 0)
            + (m.id === state.selected ? 400 : 0)
            + (m.kind === "agent" ? 300 : (m.kind === "party" ? 200 : 80))
            + (m.cast ? 60 : 0)
            - Math.min(50, d * 0.5);
          let slot = npPool[poolIdx];
          if (!slot) { slot = {}; npPool.push(slot); }
          poolIdx++;
          slot.rec = rec; slot.hx = hx; slot.hz = hz; slot.py = py;
          slot.sx = sx; slot.sy = sy; slot.pw = platePx * 0.82; slot.ph = platePx * (78 / 256) * 0.85;
          slot.ppy = ppy; slot.d = d; slot.prio = prio;
          npList.push(slot);
        }
      }
    }

    const namePx = Math.max(NAME_PX[0], Math.min(NAME_PX[1], 4.2 * ppy));
    const nameW = namePx / ppy;
    const nameH = nameW * 0.63 / 4.2;
    rec.label.scale.set(nameW, nameH, 1);
    rec.label.position.set(hx, uiTop + 0.72 + nameH / 2, hz);
    const skullPx = Math.max(24, Math.min(40, 0.9 * ppy));
    const skullW = skullPx / ppy;
    rec.skull.scale.set(skullW, skullW, 1);
    rec.skull.position.set(hx, 1.35 + skullW * 0.5, hz);
  }

  // Screen-space stack-declutter: higher-priority nameplates claim screen spots; overlapping plates nudge upward or hide.
  if (npList.length > 1) npList.sort((a, b) => b.prio - a.prio);
  npPlaced.length = 0;
  const bossCx = bossRect && bossRect.width > 0 ? (bossRect.left + bossRect.right) * 0.5 : 0;
  const bossCy = bossRect && bossRect.width > 0 ? (bossRect.top + bossRect.bottom) * 0.5 : 0;
  const bossW = bossRect && bossRect.width > 0 ? bossRect.width + 64 : 0;
  const bossH = bossRect && bossRect.width > 0 ? bossRect.height + 36 : 0;

  for (let i = 0; i < npList.length; i++) {
    const item = npList[i];
    let placedOk = false;
    for (let attempt = 0; attempt < 3; attempt++) {
      const sy = item.sy - attempt * Math.max(22, item.ph * 0.95);
      let blocked = bossW > 0 && rectOverlap(item.sx, sy, item.pw, item.ph, bossCx, bossCy, bossW, bossH);
      if (!blocked) {
        for (let j = 0; j < npPlaced.length; j++) {
          const other = npPlaced[j];
          if (rectOverlap(item.sx, sy, item.pw, item.ph, other.sx, other.sy, other.pw, other.ph)) {
            blocked = true;
            break;
          }
        }
      }
      if (!blocked) {
        const py = item.py + (attempt * Math.max(22, item.ph * 0.95)) / item.ppy;
        item.rec.plate.sprite.position.set(item.hx, py, item.hz);
        item.rec.plate.sprite.visible = true;
        item.rec.plate.sprite.material.opacity = Math.max(0.24, Math.min(1, 1 - (item.d - 42) / 55));
        item.sy = sy;
        npPlaced.push(item);
        placedOk = true;
        break;
      }
    }
    if (!placedOk) item.rec.plate.sprite.visible = false;
  }
}

function selectedModel() {
  return state.unitsById.get(state.selected) || state.agentUnit;
}

function updateTargetLabel() {
  const u = state.unitsById.get(state.selected);
  const el = $("target");
  if (el) el.textContent = u ? u.name : "";
}

function selectUnit(id) {
  state.selected = id || "";
  cam.yawOffset = 0;
  state.focusSet = false;
  $("follow").checked = true;
  updateTargetLabel();
}

function removeMarkers() {
  for (const id of [...markers.keys()]) removeMarker(id);
  state.unitsById = new Map();
  state.selected = "";
  clearEffects();
  updateTargetLabel();
}

function removeMarker(id) {
  const rec = markers.get(id);
  if (!rec) return;
  markerGroup.remove(rec.group);
  markerGroup.remove(rec.ring.group);
  markerGroup.remove(rec.castDisc);
  rec.castDisc.geometry.dispose();
  rec.castDisc.material.dispose();
  if (rec.partyGlow) {
    rec.partyGlow.geometry.dispose();
    rec.partyGlow.material.dispose();
  }
  rec.skull.material.dispose();
  rec.ring.mesh.material.map.dispose();
  rec.ring.mesh.material.dispose();
  rec.ring.ghost.material.dispose();
  rec.ring.glow.material.dispose();
  rec.ring.shadow.material.dispose();
  rec.ring.geom.dispose();
  rec.ring.glow.geometry.dispose();
  rec.ring.shadow.geometry.dispose();
  rec.body.material.dispose();
  rec.icon.material.dispose();
  if (rec.roleSprite) rec.roleSprite.material.dispose();
  if (rec.plate) {
    rec.plate.tex.dispose();
    rec.plate.sprite.material.dispose();
  }
  if (rec.mixer) rec.mixer.stopAllAction();
  zSnapCache.delete(id);
  markers.delete(id);
}

// ---------------------------------------------------------------- combat effects (pooled) & demo arena

const FCT_POOL_SIZE = 48;
const ARC_POOL_SIZE = 16;
const ARC_SEGS = 18;
const SHAPE_POOL_SIZE = 8;
const CONE_SEGS = 24;
const THREAT_MAX_LINES = 128;

// 1) Floating Combat Text pool (48 pre-allocated sprites & canvases: zero allocations in combat).
const fctPool = [];
const fctMedian = { amounts: [], median: 100 };
const fctUsedLanes = new Uint8Array(8);
for (let i = 0; i < FCT_POOL_SIZE; i++) {
  const c = document.createElement("canvas");
  c.width = 256; c.height = 96;
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  const mat = new THREE.SpriteMaterial({ map: tex, transparent: true, depthTest: false, opacity: 0 });
  const sprite = new THREE.Sprite(mat);
  sprite.visible = false;
  sprite.renderOrder = 14;
  fxGroup.add(sprite);
  fctPool.push({
    sprite, canvas: c, ctx: c.getContext("2d"), tex, active: false,
    unitId: "", mergeKey: "", isHeal: false, isPartyVictim: false, spellLabel: "",
    amount: 0, count: 1, crit: false, school: "",
    bornMs: 0, firstEventT: 0,
    lane: 0, age: 0, dur: 1.2, baseScale: 1, x0: 0, y0: 0, z0: 0, vx: 0, vy: 2.3,
  });
}

function clearEffects() {
  for (const s of fctPool) { s.active = false; s.sprite.visible = false; s.unitId = ""; s.mergeKey = ""; }
  for (const a of arcPool) { a.line.visible = false; a.orb.visible = false; }
  for (const sh of shapePool) { sh.group.visible = false; }
  threatLines.geometry.setDrawRange(0, 0);
  fctMedian.amounts.length = 0;
  fctMedian.median = 100;
}

function drawFCTSlot(slot) {
  const isHeal = slot.isHeal;
  const isPartyVictim = slot.isPartyVictim;
  const isCrit = slot.crit;
  const hasSpell = !!slot.spellLabel;
  const color = isHeal
    ? "#4ade80"
    : (isPartyVictim ? "#ef4444" : (slot.school ? Core.schoolColor(slot.school, "#ffffff") : "#ffffff"));
  const label = (isHeal ? "+" : (isPartyVictim ? "-" : "")) + Math.round(slot.amount).toLocaleString("en-US") + (isCrit ? "!" : "");
  const countTag = slot.count > 1 ? " ×" + slot.count : "";

  const g = slot.ctx;
  g.clearRect(0, 0, 256, 96);
  const fam = getComputedStyle(document.body).fontFamily;
  const yNum = hasSpell ? 60 : 48;
  g.textAlign = "center";
  g.textBaseline = "middle";

  if (hasSpell) {
    g.font = "700 18px " + fam;
    g.lineWidth = 5;
    g.strokeStyle = "rgba(8, 11, 18, 0.96)";
    g.strokeText(slot.spellLabel, 128, 22);
    g.fillStyle = "#fca5a5";
    g.fillText(slot.spellLabel, 128, 22);
  }

  g.font = (isCrit ? "900 56px " : "800 44px ") + fam;
  const mainW = g.measureText(label).width;
  const cx = countTag ? 128 - 14 : 128;

  g.lineWidth = isCrit ? 9 : 7;
  g.lineJoin = "round";
  g.strokeStyle = "rgba(8, 11, 18, 0.96)";
  g.strokeText(label, cx, yNum);
  g.fillStyle = color;
  g.fillText(label, cx, yNum);

  if (countTag) {
    g.font = "700 24px " + fam;
    g.textAlign = "left";
    g.lineWidth = 6;
    g.strokeStyle = "rgba(8, 11, 18, 0.96)";
    const tx = cx + mainW * 0.5 + 3;
    g.strokeText(countTag, tx, yNum + 6);
    g.fillStyle = "#e6b450";
    g.fillText(countTag, tx, yNum + 6);
  }
  slot.tex.needsUpdate = true;
}

function spawnFCTBatch(events) {
  if (!events || !events.length || state.numbersMode === "off") return;
  const items = Core.planFCTBatch(events, state.unitsById, fctMedian, state.numbersMode);
  if (!items.length) return;
  const nowMs = performance.now();

  for (let i = 0; i < items.length; i++) {
    const it = items[i];
    const unit = it.unit;
    if (!unit) continue;

    // 1) Merge into a very recent active slot ONLY within a strict 400ms event-time window (never reset bornMs/age).
    let merged = null;
    for (let j = 0; j < fctPool.length; j++) {
      const s = fctPool[j];
      if (s.active && s.mergeKey === it.mergeKey && s.count < 8
          && Math.abs(it.t - s.firstEventT) <= 400 && (nowMs - s.bornMs) <= 420) {
        merged = s;
        break;
      }
    }
    if (merged) {
      merged.amount += it.amount;
      merged.count += it.count;
      merged.crit = merged.crit || it.crit;
      if (it.spellLabel) merged.spellLabel = it.spellLabel;
      if (it.school) merged.school = it.school;
      merged.dur = 1.2;
      merged.baseScale = Math.max(merged.baseScale, it.relScale);
      drawFCTSlot(merged);
      continue;
    }

    // 2) Enforce max 3 live numbers per unit (.design-spec.md §4).
    let unitCount = 0;
    let smallest = null;
    fctUsedLanes.fill(0);
    for (let j = 0; j < fctPool.length; j++) {
      const s = fctPool[j];
      if (!s.active || s.unitId !== it.unitId) continue;
      unitCount++;
      if (s.age < 0.75 && s.lane < 8) fctUsedLanes[s.lane] = 1;
      if (!smallest || ((s.crit ? 1 : 0) < (smallest.crit ? 1 : 0)) || (s.crit === smallest.crit && s.amount < smallest.amount)) {
        smallest = s;
      }
    }
    let slot = null;
    if (unitCount >= 3 && smallest) {
      if (smallest.crit && !it.crit && it.amount <= smallest.amount) continue;
      slot = smallest;
    } else {
      for (let j = 0; j < fctPool.length; j++) {
        if (!fctPool[j].active) { slot = fctPool[j]; break; }
      }
    }
    if (!slot) continue;

    const rec = markers.get(unit.id);
    const ox = rec ? rec.vis.x : 0, oz = rec ? rec.vis.z : 0;
    const top = rec ? Math.max(rec.top, rec.height || 0) : 2.2;
    let lane = 0;
    while (lane < 7 && fctUsedLanes[lane]) lane++;

    slot.active = true;
    slot.unitId = it.unitId;
    slot.mergeKey = it.mergeKey;
    slot.isHeal = it.isHeal;
    slot.isPartyVictim = it.isPartyVictim;
    slot.spellLabel = it.spellLabel || "";
    slot.amount = it.amount;
    slot.count = it.count;
    slot.crit = it.crit;
    slot.school = it.school;
    slot.bornMs = nowMs;
    slot.firstEventT = it.t;
    slot.lane = lane;
    slot.age = 0;
    slot.dur = 1.2;
    slot.baseScale = it.relScale;

    drawFCTSlot(slot);

    // Radial lane fan-out around unit center keeps dense melee pack numbers separated cleanly
    const ang = it.isHeal
      ? (-Math.PI * 0.72 - lane * 0.36)
      : (it.isPartyVictim ? (Math.PI * 0.65 + lane * 0.42) : (-0.35 + lane * 1.15));
    const radOut = 0.85 + (lane % 4) * 0.52;
    slot.x0 = unit.x + ox + Math.cos(ang) * radOut;
    slot.y0 = unit.y + top + 0.65 + lane * 0.72;
    slot.z0 = unit.z + oz + Math.sin(ang) * radOut;
    slot.vx = Math.cos(ang) * 0.85;
    slot.vy = it.crit ? 2.85 : 2.35;
    slot.sprite.position.set(slot.x0, slot.y0, slot.z0);
    slot.sprite.material.opacity = 1;
    slot.sprite.visible = true;
  }
}

function updateFCT(dt) {
  const h = canvas.clientHeight || 700;
  const perYard = h / (2 * Math.tan((camera.fov * Math.PI) / 360));
  for (let i = 0; i < fctPool.length; i++) {
    const s = fctPool[i];
    if (!s.active) continue;
    s.age += dt;
    if (s.age >= s.dur) {
      s.active = false;
      s.unitId = "";
      s.mergeKey = "";
      s.sprite.visible = false;
      continue;
    }
    const p = s.age / s.dur;
    s.sprite.position.set(s.x0 + s.vx * s.age, s.y0 + s.vy * s.age - 0.65 * s.age * s.age, s.z0);
    const pop = s.crit
      ? (p < 0.14 ? (0.65 + 0.72 * (p / 0.14)) : (p < 0.32 ? 1.37 - 0.37 * ((p - 0.14) / 0.18) : 1.0))
      : (p < 0.12 ? (0.80 + 0.22 * (p / 0.12)) : 1.0);
    const d = Math.max(1, camera.position.distanceTo(s.sprite.position));
    const ppy = perYard / d;
    const px = Math.max(58, Math.min(138, 4.4 * ppy)) * s.baseScale * pop;
    const w = px / ppy;
    s.sprite.scale.set(w, w * (96 / 256), 1);
    s.sprite.material.opacity = p > 0.62 ? Math.max(0, 1 - (p - 0.62) / 0.38) : 1;
  }
}

// 2) Cast target arcs + glowing travelling orb pool.
const arcPool = [];
for (let i = 0; i < ARC_POOL_SIZE; i++) {
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.BufferAttribute(new Float32Array((ARC_SEGS + 1) * 3), 3));
  const m = new THREE.LineBasicMaterial({ color: GOLD, transparent: true, opacity: 0.78 });
  const line = new THREE.Line(g, m);
  line.visible = false;
  line.renderOrder = 8;
  const orb = new THREE.Sprite(new THREE.SpriteMaterial({ map: orbMap(), color: GOLD, transparent: true, blending: THREE.AdditiveBlending, depthWrite: false }));
  orb.scale.set(0.65, 0.65, 1);
  orb.visible = false;
  orb.renderOrder = 9;
  fxGroup.add(line, orb);
  arcPool.push({ line, orb });
}

const castTargetCarrier = { target: "", x: 0, y: 0, z: 0, kind: "" };

function updateCastArcs(now) {
  let idx = 0;
  for (let i = 0; i < sceneUnitsArr.length; i++) {
    const m = sceneUnitsArr[i];
    if (idx >= ARC_POOL_SIZE) break;
    // Calm scene (§4): cast arcs ONLY for boss/elite spells, not routine party casts.
    if (!m.cast || m.dead || !m.cast.target || (m.rank !== "boss" && m.rank !== "elite")) continue;
    castTargetCarrier.target = m.cast.target;
    castTargetCarrier.x = m.x; castTargetCarrier.y = m.y; castTargetCarrier.z = m.z;
    castTargetCarrier.kind = m.kind;
    const t = Core.resolveTarget(castTargetCarrier, sceneUnitsArr, state.unitsById);
    if (!t) continue;
    const sm = markers.get(m.id), tm = markers.get(t.id);
    const sx = m.x + (sm ? sm.vis.x : 0), sy = m.y + 1.35, sz = m.z + (sm ? sm.vis.z : 0);
    const tx = t.x + (tm ? tm.vis.x : 0), ty = t.y + 1.25, tz = t.z + (tm ? tm.vis.z : 0);
    const dist = Math.hypot(tx - sx, tz - sz);
    const mx = (sx + tx) * 0.5, my = Math.max(sy, ty) + Math.min(4.2, 1.0 + dist * 0.14), mz = (sz + tz) * 0.5;
    const slot = arcPool[idx++];
    const pos = slot.line.geometry.attributes.position;
    for (let k = 0; k <= ARC_SEGS; k++) {
      const u = k / ARC_SEGS, inv = 1 - u;
      pos.setXYZ(
        k,
        inv * inv * sx + 2 * inv * u * mx + u * u * tx,
        inv * inv * sy + 2 * inv * u * my + u * u * ty,
        inv * inv * sz + 2 * inv * u * mz + u * u * tz,
      );
    }
    pos.needsUpdate = true;
    slot.line.geometry.computeBoundingSphere();
    const col = Core.schoolColor(m.cast.school, GOLD);
    slot.line.material.color.set(col);
    slot.line.visible = true;

    const prog = Core.castProgress(m.cast, Date.now(), state.lastFrameEpochMs);
    const u = m.cast.channel ? ((now * 0.0014) % 1) : prog;
    const inv = 1 - u;
    slot.orb.position.set(
      inv * inv * sx + 2 * inv * u * mx + u * u * tx,
      inv * inv * sy + 2 * inv * u * my + u * u * ty,
      inv * inv * sz + 2 * inv * u * mz + u * u * tz,
    );
    slot.orb.material.color.set(col);
    const orbS = 0.55 + 0.25 * Math.sin(now * 0.012);
    slot.orb.scale.set(orbS, orbS, 1);
    slot.orb.visible = true;
  }
  for (let i = idx; i < ARC_POOL_SIZE; i++) {
    arcPool[i].line.visible = false;
    arcPool[i].orb.visible = false;
  }
}

// 3) Boss / unit cast ground shape decals (cone, back-cone, line) with progress fill.
const shapePool = [];
for (let i = 0; i < SHAPE_POOL_SIZE; i++) {
  const maxVerts = (CONE_SEGS + 2) * 3; // enough for both cone fan and line quad
  const bgGeo = new THREE.BufferGeometry();
  bgGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(maxVerts * 3), 3));
  const fillGeo = new THREE.BufferGeometry();
  fillGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(maxVerts * 3), 3));
  const outGeo = new THREE.BufferGeometry();
  outGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array((CONE_SEGS + 4) * 3), 3));
  const bgMat = new THREE.MeshBasicMaterial({ color: 0xef4444, transparent: true, opacity: 0.16, depthWrite: false, side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2 });
  const fillMat = new THREE.MeshBasicMaterial({ color: 0xff3b30, transparent: true, opacity: 0.42, depthWrite: false, side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -3, polygonOffsetUnits: -3 });
  const outMat = new THREE.LineBasicMaterial({ color: 0xff6b6b, transparent: true, opacity: 0.85 });
  const bgMesh = new THREE.Mesh(bgGeo, bgMat);
  const fillMesh = new THREE.Mesh(fillGeo, fillMat);
  const outline = new THREE.LineLoop(outGeo, outMat);
  bgMesh.renderOrder = 3;
  fillMesh.renderOrder = 4;
  outline.renderOrder = 5;
  const group = new THREE.Group();
  group.add(bgMesh, fillMesh, outline);
  group.visible = false;
  fxGroup.add(group);
  shapePool.push({ group, bgMesh, fillMesh, outline });
}

function writeConeVerts(posAttr, outAttr, x, y, z, yaw, len, angleRad, writeOutline) {
  const half = angleRad * 0.5;
  let vi = 0;
  for (let i = 0; i < CONE_SEGS; i++) {
    const a0 = yaw - half + (i / CONE_SEGS) * angleRad;
    const a1 = yaw - half + ((i + 1) / CONE_SEGS) * angleRad;
    posAttr.setXYZ(vi++, x, y, z);
    posAttr.setXYZ(vi++, x + Math.cos(a0) * len, y, z - Math.sin(a0) * len);
    posAttr.setXYZ(vi++, x + Math.cos(a1) * len, y, z - Math.sin(a1) * len);
  }
  posAttr.needsUpdate = true;
  if (writeOutline) {
    let oi = 0;
    outAttr.setXYZ(oi++, x, y + 0.01, z);
    for (let i = 0; i <= CONE_SEGS; i++) {
      const a = yaw - half + (i / CONE_SEGS) * angleRad;
      outAttr.setXYZ(oi++, x + Math.cos(a) * len, y + 0.01, z - Math.sin(a) * len);
    }
    outAttr.needsUpdate = true;
    return { tris: CONE_SEGS * 3, outVerts: CONE_SEGS + 2 };
  }
  return { tris: CONE_SEGS * 3 };
}

function writeLineVerts(posAttr, outAttr, x, y, z, yaw, len, width, writeOutline) {
  const fx = Math.cos(yaw), fz = -Math.sin(yaw);
  const rx = -fz * width * 0.5, rz = fx * width * 0.5;
  const ex = x + fx * len, ez = z + fz * len;
  const p0x = x - rx, p0z = z - rz;
  const p1x = x + rx, p1z = z + rz;
  const p2x = ex + rx, p2z = ez + rz;
  const p3x = ex - rx, p3z = ez - rz;
  posAttr.setXYZ(0, p0x, y, p0z); posAttr.setXYZ(1, p1x, y, p1z); posAttr.setXYZ(2, p2x, y, p2z);
  posAttr.setXYZ(3, p0x, y, p0z); posAttr.setXYZ(4, p2x, y, p2z); posAttr.setXYZ(5, p3x, y, p3z);
  posAttr.needsUpdate = true;
  if (writeOutline) {
    outAttr.setXYZ(0, p0x, y + 0.01, p0z);
    outAttr.setXYZ(1, p1x, y + 0.01, p1z);
    outAttr.setXYZ(2, p2x, y + 0.01, p2z);
    outAttr.setXYZ(3, p3x, y + 0.01, p3z);
    outAttr.needsUpdate = true;
    return { tris: 6, outVerts: 4 };
  }
  return { tris: 6 };
}

function writeCircleVerts(posAttr, outAttr, x, y, z, radius, fillFrac, writeOutline) {
  const r = Math.max(0.4, radius * fillFrac);
  let vi = 0;
  for (let i = 0; i < CONE_SEGS; i++) {
    const a0 = (i / CONE_SEGS) * Math.PI * 2;
    const a1 = ((i + 1) / CONE_SEGS) * Math.PI * 2;
    posAttr.setXYZ(vi++, x, y, z);
    posAttr.setXYZ(vi++, x + Math.cos(a0) * r, y, z - Math.sin(a0) * r);
    posAttr.setXYZ(vi++, x + Math.cos(a1) * r, y, z - Math.sin(a1) * r);
  }
  posAttr.needsUpdate = true;
  if (writeOutline) {
    let oi = 0;
    for (let i = 0; i <= CONE_SEGS; i++) {
      const a = (i / CONE_SEGS) * Math.PI * 2;
      outAttr.setXYZ(oi++, x + Math.cos(a) * radius, y + 0.015, z - Math.sin(a) * radius);
    }
    outAttr.needsUpdate = true;
    return { tris: CONE_SEGS * 3, outVerts: CONE_SEGS + 1 };
  }
  return { tris: CONE_SEGS * 3 };
}

function updateShapes(now) {
  let idx = 0;
  for (const m of state.unitsById.values()) {
    if (idx >= SHAPE_POOL_SIZE) break;
    if (!m.shape || m.dead) continue;
    const sp = Core.shapeParams(m, m.shape);
    if (!sp) continue;
    const rec = markers.get(m.id);
    const y = (rec && rec.ring && rec.ring.floor ? rec.ring.floor.point.y : m.y) + 0.08;
    const prog = m.cast ? Core.castProgress(m.cast, Date.now(), state.lastFrameEpochMs) : (0.5 + 0.5 * Math.sin(now * 0.005));
    const fillLen = Math.max(0.4, sp.length * Math.max(0.04, prog));
    const slot = shapePool[idx++];
    const bgPos = slot.bgMesh.geometry.attributes.position;
    const fillPos = slot.fillMesh.geometry.attributes.position;
    const outPos = slot.outline.geometry.attributes.position;
    if (sp.k === "line") {
      const c1 = writeLineVerts(bgPos, outPos, sp.x, y, sp.z, sp.yaw, sp.length, sp.width, true);
      writeLineVerts(fillPos, outPos, sp.x, y + 0.01, sp.z, sp.yaw, fillLen, sp.width, false);
      slot.bgMesh.geometry.setDrawRange(0, c1.tris);
      slot.fillMesh.geometry.setDrawRange(0, c1.tris);
      slot.outline.geometry.setDrawRange(0, c1.outVerts);
    } else if (sp.k === "circle") {
      const c1 = writeCircleVerts(bgPos, outPos, sp.x, y, sp.z, sp.radius, 1, true);
      writeCircleVerts(fillPos, outPos, sp.x, y + 0.01, sp.z, sp.radius, Math.max(0.08, prog), false);
      slot.bgMesh.geometry.setDrawRange(0, c1.tris);
      slot.fillMesh.geometry.setDrawRange(0, c1.tris);
      slot.outline.geometry.setDrawRange(0, c1.outVerts);
    } else {
      const c1 = writeConeVerts(bgPos, outPos, sp.x, y, sp.z, sp.yaw, sp.length, sp.angleRad, true);
      writeConeVerts(fillPos, outPos, sp.x, y + 0.01, sp.z, sp.yaw, fillLen, sp.angleRad, false);
      slot.bgMesh.geometry.setDrawRange(0, c1.tris);
      slot.fillMesh.geometry.setDrawRange(0, c1.tris);
      slot.outline.geometry.setDrawRange(0, c1.outVerts);
    }
    slot.bgMesh.geometry.computeBoundingSphere();
    slot.fillMesh.geometry.computeBoundingSphere();
    slot.outline.geometry.computeBoundingSphere();
    slot.group.visible = true;
  }
  for (let i = idx; i < SHAPE_POOL_SIZE; i++) shapePool[i].group.visible = false;
}

// 4) Threat & target lines: one batched LineSegments draw call (red for hostile -> victim, thin class colour for party -> target).
const threatGeo = new THREE.BufferGeometry();
threatGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(THREAT_MAX_LINES * 6), 3));
threatGeo.setAttribute("color", new THREE.BufferAttribute(new Float32Array(THREAT_MAX_LINES * 6), 3));
threatGeo.setDrawRange(0, 0);
const threatLines = new THREE.LineSegments(threatGeo, new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.62 }));
lineGroup.add(threatLines);
const tmpColor = new THREE.Color();

function updateThreatLines() {
  const pos = threatGeo.attributes.position;
  const col = threatGeo.attributes.color;
  // Calm scene (§4): ONLY ONE permanent line (boss -> target) in crisp crimson (#c0394b).
  const boss = Core.pickBoss(sceneUnitsArr, state.selected);
  let count = 0;
  if (boss && !boss.dead && boss.target && (boss.rank === "boss" || boss.rank === "elite")) {
    const t = Core.resolveTarget(boss, sceneUnitsArr, state.unitsById);
    if (t && !t.dead && (t.kind === "agent" || t.kind === "party")) {
      const sm = markers.get(boss.id), tm = markers.get(t.id);
      const sx = boss.x + (sm ? sm.vis.x : 0), sz = boss.z + (sm ? sm.vis.z : 0);
      const tx = t.x + (tm ? tm.vis.x : 0), tz = t.z + (tm ? tm.vis.z : 0);
      pos.setXYZ(0, sx, boss.y + 0.62, sz);
      pos.setXYZ(1, tx, t.y + 0.45, tz);
      tmpColor.set("#c0394b");
      col.setXYZ(0, tmpColor.r, tmpColor.g, tmpColor.b);
      col.setXYZ(1, tmpColor.r, tmpColor.g, tmpColor.b);
      count = 1;
    }
  }
  pos.needsUpdate = true;
  col.needsUpdate = true;
  threatGeo.setDrawRange(0, count * 2);
  threatGeo.computeBoundingSphere();
}

// 5) Synthetic dungeon arena for ?demo=1 so ground decals, shadows, and raycasts have a rich stage.
let demoArenaGroup = null;
let demoArenaBpGroup = null;

function updateArenaLook() {
  const isBP = state.look === "blueprint";
  if (demoArenaGroup) {
    const stoneFloor = demoArenaGroup.getObjectByName("arena-stone");
    const bpArena = demoArenaGroup.getObjectByName("arena-bp");
    if (stoneFloor) stoneFloor.visible = !isBP;
    if (bpArena) bpArena.visible = isBP;
  }
}

function ensureDemoArena(show) {
  if (!show) {
    if (demoArenaGroup) {
      terrainGroup.remove(demoArenaGroup);
      disposeTree(demoArenaGroup);
      demoArenaGroup = null;
      demoArenaBpGroup = null;
    }
    return;
  }
  if (demoArenaGroup) { updateArenaLook(); return; }
  const g = new THREE.Group();
  g.name = "demo-arena";
  const stoneGroup = new THREE.Group();
  stoneGroup.name = "arena-stone";
  const c = document.createElement("canvas");
  c.width = c.height = 512;
  const ctx = c.getContext("2d");
  ctx.fillStyle = "#161b29";
  ctx.fillRect(0, 0, 512, 512);
  ctx.strokeStyle = "rgba(232, 196, 106, 0.14)";
  ctx.lineWidth = 2;
  for (let i = 0; i <= 512; i += 32) {
    ctx.beginPath(); ctx.moveTo(i, 0); ctx.lineTo(i, 512); ctx.stroke();
    ctx.beginPath(); ctx.moveTo(0, i); ctx.lineTo(512, i); ctx.stroke();
  }
  ctx.strokeStyle = "rgba(232, 196, 106, 0.28)";
  ctx.lineWidth = 4;
  ctx.beginPath(); ctx.arc(256, 256, 180, 0, Math.PI * 2); ctx.stroke();
  ctx.beginPath(); ctx.arc(256, 256, 85, 0, Math.PI * 2); ctx.stroke();
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  const floor = new THREE.Mesh(
    new THREE.CylinderGeometry(34, 35, 1, 48),
    new THREE.MeshStandardMaterial({ map: tex, roughness: 0.9, metalness: 0.08 }),
  );
  floor.position.y = -0.5;
  floor.receiveShadow = true;
  stoneGroup.add(floor);

  const pillarGeo = new THREE.CylinderGeometry(1.1, 1.35, 8, 8);
  const pillarMat = new THREE.MeshStandardMaterial({ color: 0x262c3f, roughness: 0.85, metalness: 0.1 });
  const rimMat = new THREE.MeshStandardMaterial({ color: 0x8a6d2f, roughness: 0.5, metalness: 0.4 });
  const rimGeo = new THREE.CylinderGeometry(1.4, 1.4, 0.45, 8);
  for (const [px, pz] of [[-18, -18], [18, -18], [-18, 18], [18, 18]]) {
    const p = new THREE.Mesh(pillarGeo, pillarMat);
    p.position.set(px, 4, pz);
    p.castShadow = true; p.receiveShadow = true;
    const base = new THREE.Mesh(rimGeo, rimMat);
    base.position.set(px, 0.22, pz);
    stoneGroup.add(p, base);
  }
  g.add(stoneGroup);

  const bpArena = new THREE.Group();
  bpArena.name = "arena-bp";
  const bpDisc = new THREE.Mesh(
    new THREE.CircleGeometry(34, 48),
    new THREE.MeshBasicMaterial({ color: 0x5ea9ff, transparent: true, opacity: 0.22, depthWrite: false, side: THREE.DoubleSide }),
  );
  bpDisc.rotation.x = -Math.PI / 2;
  bpDisc.position.y = 0.01;
  const bpRimPts = [];
  for (let i = 0; i <= 64; i++) {
    const a = (i / 64) * Math.PI * 2;
    bpRimPts.push(Math.cos(a) * 34, 0.04, Math.sin(a) * 34);
  }
  const bpRimGeo = new THREE.BufferGeometry();
  bpRimGeo.setAttribute("position", new THREE.Float32BufferAttribute(bpRimPts, 3));
  const bpRim = new THREE.Line(bpRimGeo, new THREE.LineBasicMaterial({ color: 0xfbbf24, transparent: true, opacity: 0.9 }));
  const bpInner = new THREE.Line(
    new THREE.RingGeometry(15.9, 16.05, 48).rotateX(-Math.PI / 2),
    new THREE.LineBasicMaterial({ color: 0x9bd3ff, transparent: true, opacity: 0.55 }),
  );
  bpInner.position.y = 0.03;
  bpArena.add(bpDisc, bpRim, bpInner);
  g.add(bpArena);

  terrainGroup.add(g);
  demoArenaGroup = g;
  demoArenaBpGroup = bpArena;
  updateArenaLook();
}

// 6) Live Run Route overlay: past grey path, current bold gold leg with flowing arrows, future dashed gold, and step pins.
const routeState = {
  key: "",
  activeFrom: null,
  activeTo: null,
  arrows: [],
  arrowTex: null,
  mats: [],
  currentPin: null,
  currentBaseScale: null,
};

function arrowSpriteTex() {
  if (routeState.arrowTex) return routeState.arrowTex;
  const c = document.createElement("canvas");
  c.width = c.height = 64;
  const g = c.getContext("2d");
  g.fillStyle = "#fde68a";
  g.strokeStyle = "#0b1a33";
  g.lineWidth = 4;
  g.beginPath();
  g.moveTo(32, 8); g.lineTo(54, 48); g.lineTo(32, 36); g.lineTo(10, 48); g.closePath();
  g.stroke();
  g.fill();
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  routeState.arrowTex = tex;
  return tex;
}

function makePinTexture(step, mode) {
  const isBoss = step.k === "boss";
  const W = isBoss ? 320 : 128, H = isBoss ? 128 : 96;
  const c = document.createElement("canvas");
  c.width = W; c.height = H;
  const g = c.getContext("2d");
  const skipped = !!step.sk;
  const borderCol = skipped ? "#64748b" : (mode === "done" ? "#94a3b8" : (mode === "current" ? "#fbbf24" : "#93c5fd"));
  const fillCol = skipped ? "rgba(15, 23, 42, 0.72)" : (isBoss ? "rgba(32, 18, 12, 0.94)" : "rgba(10, 22, 46, 0.92)");

  const cy = isBoss ? 44 : 48, cx = W / 2, rad = isBoss ? 30 : 28;
  g.save();
  if (skipped) g.globalAlpha = 0.55;
  g.fillStyle = fillCol;
  g.strokeStyle = borderCol;
  g.lineWidth = mode === "current" ? 6 : 4;
  g.beginPath(); g.arc(cx, cy, rad, 0, Math.PI * 2); g.fill(); g.stroke();

  g.textAlign = "center";
  g.textBaseline = "middle";
  if (isBoss) {
    // Skull glyph inside boss pin + gold label below
    g.fillStyle = borderCol;
    g.font = "800 28px " + getComputedStyle(document.body).fontFamily;
    g.fillText("☠", cx, cy + 2);
    if (step.n) {
      g.font = "700 22px " + getComputedStyle(document.body).fontFamily;
      const lbl = Core.cleanText(step.n, 24);
      g.lineWidth = 6;
      g.strokeStyle = "rgba(6, 12, 26, 0.96)";
      g.strokeText(lbl, cx, 102);
      g.fillStyle = skipped ? "#94a3b8" : "#fff3cc";
      g.fillText(lbl, cx, 102);
    }
  } else if (step.k === "loot" || step.k === "open") {
    g.fillStyle = borderCol;
    g.font = "700 26px " + getComputedStyle(document.body).fontFamily;
    g.fillText(step.k === "loot" ? "◆" : "⚿", cx, cy + 1);
  } else {
    g.fillStyle = mode === "current" ? "#fff3cc" : borderCol;
    g.font = "800 26px " + getComputedStyle(document.body).fontFamily;
    g.fillText(String(step.i), cx, cy + 1);
  }

  if (skipped) {
    g.strokeStyle = "#f87171";
    g.lineWidth = 4;
    g.beginPath();
    g.moveTo(cx - rad - 4, cy);
    g.lineTo(cx + rad + 4, cy);
    g.stroke();
  }
  g.restore();
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  return { tex, isBoss };
}

function snapRunY(wx, wz, refY) {
  const targets = tileGroup.children.length ? tileGroup.children : vmapGroup.children;
  if (targets.length) {
    floorOrigin.set(wx, (refY || 0) + 12, wz);
    floorRay.set(floorOrigin, floorDir);
    floorRay.far = 48;
    floorHits.length = 0;
    floorRay.intersectObjects(targets, true, floorHits);
    let bestY = refY || 0, bestD = Infinity;
    for (let i = 0; i < floorHits.length; i++) {
      const h = floorHits[i];
      if (h.face) scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
      else scratchFloorNorm.copy(WORLD_UP);
      if (scratchFloorNorm.y < 0.25) continue;
      const d = Math.abs(h.point.y - (refY || 0));
      if (d < bestD) { bestD = d; bestY = h.point.y; }
    }
    if (bestD < Infinity) return bestY;
  }
  return refY || 0;
}

function clearRunRoute() {
  while (routeGroup.children.length) {
    const ch = routeGroup.children[0];
    routeGroup.remove(ch);
    if (ch.geometry) ch.geometry.dispose();
    if (ch.material) {
      if (ch.material.map && ch.material.map !== routeState.arrowTex) ch.material.map.dispose();
      ch.material.dispose();
    }
  }
  routeState.key = "";
  routeState.activeFrom = null;
  routeState.activeTo = null;
  routeState.arrows = [];
  routeState.mats = [];
  routeState.currentPin = null;
  routeState.currentBaseScale = null;
}

function updateRunRoute(run) {
  if (!run || !run.plan_steps || !run.plan_steps.length) {
    if (routeState.key) clearRunRoute();
    return;
  }
  const key = run.plan + "|" + run.step + "|" + run.state + "|" + run.plan_steps.length + "|" + (state.sceneKey || "") + "|" + state.navTiles.size;
  if (routeState.key === key) return;
  clearRunRoute();
  routeState.key = key;

  const refY = state.focusSet ? state.focus.y - 1.5 : (state.scene ? state.scene.low : 0);
  const pts = run.plan_steps.map((s) => ({
    s,
    x: s.wx,
    y: snapRunY(s.wx, s.wz, refY),
    z: s.wz,
  }));

  const pastPts = [], futurePts = [];
  let activeSeg = null;
  for (let idx = 0; idx < pts.length; idx++) {
    const cur = pts[idx];
    if (idx > 0) {
      const prev = pts[idx - 1];
      if (cur.s.i < run.step) {
        pastPts.push(prev.x, prev.y + 0.14, prev.z, cur.x, cur.y + 0.14, cur.z);
      } else if (cur.s.i === run.step) {
        activeSeg = [prev, cur];
      } else {
        futurePts.push(prev.x, prev.y + 0.14, prev.z, cur.x, cur.y + 0.14, cur.z);
      }
    }
  }
  if (!activeSeg) {
    const curIdx = pts.findIndex((p) => p.s.i === run.step);
    if (curIdx > 0) activeSeg = [pts[curIdx - 1], pts[curIdx]];
  }

  if (pastPts.length) {
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(pastPts, 3));
    const l = new THREE.LineSegments(g, new THREE.LineBasicMaterial({ color: 0x7c8ea6, transparent: true, opacity: 0.62 }));
    l.renderOrder = 3;
    routeGroup.add(l);
  }
  if (futurePts.length) {
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.Float32BufferAttribute(futurePts, 3));
    const fm = new THREE.LineDashedMaterial({ color: 0xe6b450, dashSize: 1.2, gapSize: 0.75, transparent: true, opacity: 0.65 });
    const l = new THREE.LineSegments(g, fm);
    l.computeLineDistances();
    l.renderOrder = 3;
    routeGroup.add(l);
    routeState.mats.push({ mat: fm, base: 0.65 });
  }

  // Active leg: bold gold line + animated flow chevrons from party centroid (fallback previous step) -> active step
  const curTarget = pts.find((p) => p.s.i === run.step) || (activeSeg && activeSeg[1]);
  if (curTarget) {
    let fx = activeSeg ? activeSeg[0].x : curTarget.x;
    let fy = activeSeg ? activeSeg[0].y : curTarget.y;
    let fz = activeSeg ? activeSeg[0].z : curTarget.z;
    let pn = 0, px = 0, py = 0, pz = 0;
    for (let i = 0; i < sceneUnitsArr.length; i++) {
      const u = sceneUnitsArr[i];
      if (!u.dead && (u.kind === "agent" || u.kind === "party")) { px += u.x; py += u.y; pz += u.z; pn++; }
    }
    if (pn > 0) { fx = px / pn; fy = py / pn; fz = pz / pn; }

    const ag = new THREE.BufferGeometry();
    ag.setAttribute("position", new THREE.Float32BufferAttribute([fx, fy + 0.18, fz, curTarget.x, curTarget.y + 0.18, curTarget.z], 3));
    const am = new THREE.LineDashedMaterial({ color: 0xe6b450, dashSize: 1.4, gapSize: 0.7, transparent: true, opacity: 0.92 });
    const al = new THREE.Line(ag, am);
    al.computeLineDistances();
    al.renderOrder = 4;
    routeGroup.add(al);
    routeState.mats.push({ mat: am, base: 0.92 });

    routeState.activeFrom = { x: fx, y: fy + 0.32, z: fz };
    routeState.activeTo = { x: curTarget.x, y: curTarget.y + 0.32, z: curTarget.z };
    const aTex = arrowSpriteTex();
    const angle = Math.atan2(curTarget.z - fz, curTarget.x - fx);
    for (let k = 0; k < 3; k++) {
      const sp = new THREE.Sprite(new THREE.SpriteMaterial({ map: aTex, transparent: true, depthTest: false, opacity: 0.9 }));
      sp.scale.set(1.05, 1.05, 1);
      sp.material.rotation = -angle + Math.PI * 0.5;
      sp.renderOrder = 6;
      routeGroup.add(sp);
      routeState.arrows.push({ sp, phase: k / 3 });
    }
  }

  // Ground pins & subtle pull rings
  for (const p of pts) {
    const s = p.s;
    const mode = s.i < run.step ? "done" : (s.i === run.step ? "current" : "future");
    if (s.r > 0 && !s.sk) {
      const rg = new THREE.RingGeometry(Math.max(0.2, s.r - 0.16), s.r, 32);
      rg.rotateX(-Math.PI / 2);
      const baseOp = mode === "current" ? 0.28 : 0.14;
      const rm = new THREE.MeshBasicMaterial({
        color: mode === "current" ? 0xe6b450 : (s.k === "boss" ? 0xc0394b : 0x60a5fa),
        transparent: true, opacity: baseOp, depthWrite: false, side: THREE.DoubleSide,
      });
      const rMesh = new THREE.Mesh(rg, rm);
      rMesh.position.set(p.x, p.y + 0.08, p.z);
      rMesh.renderOrder = 2;
      routeGroup.add(rMesh);
      routeState.mats.push({ mat: rm, base: baseOp });
    }
    if (s.k === "move" && mode === "done") continue;
    const nearBoss = s.k === "boss" && sceneUnitsArr.some((u) => !u.dead && u.rank === "boss" && Math.hypot(u.x - p.x, u.z - p.z) < 4);
    const built = makePinTexture(nearBoss ? Object.assign({}, s, { n: "" }) : s, mode);
    const spOp = s.sk ? 0.55 : 0.95;
    const sp = new THREE.Sprite(new THREE.SpriteMaterial({ map: built.tex, transparent: true, depthTest: false, opacity: spOp }));
    const sx = built.isBoss && !nearBoss ? 5.2 : (built.isBoss ? 2.2 : 1.9);
    const sy = built.isBoss && !nearBoss ? 2.08 : (built.isBoss ? 0.95 : 1.42);
    sp.scale.set(sx, sy, 1);
    sp.position.set(nearBoss ? p.x + 2.2 : p.x, p.y + (nearBoss ? 0.85 : (built.isBoss ? 1.5 : 1.0)), nearBoss ? p.z + 2.0 : p.z);
    sp.renderOrder = nearBoss ? 5 : 8;
    routeGroup.add(sp);
    routeState.mats.push({ mat: sp.material, base: spOp });
    if (mode === "current") {
      routeState.currentPin = sp;
      routeState.currentBaseScale = { x: sx, y: sy };
    }
  }
}

function tickRouteArrows(now) {
  const inCombat = !!(state.answer && state.answer.fight && state.answer.fight.state === "combat");
  const combatMult = inCombat ? 0.5 : 1.0;
  for (let i = 0; i < routeState.mats.length; i++) {
    const it = routeState.mats[i];
    it.mat.opacity = it.base * combatMult;
  }
  if (routeState.currentPin && routeState.currentBaseScale) {
    const pulse = 1 + 0.08 * Math.sin(now * 0.0025);
    routeState.currentPin.scale.set(routeState.currentBaseScale.x * pulse, routeState.currentBaseScale.y * pulse, 1);
  }
  if (!routeState.arrows.length || !routeState.activeFrom || !routeState.activeTo) return;
  const a = routeState.activeFrom, b = routeState.activeTo;
  const dist = Math.hypot(b.x - a.x, b.z - a.z);
  const show = dist > 1.2;
  for (let i = 0; i < routeState.arrows.length; i++) {
    const item = routeState.arrows[i];
    item.sp.visible = show;
    if (!show) continue;
    const u = ((now * 0.00055) + item.phase) % 1;
    item.sp.position.set(a.x + (b.x - a.x) * u, a.y + (b.y - a.y) * u, a.z + (b.z - a.z) * u);
    item.sp.material.opacity = Math.sin(u * Math.PI) * 0.9 * combatMult;
  }
}

// Calm scene (§4): show target line ONLY while hovering or inspecting a clicked unit.
function drawTargetLine(units, selected) {
  const focusId = state.hover || state.popoverUnitId;
  const src = focusId ? (units || []).find((u) => String(u.id) === String(focusId)) : null;
  const target = src ? Core.resolveTarget(src, units, state.unitsById) : null;
  if (!src || !target) { targetLine.visible = false; return; }
  targetLine.material.color.set(src.kind === "hostile" ? "#c0394b" : "#e6b450");
  const sm = markers.get(src.id), tm = markers.get(target.id);
  const sx = src.x + (sm ? sm.vis.x : 0), sz = src.z + (sm ? sm.vis.z : 0);
  const tx = target.x + (tm ? tm.vis.x : 0), tz = target.z + (tm ? tm.vis.z : 0);
  const p = targetLine.geometry.attributes.position;
  p.setXYZ(0, sx, src.y + 0.5, sz);
  p.setXYZ(1, tx, target.y + 0.5, tz);
  p.needsUpdate = true;
  targetLine.geometry.computeBoundingSphere();
  targetLine.computeLineDistances();
  targetLine.visible = true;
}

function drawPath(path) {
  if (!path || path.length < 2) { pathLine.visible = false; return; }
  const pts = new Float32Array(path.length * 3);
  path.forEach((p, i) => {
    const q = Core.worldPos(p[0], p[1], p[2]);
    pts[i * 3] = q.x; pts[i * 3 + 1] = q.y + 0.35; pts[i * 3 + 2] = q.z;
  });
  pathLine.geometry.dispose();
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.BufferAttribute(pts, 3));
  pathLine.geometry = g;
  pathLine.visible = true;
}

// ---------------------------------------------------------------- camera

// Three cameras over the same scene: third person behind the selected unit, free fly (WASD, mouse look), and
// top-down. The selected unit is the follow target; click one or press Tab to change it.
const CAMERA_MODES = {
  overlook: { radius: OVERLOOK_RADIUS, phi: OVERLOOK_PHI },
  third: { radius: 9, phi: 0.95 },
  top: { radius: 70, phi: TOP_PHI },
  free: { speed: 40 },
};
let cameraMode = "overlook";
state.camera = "overlook";
state.selected = "";
state.unitsById = new Map();
state.flyPos = new THREE.Vector3();
state.flySpeed = CAMERA_MODES.free.speed;
state.freeYaw = 0;
state.freePitch = 0;

const camScratchDir = new THREE.Vector3();
const camScratchFocus = new THREE.Vector3();
const camScratchClipDir = new THREE.Vector3();
const camScratchWant = new THREE.Vector3();
const camScratchSun = new THREE.Vector3(-30, 80, 40);
const camScratchSunPos = new THREE.Vector3();
const camScratchFwd = new THREE.Vector3();
const camScratchRight = new THREE.Vector3();
const camScratchMove = new THREE.Vector3();
const camScratchUnitProj = new THREE.Vector3();
const camHitBuf = [];
const autoFrameOffset = (u) => {
  const rec = markers.get(u.id);
  return rec ? rec.vis : null;
};

function setCameraMode(mode) {
  const next = CAMERA_MODES[mode] ? mode : "third";
  if (cameraMode === next) return;
  const old = CAMERA_MODES[cameraMode];
  if (cameraMode === "free") old.speed = state.flySpeed;
  else { old.radius = cam.radius; old.phi = cam.phi; }
  cameraMode = next;
  state.camera = next;
  const cfg = CAMERA_MODES[next];
  if (next === "free") {
    state.flySpeed = cfg.speed;
    state.flyPos.copy(camera.position);
    state.focus.copy(state.flyPos);
    state.focusSet = true;
    camera.getWorldDirection(camScratchDir);
    state.freePitch = Math.asin(Math.max(-1, Math.min(1, camScratchDir.y)));
    state.freeYaw = Math.atan2(-camScratchDir.x, -camScratchDir.z);
  } else {
    cam.radius = cfg.radius;
    cam.phi = cfg.phi;
  }
  $("camera").value = next;
}

// Critically damped scalar spring (zero overshoot, smooth ~1.4-1.6 s transition)
const camVel = { fx: 0, fy: 0, fz: 0, tx: 0, ty: 0, tz: 0, r: 0 };
function dampScalar(cur, target, vel, key, smoothTime, dt) {
  const stepDt = Math.min(0.1, Math.max(0.001, dt || 0.016));
  const omega = 2 / Math.max(0.05, smoothTime);
  const x = omega * stepDt;
  const exp = 1 / (1 + x + 0.48 * x * x + 0.235 * x * x * x);
  const change = cur - target;
  const temp = (vel[key] + omega * change) * stepDt;
  vel[key] = (vel[key] - omega * temp) * exp;
  return target + (change + temp) * exp;
}

function resetCamVel() {
  camVel.fx = camVel.fy = camVel.fz = camVel.tx = camVel.ty = camVel.tz = camVel.r = 0;
}

// updateCamera pulls the focus to the party+engaged pull (when followMode === "party") or the chosen unit
// (when followMode === "unit", or in third-person/top-down). Esc / unchecking Follow gives free orbit.
function updateCamera(dt) {
  if (state.camera === "free") return;
  const follow = $("follow").checked;
  if (state.camera === "overlook") {
    if (follow) {
      if (state.followMode === "unit") {
        const unit = selectedModel();
        if (unit) {
          const rec = markers.get(unit.id);
          const ox = rec ? rec.vis.x : 0, oz = rec ? rec.vis.z : 0;
          camScratchFocus.set(unit.x + ox, unit.y + 1.6, unit.z + oz);
          if (!state.focusSet) { state.focus.copy(camScratchFocus); cam.target.copy(camScratchFocus); resetCamVel(); }
          else state.focus.lerp(camScratchFocus, Math.min(1, dt * 6));
          state.focusSet = true;
        }
      } else {
        const frame = Core.computeAutoFrame(sceneUnitsArr, autoFrameOffset);
        if (frame) {
          camScratchFocus.set(frame.focus.x, frame.focus.y, frame.focus.z);
          const wantR = Math.max(25, Math.min(60, frame.radius));
          if (!state.focusSet) {
            state.focus.copy(camScratchFocus);
            cam.target.copy(camScratchFocus);
            resetCamVel();
            if (performance.now() - state.lastZoom > 2500) cam.radius = wantR;
          } else {
            state.focus.x = dampScalar(state.focus.x, camScratchFocus.x, camVel, "fx", 1.45, dt);
            state.focus.y = dampScalar(state.focus.y, camScratchFocus.y, camVel, "fy", 1.45, dt);
            state.focus.z = dampScalar(state.focus.z, camScratchFocus.z, camVel, "fz", 1.45, dt);
            if (performance.now() - state.lastZoom > 2500) {
              cam.radius = Math.min(60, dampScalar(cam.radius, wantR, camVel, "r", 1.55, dt));
            }
          }
          state.focusSet = true;
        }
      }
    }
    cam.target.x = dampScalar(cam.target.x, state.focus.x, camVel, "tx", 0.35, dt);
    cam.target.y = dampScalar(cam.target.y, state.focus.y, camVel, "ty", 0.35, dt);
    cam.target.z = dampScalar(cam.target.z, state.focus.z, camVel, "tz", 0.35, dt);
    return;
  }
  const unit = selectedModel();
  if (unit && follow) {
    const rec = markers.get(unit.id);
    const ox = rec ? rec.vis.x : 0, oz = rec ? rec.vis.z : 0;
    camScratchFocus.set(unit.x + ox, unit.y + 1.6, unit.z + oz);
    if (!state.focusSet) { state.focus.copy(camScratchFocus); cam.target.copy(camScratchFocus); resetCamVel(); }
    else state.focus.lerp(camScratchFocus, Math.min(1, dt * 10));
    state.focusSet = true;
  }
  cam.target.lerp(state.focus, Math.min(1, dt * 12));
}

const cameraRay = new THREE.Raycaster();
let cameraRayTick = 0;

// clipThirdCamera pulls the camera in when the terrain or a wall is between the unit and where the orbit put it, so
// a dungeon corner does not hide the party. It runs every few frames: the ray is cheap but not free.
function clipThirdCamera(target, want) {
  if ((cameraRayTick++ & 3) !== 0) return;
  camScratchClipDir.subVectors(want, target);
  const dist = camScratchClipDir.length();
  if (dist < 0.5) return;
  camScratchClipDir.divideScalar(dist);
  cameraRay.set(target, camScratchClipDir);
  cameraRay.far = dist;
  camHitBuf.length = 0;
  cameraRay.intersectObjects([terrainGroup, propGroup, wallGroup, vmapGroup], true, camHitBuf);
  if (camHitBuf.length) want.copy(target).addScaledVector(camScratchClipDir, Math.max(0.8, camHitBuf[0].distance - 0.4));
}

// updateSun keeps the shadow frustum around the focus: a 140-yard ortho box follows the party, so the soft shadows
// stay sharp where the camera looks instead of stretching over the whole map.
function updateSun() {
  sun.target.position.copy(state.focus);
  camScratchSunPos.copy(state.focus).add(camScratchSun);
  sun.position.copy(camScratchSunPos);
  sun.target.updateMatrixWorld();
}

function placeCamera(dt) {
  wmoClip.constant = state.focus.y + 6;
  vmapClip.constant = state.partyMedianY + 6;
  if (state.camera === "free") {
    placeFreeCamera(dt);
    return;
  }
  const unit = selectedModel();
  let theta = cam.theta;
  if (state.camera === "third" && unit) theta = Core.thirdPersonYaw(unit.facing) + cam.yawOffset;
  const r = cam.radius, sp = Math.sin(cam.phi), cp = Math.cos(cam.phi);
  camScratchWant.set(
    cam.target.x + r * sp * Math.cos(theta),
    cam.target.y + r * cp,
    cam.target.z + r * sp * Math.sin(theta),
  );
  if (state.camera === "third") clipThirdCamera(cam.target, camScratchWant);
  camera.position.copy(camScratchWant);
  camera.lookAt(cam.target);
}

function placeFreeCamera(dt) {
  const cosP = Math.cos(state.freePitch);
  camScratchFwd.set(-Math.sin(state.freeYaw) * cosP, Math.sin(state.freePitch), -Math.cos(state.freeYaw) * cosP);
  camScratchRight.set(Math.cos(state.freeYaw), 0, -Math.sin(state.freeYaw));
  camScratchMove.set(0, 0, 0);
  const k = state.keys;
  if (k.has("w")) camScratchMove.add(camScratchFwd);
  if (k.has("s")) camScratchMove.sub(camScratchFwd);
  if (k.has("d")) camScratchMove.add(camScratchRight);
  if (k.has("a")) camScratchMove.sub(camScratchRight);
  if (k.has("e")) camScratchMove.y += 1;
  if (k.has("q")) camScratchMove.y -= 1;
  if (camScratchMove.lengthSq() > 0) {
    state.flyPos.addScaledVector(camScratchMove.normalize(), state.flySpeed * (k.has("shift") ? 4 : 1) * dt);
    state.focus.copy(state.flyPos);
    state.focusSet = true;
  }
  camera.position.copy(state.flyPos);
  camera.rotation.set(state.freePitch, state.freeYaw, 0, "YXZ");
}

// pickUnit selects the unit nearest a click on screen: projecting every marker is cheaper and steadier than
// raycasting sprites, and it works for a unit whose model is only a figure.
function unitAt(e) {
  const rect = canvas.getBoundingClientRect();
  const x = e.clientX - rect.left, y = e.clientY - rect.top;
  let best = null, bestD = 44;
  camera.updateMatrixWorld();
  for (const u of state.unitsById.values()) {
    const rec = markers.get(u.id);
    const ox = rec ? rec.vis.x : 0, oz = rec ? rec.vis.z : 0, top = rec ? Math.max(rec.top, rec.height || 0) : 1.6;
    camScratchUnitProj.set(u.x + ox, u.y + top * 0.55, u.z + oz).project(camera);
    if (camScratchUnitProj.z < -1 || camScratchUnitProj.z > 1) continue;
    const sx = (camScratchUnitProj.x * 0.5 + 0.5) * rect.width, sy = (-camScratchUnitProj.y * 0.5 + 0.5) * rect.height;
    const d = Math.hypot(sx - x, sy - y);
    if (d < bestD) { bestD = d; best = u.id; }
  }
  return best;
}

function pickUnit(e) {
  const id = unitAt(e);
  if (id) {
    selectUnit(id);
    state.popoverUnitId = id;
    state.followMode = "unit";
  } else {
    state.popoverUnitId = "";
  }
  refreshOverlay([...state.unitsById.values()], performance.now());
}

// ---------------------------------------------------------------- live and replay

async function getJSON(url, signal) {
  const r = await fetch(url, { cache: "no-store", signal });
  let j = null;
  try { j = await r.json(); } catch (_) { /* not JSON */ }
  if (!r.ok) {
    const err = new Error((j && (j.message || j.reason)) || ("HTTP " + r.status));
    err.status = r.status;
    throw err;
  }
  return j;
}

function refreshOverlay(units, nowMs) {
  const ans = state.answer || {};
  overlay.update(
    {
      demo: state.mode === "demo" || !!ans.demo,
      chat: ans.chat,
      events: ans.events,
      notes: ans.notes,
      meters: ans.meters,
      fight: ans.fight,
      run: ans.run,
      units,
    },
    state.selected,
    {
      nowMs: Date.now(),
      sampleMs: state.lastFrameEpochMs || Date.now(),
      nowEpochMs: Date.now(),
      logLines: eventStore.lines,
      bossTimeline: castTimeline.entries,
      fallbackFight: fightMeterTracker.snapshot(Date.now()),
      recapAgeMs: state.fightEndAtMs ? Math.max(0, Date.now() - state.fightEndAtMs) : 0,
      popoverUnitId: state.popoverUnitId,
    },
  );
}

function updateStatusPill(now) {
  const pill = $("statusPill");
  const txt = $("statusPillText");
  if (!pill || !txt) return;
  const st = Core.feedStatus(state.mode, state.answer && state.answer.state, state.lastFrameMs, now, state.mode === "demo", state.paused);
  pill.className = "v3d-pill v3d-pill-" + st.kind;
  txt.textContent = st.label;
  const stage = $("stage");
  if (stage) stage.classList.toggle("is-stale", st.kind === "stale");
}

function applyAnswer(raw) {
  const ans = Core.normalizeAnswer(raw);
  state.answer = ans;
  const now = performance.now();
  const epochNow = Date.now();
  const isDemo = state.mode === "demo" || ans.demo;
  const map = Core.answerMap(state.map, ans);
  if (!isDemo && map != null && map !== state.map) {
    state.map = map;
    state.sceneKey = "";
    removeMarkers();
    clearNavTiles();
    clearVmap();
    state.vmapMap = null;
    state.vmapGone = false;
    loadScene3D(map);
    loadVmap(map);
    loadScene(state.focus);
  }
  let units = [];
  let frameEvents = ans.events;
  if (ans.mode === "replay") {
    const at = Core.interpolate(ans.frames, state.timeline.t);
    units = at.units;
    drawPath(at.path);
    if (at.events && at.events.length) frameEvents = at.events;
    if (at.meters) ans.meters = at.meters;
    if (at.fight) ans.fight = at.fight;
    if (at.run) ans.run = at.run;
    state.lastFrameMs = now;
    state.lastFrameEpochMs = epochNow;
  } else {
    if (ans.state === "live") {
      liveInterp.push(ans.units, now);
      units = liveInterp.sample(now);
      state.lastFrameMs = now;
      state.lastFrameEpochMs = epochNow;
    } else {
      units = ans.units;
    }
    drawPath([]);
  }
  const fState = ans.fight ? ans.fight.state : "";
  if (fState === "kill" || fState === "wipe") {
    if (state.fightEndState !== fState) {
      state.fightEndState = fState;
      state.fightEndAtMs = epochNow;
    }
  } else {
    state.fightEndState = fState;
    state.fightEndAtMs = 0;
  }

  const agent = updateMarkers(units, 0.016);
  state.agentUnit = agent;
  if (agent && !state.focusSet) {
    state.focus.set(agent.x, agent.y + 2.2, agent.z);
    state.focusSet = true;
    if (!isDemo) loadScene(state.focus);
  }
  const fightStartedMs = ans.fight && ans.fight.started_ms ? ans.fight.started_ms : 0;
  const res = eventStore.push(frameEvents, state.unitsById, fightStartedMs);
  fightMeterTracker.push(res.added, units, ans.fight);
  if (res.added.length) spawnFCTBatch(res.added);
  castTimeline.update(units, res.added, fightStartedMs, epochNow);

  const model = Core.markerModel(units);
  const chosen = model.find((u) => u.id === state.selected) || model.find((u) => u.kind === "agent");
  drawTargetLine(model, chosen);
  updateThreatLines();
  updateRunRoute(ans.run);
  refreshOverlay(units, now);
  if (isDemo) {
    setStatus("Demo fight · " + (state.demoLayout === "dungeon" ? "corridor + boss room" : "5-man encounter"), false);
  } else if (ans.mode === "live") {
    setStatus(Core.statusText("live", ans.state, ans.reason, ans.map), ans.state !== "live");
    if (ans.state !== "live") {
      removeMarkers();
      liveInterp.clear();
      state.agentUnit = null;
      targetLine.visible = false;
    }
  }
  updateStatusPill(now);
}

// One live poll at a time: a slow or stalled answer never stacks another request on top of it, and a mode or
// agent change aborts the one in flight.
async function pollLive() {
  if (state.mode !== "live" || state.polling) return;
  state.polling = true;
  state.ctrl = new AbortController();
  const timer = setTimeout(() => state.ctrl.abort(), 5000);
  try {
    const ans = await getJSON(Core.liveURL(state.agent), state.ctrl.signal);
    applyAnswer(ans);
  } catch (err) {
    if (err && err.name === "AbortError") return;
    setStatus(Core.statusText("live", "no-serve", String(err.message || err), state.map), true);
    removeMarkers();
    liveInterp.clear();
    state.agentUnit = null;
    targetLine.visible = false;
    updateThreatLines();
    overlay.update({ chat: [], events: [], notes: [String(err.message || err)] }, state.selected, { logLines: eventStore.lines });
    updateStatusPill(performance.now());
  } finally {
    clearTimeout(timer);
    state.polling = false;
    state.lastPoll = performance.now();
  }
}

async function loadReplay(name) {
  state.record = name;
  setStatus("Loading the run record…", false);
  try {
    const ans = await getJSON(Core.replayURL(name));
    const norm = Core.normalizeAnswer(ans);
    state.timeline = Core.newTimeline(norm.duration);
    state.replayFrames = norm.frames;
    $("timeline").max = String(norm.duration);
    $("timeline").value = "0";
    $("play").textContent = "Pause";
    state.map = Core.answerMap(state.map, norm);
    state.focusSet = false;
    state.sceneKey = "";
    clearNavTiles();
    clearVmap();
    state.vmapMap = null;
    state.vmapGone = false;
    if (state.map != null) { loadScene3D(state.map); loadVmap(state.map); }
    // The first frame places the focus; its agents and the scene then load around them.
    const first = Core.interpolate(norm.frames, 0);
    const agent = first.units.find((u) => u.kind === "agent") || first.units[0];
    if (agent) {
      const p = Core.worldPos(agent.x, agent.y, agent.z);
      state.focus.set(p.x, p.y + 2.2, p.z);
      state.focusSet = true;
    }
    await loadScene(state.focus);
    applyAnswer(ans);
    const notes = norm.notes.length ? " · " + norm.notes.join(" · ") : "";
    setStatus(Core.statusText("replay", "live", "", state.map) + notes, false);
  } catch (err) {
    setStatus("Replay: " + String(err.message || err), true);
  }
}

async function loadRecords() {
  const sel = $("record");
  try {
    const ans = await getJSON(Core.recordsURL());
    const list = Array.isArray(ans.records) ? ans.records : [];
    sel.replaceChildren();
    if (!list.length) {
      const o = document.createElement("option");
      o.textContent = "No run records";
      o.value = "";
      sel.appendChild(o);
      return;
    }
    for (const r of list) {
      const o = document.createElement("option");
      o.value = r.name;
      o.textContent = Core.recordLabel(r);
      sel.appendChild(o);
    }
    if (state.record) sel.value = state.record;
  } catch (err) {
    const o = document.createElement("option");
    o.textContent = "Records: " + String(err.message || err);
    o.value = "";
    sel.replaceChildren(o);
  }
}

async function loadAgents() {
  const sel = $("agent");
  try {
    const st = await getJSON("/api/state");
    const agents = (st.agents || []).filter((a) => a.kind === "forever");
    sel.replaceChildren();
    if (!agents.length) {
      const o = document.createElement("option");
      o.textContent = "No Forever serve slots";
      o.value = "";
      sel.appendChild(o);
      return;
    }
    for (const a of agents) {
      const o = document.createElement("option");
      o.value = a.id;
      o.textContent = (a.character || a.id) + (a.online ? "" : " (offline)");
      sel.appendChild(o);
    }
    if (state.agent) sel.value = state.agent;
    else state.agent = sel.value;
  } catch (err) {
    const o = document.createElement("option");
    o.textContent = "Agents: " + String(err.message || err);
    o.value = "";
    sel.replaceChildren(o);
  }
}

// ---------------------------------------------------------------- page

const overlay = Overlay.createOverlay(document, $("overlay"), {
  onSelect(id, opts) {
    selectUnit(id);
    if (opts && opts.openPopover) state.popoverUnitId = id;
    state.followMode = "unit";
    refreshOverlay([...state.unitsById.values()], performance.now());
  },
  onCloseSelection() {
    state.popoverUnitId = "";
    refreshOverlay([...state.unitsById.values()], performance.now());
  },
});

function closeHeaderPopovers() {
  if ($("viewPop")) $("viewPop").hidden = true;
  if ($("helpPop")) $("helpPop").hidden = true;
  if ($("viewBtn")) $("viewBtn").setAttribute("aria-expanded", "false");
  if ($("helpBtn")) $("helpBtn").setAttribute("aria-expanded", "false");
}

function togglePopover(btnId, popId, otherBtnId, otherPopId) {
  const pop = $(popId), btn = $(btnId), otherPop = $(otherPopId), otherBtn = $(otherBtnId);
  if (!pop || !btn) return;
  const next = pop.hidden;
  if (otherPop) otherPop.hidden = true;
  if (otherBtn) otherBtn.setAttribute("aria-expanded", "false");
  pop.hidden = !next;
  btn.setAttribute("aria-expanded", next ? "true" : "false");
}

if ($("viewBtn")) {
  $("viewBtn").addEventListener("click", (e) => {
    e.stopPropagation();
    togglePopover("viewBtn", "viewPop", "helpBtn", "helpPop");
  });
}
if ($("helpBtn")) {
  $("helpBtn").addEventListener("click", (e) => {
    e.stopPropagation();
    togglePopover("helpBtn", "helpPop", "viewBtn", "viewPop");
  });
}
document.addEventListener("click", (e) => {
  const vp = $("viewPop"), hp = $("helpPop"), vb = $("viewBtn"), hb = $("helpBtn");
  if (vp && !vp.hidden && !vp.contains(e.target) && e.target !== vb) closeHeaderPopovers();
  if (hp && !hp.hidden && !hp.contains(e.target) && e.target !== hb) closeHeaderPopovers();
});
if ($("numbers")) {
  $("numbers").addEventListener("change", (e) => {
    state.numbersMode = e.target.value;
    if (state.numbersMode === "off") {
      for (const s of fctPool) { s.active = false; s.sprite.visible = false; s.unitId = ""; s.mergeKey = ""; }
    }
  });
}
if ($("names")) {
  $("names").addEventListener("change", (e) => {
    state.showNames = !!e.target.checked;
  });
}

function setStatus(text, bad) {
  const s = $("status");
  s.textContent = text || "";
  s.className = "v3d-status" + (bad ? " bad" : "");
}

function setMode(mode) {
  if (state.ctrl) state.ctrl.abort();
  state.polling = false;
  state.paused = false;
  state.mode = mode === "replay" ? "replay" : (mode === "demo" ? "demo" : "live");
  $("timelinebox").hidden = state.mode !== "replay";
  $("agentbox").hidden = state.mode !== "live";
  $("recordbox").hidden = state.mode !== "replay";
  const isDungeonDemo = state.mode === "demo" && state.demoLayout === "dungeon";
  ensureDemoArena(state.mode === "demo" && !isDungeonDemo);
  removeMarkers();
  liveInterp.clear();
  eventStore.clear();
  castTimeline.clear();
  fightMeterTracker.clear();
  clearNavTiles();
  clearVmap();
  clearRunRoute();
  state.vmapMap = null;
  state.vmapGone = false;
  state.fightEndAtMs = 0;
  state.fightEndState = "";
  state.lastFrameMs = 0;
  state.agentUnit = null;
  state.sceneKey = "";
  state.focusSet = false;
  state.followMode = "party";
  updateStatusPill(performance.now());
  if (state.mode === "demo") {
    if (isDungeonDemo) {
      buildTiles(Core.createDungeonDemoScene(), "demo:dungeon");
      buildVmapInstances(Core.createDungeonDemoVmap(), "demo:vmap");
    } else if (!state.lookManual) {
      state.look = "blueprint";
      if ($("look")) $("look").value = "blueprint";
      applyLook();
    }
    state.demoSimSec = 9.5;
    state.lastDemoEmit = performance.now();
    applyAnswer(state.demoFeed.frameAt(state.demoSimSec, Date.now()));
  } else if (state.mode === "live") {
    loadAgents().then(pollLive);
  } else {
    loadRecords().then(() => {
      const name = state.record || $("record").value;
      if (name) loadReplay(name); else setStatus("Pick a run record to replay", true);
    });
  }
}

$("mode").addEventListener("change", (e) => setMode(e.target.value));
$("agent").addEventListener("change", (e) => {
  if (state.ctrl) state.ctrl.abort();
  state.polling = false;
  state.agent = e.target.value;
  pollLive();
});
$("record").addEventListener("change", (e) => loadReplay(e.target.value));
$("play").addEventListener("click", () => {
  state.timeline = Core.playPause(state.timeline);
  $("play").textContent = state.timeline.playing ? "Pause" : "Play";
  state.paused = !state.timeline.playing;
});
$("speed").addEventListener("change", (e) => { state.timeline = Core.setRate(state.timeline, e.target.value); });
$("timeline").addEventListener("input", (e) => {
  state.timeline = Core.seek(state.timeline, parseFloat(e.target.value));
  if (state.timeline.ended) $("play").textContent = "Play";
  applyAnswer(state.answer);
});
$("follow").addEventListener("change", () => { state.focusSet = false; });
$("walk").addEventListener("change", applyTileVisibility);
$("models").addEventListener("change", applyModelToggle);
$("camera").addEventListener("change", (e) => setCameraMode(e.target.value));
$("look").addEventListener("change", (e) => {
  const v = e.target.value;
  state.look = v === "stone" ? "stone" : (v === "model" ? "model" : "blueprint");
  state.lookManual = true;
  applyLook();
});

const params = new URLSearchParams(location.search);
const wantLook = params.get("look");
state.look = wantLook === "stone" ? "stone" : (wantLook === "model" ? "model" : "blueprint");
state.lookManual = !!wantLook;
if ($("look")) $("look").value = state.look;
applyLook();
const wantDemo = params.get("demo"), wantLive = params.get("live"), wantReplay = params.get("replay");
if (wantDemo === "1" || wantDemo === "true") {
  $("mode").value = "demo";
  setMode("demo");
} else if (wantReplay) {
  state.record = wantReplay;
  $("mode").value = "replay";
  setMode("replay");
} else {
  state.agent = wantLive || "";
  $("mode").value = "live";
  setMode("live");
}

resize();
const clock = new THREE.Clock();
let nextScene = 0;
let nextHud = 0;
let fpsFrames = 0;
let fpsLastAt = performance.now();
function tick() {
  requestAnimationFrame(tick);
  const dt = Math.min(0.1, clock.getDelta());
  const now = performance.now();
  fpsFrames++;
  if (now - fpsLastAt >= 500) {
    const fpsEl = $("fps");
    if (fpsEl) fpsEl.textContent = Math.round((fpsFrames * 1000) / (now - fpsLastAt)) + " FPS";
    fpsFrames = 0;
    fpsLastAt = now;
  }
  if (state.mode === "demo") {
    if (!state.paused) {
      state.demoSimSec = (state.demoSimSec + dt) % state.demoFeed.DURATION;
      if (now - state.lastDemoEmit >= 950) {
        state.lastDemoEmit = now;
        applyAnswer(state.demoFeed.frameAt(state.demoSimSec, Date.now()));
      }
    }
  } else if (state.mode === "live") {
    if (Core.pollDue(now, state.lastPoll, state.polling, POLL_MS)) pollLive();
  } else if (state.timeline.playing) {
    state.timeline = Core.advance(state.timeline, dt);
    $("timeline").value = String(state.timeline.t);
    $("clock").textContent = state.timeline.t.toFixed(1) + " / " + state.timeline.duration.toFixed(1) + " s";
    if (state.timeline.ended) $("play").textContent = "Play";
    applyAnswer(state.answer);
  } else if (state.answer) {
    $("clock").textContent = state.timeline.t.toFixed(1) + " / " + state.timeline.duration.toFixed(1) + " s";
  }

  // Smooth 60 fps live/demo interpolation & capped extrapolation between ~1-2s snapshots.
  if ((state.mode === "live" || state.mode === "demo") && !state.paused && state.answer && state.answer.state === "live") {
    const smoothUnits = liveInterp.sample(now);
    if (smoothUnits.length) {
      state.agentUnit = updateMarkers(smoothUnits, dt);
      const chosen = sceneUnitsArr.find((u) => u.id === state.selected) || sceneUnitsArr.find((u) => u.kind === "agent");
      drawTargetLine(sceneUnitsArr, chosen);
      updateThreatLines();
      if (now >= nextHud) {
        nextHud = now + 66;
        refreshOverlay(smoothUnits, now);
      }
    }
  }

  updateCamera(dt);
  for (const rec of markers.values()) {
    if (rec.crown && rec.crown.visible) rec.crown.rotation.y += dt * 1.1;
    if (!rec.mixer) continue;
    rec.mixer.update(dt);
    if (now >= (rec.measureAt || 0) && camera.position.distanceToSquared(rec.group.position) < 14400) {
      rec.measureAt = now + 500;
      measureMini(rec);
    }
  }
  // The tiles follow the selected unit (or the free camera): a reload only when the 49-tile set changed.
  if (now > nextScene) {
    nextScene = now + 1000;
    if (state.mode !== "demo" && state.focusSet) {
      loadScene(state.focus);
      if (state.index) refreshScene3D();
      applyCutaway();
    }
    updateSun();
    updateStatusPill(now);
  }
  placeCamera(dt);
  sizeOverheads();
  updateRings(now);
  updateCastArcs(now);
  updateShapes(now);
  tickRouteArrows(now);
  updateFCT(dt);
  fadeOccluders(now);
  renderer.render(scene, camera);
}
tick();

// Live answers come from the dashboard's poll cache; the first one also names the map and the focus.
setInterval(() => { if (state.mode === "live") loadAgents(); }, 15000);

