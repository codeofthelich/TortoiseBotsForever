// The 3D view: the walkable mesh around the agent as a shaded surface and, when the folder
// `forever-agent scene3d-export` wrote exists for the map, the terrain, buildings and dungeon walls generated from
// the user's own game client on top of it. Every unit stands in a ground ring decal with a mini or a capsule on it;
// an orbit camera follows the agent. Two modes feed it: live (the dashboard's own poll of a serve slot) and replay (a
// recorded run, with a timeline). The data contract is in docs/manual/developers/view3d-data-format.md; core.js
// holds the pure model, overlay.js the HTML overlay.
import * as SceneBuild from "./scene-build.js";
import * as THREE from "./three.module.min.js";
import { GLTFLoader } from "./GLTFLoader.js";
import { clone as cloneSkeleton } from "./SkeletonUtils.js";
import { mergeGeometries } from "./BufferGeometryUtils.js";

const Core = window.View3DCore;
const Overlay = window.View3DOverlay;
const $ = (id) => document.getElementById(id);
const POLL_MS = 1000; // independent setTimeout live poll rate (~1 s to track server feed without rAF stalls)
const VALID_VIEWS = ["tactical", "iso", "shoulder", "free"];
const VIEW_PRESETS = {
  tactical: { phi: 0.175, theta: Math.PI, radius: null, label: "Tactical" },
  iso:      { phi: 0.58,  theta: Math.PI * 0.25, radius: null, label: "Isometric" },
  shoulder: { phi: 1.13,  theta: null, radius: 10.5, label: "Over-shoulder" },
  free:     { phi: null,  theta: null, radius: null, label: "Free" },
};
const OVERLOOK_RADIUS = 30, OVERLOOK_PHI = VIEW_PRESETS.iso.phi;

const wantParamsInit = new URLSearchParams(location.search);
const wantLayoutInit = wantParamsInit.get("layout") || "";
const wantLookInit = wantParamsInit.get("look") || "";
const wantOocInit = wantParamsInit.get("ooc") === "1";
const wantExtraTotems = wantParamsInit.get("totems") === "4";
const wantWallsParam = (wantParamsInit.get("walls") || "").toLowerCase();
const wantFollowParam = (wantParamsInit.get("follow") || "").trim();
const wantQualityParam = (wantParamsInit.get("quality") || "").toLowerCase().trim();
const wantViewRaw = (wantParamsInit.get("view") || "").toLowerCase();
const VIEW_ALIASES = { overlook: "iso", top: "tactical", third: "shoulder" };
const wantViewNorm = VIEW_ALIASES[wantViewRaw] || wantViewRaw;
function savedPref(k, def) { try { return localStorage.getItem(k) || def; } catch (_) { return def; } }
const initQualityPref = Core.normalizeQuality(wantQualityParam || savedPref("fa-dash3d-quality", "auto"));
const initQuality = initQualityPref === "auto" ? "high" : initQualityPref;
const VALID_WALLS = ["cut", "solid", "ghost", "floor"];
const initWalls = VALID_WALLS.includes(wantWallsParam) ? wantWallsParam : (VALID_WALLS.includes(savedPref("fa-dash3d-walls", "cut")) ? savedPref("fa-dash3d-walls", "cut") : "cut");
const initCutH = Math.max(2, Math.min(15, parseFloat(savedPref("fa-dash3d-cutheight", "4.5")) || 4.5));
const wantElevParam = (wantParamsInit.get("elev") || "").toLowerCase().trim();
const savedElevMode = savedPref("fa-dash3d-elev-mode", "auto");
const initElevMode = wantElevParam
  ? (wantElevParam === "auto" ? "auto" : "manual")
  : (savedElevMode === "manual" ? "manual" : "auto");
const initElevY = wantElevParam && wantElevParam !== "auto" && Number.isFinite(parseFloat(wantElevParam))
  ? parseFloat(wantElevParam)
  : (Number.isFinite(parseFloat(savedPref("fa-dash3d-elev-y", ""))) ? parseFloat(savedPref("fa-dash3d-elev-y", "")) : NaN);
const savedView = savedPref("fa-dash3d-view", "iso");
const initView = VALID_VIEWS.includes(wantViewNorm)
  ? wantViewNorm
  : (VALID_VIEWS.includes(savedView) && savedView !== "shoulder" ? savedView : "iso");
const initFollowLower = wantFollowParam.toLowerCase();
const initFollowMode = initFollowLower === "party" ? "party" : "fight";
const state = {
  mode: "live", agent: "", record: "", answer: null, scene: null, map: null, sceneKey: "", sceneGen: 0,
  timeline: Core.newTimeline(0), replayFrames: [], lastPoll: 0, lastFrameMs: 0, lastFrameEpochMs: 0,
  lastFrameRecvEpoch: 0, lastFrameAgeMs: 0, pollTimer: 0, liveGen: 0, lastUnits: [],
  fightEndAtMs: 0, fightEndState: "",
  focus: new THREE.Vector3(), focusSet: false,
  followMode: initFollowMode, followUnitId: "",
  pendingFollowQuery: (wantFollowParam && initFollowLower !== "fight" && initFollowLower !== "party") ? wantFollowParam : "",
  wantShoulderInit: initView === "shoulder",
  camPreset: (initView === "shoulder" && !wantFollowParam) ? "iso" : initView,
  zoomMult: 1.0, frameHalfExtent: 8.0, fightFloorY: 0,
  paused: false,
  selected: "", popoverUnitId: "",
  agentUnit: null, polling: false, ctrl: null,
  hover: "", index: null, indexMap: null, navTiles: new Map(), navWalls: [], modelFloorMeshes: [], modelFloorEdges: null, terrain: new Map(), terrainLoading: new Set(), terrainMissing: new Set(),
  placements: new Map(), placementLoading: new Set(), placementMissing: new Set(), placed: new Map(), models: new Map(),
  cutGroups: [],
  keys: new Set(), navmeshGone: false, assetsGone: false, vmapGone: false, vmapMap: null, vmapMeshes: [], vmapEdges: [], vmapEdgesBuilt: false, vmapKey: "",
  vmapIsCave: false, caveCutHeight: 11.5, autoCutHeight: null, cutHeightManual: false,
  elevMode: initElevMode, elevY: initElevY, elevInfo: { minY: -10, maxY: 20, levels: [] }, vmapElev: null, navElev: null, navSceneRef: null, elevLocalX: NaN, elevLocalZ: NaN, lastElevText: "",
  faded: new Map(), culled: new Set(), lastZoom: 0,
  demoLayout: wantLayoutInit === "arena" ? "arena" : "dungeon",
  demoOoc: wantOocInit,
  demoFeed: Core.createDemoFeed({ layout: wantLayoutInit === "arena" ? "arena" : "dungeon", ooc: wantOocInit, extraTotems: wantExtraTotems }), demoSimSec: 9.5, lastDemoEmit: 0,
  look: wantLookInit === "stone" ? "stone" : (wantLookInit === "model" ? "model" : "blueprint"),
  lookManual: !!wantLookInit,
  walls: initWalls,
  cutHeight: initCutH,
  cutPlaneY: 0,
  cutPlaneInit: false,
  numbersMode: "important",
  showNames: true,
  qualityPref: initQualityPref,
  quality: initQuality,
  autoLevel: 0,
  bpLevels: [], bpEdgeMeshes: [], bpWalls: [], bpConnectors: null, bpLastPartyX: NaN, bpLastPartyZ: NaN,
  partyMedianY: 0,
};
const QUALITY_TIERS = {
  low: { label: "Low", tier: 0, shadowSize: 512, maxDpr: 1.25 },
  medium: { label: "Med", tier: 1, shadowSize: 1024, maxDpr: 1.25 },
  high: { label: "High", tier: 2, shadowSize: 2048, maxDpr: 1.25 },
};
// Keep the medium post-processing path (including outlines) when only shadows need relief.
const autoLevels = [
  { tier: "high", dpr: 1.25, shadow: 2048 },
  { tier: "high", dpr: 1, shadow: 2048 },
  { tier: "high", dpr: 0.85, shadow: 2048 },
  { tier: "medium", dpr: 0.85, shadow: 2048 },
  { tier: "medium", dpr: 0.85, shadow: 1024 },
  { tier: "medium", dpr: 0.85, shadow: 512 },
];
const perfStats = { samples: [], avgMs: 16, frameCount: 0, lastRenderMs: 16,
  lastActive: null, slowMs: 0, fastMs: 0 };
let frameDirty = true, motionPending = false, animating = false;
let idleTimer = null, rafPending = false;
function queueFrame() {
  if (rafPending || document.visibilityState === "hidden") return;
  rafPending = true;
  requestAnimationFrame(tick);
}

function invalidate() {
  frameDirty = true;
  if (idleTimer !== null) {
    clearTimeout(idleTimer);
    idleTimer = null;
    queueFrame();
  }
}

const aoState = { worker: null, vmapBakedKey: "", floorBakedKey: "", status: "idle" };
// Only builds that ship the optional worker supply its URL on the module script.
const aoWorkerURL = document.querySelector("script[data-ao-worker]")?.dataset.aoWorker;
if (aoWorkerURL && typeof Worker !== "undefined") {
  try { aoState.worker = new Worker(aoWorkerURL); } catch (_) { aoState.worker = null; }
}
const liveInterp = Core.createLiveInterpolator();
const eventStore = Core.createEventStore(80);
const castTimeline = Core.createCastTimeline(8);
const fightMeterTracker = Core.createFightMeterTracker();
const zSnapCache = new Map();
let geometryVersion = 0, groundVersion = 0, occlusionVersion = 0;

function groundChanged() {
  invalidate();
  geometryVersion++;
  groundVersion++;
  zSnapCache.clear();
}

function setRayVisible(obj, visible) {
  if (obj.visible === visible) return;
  obj.visible = visible;
  invalidate();
  geometryVersion++;
}

// ---------------------------------------------------------------- renderer, camera, lights

const canvas = $("view");
const bodyFont = getComputedStyle(document.body).fontFamily;
let canvasRect, bossBounds;
const renderer = new THREE.WebGLRenderer({ canvas, antialias: true, powerPreference: "high-performance" });
renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, QUALITY_TIERS[state.quality].maxDpr));
renderer.outputColorSpace = THREE.SRGBColorSpace;
renderer.toneMapping = THREE.ACESFilmicToneMapping;
renderer.toneMappingExposure = 1.10;
renderer.shadowMap.enabled = true;
renderer.shadowMap.autoUpdate = false;
renderer.shadowMap.type = THREE.PCFSoftShadowMap;
renderer.localClippingEnabled = true;

const scene = new THREE.Scene();
scene.background = new THREE.Color(0x070913);
// Linear distance fog fades distant architecture into background navy without washing out units (.fog = false on units).
scene.fog = new THREE.Fog(0x070913, 38, 108);

const hudScene = new THREE.Scene();
const hudUnitsGroup = new THREE.Group();
const hudFctGroup = new THREE.Group();
hudScene.add(hudUnitsGroup, hudFctGroup);

const camera = new THREE.PerspectiveCamera(45, 1, 0.5, 4000);
const initCamCfg = VIEW_PRESETS[state.camPreset] || VIEW_PRESETS.iso;
const cam = {
  radius: OVERLOOK_RADIUS,
  theta: initCamCfg.theta != null ? initCamCfg.theta : Math.PI * 0.25,
  phi: initCamCfg.phi != null ? initCamCfg.phi : OVERLOOK_PHI,
  yawOffset: 0,
  target: new THREE.Vector3(),
};

// 3-point tactical dungeon lighting calibrated for ACESFilmic: steep overhead key light prevents walls from
// throwing dark slabs across corridors while preserving crisp grounding shadows and class saturation.
const hemiLight = new THREE.HemisphereLight(0xe4eeff, 0x262e42, 1.08);
scene.add(hemiLight);
const sun = new THREE.DirectionalLight(0xfff3de, 1.12);
sun.position.set(-14, 96, 18);
sun.castShadow = true;
sun.shadow.mapSize.set(QUALITY_TIERS[state.quality].shadowSize, QUALITY_TIERS[state.quality].shadowSize);
sun.shadow.camera.left = -36;
sun.shadow.camera.right = 36;
sun.shadow.camera.top = 36;
sun.shadow.camera.bottom = -36;
sun.shadow.camera.near = 4;
sun.shadow.camera.far = 220;
sun.shadow.bias = -0.0005;
sun.shadow.normalBias = 0.035;
scene.add(sun, sun.target);
const rimLight = new THREE.DirectionalLight(0x90c8ff, 0.54);
rimLight.position.set(42, 34, -38);
scene.add(rimLight);

const tileGroup = new THREE.Group();    // the navmesh fallback (stage 1) and the walkable overlay
const modelFloorGroup = new THREE.Group(); // Model look opaque warm-stone navmesh floor + drop-off edges
const wallGroup = new THREE.Group();    // extruded navmesh boundary walls for dungeon readability
const bpGroup = new THREE.Group();      // Blueprint architectural view (grid, pale-blue plates, glassy walls, connectors)
const vmapGroup = new THREE.Group();    // Clay/stone dungeon/world geometry decoded from /api/view3d/vmap
const vmapEdgeGroup = new THREE.Group();// Optional crease outlines shown only in Ghost mode
const routeGroup = new THREE.Group();   // Live run route paths, arrows, and pins
const terrainGroup = new THREE.Group(); // the terrain GLBs of the generated scene
const COLLISION_LAYER = 1;
const propGroup = new THREE.Group();    // the WMO and M2 placements on them
const markerGroup = new THREE.Group();
const lineGroup = new THREE.Group();
const fxGroup = new THREE.Group();      // pooled combat text, cast arcs, ground shapes
scene.add(bpGroup, vmapGroup, vmapEdgeGroup, modelFloorGroup, tileGroup, wallGroup, terrainGroup, propGroup, routeGroup, markerGroup, lineGroup, fxGroup);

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
  const m = new THREE.LineBasicMaterial({ color, transparent: true, opacity: 0.85, linewidth: width, fog: false });
  const l = new THREE.Line(g, m);
  l.visible = false;
  return l;
}

function makeDashedLine(color) {
  const g = new THREE.BufferGeometry();
  g.setAttribute("position", new THREE.BufferAttribute(new Float32Array(6), 3));
  const m = new THREE.LineDashedMaterial({ color, dashSize: 1.4, gapSize: 0.9, transparent: true, opacity: 0.9, fog: false });
  const l = new THREE.Line(g, m);
  l.visible = false;
  return l;
}

// ---------------------------------------------------------------- Post-processing pipeline (MSAA/FXAA, Depth+Normal edges, SSAO, Selective Bloom)

function createPostPipeline() {
  const isWebGL2 = renderer.capabilities.isWebGL2;
  const quadScene = new THREE.Scene();
  const quadCam = new THREE.OrthographicCamera(-1, 1, 1, -1, 0, 1);
  const quadGeo = new THREE.PlaneGeometry(2, 2);

  const dnVert = `
    varying vec3 vViewNorm;
    varying float vViewZ;
    #include <clipping_planes_pars_vertex>
    void main() {
      vec4 mvPosition = modelViewMatrix * vec4(position, 1.0);
      vViewNorm = normalize(normalMatrix * normal);
      vViewZ = -mvPosition.z;
      gl_Position = projectionMatrix * mvPosition;
      #include <clipping_planes_vertex>
    }
  `;
  const dnFrag = `
    uniform float uUnitTag;
    varying vec3 vViewNorm;
    varying float vViewZ;
    #include <clipping_planes_pars_fragment>
    void main() {
      #include <clipping_planes_fragment>
      vec3 n = normalize(vViewNorm);
      if (!gl_FrontFacing) n = -n;
      gl_FragColor = vec4(n.x * 0.5 + 0.5, n.y * 0.5 + 0.5, uUnitTag, vViewZ);
    }
  `;
  const dnClippedMat = new THREE.ShaderMaterial({
    vertexShader: dnVert,
    fragmentShader: dnFrag,
    uniforms: { uUnitTag: { value: 0.0 } },
    side: THREE.DoubleSide,
    clipping: true,
    toneMapped: false,
  });
  const dnUnitMat = new THREE.ShaderMaterial({
    vertexShader: dnVert,
    fragmentShader: dnFrag,
    uniforms: { uUnitTag: { value: 0.6 } },
    side: THREE.DoubleSide,
    clipping: false,
    toneMapped: false,
  });

  dnUnitMat.onBeforeRender = (renderer, scene, camera, geometry, object) => {
    dnUnitMat.uniforms.uUnitTag.value = object.userData.dnTag;
    dnUnitMat.uniformsNeedUpdate = true;
  };

  const baseVert = `
    varying vec2 vUv;
    void main() {
      vUv = uv;
      gl_Position = vec4(position.xy, 0.0, 1.0);
    }
  `;

  const ssaoMat = new THREE.ShaderMaterial({
    vertexShader: baseVert,
    fragmentShader: `
      uniform sampler2D tDN;
      uniform vec2 uTexel;
      uniform float uAspect;
      uniform float uTanHalfFov;
      varying vec2 vUv;
      vec3 decodePos(vec2 uv, float d) {
        return vec3((uv.x * 2.0 - 1.0) * uAspect * uTanHalfFov * d, (uv.y * 2.0 - 1.0) * uTanHalfFov * d, -d);
      }
      void main() {
        vec4 dn = texture2D(tDN, vUv);
        float d = dn.a;
        if (d <= 0.01 || d > 220.0 || dn.b > 0.25) {
          gl_FragColor = vec4(1.0);
          return;
        }
        vec2 nxy = dn.xy * 2.0 - 1.0;
        vec3 N = normalize(vec3(nxy, sqrt(max(0.002, 1.0 - dot(nxy, nxy)))));
        vec3 P = decodePos(vUv, d);
        float ang0 = fract(sin(dot(gl_FragCoord.xy, vec2(12.9898, 78.233))) * 43758.5453) * 6.283185;
        vec3 upVec = abs(N.y) < 0.9 ? vec3(0.0, 1.0, 0.0) : vec3(1.0, 0.0, 0.0);
        vec3 T = normalize(cross(upVec, N));
        vec3 B = cross(N, T);
        float occ = 0.0;
        const float RADIUS = 1.65;
        for (int i = 0; i < 8; i++) {
          float fi = float(i);
          float a = ang0 + fi * 2.399963;
          float r = sqrt((fi + 0.5) / 8.0) * RADIUS;
          float h = 0.2 + 0.55 * ((fi + 0.5) / 8.0);
          vec3 sampleDir = normalize(T * (cos(a) * r) + B * (sin(a) * r) + N * h);
          vec3 sp = P + sampleDir * r;
          float sz = -sp.z;
          if (sz <= 0.1) continue;
          vec2 suv = vec2(
            sp.x / (sz * uAspect * uTanHalfFov) * 0.5 + 0.5,
            sp.y / (sz * uTanHalfFov) * 0.5 + 0.5
          );
          if (suv.x < 0.0 || suv.x > 1.0 || suv.y < 0.0 || suv.y > 1.0) continue;
          float sd = texture2D(tDN, suv).a;
          float diff = sz - sd;
          float range = smoothstep(0.0, 1.0, RADIUS / max(0.25, abs(d - sd)));
          if (diff > 0.06 && sd > 0.05) occ += range * smoothstep(0.06, 0.35, diff);
        }
        float ao = clamp(1.0 - (occ / 8.0) * 1.15, 0.42, 1.0);
        gl_FragColor = vec4(ao, ao, ao, 1.0);
      }
    `,
    uniforms: {
      tDN: { value: null },
      uTexel: { value: new THREE.Vector2(1 / 640, 1 / 400) },
      uAspect: { value: 1.6 },
      uTanHalfFov: { value: Math.tan((45 * Math.PI) / 360) },
    },
    depthTest: false, depthWrite: false, toneMapped: false,
  });

  const bloomExtractMat = new THREE.ShaderMaterial({
    vertexShader: baseVert,
    fragmentShader: `
      uniform sampler2D tColor;
      varying vec2 vUv;
      void main() {
        vec3 c = texture2D(tColor, vUv).rgb;
        float mx = max(max(c.r, c.g), c.b);
        float soft = smoothstep(0.88, 1.35, mx);
        gl_FragColor = vec4(c * soft, 1.0);
      }
    `,
    uniforms: { tColor: { value: null } },
    depthTest: false, depthWrite: false, toneMapped: false,
  });

  const bloomBlurMat = new THREE.ShaderMaterial({
    vertexShader: baseVert,
    fragmentShader: `
      uniform sampler2D tTex;
      uniform vec2 uDir;
      varying vec2 vUv;
      void main() {
        vec3 sum = texture2D(tTex, vUv).rgb * 0.227027;
        sum += (texture2D(tTex, vUv + uDir * 1.3846).rgb + texture2D(tTex, vUv - uDir * 1.3846).rgb) * 0.316216;
        sum += (texture2D(tTex, vUv + uDir * 3.2307).rgb + texture2D(tTex, vUv - uDir * 3.2307).rgb) * 0.070270;
        gl_FragColor = vec4(sum, 1.0);
      }
    `,
    uniforms: { tTex: { value: null }, uDir: { value: new THREE.Vector2(0.002, 0) } },
    depthTest: false, depthWrite: false, toneMapped: false,
  });

  const fxaaMat = new THREE.ShaderMaterial({
    vertexShader: baseVert,
    fragmentShader: `
      uniform sampler2D tColor;
      uniform vec2 uTexel;
      varying vec2 vUv;
      float luma(vec3 c) { return dot(c, vec3(0.299, 0.587, 0.114)); }
      void main() {
        vec3 rgbM = texture2D(tColor, vUv).rgb;
        vec3 rgbNW = texture2D(tColor, vUv + vec2(-1.0, -1.0) * uTexel).rgb;
        vec3 rgbNE = texture2D(tColor, vUv + vec2(1.0, -1.0) * uTexel).rgb;
        vec3 rgbSW = texture2D(tColor, vUv + vec2(-1.0, 1.0) * uTexel).rgb;
        vec3 rgbSE = texture2D(tColor, vUv + vec2(1.0, 1.0) * uTexel).rgb;
        float lM = luma(rgbM), lNW = luma(rgbNW), lNE = luma(rgbNE), lSW = luma(rgbSW), lSE = luma(rgbSE);
        float lMin = min(lM, min(min(lNW, lNE), min(lSW, lSE)));
        float lMax = max(lM, max(max(lNW, lNE), max(lSW, lSE)));
        vec2 dir = vec2(-((lNW + lNE) - (lSW + lSE)), (lNW + lSW) - (lNE + lSE));
        float dirReduce = max((lNW + lNE + lSW + lSE) * 0.03125, 0.0078125);
        float rcpDirMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + dirReduce);
        dir = clamp(dir * rcpDirMin, vec2(-4.0), vec2(4.0)) * uTexel;
        vec3 rgbA = 0.5 * (texture2D(tColor, vUv + dir * (1.0 / 3.0 - 0.5)).rgb + texture2D(tColor, vUv + dir * (2.0 / 3.0 - 0.5)).rgb);
        vec3 rgbB = rgbA * 0.5 + 0.25 * (texture2D(tColor, vUv - dir * 0.5).rgb + texture2D(tColor, vUv + dir * 0.5).rgb);
        float lB = luma(rgbB);
        vec3 col = (lB < lMin || lB > lMax) ? rgbA : rgbB;
        float vig = smoothstep(0.58, 1.42, length(vUv - 0.5) * 1.45) * 0.14;
        col *= (1.0 - vig);
        gl_FragColor = vec4(col, 1.0);
        #include <tonemapping_fragment>
        #include <colorspace_fragment>
      }
    `,
    uniforms: { tColor: { value: null }, uTexel: { value: new THREE.Vector2(1 / 640, 1 / 400) } },
    depthTest: false, depthWrite: false, toneMapped: true,
  });

  const compositeMat = new THREE.ShaderMaterial({
    vertexShader: baseVert,
    fragmentShader: `
      uniform sampler2D tColor;
      uniform sampler2D tDN;
      uniform sampler2D tSSAO;
      uniform sampler2D tBloom;
      uniform vec2 uTexel;
      uniform float uHasSSAO;
      uniform float uHasBloom;
      varying vec2 vUv;
      void main() {
        vec3 col = texture2D(tColor, vUv).rgb;
        vec4 dn = texture2D(tDN, vUv);
        float d = dn.a;
        vec2 n = dn.xy * 2.0 - 1.0;

        vec4 dnL = texture2D(tDN, vUv - vec2(uTexel.x, 0.0));
        vec4 dnR = texture2D(tDN, vUv + vec2(uTexel.x, 0.0));
        vec4 dnU = texture2D(tDN, vUv - vec2(0.0, uTexel.y));
        vec4 dnD = texture2D(tDN, vUv + vec2(0.0, uTexel.y));

        if (uHasSSAO > 0.5 && dn.b < 0.25 && d > 0.05 && d < 220.0) {
          float ao0 = texture2D(tSSAO, vUv).r;
          float ao1 = texture2D(tSSAO, vUv + vec2(uTexel.x * 1.5, uTexel.y * 1.5)).r;
          float ao2 = texture2D(tSSAO, vUv - vec2(uTexel.x * 1.5, uTexel.y * 1.5)).r;
          float ao3 = texture2D(tSSAO, vUv + vec2(-uTexel.x * 1.5, uTexel.y * 1.5)).r;
          float ao = (ao0 + ao1 + ao2 + ao3) * 0.25;
          col *= mix(1.0, ao, 0.34);
        }

        // Crisp 1-2 px ink outline around unit silhouettes (against floor OR neighboring units).
        float unitEdge = 0.0;
        if (dn.b < 0.25) {
          if (dnL.b > 0.25 || dnR.b > 0.25 || dnU.b > 0.25 || dnD.b > 0.25) unitEdge = 1.0;
        } else {
          if ((dnL.b > 0.25 && abs(dn.b - dnL.b) > 0.005) ||
              (dnR.b > 0.25 && abs(dn.b - dnR.b) > 0.005) ||
              (dnU.b > 0.25 && abs(dn.b - dnU.b) > 0.005) ||
              (dnD.b > 0.25 && abs(dn.b - dnD.b) > 0.005)) unitEdge = 0.72;
        }

        // Low-opacity screen-space depth+normal edge contours on level geometry for illustrated map legibility.
        float archEdge = 0.0;
        if (dn.b < 0.25 && d > 0.1 && d < 180.0) {
          float dJump = 0.0;
          float nJump = 0.0;
          if (dnL.b < 0.25) { dJump = max(dJump, abs(d - dnL.a) / max(1.0, d)); nJump = max(nJump, length(n - (dnL.xy * 2.0 - 1.0))); }
          if (dnR.b < 0.25) { dJump = max(dJump, abs(d - dnR.a) / max(1.0, d)); nJump = max(nJump, length(n - (dnR.xy * 2.0 - 1.0))); }
          if (dnU.b < 0.25) { dJump = max(dJump, abs(d - dnU.a) / max(1.0, d)); nJump = max(nJump, length(n - (dnU.xy * 2.0 - 1.0))); }
          if (dnD.b < 0.25) { dJump = max(dJump, abs(d - dnD.a) / max(1.0, d)); nJump = max(nJump, length(n - (dnD.xy * 2.0 - 1.0))); }
          archEdge = max(smoothstep(0.045, 0.14, dJump), smoothstep(0.32, 0.76, nJump) * 0.75);
        }

        col = mix(col, vec3(0.025, 0.032, 0.055), archEdge * 0.26);
        col = mix(col, vec3(0.012, 0.016, 0.032), unitEdge * 0.92);

        if (uHasBloom > 0.5) {
          col += texture2D(tBloom, vUv).rgb * 0.30;
        }
        float vig = smoothstep(0.58, 1.42, length(vUv - 0.5) * 1.45) * 0.14;
        col *= (1.0 - vig);
        gl_FragColor = vec4(col, 1.0);
        #include <tonemapping_fragment>
        #include <colorspace_fragment>
      }
    `,
    uniforms: {
      tColor: { value: null },
      tDN: { value: null },
      tSSAO: { value: null },
      tBloom: { value: null },
      uTexel: { value: new THREE.Vector2(1 / 640, 1 / 400) },
      uHasSSAO: { value: 0 },
      uHasBloom: { value: 0 },
    },
    depthTest: false, depthWrite: false, toneMapped: true,
  });

  const quadMesh = new THREE.Mesh(quadGeo, compositeMat);
  quadMesh.frustumCulled = false;
  quadScene.add(quadMesh);

  let width = 1, height = 1, tier = "";
  let colorTarget = null, dnTarget = null, ssaoTarget = null, bloomA = null, bloomB = null;

  function disposeTargets() {
    for (const t of [colorTarget, dnTarget, ssaoTarget, bloomA, bloomB]) if (t) t.dispose();
    colorTarget = dnTarget = ssaoTarget = bloomA = bloomB = null;
  }

  function resizeTargets(w, h, q) {
    const rw = Math.max(2, Math.floor(w * renderer.getPixelRatio()));
    const rh = Math.max(2, Math.floor(h * renderer.getPixelRatio()));
    if (rw === width && rh === height && q === tier && colorTarget) return;
    disposeTargets();
    width = rw; height = rh; tier = q;
    const msaa = (isWebGL2 && q !== "low") ? 4 : 0;
    colorTarget = new THREE.WebGLRenderTarget(rw, rh, {
      type: THREE.HalfFloatType,
      minFilter: THREE.LinearFilter,
      magFilter: THREE.LinearFilter,
      samples: msaa,
      depthBuffer: true,
    });
    if (q !== "low") {
      dnTarget = new THREE.WebGLRenderTarget(rw, rh, {
        type: THREE.HalfFloatType,
        minFilter: THREE.NearestFilter,
        magFilter: THREE.NearestFilter,
        depthBuffer: true,
      });
    }
    if (q === "high") {
      const hw = Math.max(2, rw >> 1), hh = Math.max(2, rh >> 1);
      ssaoTarget = new THREE.WebGLRenderTarget(hw, hh, {
        type: THREE.HalfFloatType,
        minFilter: THREE.LinearFilter,
        magFilter: THREE.LinearFilter,
        depthBuffer: false,
      });
      const bw = Math.max(2, rw >> 2), bh = Math.max(2, rh >> 2);
      bloomA = new THREE.WebGLRenderTarget(bw, bh, {
        type: THREE.HalfFloatType,
        minFilter: THREE.LinearFilter,
        magFilter: THREE.LinearFilter,
        depthBuffer: false,
      });
      bloomB = bloomA.clone();
    }
  }

  const savedMats = [];
  function renderDepthNormal() {
    if (!dnTarget) return;
    savedMats.length = 0;
    const fxVis = fxGroup.visible, lnVis = lineGroup.visible, rtVis = routeGroup.visible, edgeVis = vmapEdgeGroup.visible;
    const bpVis = bpGroup.visible;
    fxGroup.visible = false; lineGroup.visible = false; routeGroup.visible = false; vmapEdgeGroup.visible = false;
    if (bpVis) bpGroup.visible = false;

    const isGhost = state.walls === "ghost";
    const useClip = state.look === "model" && (state.walls === "cut" || state.walls === "solid" || isGhost);
    dnClippedMat.clippingPlanes = useClip ? [vmapClip] : [];
    const floorClipOnly = state.look === "model" ? [vmapClip] : [];

    // Swap vmap/floor/arena meshes onto dnClippedMat, skipping ghost walls so translucent glass isn't outlined.
    if (vmapGroup.visible) for (const m of state.vmapMeshes) {
      if (!m.visible || !m.layers.test(camera.layers)) continue;
      savedMats.push(m, m.material, true);
      if (isGhost) m.visible = false;
      else m.material = dnClippedMat;
    }
    if (modelFloorGroup.visible) for (const m of state.modelFloorMeshes) {
      if (!m.visible) continue;
      savedMats.push(m, m.material, true);
      dnClippedMat.clippingPlanes = floorClipOnly;
      m.material = dnClippedMat;
    }
    for (const m of state.navTiles.values()) {
      if (!m.visible) continue;
      savedMats.push(m, m.material, true);
      m.material = dnClippedMat;
    }
    if (demoArenaGroup) {
      demoArenaGroup.traverse((o) => {
        if (!o.isMesh || !o.visible) return;
        savedMats.push(o, o.material, true);
        o.material = dnClippedMat;
      });
    }

    // Tag living/falling unit silhouettes uniquely so neighbors separate with a crisp 1-2 px outline.
    let unitIdx = 1;
    for (const rec of markers.values()) {
      savedMats.push(rec.ring.group, null, rec.ring.group.visible);
      rec.ring.group.visible = false;
      savedMats.push(rec.occGroup, null, rec.occGroup.visible);
      rec.occGroup.visible = false;
      savedMats.push(rec.castDisc, null, rec.castDisc.visible);
      rec.castDisc.visible = false;
      if (rec.totemPulse) { savedMats.push(rec.totemPulse, null, rec.totemPulse.visible); rec.totemPulse.visible = false; }

      const tag = 0.55 + ((unitIdx++ % 40) * 0.01);
      const figRoot = rec.mini && rec.mini.visible ? rec.mini : rec.fig;
      figRoot.traverseVisible((o) => {
        if (!o.isMesh || o === rec.tomb) return;
        savedMats.push(o, o.material, true);
        o.userData.dnTag = tag;
        o.material = dnUnitMat;
      });
      if (rec.tomb && rec.tomb.visible) {
        rec.tomb.traverse((o) => {
          if (!o.isMesh || !o.visible) return;
          savedMats.push(o, o.material, true);
          o.userData.dnTag = 0.6;
          o.material = dnUnitMat;
        });
      }
    }

    const oldBg = scene.background;
    const oldFog = scene.fog;
    scene.background = null;
    scene.fog = null;
    renderer.setRenderTarget(dnTarget);
    renderer.setClearColor(0x000000, 0);
    renderer.clear();
    renderer.render(scene, camera);
    scene.background = oldBg;
    scene.fog = oldFog;

    for (let i = 0; i < savedMats.length; i += 3) {
      const obj = savedMats[i], mat = savedMats[i + 1], vis = savedMats[i + 2];
      if (mat !== null) obj.material = mat;
      obj.visible = vis;
    }
    fxGroup.visible = fxVis; lineGroup.visible = lnVis; routeGroup.visible = rtVis; vmapEdgeGroup.visible = edgeVis;
    bpGroup.visible = bpVis;
  }

  function renderFrame() {
    const q = state.quality;

    // 1) World scene pass into linear HDR render target (MSAA on Med/High, 0 samples on Low)
    renderer.setRenderTarget(colorTarget);
    renderer.clear();
    renderer.render(scene, camera);
    perfStats.worldCalls = renderer.info.render.calls;
    perfStats.worldTris = renderer.info.render.triangles;

    if (q === "low") {
      fxaaMat.uniforms.tColor.value = colorTarget.texture;
      fxaaMat.uniforms.uTexel.value.set(1 / width, 1 / height);
      quadMesh.material = fxaaMat;
      renderer.setRenderTarget(null);
      renderer.render(quadScene, quadCam);
    } else {
      // 2) Depth + Normal + Unit-ID pass
      renderDepthNormal();

      // 3) Optional SSAO (High only)
      let hasSSAO = 0;
      if (q === "high" && ssaoTarget) {
        ssaoMat.uniforms.tDN.value = dnTarget.texture;
        ssaoMat.uniforms.uTexel.value.set(1 / ssaoTarget.width, 1 / ssaoTarget.height);
        ssaoMat.uniforms.uAspect.value = camera.aspect;
        ssaoMat.uniforms.uTanHalfFov.value = Math.tan((camera.fov * Math.PI) / 360);
        quadMesh.material = ssaoMat;
        renderer.setRenderTarget(ssaoTarget);
        renderer.render(quadScene, quadCam);
        hasSSAO = 1;
      }

      // 4) Optional Selective HDR Bloom (High only, threshold > 0.88 so only spell VFX/emissive peaks bloom)
      let hasBloom = 0;
      if (q === "high" && bloomA && bloomB) {
        bloomExtractMat.uniforms.tColor.value = colorTarget.texture;
        quadMesh.material = bloomExtractMat;
        renderer.setRenderTarget(bloomA);
        renderer.render(quadScene, quadCam);

        quadMesh.material = bloomBlurMat;
        bloomBlurMat.uniforms.tTex.value = bloomA.texture;
        bloomBlurMat.uniforms.uDir.value.set(1.2 / bloomA.width, 0);
        renderer.setRenderTarget(bloomB);
        renderer.render(quadScene, quadCam);

        bloomBlurMat.uniforms.tTex.value = bloomB.texture;
        bloomBlurMat.uniforms.uDir.value.set(0, 1.2 / bloomA.height);
        renderer.setRenderTarget(bloomA);
        renderer.render(quadScene, quadCam);
        hasBloom = 1;
      }

      // 5) Composite edges, unit outline, SSAO, bloom, vignette + ACESFilmic + SRGB
      compositeMat.uniforms.tColor.value = colorTarget.texture;
      compositeMat.uniforms.tDN.value = dnTarget.texture;
      compositeMat.uniforms.tSSAO.value = ssaoTarget ? ssaoTarget.texture : null;
      compositeMat.uniforms.tBloom.value = bloomA ? bloomA.texture : null;
      compositeMat.uniforms.uTexel.value.set(1 / width, 1 / height);
      compositeMat.uniforms.uHasSSAO.value = hasSSAO;
      compositeMat.uniforms.uHasBloom.value = hasBloom;
      quadMesh.material = compositeMat;
      renderer.setRenderTarget(null);
      renderer.render(quadScene, quadCam);
    }

    // 6) Overlay HUD billboard sprites (nameplates, role badges, cast icons, skulls, FCT) cleanly un-outlined.
    const prevAuto = renderer.autoClear;
    renderer.autoClear = false;
    renderer.clearDepth();
    renderer.render(hudScene, camera);
    renderer.autoClear = prevAuto;
  }

  return { resize: resizeTargets, renderFrame, dispose: disposeTargets };
}

const postPipeline = createPostPipeline();

function applyQualityTier(pref, level = 0) {
  state.qualityPref = pref;
  state.autoLevel = level;
  const auto = pref === "auto" ? autoLevels[level] : null;
  const tier = auto ? auto.tier : pref;
  state.quality = tier;
  const cfg = QUALITY_TIERS[tier];
  const shadowSize = auto ? auto.shadow : cfg.shadowSize;
  renderer.setPixelRatio(Math.min(window.devicePixelRatio || 1, auto ? auto.dpr : cfg.maxDpr));
  archUniforms.uQualityTier.value = cfg.tier;
  if (sun.shadow.mapSize.width !== shadowSize) {
    sun.shadow.mapSize.set(shadowSize, shadowSize);
    if (sun.shadow.map) { sun.shadow.map.dispose(); sun.shadow.map = null; }
    renderer.shadowMap.needsUpdate = true;
  }
  const label = auto && shadowSize === 512 ? "Low" : cfg.label;
  const qa = $("qualityActive");
  if (qa) {
    qa.textContent = auto ? "Auto (" + label + ")" : label;
    qa.title = "DPR " + renderer.getPixelRatio() + " · " + shadowSize + " px shadows";
  }
  const select = $("quality");
  if (select) {
    select.value = pref;
    if (select.options) select.options[0].textContent = auto ? "Auto (" + label + ")" : "Auto";
  }
  perfStats.samples.length = 0;
  perfStats.slowMs = perfStats.fastMs = 0;
  perfStats.lastActive = null;
  resize();
}

function sampleFrame(now, renderMs, active) {
  const stats = perfStats;
  stats.lastRenderMs = renderMs;
  const elapsed = stats.lastActive === null ? 0 : now - stats.lastActive;
  stats.lastActive = active ? now : null;
  if (!active || elapsed <= 0 || elapsed > 350 || renderMs > 350) {
    stats.slowMs = stats.fastMs = 0;
    return;
  }
  // rAF also catches GPU backpressure. A normal 60 Hz vsync wait is not render work.
  const ms = elapsed > 21 ? Math.max(renderMs, elapsed) : renderMs;
  const samples = stats.samples;
  samples.push(ms);
  if (samples.length > 24) samples.shift();
  let sum = 0;
  for (const t of samples) sum += t;
  stats.avgMs = sum / samples.length;
  if (state.qualityPref !== "auto") return;
  stats.slowMs = stats.avgMs > 22 ? stats.slowMs + elapsed : 0;
  stats.fastMs = stats.avgMs < 12 ? stats.fastMs + elapsed : 0;
  const direction = stats.slowMs >= 2000 ? 1 : stats.fastMs >= 10000 ? -1 : 0;
  if (!direction) return;
  const dpr = window.devicePixelRatio || 1;
  const current = autoLevels[state.autoLevel];
  for (let i = state.autoLevel + direction; autoLevels[i]; i += direction) {
    const next = autoLevels[i];
    if (next.tier !== current.tier || next.shadow !== current.shadow ||
        Math.min(dpr, current.dpr) !== Math.min(dpr, next.dpr)) {
      applyQualityTier("auto", i);
      break;
    }
  }
}

function resize() {
  invalidate();
  canvasRect = canvas.getBoundingClientRect();
  bossBounds = bossPanel.getBoundingClientRect();
  const w = Math.round(canvasRect.width) || 640, h = Math.round(canvasRect.height) || 400;
  renderer.setSize(w, h, false);
  camera.aspect = w / Math.max(1, h);
  camera.updateProjectionMatrix();
  postPipeline.resize(w, h, state.quality);
}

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
    if (id !== state.hover) { invalidate(); state.hover = id; updateLabels(); }
    return;
  }
  invalidate();
  const dx = e.clientX - drag.x, dy = e.clientY - drag.y;
  drag.x = e.clientX;
  drag.y = e.clientY;
  drag.moved += Math.abs(dx) + Math.abs(dy);
  if (drag.moved >= 5 && state.camPreset !== "free") {
    switchDragToFree();
  }
  if (drag.button === 0) {
    cam.theta -= dx * 0.006;
    cam.phi = Math.max(0.12, Math.min(1.48, cam.phi - dy * 0.005));
  } else {
    // Right button pans focus over the ground cleanly in Free mode.
    const k = cam.radius * 0.0016;
    const sin = Math.sin(cam.theta), cos = Math.cos(cam.theta);
    state.focus.x -= (sin * dx + cos * dy) * k;
    state.focus.z += (cos * dx - sin * dy) * k;
    cam.target.x = state.focus.x;
    cam.target.z = state.focus.z;
    state.focusSet = true;
  }
});
canvas.addEventListener("wheel", (e) => {
  e.preventDefault();
  const step = Math.sign(e.deltaY);
  if (!step) return;
  const factor = 1 + step * 0.12;
  if (state.camPreset === "tactical" || state.camPreset === "iso") {
    if (state.followMode === "unit") {
      state.zoomMult = Math.max(8 / 24, Math.min(90 / 24, state.zoomMult * factor));
    } else {
      state.zoomMult = Math.max(0.45, Math.min(3.2, state.zoomMult * factor));
    }
  } else if (state.camPreset === "shoulder") {
    cam.radius = Math.max(4, Math.min(40, cam.radius * factor));
  } else {
    cam.radius = Math.max(6, Math.min(220, cam.radius * factor));
  }
  state.lastZoom = performance.now();
}, { passive: false });
canvas.addEventListener("contextmenu", (e) => e.preventDefault());

// Keyboard: 1-4 Perspectives (Tactical/Iso/Shoulder/Free), F Fight, Esc back to Fight, B boss, Tab unit, W walls, Space pause.
function togglePause() {
  if (state.mode === "replay") {
    if (!state.replayFrames.length) return;
    state.timeline = Core.playPause(state.timeline);
    $("play").textContent = state.timeline.playing ? "Pause" : "Play";
    state.paused = !state.timeline.playing;
  } else {
    state.paused = !state.paused;
  }
  updateStatusPill();
}

window.addEventListener("keydown", (e) => {
  const tag = e.target && e.target.tagName;
  if (tag === "INPUT" || tag === "SELECT" || tag === "TEXTAREA") return;
  if (e.key === "Tab") {
    e.preventDefault();
    const n = Core.nextUnit([...state.unitsById.values()], state.selected, e.shiftKey ? -1 : 1);
    if (n) setFollow("unit", n.id, { openPopover: false });
    return;
  }
  if (e.code === "Space" || e.key === " ") {
    e.preventDefault();
    if (e.repeat) return;
    togglePause();
    return;
  }
  if (e.key === "Escape") {
    closeHeaderPopovers();
    state.popoverUnitId = "";
    resetToFightView();
    return;
  }
  if (e.key === "1") { setViewPreset("tactical"); return; }
  if (e.key === "2") { setViewPreset("iso"); return; }
  if (e.key === "3") { setViewPreset("shoulder"); return; }
  if (e.key === "4") { setViewPreset("free"); return; }
  const k = e.key.toLowerCase();
  if (k === "f") {
    setFollow("fight", "");
    if (state.camPreset === "free" || state.camPreset === "shoulder") setViewPreset("iso");
    return;
  }
  if (k === "b") {
    const boss = Core.pickBoss([...state.unitsById.values()], state.selected);
    if (boss) setFollow("unit", boss.id, { openPopover: true });
    return;
  }
  if (e.key === "PageUp") {
    e.preventDefault();
    stepElevationBy(1);
    return;
  }
  if (e.key === "PageDown") {
    e.preventDefault();
    stepElevationBy(-1);
    return;
  }
  if (k === "w" && state.camPreset !== "free") {
    const cur = VALID_WALLS.indexOf(state.walls);
    setWallsMode(VALID_WALLS[(cur + 1) % VALID_WALLS.length]);
    return;
  }
  if (k === "shift" || "wasdqe".includes(k)) {
    state.keys.add(k === "shift" ? "shift" : k);
    if (state.camPreset === "free") e.preventDefault();
  }
});
window.addEventListener("keyup", (e) => state.keys.delete(e.key.toLowerCase()));
window.addEventListener("blur", () => state.keys.clear());

// ---------------------------------------------------------------- tiles & extruded dungeon walls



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
  restoreAllFades();
  groundChanged();
  detachLayer(tileGroup, false);
  detachLayer(wallGroup, false);
  detachLayer(bpGroup, false);
  detachLayer(modelFloorGroup, true);
  if (state.modelFloorEdges) state.modelFloorEdges.material.dispose();
  state.navTiles.clear();
  state.navWalls = [];
  state.bpLevels = [];
  state.bpWalls = [];
  state.bpEdgeMeshes = [];
  state.modelFloorMeshes = [];
  state.modelFloorEdges = state.bpConnectors = null;
  state.bpLastPartyX = NaN;
  state.bpLastPartyZ = NaN;
  state.navElev = null;
  state.navSceneRef = null;
  state.elevLocalX = NaN;
  state.elevLocalZ = NaN;
}

function injectStoneBandDim(mat) {
  mat.onBeforeCompile = (shader) => {
    shader.uniforms.uFocusFloorY = archUniforms.uFocusFloorY;
    shader.uniforms.uManualBand = archUniforms.uManualBand;
    shader.vertexShader = shader.vertexShader
      .replace("#include <common>", "#include <common>\nvarying float vStoneWY;")
      .replace("#include <begin_vertex>", "#include <begin_vertex>\nvStoneWY = (modelMatrix * vec4(transformed, 1.0)).y;");
    shader.fragmentShader = shader.fragmentShader
      .replace("#include <common>", "#include <common>\nvarying float vStoneWY;\nuniform float uFocusFloorY;\nuniform float uManualBand;")
      .replace(
        "#include <color_fragment>",
        "#include <color_fragment>\n" +
        "float stDy = vStoneWY - uFocusFloorY;\n" +
        "if (uManualBand > 0.5 && stDy < -0.6) {\n" +
        "  float stFade = clamp((-0.6 - stDy) / 7.5, 0.0, 0.74);\n" +
        "  diffuseColor.rgb = mix(diffuseColor.rgb, vec3(0.032, 0.040, 0.062), stFade);\n" +
        "}\n",
      );
  };
}

// Assemble a detached layer so raycasts and rendering never see a half-installed map.
function newLayer() {
  return { navTiles: new Map(), modelFloorMeshes: [], navWalls: [], bpLevels: [], bpWalls: [], bpEdgeMeshes: [],
    vmapMeshes: [], vmapEdges: [], groups: new Map() };
}

function addPart(layer, part) {
  const geo = new THREE.BufferGeometry();
  for (const name of ["position", "normal", "uv", "color", "aAO"]) {
    if (part[name]) geo.setAttribute(name, new THREE.BufferAttribute(part[name], name === "uv" ? 2 : name === "aAO" ? 1 : 3));
  }
  if (part.index) geo.setIndex(new THREE.BufferAttribute(part.index, 1));
  geo.boundingSphere = new THREE.Sphere(new THREE.Vector3().fromArray(part.sphere), part.sphere[3]);
  if (part.bounds) geo.boundingBox = new THREE.Box3().setFromArray(part.bounds);
  if (part.floorIndex) routeSurfaces.set(geo, makeRouteSurface(geo, part));
  const { key, kind, cx, cy, cz } = part;
  const m2 = kind === "m2";
  let obj, parent;
  switch (part.type) {
    case "vmap":
      obj = new THREE.Mesh(geo, m2 ? clayM2Mat : clayWmoMat);
      obj.name = "vmap " + part.name;
      obj.userData = { kind, wmo: true, vmap: true };
      obj.receiveShadow = true;
      layer.vmapMeshes.push(obj);
      parent = vmapGroup;
      break;
    case "edge":
      obj = new THREE.LineSegments(geo, m2 ? vmapEdgeM2Mat : vmapEdgeWmoMat);
      obj.userData = { kind, vmapEdge: true };
      obj.renderOrder = 2;
      layer.vmapEdges.push(obj);
      parent = vmapEdgeGroup;
      break;
    case "tile":
      obj = new THREE.Mesh(geo, new THREE.MeshStandardMaterial({
        vertexColors: true, map: floorContourMap(), roughness: 0.92, metalness: 0.06, side: THREE.DoubleSide,
      }));
      injectStoneBandDim(obj.material);
      obj.name = "tile " + key;
      obj.userData.key = key;
      obj.receiveShadow = true;
      layer.navTiles.set(key, obj);
      parent = tileGroup;
      break;
    case "modelFloor":
      obj = new THREE.Mesh(geo, modelFloorMat);
      obj.name = "mfloor " + key;
      obj.userData.navFloor = true;
      obj.receiveShadow = true;
      obj.renderOrder = 1;
      layer.modelFloorMeshes.push(obj);
      parent = modelFloorGroup;
      break;
    case "drop":
      obj = new THREE.LineSegments(geo, new THREE.LineBasicMaterial({
        color: 0x161d2b, transparent: true, opacity: 0.85, clippingPlanes: [vmapClip],
      }));
      obj.renderOrder = 2;
      layer.modelFloorEdges = obj;
      parent = modelFloorGroup;
      break;
    case "wall":
      obj = new THREE.Mesh(geo, new THREE.MeshStandardMaterial({
        map: wallGradientMap(), transparent: true, opacity: 0.82, depthWrite: false,
        side: THREE.DoubleSide, roughness: 0.88, metalness: 0.08,
      }));
      obj.name = "wall " + key;
      obj.userData = { wmo: true, navWall: true, cx, cz };
      obj.renderOrder = 1;
      layer.navWalls.push(obj);
      parent = wallGroup;
      break;
    case "level":
      obj = new THREE.Mesh(geo, new THREE.MeshBasicMaterial({
        color: 0x16396b, transparent: true, opacity: 0.42, depthWrite: true, side: THREE.DoubleSide,
      }));
      obj.userData = { midY: part.midY, cx, cz };
      layer.bpLevels.push(obj);
      parent = bpGroup;
      break;
    case "bpWall":
      obj = new THREE.Mesh(geo, new THREE.MeshBasicMaterial({
        color: 0x3b82f6, transparent: true, opacity: 0.24, depthWrite: false, side: THREE.DoubleSide,
      }));
      obj.userData = { cx, cy, cz };
      obj.renderOrder = 1;
      layer.bpWalls.push(obj);
      parent = bpGroup;
      break;
    case "bpEdge":
      obj = new THREE.LineSegments(geo, new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.85 }));
      obj.userData = { cx, cy, cz, eMeta: part.eMeta };
      obj.renderOrder = 2;
      layer.bpEdgeMeshes.push(obj);
      parent = bpGroup;
      break;
    case "connectors":
      obj = new THREE.LineSegments(geo, new THREE.LineDashedMaterial({
        color: 0xfbbf24, dashSize: 0.75, gapSize: 0.45, transparent: true, opacity: 0.9,
      }));
      obj.computeLineDistances();
      obj.renderOrder = 3;
      layer.bpConnectors = obj;
      parent = bpGroup;
      break;
  }
  if (!layer.groups.has(parent)) layer.groups.set(parent, new THREE.Group());
  layer.groups.get(parent).add(obj);
}

function attachLayer(layer) {
  for (const [parent, group] of layer.groups) parent.add(group);
  invalidate();
}

// All loads and disposals share one frame budget, even when multiple worker replies arrive together.
const sceneJobs = [];
function runSceneJobs() {
  const until = performance.now() + 3;
  do {
    const job = sceneJobs[0];
    try {
      if (!job.step()) continue;
      job.resolve();
    } catch (err) { job.reject(err); }
    sceneJobs.shift();
  } while (sceneJobs.length && performance.now() < until);
  if (sceneJobs.length) requestAnimationFrame(runSceneJobs);
}
function sliceScene(step) {
  return new Promise((resolve, reject) => {
    if (sceneJobs.push({ step, resolve, reject }) === 1) requestAnimationFrame(runSceneJobs);
  });
}

function detachLayer(parent, sharedMaterial) {
  for (const group of parent.children.slice()) {
    if (!group.isGroup) continue;
    parent.remove(group);
    let i = 0;
    sliceScene(() => {
      const obj = group.children[i++];
      obj.geometry.dispose();
      if (!sharedMaterial) obj.material.dispose();
      return i >= group.children.length;
    });
  }
}

let sceneWorker, workerSerial = 0;
const pendingBuilds = new Map();
function getSceneWorker() {
  if (sceneWorker !== undefined) return sceneWorker;
  if (typeof Worker === "undefined") return null;
  try {
    sceneWorker = new Worker("./scene-worker.js", { type: "module" });
    sceneWorker.onmessage = ({ data }) => {
      const job = pendingBuilds.get(data.id);
      if (!job) return;
      if (!job.current()) { job.resolve(null); return; }
      if (data.batch) { job.parts.push(...data.batch); return; }
      if (data.error) job.reject(new Error(data.error));
      else job.resolve(data.result);
    };
    sceneWorker.onerror = () => {
      sceneWorker.terminate();
      sceneWorker = null;
      for (const job of pendingBuilds.values()) job.resolve(null);
      pendingBuilds.clear();
    };
  } catch (_) { sceneWorker = null; }
  return sceneWorker;
}

async function prepareMap(kind, blob, opts, current) {
  const parts = [];
  const worker = getSceneWorker();
  let meta;
  if (worker) {
    const id = ++workerSerial;
    try {
      meta = await new Promise((resolve, reject) => {
        pendingBuilds.set(id, { parts, resolve, reject, current });
        worker.postMessage({ id, kind, blob, opts });
      });
    } finally { pendingBuilds.delete(id); }
  }
  if (!current()) return null;
  if (meta == null) {
    // The same builders also work in viewers where module workers are unavailable.
    const json = JSON.parse(await blob.text());
    if (!current()) return null;
    if (kind === "index") return Core.normalizeIndex(json);
    if (kind === "placements") return Core.normalizePlacements(json);
    const input = kind === "edges" ? { source: Core.decodeVmapAnswer(json), cave: opts.cave } : json;
    meta = SceneBuild.prepare(Core, kind, input, opts);
  }
  if (kind === "index" || kind === "placements") return meta;
  const layer = newLayer(), items = meta.parts || parts;
  let i = 0;
  if (items.length) await sliceScene(() => {
    if (!current()) return true;
    addPart(layer, items[i++]);
    return i === items.length;
  });
  return current() ? { layer, meta, blob, opts } : null;
}

async function fetchMap(kind, url, current) {
  const r = await fetch(url, { cache: "default" });
  if (!r.ok) {
    const problem = await r.json().catch(() => null);
    const err = new Error(problem?.message || problem?.reason || "HTTP " + r.status);
    err.status = r.status;
    throw err;
  }
  const blob = await r.blob();
  return current() ? prepareMap(kind, blob, localElevOpts(), current) : null;
}

// The worker already sampled local floors. A moving focus can invalidate that sample in flight.
function rememberElevationFocus(opts) {
  if (opts) {
    state.elevLocalX = opts.focusX;
    state.elevLocalZ = opts.focusZ;
  }
}

function installTiles({ layer, meta, opts }, url) {
  clearNavTiles();
  const sc = meta.info;
  state.scene = sc;
  state.navTiles = layer.navTiles;
  state.navWalls = layer.navWalls;
  state.modelFloorMeshes = layer.modelFloorMeshes;
  state.modelFloorEdges = layer.modelFloorEdges;
  state.bpLevels = layer.bpLevels;
  state.bpWalls = layer.bpWalls;
  state.bpEdgeMeshes = layer.bpEdgeMeshes;
  state.bpConnectors = layer.bpConnectors;
  attachLayer(layer);
  bpGridPlane.position.y = sc.low - 0.65;
  state.navSceneRef = meta.source || { tiles: meta.tiles };
  state.navElev = meta.elevation;
  rememberElevationFocus(opts);
  scheduleFloorAOBake(url);
  refreshElevationInfo();
  state.sceneKey = url;
  applyTileVisibility();
  if (sc.note || sc.truncated) setStatus(sc.note || "The mesh was cut to its tile or triangle budget around you.", true);
}

let vmapInput = null;
function installVmap({ layer, meta, blob, opts }, key) {
  clearVmap();
  if (!layer.vmapMeshes.length) return;
  vmapInput = blob || meta;
  state.vmapMeshes = layer.vmapMeshes;
  state.vmapIsCave = meta.cave;
  state.vmapElev = meta.elevation;
  rememberElevationFocus(opts);
  archUniforms.uTerrainStyle.value = meta.cave ? 1 : 0;
  nextCaveCeilProbe = 0;
  attachLayer(layer);
  state.vmapKey = key || "vmap";
  scheduleVmapAOBake(state.vmapKey);
  refreshElevationInfo();
  if (!state.lookManual) {
    state.look = "model";
    if ($("look")) $("look").value = "model";
  }
  syncWallsUI();
  applyLook();
}

function demoLayer(kind, input) {
  const layer = newLayer();
  const meta = SceneBuild.prepare(Core, kind, input, localElevOpts());
  for (const part of meta.parts) addPart(layer, part);
  return { layer, meta };
}
function buildTiles(json, url) { installTiles(demoLayer("nav", json), url); }
function buildVmapInstances(raw, key) { installVmap(demoLayer("vmap", raw), key); }

async function ensureVmapEdges() {
  if (state.vmapEdgesBuilt || !state.vmapMeshes.length) return;
  state.vmapEdgesBuilt = true;
  const input = vmapInput;
  try {
    const result = input.source ? demoLayer("edges", input)
      : await prepareMap("edges", input, { cave: state.vmapIsCave }, () => input === vmapInput);
    if (!result || vmapInput !== input) return;
    state.vmapEdges = result.layer.vmapEdges;
    attachLayer(result.layer);
    vmapInput = null;
    applyModelToggle();
  } catch (err) {
    if (vmapInput === input) { state.vmapEdgesBuilt = false; setStatus(String(err), true); }
  }
}

// Shared uniforms & shader injection for Model architectural look:
// - Walkable vmap faces (normal.y > 0.65) always read as warm limestone #c8bfb0 with a subtle 2 yd grid even without navmesh
// - Vertical walls/pillars read as contrasting darker slate #565b66 with clean #1e2330 cut-away caps
// - Lower floors darken gently by height difference so levels separate clearly
const archUniforms = {
  uFocusFloorY: { value: 0 },
  uCutLook: { value: 1.0 },
  uQualityTier: { value: QUALITY_TIERS[state.quality].tier },
  uTerrainStyle: { value: 0.0 }, // 0 = masonry WMO rooms, 1 = natural cave/rock cavern
  uCutY: { value: 60.0 },
  uManualBand: { value: initElevMode === "manual" ? 1.0 : 0.0 },
};

function setupAOWorker() {
  if (!aoState.worker || aoState.worker._bound) return;
  aoState.worker._bound = true;
  aoState.worker.onmessage = (ev) => {
    invalidate();
    const msg = ev.data;
    if (!msg) return;
    if ((msg.type === "vmapAOBatch" || msg.type === "vmapAO") && msg.key === state.vmapKey) {
      for (const r of msg.results || []) {
        const mesh = state.vmapMeshes[r.id];
        const attr = mesh && mesh.geometry && mesh.geometry.getAttribute("aAO");
        if (attr && r.ao && attr.array.length === r.ao.length) {
          attr.array.set(r.ao);
          attr.needsUpdate = true;
        }
      }
      if (msg.type === "vmapAO") {
        aoState.vmapBakedKey = msg.key;
        aoState.status = "vmap+ready";
        if (state.modelFloorMeshes.length) scheduleFloorAOBake(state.sceneKey);
      } else {
        aoState.status = "vmap-stream";
      }
    } else if (msg.type === "floorAO" && msg.key === state.sceneKey) {
      for (const r of msg.results || []) {
        const mesh = state.modelFloorMeshes[r.id];
        const attr = mesh && mesh.geometry && mesh.geometry.getAttribute("aAO");
        if (attr && r.ao && attr.array.length === r.ao.length) {
          attr.array.set(r.ao);
          attr.needsUpdate = true;
        }
      }
      aoState.floorBakedKey = msg.key;
      aoState.status = "vmap+floor";
    }
  };
}
setupAOWorker();

function scheduleVmapAOBake(key) {
  if (!aoState.worker || !state.vmapMeshes.length) return;
  const meshes = [];
  const transfers = [];
  for (let i = 0; i < state.vmapMeshes.length; i++) {
    const m = state.vmapMeshes[i];
    const pAttr = m.geometry.getAttribute("position");
    const nAttr = m.geometry.getAttribute("normal");
    const iAttr = m.geometry.getIndex();
    if (!pAttr || !iAttr) continue;
    const posCopy = new Float32Array(pAttr.array);
    const normCopy = nAttr ? new Float32Array(nAttr.array) : null;
    const idxCopy = iAttr.array instanceof Uint32Array ? new Uint32Array(iAttr.array) : new Uint16Array(iAttr.array);
    meshes.push({ id: i, isM2: m.userData.kind === "m2", positions: posCopy, normals: normCopy, indices: idxCopy });
    transfers.push(posCopy.buffer, idxCopy.buffer);
    if (normCopy) transfers.push(normCopy.buffer);
  }
  if (!meshes.length) return;
  const fx = state.focus.x || 0, fz = state.focus.z || 0;
  meshes.sort((a, b) => {
    const ma = state.vmapMeshes[a.id], mb = state.vmapMeshes[b.id];
    const ca = ma && ma.geometry && ma.geometry.boundingSphere ? ma.geometry.boundingSphere.center : null;
    const cb = mb && mb.geometry && mb.geometry.boundingSphere ? mb.geometry.boundingSphere.center : null;
    const da = ca ? (ca.x - fx) * (ca.x - fx) + (ca.z - fz) * (ca.z - fz) : 1e9;
    const db = cb ? (cb.x - fx) * (cb.x - fx) + (cb.z - fz) * (cb.z - fz) : 1e9;
    return da - db;
  });
  aoState.status = "baking-vmap";
  aoState.worker.postMessage({ type: "bakeVmap", key, meshes }, transfers);
}

function scheduleFloorAOBake(key) {
  if (!aoState.worker || !state.modelFloorMeshes.length || aoState.vmapBakedKey !== state.vmapKey) return;
  const tiles = [];
  const transfers = [];
  for (let i = 0; i < state.modelFloorMeshes.length; i++) {
    const m = state.modelFloorMeshes[i];
    const pAttr = m.geometry.getAttribute("position");
    const nAttr = m.geometry.getAttribute("normal");
    if (!pAttr) continue;
    const posCopy = new Float32Array(pAttr.array);
    const normCopy = nAttr ? new Float32Array(nAttr.array) : null;
    tiles.push({ id: i, positions: posCopy, normals: normCopy });
    transfers.push(posCopy.buffer);
    if (normCopy) transfers.push(normCopy.buffer);
  }
  if (!tiles.length) return;
  aoState.status = "baking-floors";
  aoState.worker.postMessage({ type: "bakeFloors", key, tiles }, transfers);
}

function injectArchShader(mat, isWall) {
  mat.onBeforeCompile = (shader) => {
    shader.uniforms.uFocusFloorY = archUniforms.uFocusFloorY;
    shader.uniforms.uCutLook = archUniforms.uCutLook;
    shader.uniforms.uQualityTier = archUniforms.uQualityTier;
    shader.uniforms.uTerrainStyle = archUniforms.uTerrainStyle;
    shader.uniforms.uCutY = archUniforms.uCutY;
    shader.uniforms.uManualBand = archUniforms.uManualBand;
    shader.vertexShader = shader.vertexShader
      .replace("#include <common>", "#include <common>\nattribute float aAO;\nvarying vec3 vArchWPos;\nvarying vec3 vArchWNorm;\nvarying float vArchAO;")
      .replace("#include <begin_vertex>", "#include <begin_vertex>\nvArchWPos = (modelMatrix * vec4(transformed, 1.0)).xyz;\nvArchWNorm = normalize(mat3(modelMatrix) * normal);\nvArchAO = aAO;");
    const commonHelpers =
      "#include <common>\n" +
      "varying vec3 vArchWPos;\n" +
      "varying vec3 vArchWNorm;\n" +
      "varying float vArchAO;\n" +
      "uniform float uFocusFloorY;\n" +
      "uniform float uCutLook;\n" +
      "uniform float uQualityTier;\n" +
      "uniform float uTerrainStyle;\n" +
      "uniform float uCutY;\n" +
      "uniform float uManualBand;\n" +
      "float archHash21(vec2 p) {\n" +
      "  p = fract(p * vec2(123.34, 456.21));\n" +
      "  p += dot(p, p + 45.32);\n" +
      "  return fract(p.x * p.y);\n" +
      "}\n" +
      "float archNoise(vec2 p) {\n" +
      "  vec2 i = floor(p); vec2 f = fract(p);\n" +
      "  f = f * f * (3.0 - 2.0 * f);\n" +
      "  return mix(mix(archHash21(i), archHash21(i + vec2(1.0, 0.0)), f.x),\n" +
      "             mix(archHash21(i + vec2(0.0, 1.0)), archHash21(i + vec2(1.0, 1.0)), f.x), f.y);\n" +
      "}\n" +
      "float archRockFbm(vec2 p) {\n" +
      "  float n = 0.56 * archNoise(p);\n" +
      "  p = mat2(0.8, 0.6, -0.6, 0.8) * p * 2.13 + vec2(13.7, 7.1);\n" +
      "  n += 0.28 * archNoise(p);\n" +
      "  p = mat2(0.8, 0.6, -0.6, 0.8) * p * 2.07 + vec2(4.3, 19.2);\n" +
      "  n += 0.16 * archNoise(p);\n" +
      "  return n;\n" +
      "}\n" +
      "vec3 archCaveFloorCol(vec2 xz, float qTier) {\n" +
      "  vec3 baseCol = vec3(0.118, 0.126, 0.148);\n" +
      "  if (qTier < 0.5) return baseCol;\n" +
      "  float broad = archRockFbm(xz * 0.085);\n" +
      "  float mid = archRockFbm(xz * 0.24 + vec2(7.3, 19.1));\n" +
      "  float grain = archNoise(xz * 1.45);\n" +
      "  float fissure = smoothstep(0.014, 0.060, abs(archRockFbm(xz * 0.19 + vec2(broad * 0.85)) - 0.50));\n" +
      "  vec3 col = baseCol * (0.86 + 0.24 * broad) * (0.93 + 0.14 * mid) * (0.96 + 0.08 * grain);\n" +
      "  return mix(col * 0.84, col, fissure);\n" +
      "}\n" +
      "void archStonePattern(vec2 p, vec2 blockScale, float stagger, out float grout, out float cellTone, out float grain) {\n" +
      "  vec2 st = p / blockScale;\n" +
      "  float row = floor(st.y);\n" +
      "  st.x += mod(row, 2.0) * stagger;\n" +
      "  vec2 cell = floor(st);\n" +
      "  vec2 uv = fract(st);\n" +
      "  float j = (archHash21(cell) - 0.5) * 0.08;\n" +
      "  vec2 d = min(uv, 1.0 - uv);\n" +
      "  vec2 fw = max(fwidth(st), vec2(0.015));\n" +
      "  float gx = smoothstep(0.022, 0.022 + fw.x * 1.4, d.x);\n" +
      "  float gy = smoothstep(0.028, 0.028 + fw.y * 1.4, d.y);\n" +
      "  grout = gx * gy;\n" +
      "  cellTone = clamp(0.95 + j + 0.03 * archHash21(cell + 17.3), 0.88, 1.05);\n" +
      "  grain = uQualityTier > 1.5 ? (0.96 + 0.08 * archNoise(p * 3.1)) : 1.0;\n" +
      "}\n";
    const fragBlock =
      "#include <color_fragment>\n" +
      "float stoneGrout = 1.0;\n" +
      "if (uTerrainStyle > 0.5) {\n" +
      (isWall
        ? "  if (!gl_FrontFacing) {\n" +
          "    diffuseColor.rgb = vec3(0.014, 0.018, 0.028);\n" +
          "  } else {\n" +
          "    vec3 floorRock = archCaveFloorCol(vArchWPos.xz, uQualityTier);\n" +
          "    float wallMix = 1.0 - smoothstep(0.46, 0.80, vArchWNorm.y);\n" +
          "    float strata = uQualityTier >= 0.5 ? archRockFbm(vec2(vArchWPos.x * 0.14 + vArchWPos.z * 0.14, vArchWPos.y * 0.52 + archNoise(vArchWPos.xz * 0.12) * 1.4)) : 0.5;\n" +
          "    float crag = uQualityTier >= 0.5 ? archNoise(vArchWPos.xz * 0.85 + vec2(0.0, vArchWPos.y * 0.7)) : 0.5;\n" +
          "    vec3 wallRock = vec3(0.032, 0.036, 0.048) * (0.72 + 0.65 * strata) * (0.88 + 0.24 * crag);\n" +
          "    diffuseColor.rgb = mix(floorRock, wallRock, wallMix);\n" +
          "    stoneGrout = mix(0.85, 0.55 + 0.45 * strata, wallMix);\n" +
          "    if (uCutLook > 0.5 && wallMix > 0.25) {\n" +
          "      float cutBand = 1.0 - smoothstep(0.0, 0.70, abs(vArchWPos.y - uCutY));\n" +
          "      diffuseColor.rgb = mix(diffuseColor.rgb, vec3(0.17, 0.19, 0.24), cutBand * 0.68);\n" +
          "    }\n" +
          "  }\n"
        : "  vec3 caveF = archCaveFloorCol(vArchWPos.xz, uQualityTier);\n" +
          "  float slopeM = 1.0 - smoothstep(0.55, 0.90, vArchWNorm.y);\n" +
          "  diffuseColor.rgb = mix(caveF, vec3(0.042, 0.046, 0.060), slopeM * 0.72);\n" +
          "  stoneGrout = 0.85;\n") +
      "} else if (uQualityTier < 0.5) {\n" +
      (isWall
        ? "  if (!gl_FrontFacing) diffuseColor.rgb = vec3(0.045, 0.058, 0.088);\n" +
          "  else if (vArchWNorm.y > 0.76) {\n" +
          "    vec2 gf = abs(fract(vArchWPos.xz * 0.5) - 0.5);\n" +
          "    float gLine = 1.0 - smoothstep(0.45, 0.495, max(gf.x, gf.y));\n" +
          "    diffuseColor.rgb = diffuseColor.rgb * (0.86 + 0.14 * gLine);\n" +
          "  } else if (uCutLook > 0.5) diffuseColor.rgb = mix(vec3(0.055, 0.068, 0.095), diffuseColor.rgb, 0.45);\n"
        : "  vec2 nfg = abs(fract(vArchWPos.xz * 0.5) - 0.5);\n" +
          "  diffuseColor.rgb *= (0.94 + 0.06 * (1.0 - smoothstep(0.45, 0.495, max(nfg.x, nfg.y))));\n") +
      "} else {\n" +
      (isWall
        ? "  if (!gl_FrontFacing) {\n" +
          "    diffuseColor.rgb = vec3(0.045, 0.058, 0.088);\n" +
          "  } else if (vArchWNorm.y > 0.76) {\n" +
          "    float gr, ct, gn;\n" +
          "    archStonePattern(vArchWPos.xz, vec2(1.85, 1.50), 0.5, gr, ct, gn);\n" +
          "    stoneGrout = gr;\n" +
          "    vec3 stoneBase = diffuseColor.rgb * 1.04;\n" +
          "    diffuseColor.rgb = mix(stoneBase * 0.72, stoneBase * ct * gn, 0.42 + 0.58 * gr);\n" +
          "  } else {\n" +
          "    float hCoord = abs(vArchWNorm.x) > abs(vArchWNorm.z) ? vArchWPos.z : vArchWPos.x;\n" +
          "    float gr, ct, gn;\n" +
          "    archStonePattern(vec2(hCoord, vArchWPos.y), vec2(1.95, 0.92), 0.5, gr, ct, gn);\n" +
          "    stoneGrout = gr;\n" +
          "    vec3 wallBase = uCutLook > 0.5 ? mix(vec3(0.052, 0.064, 0.092), diffuseColor.rgb, 0.40) : diffuseColor.rgb;\n" +
          "    diffuseColor.rgb = mix(wallBase * 0.70, wallBase * ct * gn, 0.35 + 0.65 * gr);\n" +
          "    if (uCutLook > 0.5) {\n" +
          "      float cutBand = 1.0 - smoothstep(0.0, 0.32, abs(vArchWPos.y - uCutY));\n" +
          "      diffuseColor.rgb = mix(diffuseColor.rgb, vec3(0.18, 0.21, 0.28), cutBand * 0.55);\n" +
          "    }\n" +
          "  }\n"
        : "  float gr, ct, gn;\n" +
          "  archStonePattern(vArchWPos.xz, vec2(1.85, 1.50), 0.5, gr, ct, gn);\n" +
          "  stoneGrout = gr;\n" +
          "  vec3 navCol = mix(diffuseColor.rgb * 0.76, diffuseColor.rgb * ct * gn, 0.42 + 0.58 * gr);\n" +
          "  float navSlope = 1.0 - smoothstep(0.65, 0.93, vArchWNorm.y);\n" +
          "  diffuseColor.rgb = mix(navCol, navCol * vec3(0.76, 0.72, 0.66), navSlope * 0.65);\n") +
      "}\n" +
      "diffuseColor.rgb *= mix(1.0, clamp(vArchAO, 0.58, 1.0), 0.62);\n" +
      "float floorDy = vArchWPos.y - uFocusFloorY;\n" +
      "if (gl_FrontFacing && vArchWNorm.y > 0.35) {\n" +
      "  if (floorDy > 0.2) {\n" +
      "    float upT = clamp(floorDy / 10.0, 0.0, 1.0);\n" +
      "    diffuseColor.rgb *= mix(vec3(1.0), vec3(1.24, 1.19, 1.09), upT * 0.65);\n" +
      "  }\n" +
      "  if (uQualityTier >= 0.5) {\n" +
      "    float cPeriod = 2.0;\n" +
      "    float cPhase = fract(vArchWPos.y / cPeriod);\n" +
      "    float cDist = min(cPhase, 1.0 - cPhase) * cPeriod;\n" +
      "    float cFw = max(fwidth(vArchWPos.y), 0.025);\n" +
      "    float cLine = 1.0 - smoothstep(0.032, 0.032 + cFw * 1.35, cDist);\n" +
      "    float slopeBoost = smoothstep(0.02, 0.28, clamp(1.0 - vArchWNorm.y, 0.0, 1.0));\n" +
      "    diffuseColor.rgb = mix(diffuseColor.rgb, diffuseColor.rgb * 0.44, cLine * (0.10 + 0.38 * slopeBoost));\n" +
      "  }\n" +
      "}\n" +
      "if (floorDy < -0.6) {\n" +
      "  float dimSpan = uManualBand > 0.5 ? 7.5 : 14.0;\n" +
      "  float dimCap = uManualBand > 0.5 ? 0.76 : 0.62;\n" +
      "  float dFade = clamp((-0.6 - floorDy) / dimSpan, 0.0, dimCap);\n" +
      "  diffuseColor.rgb = mix(diffuseColor.rgb, vec3(0.032, 0.040, 0.062), dFade);\n" +
      "}\n";
    const roughBlock =
      "#include <roughnessmap_fragment>\n" +
      "if (uQualityTier >= 0.5) {\n" +
      "  roughnessFactor = mix(0.98, roughnessFactor * 0.90, stoneGrout);\n" +
      "}\n";
    shader.fragmentShader = shader.fragmentShader
      .replace("#include <common>", commonHelpers)
      .replace("#include <color_fragment>", fragBlock)
      .replace("#include <roughnessmap_fragment>", roughBlock);
  };
}

const modelFloorMat = new THREE.MeshStandardMaterial({
  vertexColors: true, roughness: 0.94, metalness: 0.02, side: THREE.DoubleSide,
  polygonOffset: true, polygonOffsetFactor: -2, polygonOffsetUnits: -2,
  clippingPlanes: [vmapClip], clipShadows: true,
});
injectArchShader(modelFloorMat, false);

// Contrasting darker slate stone for vmap walls & props so warm #c8bfb0/#cfc6b6 floors always pop.
const clayWmoMat = new THREE.MeshStandardMaterial({
  vertexColors: true, roughness: 0.92, metalness: 0.03, flatShading: true, side: THREE.DoubleSide,
  clippingPlanes: [vmapClip], clipShadows: true,
});
injectArchShader(clayWmoMat, true);
const clayM2Mat = new THREE.MeshStandardMaterial({
  vertexColors: true, roughness: 0.85, metalness: 0.08, flatShading: true, side: THREE.DoubleSide,
  clippingPlanes: [vmapClip], clipShadows: true,
});
injectArchShader(clayM2Mat, true);
const vmapEdgeWmoMat = new THREE.LineBasicMaterial({
  color: 0x1a202e, transparent: true, opacity: 0.40, clippingPlanes: [vmapClip],
});
const vmapEdgeM2Mat = new THREE.LineBasicMaterial({
  color: 0x1e2636, transparent: true, opacity: 0.34, clippingPlanes: [vmapClip],
});


function clearVmap() {
  groundChanged();
  restoreAllFades();
  vmapInput = null;
  detachLayer(vmapGroup, true);
  detachLayer(vmapEdgeGroup, true);
  state.vmapMeshes = [];
  state.vmapEdges = [];
  state.vmapEdgesBuilt = false;
  state.vmapKey = "";
  state.vmapIsCave = false;
  state.autoCutHeight = null;
  state.vmapElev = null;
  state.elevLocalX = NaN;
  state.elevLocalZ = NaN;
  archUniforms.uTerrainStyle.value = 0.0;
}

const caveCeilRay = new THREE.Raycaster();
const caveCeilDir = new THREE.Vector3(0, 1, 0);
const caveCeilOrigin = new THREE.Vector3();
let nextCaveCeilProbe = 0;

function activeCutHeight() {
  if (state.walls === "solid") return 13;
  if (state.walls === "floor") return 3.8;
  if (!state.cutHeightManual && Number.isFinite(state.autoCutHeight)) return state.autoCutHeight;
  if (state.vmapIsCave && !state.cutHeightManual) return state.caveCutHeight || 11.5;
  return state.cutHeight;
}

function probeOverheadCeilingY(x, startY, z) {
  caveCeilOrigin.set(x, startY, z);
  caveCeilRay.set(caveCeilOrigin, caveCeilDir);
  caveCeilRay.far = 35;
  const hits = floorHits;
  hits.length = 0;
  caveCeilRay.intersectObjects(rayMeshes().ceilings, false, hits);
  for (let i = 0; i < hits.length; i++) {
    const h = hits[i];
    if (h.face) {
      scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
      if (scratchFloorNorm.y > -0.35) continue;
    }
    return h.point.y;
  }
  return Infinity;
}

function updateAutoCutHeight(now) {
  if (!state.vmapMeshes.length || now < nextCaveCeilProbe) return;
  nextCaveCeilProbe = now + 1200;
  if (state.cutHeightManual || state.elevMode === "manual") return;
  const baseY = state.cutPlaneY || state.partyMedianY || 0;
  const cx = state.focusSet ? state.focus.x : 0;
  const cz = state.focusSet ? state.focus.z : 0;

  if (state.vmapIsCave) {
    let minCeilY = Infinity;
    const probes = [[cx, cz], [cx + 8, cz], [cx - 8, cz], [cx, cz + 8], [cx, cz - 8]];
    for (let pi = 0; pi < probes.length; pi++) {
      const cy = probeOverheadCeilingY(probes[pi][0], baseY + 2.2, probes[pi][1]);
      if (cy < minCeilY) minCeilY = cy;
    }
    const ceilClearance = Number.isFinite(minCeilY) ? (minCeilY - baseY) : null;
    const want = Core.computeAutoCutHeight({ baseCut: state.cutHeight, isCave: true, ceilClearance });
    state.caveCutHeight = want;
    state.autoCutHeight = want;
    syncWallsUI();
    return;
  }

  // Masonry halls: check if nearby units stand on open elevated balconies/daises above default cutHeight
  // (e.g. BRD Emperor's throne room balconies at +6.4 yd) below the vaulted hall ceiling.
  let maxUnitDeltaY = 0;
  const elevProbes = [];
  for (let i = 0; i < sceneUnitsArr.length; i++) {
    const u = sceneUnitsArr[i];
    if (!u || u.dead) continue;
    const d = Math.hypot((+u.x || 0) - cx, (+u.z || 0) - cz);
    if (d > 65) continue;
    const dy = (+u.y || 0) - baseY;
    if (dy > 0.5 && dy <= 9.0) {
      if (dy > maxUnitDeltaY) maxUnitDeltaY = dy;
      if (dy > state.cutHeight - 0.5 && elevProbes.length < 4) elevProbes.push([u.x, u.y + 1.8, u.z]);
    }
  }
  if (maxUnitDeltaY <= state.cutHeight - 0.5) {
    if (state.autoCutHeight !== state.cutHeight) {
      state.autoCutHeight = state.cutHeight;
      syncWallsUI();
    }
    return;
  }
  let minCeilY = Infinity;
  const focusCeil = probeOverheadCeilingY(cx, baseY + 2.2, cz);
  if (focusCeil < minCeilY) minCeilY = focusCeil;
  if (state.agentUnit) {
    const agCeil = probeOverheadCeilingY(state.agentUnit.x, baseY + 2.2, state.agentUnit.z);
    if (agCeil < minCeilY) minCeilY = agCeil;
  }
  for (let pi = 0; pi < elevProbes.length; pi++) {
    const ep = elevProbes[pi];
    const ec = probeOverheadCeilingY(ep[0], ep[1], ep[2]);
    if (ec < minCeilY) minCeilY = ec;
  }
  const ceilClearance = Number.isFinite(minCeilY) ? (minCeilY - baseY) : null;
  const want = Core.computeAutoCutHeight({ baseCut: state.cutHeight, isCave: false, ceilClearance, maxUnitDeltaY });
  if (want !== state.autoCutHeight) {
    state.autoCutHeight = want;
    syncWallsUI();
  }
}

async function loadVmap(map) {
  if (map == null || state.vmapMap === map || state.vmapGone) return;
  state.vmapMap = map;
  const gen = state.sceneGen;
  const current = () => gen === state.sceneGen && state.vmapMap === map;
  try {
    const data = await fetchMap("vmap", Core.vmapURL(map), current);
    if (!current()) return;
    if (data?.layer.vmapMeshes.length) {
      installVmap(data, "vmap:" + map);
    } else {
      state.vmapGone = true;
    }
  } catch (err) {
    if (!current()) return;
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
    scene.fog.near = isBP ? 54 : (isModel ? (state.vmapIsCave ? 80 : 52) : 38);
    scene.fog.far = isBP ? 148 : (isModel ? (state.vmapIsCave ? 230 : 150) : 106);
  }
  applyTileVisibility();
  updateArenaLook();
}

// A navmesh tile is the ground where the generated scene has no terrain GLB for that cell; the overlay turns it on
// everywhere, transparent, so the walkable surface can be read through the art.
function applyTileVisibility() {
  groundChanged();
  const overlay = $("walk").checked;
  const shell = !!(state.index && (state.index.global || (state.index.tiles.length === 0 && state.index.wmo.length > 0)));
  const hasVmap = state.vmapMeshes.length > 0;
  const isModel = state.look === "model" && hasVmap;
  const isBP = state.look === "blueprint" || (state.look === "model" && !isModel);
  const showFallback = !shell && state.terrain.size === 0 && !isModel;
  const wMode = state.walls;

  const hasNavFloor = state.modelFloorMeshes.length > 0 || state.navTiles.size > 0;
  vmapGroup.visible = isModel && wMode !== "floor";
  // Always draw crisp step/ledge/wall-base crease outlines in Cut/Solid/Ghost so raised platforms & ledges read as height.
  const needEdges = isModel && wMode !== "floor";
  if (needEdges) ensureVmapEdges();
  vmapEdgeGroup.visible = needEdges;
  vmapEdgeWmoMat.opacity = wMode === "ghost" ? 0.48 : (state.vmapIsCave ? 0.22 : 0.40);
  modelFloorGroup.visible = isModel;
  const showDock = isModel || hasNavFloor;
  if ($("wallsDock")) $("wallsDock").hidden = !showDock;
  if ($("wallsBar")) $("wallsBar").hidden = !isModel;
  if ($("cutHeightRow")) $("cutHeightRow").hidden = !isModel || state.walls !== "cut";
  if ($("elevDock")) $("elevDock").hidden = !showDock;

  const isGhost = wMode === "ghost";
  const useClip = wMode === "cut" || wMode === "solid" || isGhost;
  const wantClips = useClip ? [vmapClip] : [];
  for (const m of [clayWmoMat, clayM2Mat]) {
    const changed = m.transparent !== isGhost || (m.clippingPlanes.length > 0) !== useClip;
    m.transparent = isGhost;
    m.opacity = isGhost ? 0.25 : 1.0;
    m.depthWrite = !isGhost;
    m.clippingPlanes = wantClips;
    if (changed) m.needsUpdate = true;
  }
  const wantFloorClips = isModel ? [vmapClip] : [];
  if ((modelFloorMat.clippingPlanes.length > 0) !== isModel) {
    modelFloorMat.clippingPlanes = wantFloorClips;
    modelFloorMat.needsUpdate = true;
  }
  if (state.modelFloorEdges && state.modelFloorEdges.material) {
    state.modelFloorEdges.material.clippingPlanes = wantFloorClips;
  }
  for (const em of [vmapEdgeWmoMat, vmapEdgeM2Mat]) {
    em.clippingPlanes = wantClips;
  }
  archUniforms.uCutLook.value = (isModel && wMode === "cut") ? 1.0 : 0.0;
  if (isGhost === false) restoreAllFades();

  applyModelToggle();

  bpGroup.visible = isBP && (showFallback || !!demoArenaGroup);
  bpGridPlane.visible = isBP;
  const showStone = !isBP && !isModel && showFallback;
  const navClips = state.elevMode === "manual" ? [vmapClip] : [];
  for (const w of state.navWalls) {
    w.visible = showStone;
    if (w.material && (w.material.clippingPlanes ? w.material.clippingPlanes.length : 0) !== navClips.length) {
      w.material.clippingPlanes = navClips;
      w.material.needsUpdate = true;
    }
  }
  for (const [key, mesh] of state.navTiles) {
    mesh.visible = overlay || (!isBP && !isModel && !shell && !state.terrain.has(key));
    const clipChanged = (mesh.material.clippingPlanes ? mesh.material.clippingPlanes.length : 0) !== navClips.length;
    if (mesh.material.transparent !== overlay || clipChanged) {
      mesh.material.transparent = overlay;
      mesh.material.depthWrite = !overlay;
      mesh.material.clippingPlanes = navClips;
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
  const gen = state.sceneGen;
  const current = () => gen === state.sceneGen && state.sceneKey === url;
  try {
    const data = await fetchMap("nav", url, current);
    if (!current()) return;
    state.navmeshGone = false;
    if (data) installTiles(data, url);
  } catch (err) {
    if (!current()) return;
    state.sceneKey = "";
    state.navmeshGone = true; // no walkable mesh here: the generated art is the ground
    if (!state.index) setStatus(String(err.message || err), true);
  }
}

// ---------------------------------------------------------------- the generated scene (`forever-agent scene3d-export`)

const gltfLoader = new GLTFLoader(); // one manager for every file: the loader is stateless and safe to share

function loadGLTF(url) {
  if (state.assetsGone) return Promise.reject(new Error("assets unavailable"));
  const gen = state.sceneGen;
  return new Promise((resolve, reject) => {
    gltfLoader.load(url, resolve, undefined, (err) => {
      if (gen === state.sceneGen && err && (err.response?.status === 503 || String(err).includes("503"))) {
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

// A mode switch can return to the same map while its previous requests are still in flight.
function clearScene3D() {
  state.sceneGen++;
  invalidate();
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
  if (map == null || state.indexMap === map) return;
  clearScene3D();
  if (state.assetsGone) return;
  state.indexMap = map;
  const gen = state.sceneGen;
  try {
    const index = await fetchMap("index", Core.indexURL(map), () => state.sceneGen === gen);
    if (state.sceneGen !== gen) return;
    state.index = index;
    applyTileVisibility();
    refreshScene3D();
  } catch (err) {
    if (state.sceneGen !== gen) return;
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
  const previousTerrain = state.terrain.size;
  for (const key of [...state.terrain.keys()]) if (!keep.has(key)) removeTerrain(key);
  if (state.terrain.size !== previousTerrain) applyTileVisibility();
  for (const t of exported) {
    loadTerrain(t);
    loadPlacements(Core.tileKey(t));
  }
  if (index.global) loadPlacements("global");
  for (const key of [...state.placed.keys()]) {
    if (key !== "global" && !keep.has(key)) removePlaced(key);
  }
}

function loadTerrain(t) {
  const key = Core.tileKey(t);
  if (state.terrain.has(key) || state.terrainLoading.has(key) || state.terrainMissing.has(key)) return;
  const gen = state.sceneGen;
  state.terrainLoading.add(key);
  loadGLB(Core.terrainURL(state.map, t)).then((obj) => {
    if (gen !== state.sceneGen) return disposeTree(obj);
    state.terrainLoading.delete(key);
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
    if (gen !== state.sceneGen) return;
    state.terrainLoading.delete(key);
    state.terrainMissing.add(key); // the navmesh stays for this cell
  });
}

function removeTerrain(key) {
  const obj = state.terrain.get(key);
  if (!obj) return;
  terrainGroup.remove(obj);
  disposeTree(obj);
  state.terrain.delete(key);
  groundChanged();
}

function loadPlacements(key) {
  if (state.placed.has(key) || state.placementLoading.has(key) || state.placementMissing.has(key)) return;
  if (state.placements.has(key)) {
    placeAll(key);
    return;
  }
  const map = state.map;
  const gen = state.sceneGen;
  const url = key === "global" ? Core.globalPlacementsURL(map) : Core.placementsURL(map, Core.tileOfKey(key));
  state.placementLoading.add(key);
  fetchMap("placements", url, () => gen === state.sceneGen).then((placements) => {
    if (gen !== state.sceneGen) return;
    state.placementLoading.delete(key);
    if (!placements) return;
    state.placements.set(key, placements);
    placeAll(key);
  }).catch((err) => {
    if (gen !== state.sceneGen) return;
    state.placementLoading.delete(key);
    if (err?.status === 404) state.placementMissing.add(key);
  });
}

// The cached GLB owns the source geometry, materials and textures until the map changes.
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

// Tiles share one batch per model, but can unload their placements independently.
const m2Batches = new Map();
const propMatrix = new THREE.Matrix4();
const identityMatrix = new THREE.Matrix4();
const propBox = new THREE.Box3();
const propVertex = new THREE.Vector3();

// Rotating a local bounding box can extend it past every transformed vertex.
function expandPlacementBounds(bounds, geometry, matrix) {
  const e = matrix.elements;
  if (!(e[1] || e[2] || e[4] || e[6] || e[8] || e[9])) {
    if (!geometry.boundingBox) geometry.computeBoundingBox();
    bounds.union(propBox.copy(geometry.boundingBox).applyMatrix4(matrix));
    return;
  }
  const pos = geometry.attributes.position;
  for (let i = 0; i < pos.count; i++) bounds.expandByPoint(propVertex.fromBufferAttribute(pos, i).applyMatrix4(matrix));
}

function addM2(group, model, placements) {
  const id = placements[0].fdid;
  group.userData.m2Ids.push(id);
  let batch = m2Batches.get(id);
  if (!batch) {
    const parts = [];
    model.updateMatrixWorld(true);
    const inverse = model.matrixWorld.clone().invert();
    model.traverseVisible((m) => {
      if (!m.isMesh) return;
      parts.push({ source: m, local: new THREE.Matrix4().multiplyMatrices(inverse, m.matrixWorld), mesh: null });
    });
    batch = { parts, items: [] };
    m2Batches.set(id, batch);
  }
  const transform = new THREE.Object3D();
  for (const p of placements) {
    transform.position.fromArray(p.pos);
    transform.quaternion.fromArray(p.rot);
    transform.scale.setScalar(p.scale);
    transform.updateMatrix();
    const bounds = new THREE.Box3();
    for (const part of batch.parts) {
      propMatrix.multiplyMatrices(transform.matrix, part.local);
      expandPlacementBounds(bounds, part.source.geometry, propMatrix);
    }
    batch.items.push({ group, matrix: transform.matrix.clone(), bounds, key: placementKey("m2", bounds), range: 0 });
  }
  updateM2(batch, $("models").checked);
}

function dropInstances(mesh) {
  propGroup.remove(mesh);
  mesh.dispose();
}

// Keep casters at the front so the shadow pass can use the same buffer as the colour pass.
function beforePropShadow() { this.count = this.userData.near; }
function afterPropShadow() { this.count = this.userData.total; }

function updateM2(batch, show, changed = false) {
  let near = 0, total = 0;
  for (const item of batch.items) {
    const d = show ? item.bounds.distanceToPoint(state.focus) : Infinity;
    const range = d <= 40 ? 2 : d <= 100 ? 1 : 0;
    if (range !== item.range) changed = true;
    item.range = range;
    if (range === 2) near++;
    if (range) total++;
  }
  if (!changed) return total > 0;
  invalidate();
  for (const part of batch.parts) {
    let mesh = part.mesh;
    if (total && (!mesh || mesh.instanceMatrix.count < total)) {
      const capacity = Math.max(total, mesh ? mesh.instanceMatrix.count * 2 : 0);
      if (mesh) dropInstances(mesh);
      mesh = part.mesh = new THREE.InstancedMesh(part.source.geometry, part.source.material, capacity);
      mesh.userData.kind = "m2";
      mesh.receiveShadow = true;
      mesh.onBeforeShadow = beforePropShadow;
      mesh.onAfterShadow = afterPropShadow;
      propGroup.add(mesh);
    }
    if (!mesh) continue;
    let caster = 0, other = near;
    for (const item of batch.items) {
      if (!item.range) continue;
      mesh.setMatrixAt(item.range === 2 ? caster++ : other++, propMatrix.multiplyMatrices(item.matrix, part.local));
    }
    mesh.userData.near = near;
    mesh.userData.total = mesh.count = total;
    mesh.visible = total > 0;
    mesh.castShadow = near > 0;
    mesh.instanceMatrix.needsUpdate = true;
    mesh.computeBoundingSphere();
  }
  geometryVersion++;
  return total > 0;
}

// The original primitives stay on the ray layer. Adjacent visible ranges with the same
// opacity share a draw, so a single wall can still fade or disappear at a floor cut.
const wmoBatchOf = new WeakMap();
const dirtyWmoBatches = new Set();

function markWmoRange(m) {
  const batch = wmoBatchOf.get(m);
  if (batch) dirtyWmoBatches.add(batch);
}

function flushWmoRanges() {
  for (const batch of dirtyWmoBatches) updateWmoRanges(batch);
  dirtyWmoBatches.clear();
}

function updateWmoRanges(batch) {
  const geo = batch.mesh.geometry;
  geo.clearGroups();
  let start = 0, last = null;
  for (const m of batch.parts) {
    const count = (m.geometry.index || m.geometry.attributes.position).count;
    let parent = m;
    while (parent !== batch.root && parent.visible) parent = parent.parent;
    if (parent === batch.root) {
      const index = state.faded.has(m) ? 1 : 0;
      if (last && last.materialIndex === index && last.start + last.count === start) last.count += count;
      else {
        geo.addGroup(start, count, index);
        last = geo.groups[geo.groups.length - 1];
      }
    }
    start += count;
  }
  batch.mesh.visible = !!last;
}

function mergeWmo(obj) {
  const buckets = new Map();
  obj.updateMatrixWorld(true);
  const inverse = obj.matrixWorld.clone().invert();
  obj.traverseVisible((m) => {
    if (!m.isMesh || Array.isArray(m.material) || m.isSkinnedMesh || m.matrixWorld.determinant() < 0) return;
    const attrs = m.geometry.attributes;
    const layout = Object.keys(attrs).sort().map((key) => {
      const a = attrs[key];
      return [key, a.itemSize, a.normalized, a.array.constructor.name].join("/");
    });
    const key = [m.material.id, !!m.geometry.index, ...layout].join(":");
    if (!buckets.has(key)) buckets.set(key, []);
    buckets.get(key).push(m);
  });
  for (const parts of buckets.values()) {
    if (parts.length < 2) continue;
    // A height cut should leave one continuous range even when the exporter interleaves floors.
    parts.sort((a, b) => (a.userData.cutY ?? -Infinity) - (b.userData.cutY ?? -Infinity));
    const geometry = mergeGeometries(parts.map((m) => {
      propMatrix.multiplyMatrices(inverse, m.matrixWorld);
      return propMatrix.equals(identityMatrix) ? m.geometry : m.geometry.clone().applyMatrix4(propMatrix);
    }));
    if (!geometry) continue;
    const mat = parts[0].material;
    const mesh = new THREE.Mesh(geometry, [mat, fadeMaterial(mat)]);
    mesh.receiveShadow = true;
    mesh.userData.mergedWmo = true;
    const batch = { root: obj, mesh, parts };
    for (const m of parts) {
      m.layers.set(COLLISION_LAYER);
      wmoBatchOf.set(m, batch);
    }
    obj.add(mesh);
    updateWmoRanges(batch);
  }
}

function placeWmo(group, model, p) {
  const obj = model.clone(true);
  obj.position.fromArray(p.pos);
  obj.quaternion.fromArray(p.rot);
  obj.scale.setScalar(p.scale);
  obj.userData.kind = "wmo";
  obj.updateMatrixWorld(true);
  const bounds = new THREE.Box3();
  obj.traverse(m => {
    if (m.isMesh) expandPlacementBounds(bounds, m.geometry, m.matrixWorld);
  });
  obj.userData.bounds = bounds;
  obj.userData.placementKey = placementKey("wmo", bounds);
  const clipped = new Map();
  function clipMaterial(mat) {
    if (!clipped.has(mat)) {
      const c = mat.clone();
      c.clippingPlanes = [wmoClip];
      c.clipShadows = true;
      clipped.set(mat, c);
    }
    return clipped.get(mat);
  }
  obj.userData.clippedMaterials = clipped;
  obj.traverse((o) => {
    if (o.isMesh) {
      o.userData.wmo = true;
      o.userData.placementKey = obj.userData.placementKey;
      o.receiveShadow = true;
      if (o.geometry.userData.ceiling) o.visible = false;
    }
    if (!Array.isArray(o.userData.min) || !Array.isArray(o.userData.max)) return;
    const cutY = p.pos[1] + (Number(o.userData.min[1]) || 0);
    state.cutGroups.push({ group, obj: o, cutY });
    o.traverse((m) => {
      if (!m.isMesh) return;
      m.userData.cutY = Math.max(m.userData.cutY ?? -Infinity, cutY);
      if (o.userData.interior === false || m.userData.clipped) return;
      m.userData.clipped = true;
      m.material = Array.isArray(m.material) ? m.material.map(clipMaterial) : clipMaterial(m.material);
    });
  });
  mergeWmo(obj);
  updateWmoDistance(obj);
  group.add(obj);
  geometryVersion++;
}

async function placeAll(key) {
  const list = state.placements.get(key) || [];
  const group = new THREE.Group();
  group.name = "placements " + key;
  group.userData.m2Ids = [];
  state.placed.set(key, group);
  propGroup.add(group);
  const files = new Map();
  for (const p of list) {
    const file = p.kind + ":" + p.fdid;
    if (!files.has(file)) files.set(file, []);
    files.get(file).push(p);
  }
  for (const placements of files.values()) {
    const { kind, fdid } = placements[0];
    const model = await modelFor(kind, fdid);
    if (state.placed.get(key) !== group) return;
    if (!model) continue;
    invalidate();
    if (kind === "m2") addM2(group, model, placements);
    else for (const p of placements) placeWmo(group, model, p);
  }
  applyModelToggle();
  applyCutaway();
}

// applyCutaway hides the dungeon groups whose lowest point is above the focus plus a margin: the party's floor and
// everything below stay, an upper floor or a roof slab goes, so the elevated camera looks into the room.
function applyCutaway() {
  if (!state.cutGroups.length) return;
  const y = state.focus.y + 3;
  for (const g of state.cutGroups) {
    const visible = g.cutY <= y;
    if (g.obj.visible === visible) continue;
    setRayVisible(g.obj, visible);
    g.obj.traverse(markWmoRange);
  }
  flushWmoRanges();
}

// fadeOccluders makes any WMO primitive between the camera and the focus almost transparent, so a wall that
// survives the clip plane cannot hide the party. Meshes that leave the segment get their material back.
const occluderRay = new THREE.Raycaster();
occluderRay.layers.enable(COLLISION_LAYER);
let nextOcclusion = 0;

const fadeTwins = new WeakMap();
function fadeMaterial(source) {
  let twin = fadeTwins.get(source);
  if (!twin) {
    twin = source.clone();
    twin.transparent = true;
    twin.opacity = 0.22;
    twin.depthWrite = false;
    fadeTwins.set(source, twin);
    source.addEventListener("dispose", () => twin.dispose());
  }
  // Material.clone copies planes by value, but the cut height moves.
  twin.clippingPlanes = source.clippingPlanes;
  return twin;
}

function fadeMesh(mesh) {
  if (state.faded.has(mesh)) return;
  const orig = mesh.material;
  invalidate();
  occlusionVersion++;
  state.faded.set(mesh, orig);
  markWmoRange(mesh);
  mesh.material = Array.isArray(orig) ? orig.map(fadeMaterial) : fadeMaterial(orig);
}

function restoreFade(mesh) {
  if (state.culled.has(mesh)) {
    mesh.visible = true;
    state.culled.delete(mesh);
  }
  const saved = state.faded.get(mesh);
  if (!saved) return;
  mesh.material = saved;
  invalidate();
  occlusionVersion++;
  state.faded.delete(mesh);
  markWmoRange(mesh);
}

function restoreAllFades() {
  for (const mesh of state.culled) {
    mesh.visible = true;
    state.culled.delete(mesh);
  }
  for (const mesh of state.faded.keys()) restoreFade(mesh);
  flushWmoRanges();
}

const scratchDir = new THREE.Vector3();
const scratchN = new THREE.Vector3();
const scratchNorth = new THREE.Vector3();
const scratchEast = new THREE.Vector3();
const scratchDir2 = new THREE.Vector3();
const partyYs = [], fadeHits = [];
const fadeSet = new Set();
const partyProbe = new THREE.Vector3();

function fadeOccluders(now) {
  if (now < nextOcclusion) return;
  nextOcclusion = now + 150;
  const isBP = state.look === "blueprint";
  const showFallback = state.terrain.size === 0 && !(state.index && (state.index.global || (state.index.tiles.length === 0 && state.index.wmo.length > 0)));

  // Update dollhouse clip plane (~6 yd above party's median vertical floor) and compute party centroid
  let px = state.focus.x, py = state.focus.y - 1.5, pz = state.focus.z, pn = 0, sx = 0, sz = 0;
  partyYs.length = 0;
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
  if (!state.cutPlaneInit && sceneUnitsArr.length > 0) {
    state.cutPlaneY = state.partyMedianY;
    state.cutPlaneInit = true;
    vmapClip.constant = state.cutPlaneY + activeCutHeight();
    archUniforms.uCutY.value = vmapClip.constant;
    archUniforms.uFocusFloorY.value = state.cutPlaneY;
  }

  if (isBP) {
    const bpBandY = state.elevMode === "manual" && Number.isFinite(state.elevY) ? state.elevY : py;
    bpGridPlane.position.x = Math.round(state.focus.x / 10) * 10;
    bpGridPlane.position.z = Math.round(state.focus.z / 10) * 10;
    if (state.scene) bpGridPlane.position.y = Math.min(state.scene.low - 0.65, state.focus.y - 4);

    for (const m of state.bpLevels) {
      const dd = Math.hypot(m.userData.cx - px, m.userData.cz - pz);
      const visible = Math.abs(m.userData.midY - bpBandY) <= 5.5 && dd <= 62;
      if (visible !== m.visible) {
        m.visible = visible;
        groundChanged();
      }
    }
    for (const w of state.bpWalls) {
      const dh = Math.abs(w.userData.cy - bpBandY);
      const dd = Math.hypot(w.userData.cx - px, w.userData.cz - pz);
      w.visible = dh <= 4.0 && dd <= 60;
    }
    for (const eLines of state.bpEdgeMeshes) {
      const dd = Math.hypot((eLines.userData.cx || 0) - px, (eLines.userData.cz || 0) - pz);
      eLines.visible = dd <= 62;
    }
    if (Number.isNaN(state.bpLastPartyX) || Math.hypot(px - state.bpLastPartyX, pz - state.bpLastPartyZ) > 1.2) {
      state.bpLastPartyX = px; state.bpLastPartyZ = pz;
      for (const eLines of state.bpEdgeMeshes) {
        if (!eLines.visible) continue;
        const meta = eLines.userData.eMeta;
        const col = eLines.geometry.attributes.color;
        if (!meta || !col) continue;
        for (let i = 0; i < meta.length; i++) {
          const sameLvl = Math.abs(meta[i].my - py) <= 4.0;
          const d2 = Math.hypot(meta[i].mx - px, meta[i].mz - pz);
          const c = (sameLvl && d2 <= 20) ? BP_EDGE_GOLD : (sameLvl && d2 <= 60 ? BP_EDGE_ICE : BP_EDGE_FAINT);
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
    if (!showWalls) { setRayVisible(w, false); continue; }
    const d = Math.hypot(w.userData.cx - state.focus.x, w.userData.cz - state.focus.z);
    setRayVisible(w, d <= 60);
    if (w.visible && !state.faded.has(w)) {
      w.material.opacity = d < 16 ? 0.52 : 0.78;
    }
  }
  if (state.camPreset === "free") return;
  const from = camera.position;
  fadeSet.clear();
  const targets = rayMeshes().fade;
  const isClip = state.look === "model" && (state.walls === "cut" || state.walls === "solid");
  if (targets.length) {
    let party = null;
    for (const u of sceneUnitsArr) {
      if (!u.dead && (u.kind === "agent" || u.kind === "party")) {
        party = partyProbe.set(u.x, u.y + 1, u.z);
        break;
      }
    }
    for (let pi = 0; pi < (party ? 2 : 1); pi++) {
      const to = pi ? party : cam.target;
      scratchDir.subVectors(to, from);
      const dist = scratchDir.length();
      if (dist < 1) continue;
      occluderRay.set(from, scratchDir.divideScalar(dist));
      occluderRay.far = Math.max(0.5, dist - 0.8);
      fadeHits.length = 0;
      occluderRay.intersectObjects(targets, false, fadeHits);
      for (const h of fadeHits) {
        if (isClip && h.point.y > vmapClip.constant) continue;
        if (h.face) {
          scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
          if (Math.abs(scratchFloorNorm.y) > 0.72 && h.point.y <= state.cutPlaneY + 1.5) continue;
        } else if (h.object.userData.navFloor && h.point.y <= state.cutPlaneY + 1.5) {
          continue;
        }
        fadeSet.add(h.object);
      }
    }
  }
  for (const mesh of state.culled) if (!fadeSet.has(mesh)) restoreFade(mesh);
  for (const mesh of state.faded.keys()) if (!fadeSet.has(mesh)) restoreFade(mesh);
  for (const mesh of fadeSet) fadeMesh(mesh);
  flushWmoRanges();
}

function removePlaced(key) {
  invalidate();
  const group = state.placed.get(key);
  if (!group) return;
  restoreAllFades();
  for (const id of group.userData.m2Ids) {
    const batch = m2Batches.get(id);
    const kept = batch.items.filter((item) => item.group !== group);
    if (!kept.length) {
      for (const part of batch.parts) if (part.mesh) dropInstances(part.mesh);
      m2Batches.delete(id);
    } else {
      batch.items = kept;
      updateM2(batch, $("models").checked, true);
    }
  }
  for (const obj of group.children) {
    for (const mat of obj.userData.clippedMaterials.values()) mat.dispose();
    for (const mesh of obj.children) if (mesh.userData.mergedWmo) mesh.geometry.dispose();
  }
  state.cutGroups = state.cutGroups.filter((cut) => cut.group !== group);
  propGroup.remove(group);
  state.placed.delete(key);
  geometryVersion++;
}

function updateWmoDistance(obj) {
  const distance = obj.userData.bounds.distanceToPoint(state.focus);
  const cast = distance <= 40;
  if (obj.userData.casts !== cast) {
    invalidate();
    obj.userData.casts = cast;
    obj.traverse((m) => { if (m.isMesh) m.castShadow = cast; });
  }
  setRayVisible(obj, distance <= 100);
}

// VMAP and the export have no shared placement ID. Require the same kind and
// world bounds to a hundredth of a yard. Prefer extra detail to a missing wall.
function placementKey(kind, bounds) {
  if (bounds.isEmpty()) return "";
  const { min, max } = bounds;
  return kind + ":" + [min.x, min.y, min.z, max.x, max.y, max.z].map(v => Math.round(v * 100)).join(",");
}

function applyModelToggle() {
  const show = $("models").checked;
  const replacements = new Set();
  for (const batch of m2Batches.values()) {
    if (!updateM2(batch, show)) continue;
    for (const item of batch.items) if (item.range) replacements.add(item.key);
  }
  for (const group of state.placed.values()) {
    for (const obj of group.children) {
      updateWmoDistance(obj);
      if (obj.visible) replacements.add(obj.userData.placementKey);
    }
  }
  if (!vmapGroup.visible) return;
  for (let i = 0; i < state.vmapMeshes.length; i++) {
    const m = state.vmapMeshes[i];
    const m2 = m.userData.kind === "m2";
    // One loaded placement can replace at most one collision instance.
    const key = m.userData.placementKey ??= placementKey(m.userData.kind, propBox.setFromObject(m));
    const proxy = !!key && replacements.delete(key);
    const distance = m.geometry.boundingSphere.distanceToPoint(state.focus);
    if (proxy !== m.layers.isEnabled(COLLISION_LAYER)) {
      invalidate();
      m.layers.set(proxy ? COLLISION_LAYER : 0);
      geometryVersion++;
    }
    // Corridor walls rely on AO so they never throw dark slabs over the party.
    m.castShadow = m2 && !proxy && distance <= 40;
    setRayVisible(m, distance <= 100 && (!m2 || show));
    if (state.vmapEdges[i]) state.vmapEdges[i].visible = m.visible && !proxy;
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

// Procedural articulated tabletop miniature kit (shared geometries & fog-free ACES-calibrated materials).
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
    bakePart(new THREE.CylinderGeometry(0.42, 0.48, 0.09, 18), 0, 0.045, 0),
    bakePart(new THREE.CylinderGeometry(0.35, 0.40, 0.04, 18), 0, 0.11, 0),
  ], false);

  // Articulated limb parts (pivot at shoulder y=1.32, hip y=0.58)
  const legGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.11, 0.24, 3, 8), 0, -0.24, 0),
    bakePart(new THREE.BoxGeometry(0.24, 0.14, 0.18), 0.05, -0.44, 0),
  ], false);
  const armGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.085, 0.28, 3, 8), 0.08, -0.18, 0, 0, 0, 0.36),
    bakePart(new THREE.SphereGeometry(0.08, 8, 6), 0.17, -0.34, 0),
  ], false);

  const buildTorso = (opts) => {
    const parts = [];
    if (opts.robe) {
      parts.push(
        bakePart(new THREE.CylinderGeometry(0.25, 0.44, 0.72, 12), 0, 0.56, 0), // flared long robe skirt
        bakePart(new THREE.CylinderGeometry(0.30, 0.25, 0.54, 10), 0, 1.14, 0), // chest tunic
        bakePart(new THREE.TorusGeometry(0.26, 0.045, 6, 14), 0, 0.90, 0, Math.PI * 0.5, 0, 0) // sash belt
      );
    } else if (opts.undead) {
      parts.push(
        bakePart(new THREE.CylinderGeometry(0.22, 0.17, 0.42, 8), -0.04, 0.78, 0, 0, 0, -0.18), // gaunt waist
        bakePart(new THREE.CylinderGeometry(0.30, 0.21, 0.44, 8), 0.06, 1.14, 0, 0, 0, -0.22), // hunched ribcage
        bakePart(new THREE.BoxGeometry(0.22, 0.22, 0.56), 0.06, 1.24, 0, 0, 0, -0.20)
      );
    } else {
      parts.push(
        bakePart(new THREE.CylinderGeometry(0.32, 0.24, 0.62, 10), 0, 0.96, 0),
        bakePart(new THREE.CapsuleGeometry(0.24, 0.24, 3, 10), 0.03, 1.22, 0, Math.PI * 0.5, 0, 0, 0.92, 1.15, 0.85)
      );
    }
    if (opts.plate) {
      // Sculpted armored pauldrons
      parts.push(
        bakePart(new THREE.SphereGeometry(0.22, 8, 6), 0.02, 1.40, -0.38, 0, 0, 0, 1.12, 0.85, 1.10),
        bakePart(new THREE.SphereGeometry(0.22, 8, 6), 0.02, 1.40, 0.38, 0, 0, 0, 1.12, 0.85, 1.10),
        bakePart(new THREE.ConeGeometry(0.11, 0.22, 5), 0.02, 1.54, -0.42, 0.25, 0, 0),
        bakePart(new THREE.ConeGeometry(0.11, 0.22, 5), 0.02, 1.54, 0.42, -0.25, 0, 0)
      );
    } else if (opts.mantle) {
      parts.push(
        bakePart(new THREE.ConeGeometry(0.24, 0.36, 8), -0.08, 1.38, 0, 0, 0, 0.52, 1.1, 1.0, 1.75) // shoulder mantle/collar
      );
    } else if (opts.jagged) {
      parts.push(
        bakePart(new THREE.ConeGeometry(0.16, 0.34, 5), 0.06, 1.44, -0.36, 0.35, 0, -0.3),
        bakePart(new THREE.ConeGeometry(0.16, 0.34, 5), 0.06, 1.44, 0.36, -0.35, 0, -0.3)
      );
    }
    if (opts.quiver) {
      parts.push(
        bakePart(new THREE.CylinderGeometry(0.08, 0.06, 0.56, 7), -0.24, 1.24, -0.14, 0.22, 0, 0.35),
        bakePart(new THREE.ConeGeometry(0.04, 0.14, 4), -0.32, 1.54, -0.20, 0.22, 0, 0.35)
      );
    }
    if (opts.cloak) {
      parts.push(bakePart(new THREE.BoxGeometry(0.10, 0.78, 0.46), -0.24, 1.00, 0, 0, 0, 0.16));
    }
    // Head + class/archetype headgear
    const hx = opts.undead ? 0.16 : 0.02;
    const hy = opts.undead ? 1.56 : 1.66;
    parts.push(bakePart(new THREE.SphereGeometry(0.22, 10, 8), hx, hy, 0));
    if (opts.hood) {
      parts.push(
        bakePart(new THREE.ConeGeometry(0.26, 0.36, 8), hx - 0.06, hy + 0.10, 0, 0, 0, 0.58),
        bakePart(new THREE.BoxGeometry(0.18, 0.11, 0.22), hx + 0.18, hy + 0.02, 0)
      );
    } else if (opts.helm) {
      parts.push(
        bakePart(new THREE.BoxGeometry(0.20, 0.12, 0.24), hx + 0.18, hy, 0), // visor
        bakePart(new THREE.BoxGeometry(0.24, 0.18, 0.07), hx - 0.02, hy + 0.20, 0) // crest
      );
    } else if (opts.halo) {
      parts.push(
        bakePart(new THREE.ConeGeometry(0.18, 0.28, 8), hx, hy + 0.22, 0),
        bakePart(new THREE.TorusGeometry(0.26, 0.03, 6, 16), hx - 0.04, hy + 0.16, 0, 0, Math.PI * 0.5, 0)
      );
    } else if (opts.horns) {
      parts.push(
        bakePart(new THREE.ConeGeometry(0.065, 0.34, 6), hx + 0.04, hy + 0.22, -0.18, 0.42, 0, -0.22),
        bakePart(new THREE.ConeGeometry(0.065, 0.34, 6), hx + 0.04, hy + 0.22, 0.18, -0.42, 0, -0.22)
      );
    } else if (opts.antlers) {
      parts.push(
        bakePart(new THREE.CylinderGeometry(0.028, 0.04, 0.38, 6), hx + 0.02, hy + 0.24, -0.16, 0.45, 0, 0.12),
        bakePart(new THREE.CylinderGeometry(0.028, 0.04, 0.38, 6), hx + 0.02, hy + 0.24, 0.16, -0.45, 0, 0.12),
        bakePart(new THREE.ConeGeometry(0.03, 0.18, 5), hx + 0.08, hy + 0.38, -0.28, 0.2, 0, -0.5),
        bakePart(new THREE.ConeGeometry(0.03, 0.18, 5), hx + 0.08, hy + 0.38, 0.28, -0.2, 0, -0.5)
      );
    } else {
      parts.push(bakePart(new THREE.BoxGeometry(0.16, 0.09, 0.22), hx + 0.17, hy, 0));
    }
    return mergeGeometries(parts, false);
  };

  const torsoKits = {
    warrior: buildTorso({ plate: true, helm: true, cloak: false }),
    paladin: buildTorso({ plate: true, helm: true, halo: false, mantle: true }),
    priest: buildTorso({ robe: true, mantle: true, halo: true }),
    mage: buildTorso({ robe: true, mantle: true, hood: true }),
    warlock: buildTorso({ robe: true, jagged: true, horns: true }),
    rogue: buildTorso({ hood: true, cloak: true }),
    hunter: buildTorso({ hood: true, cloak: true, quiver: true }),
    shaman: buildTorso({ plate: true, cloak: true }),
    druid: buildTorso({ mantle: true, cloak: true, antlers: true }),
    undead: buildTorso({ undead: true, jagged: true }),
    humanoid: buildTorso({ plate: true, helm: true }),
  };

  const elementalGeo = mergeGeometries([
    bakePart(new THREE.OctahedronGeometry(0.42, 0), 0, 1.18, 0, 0, 0, 0, 0.92, 1.38, 0.92), // crystalline core
    bakePart(new THREE.ConeGeometry(0.24, 0.56, 6), 0, 0.44, 0, Math.PI, 0, 0), // hovering vortex tail
    bakePart(new THREE.IcosahedronGeometry(0.18, 0), 0.12, 1.72, 0), // head shard
    bakePart(new THREE.BoxGeometry(0.14, 0.10, 0.18), 0.26, 1.72, 0), // eye bar
    bakePart(new THREE.DodecahedronGeometry(0.15, 0), 0.12, 1.24, -0.48), // floating left boulder
    bakePart(new THREE.DodecahedronGeometry(0.15, 0), 0.12, 1.24, 0.48), // floating right boulder
  ], false);

  const beastBodyGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.28, 0.72, 4, 10), 0, 0.74, 0, 0, 0, Math.PI * 0.5),
    bakePart(new THREE.IcosahedronGeometry(0.32, 1), 0.34, 0.84, 0, 0, 0, 0, 1.05, 0.95, 1.0), // furry ruff
    bakePart(new THREE.BoxGeometry(0.38, 0.30, 0.34), 0.64, 0.96, 0),
    bakePart(new THREE.ConeGeometry(0.14, 0.42, 6), 0.96, 0.92, 0, 0, 0, -Math.PI / 2), // wolf snout
    bakePart(new THREE.ConeGeometry(0.08, 0.22, 4), 0.62, 1.18, -0.12, -0.15, 0, -0.25),
    bakePart(new THREE.ConeGeometry(0.08, 0.22, 4), 0.62, 1.18, 0.12, 0.15, 0, -0.25),
    bakePart(new THREE.ConeGeometry(0.09, 0.50, 5), -0.68, 0.88, 0, 0, 0, 1.05),
  ], false);
  const beastLegGeo = bakePart(new THREE.CapsuleGeometry(0.075, 0.34, 3, 7), 0, -0.20, 0);

  // Winged quadruped dragon miniature (facing +x, feet at y=0, canonical length ~3.8, wingspan ~3.8):
  // muscular crouched thorax/haunches, S-curved neck + horned snout, dorsal spine crest, barbed tail,
  // 4 clawed legs, and articulated outstretched bat-like veined wings (separate bone spars & dark webbed membranes).
  const bakeLimb = (rTop, rBot, a, b, segs = 6) => {
    const va = new THREE.Vector3(a[0], a[1], a[2]);
    const vb = new THREE.Vector3(b[0], b[1], b[2]);
    const dir = vb.clone().sub(va);
    const len = Math.max(0.01, dir.length());
    const mid = va.clone().add(vb).multiplyScalar(0.5);
    const raw = new THREE.CylinderGeometry(rTop, rBot, len, segs);
    const g = raw.index ? raw.toNonIndexed() : raw.clone();
    if (g.attributes.uv) g.deleteAttribute("uv");
    raw.dispose();
    const q = new THREE.Quaternion().setFromUnitVectors(new THREE.Vector3(0, 1, 0), dir.normalize());
    TMP_MAT4.compose(mid, q, TMP_SCALE.set(1, 1, 1));
    g.applyMatrix4(TMP_MAT4);
    return g;
  };
  const bakeTriFan = (tris) => {
    const pos = new Float32Array(tris.length * 9);
    for (let i = 0; i < tris.length; i++) {
      for (let k = 0; k < 3; k++) {
        pos[i * 9 + k * 3] = tris[i][k][0];
        pos[i * 9 + k * 3 + 1] = tris[i][k][1];
        pos[i * 9 + k * 3 + 2] = tris[i][k][2];
      }
    }
    const g = new THREE.BufferGeometry();
    g.setAttribute("position", new THREE.BufferAttribute(pos, 3));
    g.computeVertexNormals();
    return g;
  };

  const dragonBodyGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.35, 0.80, 5, 12), 0.16, 0.68, 0, 0, 0, Math.PI * 0.5, 1.0, 1.0, 0.94), // deep thorax (centered over ring)
    bakePart(new THREE.SphereGeometry(0.35, 10, 8), -0.34, 0.64, 0, 0, 0, 0, 1.12, 0.92, 0.98),                // haunches
    bakePart(new THREE.SphereGeometry(0.34, 10, 8), 0.50, 0.78, 0, 0, 0, 0, 1.0, 0.94, 1.16),                  // shoulder ridge
    bakeLimb(0.21, 0.29, [0.58, 0.78, 0], [0.92, 1.12, 0], 9),                                                 // lower neck
    bakeLimb(0.17, 0.21, [0.88, 1.08, 0], [1.18, 1.38, 0], 9),                                                 // upper neck
    bakePart(new THREE.BoxGeometry(0.40, 0.27, 0.33), 1.32, 1.40, 0, 0, 0, -0.08),                             // skull
    bakePart(new THREE.ConeGeometry(0.17, 0.50, 6), 1.68, 1.38, 0, 0, 0, -Math.PI * 0.5, 0.85, 1.0, 1.08),     // snout
    bakePart(new THREE.BoxGeometry(0.34, 0.10, 0.21), 1.52, 1.24, 0, 0, 0, -0.14),                             // lower jaw
    bakeLimb(0.16, 0.26, [-0.50, 0.60, 0], [-1.02, 0.44, 0], 8),                                               // tail base
    bakeLimb(0.095, 0.16, [-0.98, 0.45, 0], [-1.50, 0.28, 0], 8),                                              // tail mid
    bakeLimb(0.03, 0.095, [-1.46, 0.29, 0], [-1.96, 0.20, 0], 7),                                              // tail tip
  ], false);

  const dragonAccentGeo = mergeGeometries([
    // Swept-back twin curved dragon horns + brow spikes
    bakeLimb(0.015, 0.068, [1.24, 1.52, -0.13], [0.82, 1.80, -0.29], 6),
    bakeLimb(0.015, 0.068, [1.24, 1.52, 0.13], [0.82, 1.80, 0.29], 6),
    bakeLimb(0.012, 0.042, [1.34, 1.48, -0.15], [1.14, 1.67, -0.24], 5),
    bakeLimb(0.012, 0.042, [1.34, 1.48, 0.15], [1.14, 1.67, 0.24], 5),
    // Dorsal spine ridge fins from neck to tail
    bakePart(new THREE.ConeGeometry(0.055, 0.24, 4), 0.90, 1.28, 0, 0, 0, 0.42),
    bakePart(new THREE.ConeGeometry(0.065, 0.28, 4), 0.58, 1.12, 0, 0, 0, 0.26),
    bakePart(new THREE.ConeGeometry(0.065, 0.28, 4), 0.22, 1.08, 0, 0, 0, 0.22),
    bakePart(new THREE.ConeGeometry(0.060, 0.26, 4), -0.14, 1.02, 0, 0, 0, 0.26),
    bakePart(new THREE.ConeGeometry(0.052, 0.22, 4), -0.50, 0.86, 0, 0, 0, 0.34),
    bakePart(new THREE.ConeGeometry(0.044, 0.18, 4), -0.90, 0.62, 0, 0, 0, 0.40),
    // Barbed tail spade
    bakePart(new THREE.OctahedronGeometry(0.15, 0), -2.00, 0.20, 0, 0, 0, 0, 1.45, 0.35, 1.20),
  ], false);

  const dragonLegGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.115, 0.24, 3, 7), 0, -0.18, 0),
    bakePart(new THREE.CapsuleGeometry(0.088, 0.22, 3, 7), 0.04, -0.38, 0),
    bakePart(new THREE.BoxGeometry(0.28, 0.11, 0.24), 0.10, -0.51, 0),
  ], false);

  const buildDragonWing = (side) => {
    const pRoot = [0, 0, 0];
    const pElbow = [0.22, 0.50, side * 0.72];
    const pTip = [-0.28, 0.64, side * 1.72];
    const pF1 = [-0.68, 0.32, side * 1.38];
    const pF2 = [-0.90, 0.16, side * 0.92];
    const pF3 = [-0.84, 0.05, side * 0.42];
    const pBack = [-0.62, -0.14, side * 0.02];
    const pThumb = [0.40, 0.62, side * 0.80];
    const boneGeo = mergeGeometries([
      bakeLimb(0.068, 0.092, pRoot, pElbow, 6),    // wing humerus
      bakeLimb(0.036, 0.068, pElbow, pTip, 6),     // outer leading spar
      bakeLimb(0.016, 0.048, pElbow, pThumb, 5),   // wing thumb claw
      bakeLimb(0.022, 0.044, pElbow, pF1, 5),      // outer finger rib
      bakeLimb(0.022, 0.044, pElbow, pF2, 5),      // mid finger rib
      bakeLimb(0.020, 0.040, pElbow, pF3, 5),      // inner finger rib
    ], false);
    const memGeo = bakeTriFan([
      [pElbow, pTip, pF1],
      [pElbow, pF1, pF2],
      [pElbow, pF2, pF3],
      [pRoot, pElbow, pF3],
      [pRoot, pF3, pBack],
    ]);
    return { boneGeo, memGeo };
  };
  const dragonWingL = buildDragonWing(-1);
  const dragonWingR = buildDragonWing(1);

  // Hand-local weapons (mounted inside arm pivots at shoulder `(0, 1.32, ±0.35)` so arm swings carry weapon!)
  const wpnShieldLGeo = mergeGeometries([
    bakePart(new THREE.BoxGeometry(0.10, 0.68, 0.48), 0.26, -0.24, -0.14, 0, 0.32, 0),
    bakePart(new THREE.ConeGeometry(0.12, 0.10, 6), 0.33, -0.22, -0.16, 0, 0, -Math.PI / 2),
  ], false);
  const wpnSwordRGeo = mergeGeometries([
    bakePart(new THREE.BoxGeometry(0.08, 0.82, 0.06), 0.28, -0.08, 0.08, 0, 0, -0.82),
    bakePart(new THREE.BoxGeometry(0.06, 0.06, 0.28), 0.17, -0.28, 0.08, 0, 0, -0.82),
  ], false);
  const wpnHammerRGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.04, 0.04, 0.92, 6), 0.26, -0.06, 0.08, 0, 0, -0.82),
    bakePart(new THREE.BoxGeometry(0.24, 0.32, 0.22), 0.46, 0.16, 0.08, 0, 0, -0.82),
  ], false);
  const wpnStaffRGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.04, 0.04, 1.72, 6), 0.22, -0.14, 0.08, 0, 0, -0.22),
    bakePart(new THREE.OctahedronGeometry(0.16, 0), 0.40, 0.72, 0.08),
  ], false);
  const wpnTotemStaffRGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.045, 0.04, 1.72, 6), 0.22, -0.14, 0.08, 0, 0, -0.22),
    bakePart(new THREE.BoxGeometry(0.22, 0.22, 0.22), 0.40, 0.68, 0.08, 0, Math.PI * 0.25, 0),
    bakePart(new THREE.BoxGeometry(0.08, 0.08, 0.44), 0.38, 0.64, 0.08),
  ], false);
  const wpnBowLGeo = mergeGeometries([
    bakePart(new THREE.TorusGeometry(0.46, 0.032, 6, 12, Math.PI * 1.15), 0.22, -0.18, -0.08, 0, 0, -Math.PI * 0.58),
    bakePart(new THREE.CylinderGeometry(0.015, 0.015, 0.86, 4), 0.24, -0.18, -0.08),
  ], false);
  const wpnDaggerGeo = bakePart(new THREE.ConeGeometry(0.06, 0.52, 4), 0.28, -0.24, 0, 0, 0, -1.25);
  const wpnAxeRGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.04, 0.04, 0.96, 6), 0.24, -0.10, 0.08, 0, 0, -0.68),
    bakePart(new THREE.BoxGeometry(0.24, 0.30, 0.07), 0.42, 0.16, 0.08, 0, 0, -0.68),
  ], false);

  // Recognisable carved totem miniature (wooden pole + tribal wings; separate element-coloured top finial).
  const totemPoleGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.30, 0.36, 0.16, 8), 0, 0.08, 0),            // stepped stone/wood plinth
    bakePart(new THREE.CylinderGeometry(0.16, 0.21, 0.84, 8), 0, 0.56, 0),            // carved wooden shaft
    bakePart(new THREE.BoxGeometry(0.26, 0.14, 0.26), 0, 0.46, 0, 0, Math.PI * 0.25, 0), // carved mid band
    bakePart(new THREE.BoxGeometry(0.10, 0.22, 0.62), 0, 0.78, 0, 0, 0, 0.12),        // carved tribal wings
    bakePart(new THREE.CylinderGeometry(0.22, 0.18, 0.12, 8), 0, 0.98, 0),            // collar under finial
  ], false);
  const totemTopGeo = mergeGeometries([
    bakePart(new THREE.OctahedronGeometry(0.25, 0), 0, 1.24, 0, 0, Math.PI * 0.25, 0, 1.0, 1.22, 1.0), // glowing elemental crown
    bakePart(new THREE.TorusGeometry(0.23, 0.04, 6, 12), 0, 1.08, 0, Math.PI * 0.5, 0, 0),              // element ring
  ], false);

  // Distinct summon / pet silhouettes (scaled smaller than players).
  const impGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.18, 0.15, 0.48, 8), 0.02, 0.54, 0, 0, 0, -0.18), // hunched torso
    bakePart(new THREE.SphereGeometry(0.20, 8, 7), 0.10, 0.94, 0),                         // head
    bakePart(new THREE.ConeGeometry(0.06, 0.30, 5), 0.08, 0.96, -0.22, 0.65, 0, 0.15),     // big pointed left ear
    bakePart(new THREE.ConeGeometry(0.06, 0.30, 5), 0.08, 0.96, 0.22, -0.65, 0, 0.15),     // big pointed right ear
    bakePart(new THREE.ConeGeometry(0.045, 0.24, 5), 0.14, 1.16, -0.10, 0.35, 0, -0.25),   // left horn
    bakePart(new THREE.ConeGeometry(0.045, 0.24, 5), 0.14, 1.16, 0.10, -0.35, 0, -0.25),   // right horn
    bakePart(new THREE.BoxGeometry(0.05, 0.32, 0.36), -0.18, 0.72, -0.22, 0.25, 0.35, 0.2), // mini bat wing L
    bakePart(new THREE.BoxGeometry(0.05, 0.32, 0.36), -0.18, 0.72, 0.22, -0.25, -0.35, 0.2), // mini bat wing R
    bakePart(new THREE.ConeGeometry(0.04, 0.48, 5), -0.28, 0.42, 0, 0, 0, 1.15),           // pointed demon tail
  ], false);
  const impAccentGeo = mergeGeometries([
    bakePart(new THREE.SphereGeometry(0.08, 7, 6), 0.30, 0.68, -0.26), // fiery hand wisp L
    bakePart(new THREE.SphereGeometry(0.08, 7, 6), 0.30, 0.68, 0.26),  // fiery hand wisp R
  ], false);

  const voidwalkerGeo = mergeGeometries([
    bakePart(new THREE.ConeGeometry(0.32, 0.68, 8), -0.04, 0.44, 0, Math.PI, 0, 0),        // floating smoky tail
    bakePart(new THREE.CylinderGeometry(0.46, 0.28, 0.72, 9), 0.04, 1.06, 0, 0, 0, -0.16), // broad hunched chest
    bakePart(new THREE.SphereGeometry(0.24, 8, 7), 0.18, 1.48, 0),                         // hunched head
    bakePart(new THREE.CapsuleGeometry(0.16, 0.48, 3, 8), 0.20, 1.06, -0.48, 0.22, 0, 0.42), // bulky clawed arm L
    bakePart(new THREE.CapsuleGeometry(0.16, 0.48, 3, 8), 0.20, 1.06, 0.48, -0.22, 0, 0.42), // bulky clawed arm R
  ], false);
  const voidwalkerAccentGeo = mergeGeometries([
    bakePart(new THREE.TorusGeometry(0.18, 0.045, 6, 12), 0.32, 0.88, -0.52, 0, Math.PI * 0.5, 0), // wrist bracer L
    bakePart(new THREE.TorusGeometry(0.18, 0.045, 6, 12), 0.32, 0.88, 0.52, 0, Math.PI * 0.5, 0),  // wrist bracer R
    bakePart(new THREE.OctahedronGeometry(0.14, 0), 0.30, 1.18, 0),                                // glowing chest core
  ], false);

  const succubusGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.19, 0.26, 0.66, 9), 0, 0.64, 0),                 // slender lower body
    bakePart(new THREE.CylinderGeometry(0.23, 0.18, 0.48, 9), 0, 1.14, 0),                 // upper torso
    bakePart(new THREE.SphereGeometry(0.19, 9, 7), 0.04, 1.54, 0),                         // head
    bakePart(new THREE.ConeGeometry(0.045, 0.26, 5), 0.04, 1.74, -0.14, 0.48, 0, -0.2),    // curved horn L
    bakePart(new THREE.ConeGeometry(0.045, 0.26, 5), 0.04, 1.74, 0.14, -0.48, 0, -0.2),    // curved horn R
    bakePart(new THREE.ConeGeometry(0.04, 0.52, 5), -0.26, 0.56, 0, 0, 0, 1.1),            // tail
  ], false);
  const succubusAccentGeo = mergeGeometries([
    bakePart(new THREE.BoxGeometry(0.05, 0.68, 0.58), -0.22, 1.24, -0.34, 0.28, 0.45, 0.25), // swept demon wing L
    bakePart(new THREE.BoxGeometry(0.05, 0.68, 0.58), -0.22, 1.24, 0.34, -0.28, -0.45, 0.25), // swept demon wing R
    bakePart(new THREE.TorusGeometry(0.32, 0.025, 5, 12, Math.PI * 1.2), 0.34, 0.96, 0.34, 0.4, 0, -0.5), // whip arc
  ], false);

  const felhunterGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.24, 0.78, 4, 9), 0, 0.66, 0, 0, 0, Math.PI * 0.5), // low hound body
    bakePart(new THREE.BoxGeometry(0.42, 0.28, 0.30), 0.58, 0.78, 0),                       // wide jawed head
    bakePart(new THREE.ConeGeometry(0.08, 0.34, 5), -0.60, 0.74, 0, 0, 0, 1.05),            // hound tail
  ], false);
  const felhunterAccentGeo = mergeGeometries([
    bakePart(new THREE.ConeGeometry(0.06, 0.62, 6), 0.24, 1.12, -0.18, 0.28, 0, -0.52),     // dorsal feeler tentacle L
    bakePart(new THREE.ConeGeometry(0.06, 0.62, 6), 0.24, 1.12, 0.18, -0.28, 0, -0.52),     // dorsal feeler tentacle R
    bakePart(new THREE.SphereGeometry(0.07, 6, 6), 0.42, 1.38, -0.26),                      // glowing tip L
    bakePart(new THREE.SphereGeometry(0.07, 6, 6), 0.42, 1.38, 0.26),                       // glowing tip R
  ], false);

  const waterElemGeo = mergeGeometries([
    bakePart(new THREE.ConeGeometry(0.34, 0.76, 9), 0, 0.48, 0, Math.PI, 0, 0),             // swirling liquid vortex
    bakePart(new THREE.CylinderGeometry(0.42, 0.26, 0.66, 8), 0, 1.08, 0),                  // surging torso
    bakePart(new THREE.OctahedronGeometry(0.24, 0), 0.08, 1.56, 0),                         // watery head crest
    bakePart(new THREE.DodecahedronGeometry(0.18, 0), 0.12, 1.18, -0.46),                   // shoulder surge L
    bakePart(new THREE.DodecahedronGeometry(0.18, 0), 0.12, 1.18, 0.46),                    // shoulder surge R
  ], false);
  const waterElemAccentGeo = mergeGeometries([
    bakePart(new THREE.TorusGeometry(0.20, 0.04, 6, 12), 0.18, 0.96, -0.48, 0, Math.PI * 0.5, 0), // ice bracer L
    bakePart(new THREE.TorusGeometry(0.20, 0.04, 6, 12), 0.18, 0.96, 0.48, 0, Math.PI * 0.5, 0),  // ice bracer R
    bakePart(new THREE.TorusGeometry(0.38, 0.035, 6, 16), 0, 0.34, 0, Math.PI * 0.5, 0, 0),       // swirl ring
  ], false);

  const treantGeo = mergeGeometries([
    bakePart(new THREE.CylinderGeometry(0.24, 0.38, 0.96, 7), 0, 0.56, 0),                  // gnarled wooden trunk
    bakePart(new THREE.BoxGeometry(0.16, 0.16, 0.62), 0, 0.14, 0, 0, 0.4, 0),               // spreading roots
    bakePart(new THREE.BoxGeometry(0.62, 0.16, 0.16), 0, 0.14, 0, 0, 0.4, 0),
    bakePart(new THREE.CylinderGeometry(0.08, 0.12, 0.56, 6), 0.14, 0.96, -0.36, 0.55, 0, -0.45), // branch arm L
    bakePart(new THREE.CylinderGeometry(0.08, 0.12, 0.56, 6), 0.14, 0.96, 0.36, -0.55, 0, -0.45), // branch arm R
  ], false);
  const treantAccentGeo = mergeGeometries([
    bakePart(new THREE.DodecahedronGeometry(0.42, 0), 0, 1.34, 0, 0, 0, 0, 1.15, 0.85, 1.15), // leafy canopy crown
    bakePart(new THREE.DodecahedronGeometry(0.24, 0), 0.18, 1.18, -0.38),                     // mossy shoulder L
    bakePart(new THREE.DodecahedronGeometry(0.24, 0), 0.18, 1.18, 0.38),                      // mossy shoulder R
  ], false);

  const catBodyGeo = mergeGeometries([
    bakePart(new THREE.CapsuleGeometry(0.22, 0.82, 4, 10), 0, 0.62, 0, 0, 0, Math.PI * 0.5),  // sleek elongated feline torso
    bakePart(new THREE.SphereGeometry(0.22, 9, 7), 0.58, 0.78, 0, 0, 0, 0, 1.05, 0.92, 0.95), // compact cat head
    bakePart(new THREE.ConeGeometry(0.07, 0.16, 4), 0.56, 0.98, -0.11, -0.12, 0, -0.15),      // ear L
    bakePart(new THREE.ConeGeometry(0.07, 0.16, 4), 0.56, 0.98, 0.11, 0.12, 0, -0.15),        // ear R
    bakePart(new THREE.TorusGeometry(0.26, 0.045, 5, 10, Math.PI * 0.95), -0.64, 0.86, 0, 0, 0, -0.4), // curved sweeping tail
  ], false);

  // Bevelled grey memorial slab shown when a unit dies.
  const tombGeo = mergeGeometries([
    bakePart(new THREE.BoxGeometry(0.92, 0.14, 0.62), 0, 0.20, 0),
    bakePart(new THREE.CylinderGeometry(0.28, 0.36, 0.44, 6), -0.16, 0.44, 0, 0, 0, -0.12, 0.55, 1.0, 1.15),
  ], false);

  miniKit = {
    baseGeo, legGeo, armGeo, torsoKits, elementalGeo, beastBodyGeo, catBodyGeo, beastLegGeo,
    dragonBodyGeo, dragonAccentGeo, dragonLegGeo,
    dragonWingBoneLGeo: dragonWingL.boneGeo, dragonWingMemLGeo: dragonWingL.memGeo,
    dragonWingBoneRGeo: dragonWingR.boneGeo, dragonWingMemRGeo: dragonWingR.memGeo,
    totemPoleGeo, totemTopGeo, impGeo, impAccentGeo, voidwalkerGeo, voidwalkerAccentGeo,
    succubusGeo, succubusAccentGeo, felhunterGeo, felhunterAccentGeo, waterElemGeo, waterElemAccentGeo,
    treantGeo, treantAccentGeo, tombGeo,
    wpnShieldLGeo, wpnSwordRGeo, wpnHammerRGeo, wpnStaffRGeo, wpnTotemStaffRGeo, wpnBowLGeo, wpnDaggerGeo, wpnAxeRGeo,
    baseMats: {
      tank: new THREE.MeshStandardMaterial({ color: 0x262f42, roughness: 0.64, metalness: 0.22, fog: false }),
      heal: new THREE.MeshStandardMaterial({ color: 0x262f42, roughness: 0.64, metalness: 0.22, fog: false }),
      dps: new THREE.MeshStandardMaterial({ color: 0x262f42, roughness: 0.64, metalness: 0.22, fog: false }),
      hostile: new THREE.MeshStandardMaterial({ color: 0x2c1b22, roughness: 0.68, metalness: 0.18, fog: false }),
      boss: new THREE.MeshStandardMaterial({ color: 0x331c24, roughness: 0.56, metalness: 0.30, fog: false }),
      neutral: new THREE.MeshStandardMaterial({ color: 0x283040, roughness: 0.72, metalness: 0.14, fog: false }),
    },
    tombMat: new THREE.MeshStandardMaterial({ color: 0x6b7280, roughness: 0.85, metalness: 0.08, fog: false }),
    propMats: {
      steel: new THREE.MeshStandardMaterial({ color: 0xd8dee9, emissive: 0x475569, emissiveIntensity: 0.16, roughness: 0.32, metalness: 0.68, fog: false }),
      holy: new THREE.MeshStandardMaterial({ color: 0xfef08a, emissive: 0xfbbf24, emissiveIntensity: 0.48, roughness: 0.28, metalness: 0.35, fog: false }),
      arcane: new THREE.MeshStandardMaterial({ color: 0x67e8f9, emissive: 0x38bdf8, emissiveIntensity: 0.45, roughness: 0.28, metalness: 0.35, fog: false }),
      shadow: new THREE.MeshStandardMaterial({ color: 0xc084fc, emissive: 0x9333ea, emissiveIntensity: 0.42, roughness: 0.32, metalness: 0.3, fog: false }),
      nature: new THREE.MeshStandardMaterial({ color: 0x86efac, emissive: 0x22c55e, emissiveIntensity: 0.36, roughness: 0.42, metalness: 0.15, fog: false }),
      wood: new THREE.MeshStandardMaterial({ color: 0xb47b44, emissive: 0x451a03, emissiveIntensity: 0.10, roughness: 0.62, metalness: 0.1, fog: false }),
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
  g.font = "600 30px " + bodyFont;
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
    polygonOffset: true, polygonOffsetFactor: -6, polygonOffsetUnits: -6, fog: false,
  });
  const mesh = new THREE.Mesh(geom, mat);
  mesh.renderOrder = 2;
  const ghostMat = mat.clone();
  ghostMat.depthTest = false;
  ghostMat.depthWrite = false;
  ghostMat.opacity = 0.48;
  const ghost = new THREE.Mesh(geom, ghostMat);
  ghost.renderOrder = 9;
  ghost.visible = false;
  const glow = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshBasicMaterial({
    map: glowMap(), color: GOLD, transparent: true, opacity: 0.18, depthWrite: false,
    blending: THREE.AdditiveBlending, side: THREE.DoubleSide, fog: false,
  }));
  glow.position.z = -0.008;
  glow.renderOrder = 1;
  // The soft contact shadow belongs to the floor too; it is depth-tested so a body or a wall covers it.
  const shadow = new THREE.Mesh(new THREE.PlaneGeometry(1, 1), new THREE.MeshBasicMaterial({
    map: shadowMap(), transparent: true, opacity: 0.5, depthWrite: false, depthTest: true,
    side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -1, polygonOffsetUnits: -1, fog: false,
  }));
  shadow.position.z = -0.012;
  shadow.renderOrder = 0;
  const group = new THREE.Group();
  group.add(shadow, glow, mesh, ghost);
  return {
    group, mesh, ghost, glow, shadow, geom, canvas, ctx: canvas.getContext("2d"), tex, radius: 0.62,
    normal: new THREE.Vector3(0, 1, 0),
    floor: { point: new THREE.Vector3(), normal: new THREE.Vector3(0, 1, 0), offset: 0.02, target: 0.02, at: null },
    hp: -1, pw: -1, cast: -1, role: "", sel: false, fol: false, dead: false, notch: 99, color: "", boost: -1,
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
  const dist = camera.position.distanceTo(p.group.position);
  const boost = Math.min(1, Math.max(0, (dist - 15) / 60));
  const cast = m.cast && !m.dead ? 1 : 0;
  const castProg = cast ? Math.round(Core.castProgress(m.cast, Date.now(), state.lastFrameEpochMs) * 24) : -1;
  const fol = (state.followMode === "unit" && m.id === state.followUnitId) ? 1 : 0;
  const sel = (m.id === state.popoverUnitId || (!fol && m.id === state.selected)) ? 1 : 0;
  const role = m.role_kind || "";
  const isParty = m.kind === "agent" || m.kind === "party";
  const isPet = m.kind === "pet";
  const isHostile = m.kind === "hostile";
  const isTotem = Core.isTotemUnit(m);
  const aggro = isParty && !m.dead && state.bossAggroId === m.id ? 1 : 0;
  const aggroPulse = aggro ? Math.round((0.5 + 0.5 * Math.sin(now * 0.008)) * 5) : 0;
  p.mesh.visible = true;
  // Identity by class colour (party/pets), element colour (totems), crimson #e11d48 + spiked double ring (hostiles), gold outer halo when followed.
  const ownU = isPet && m.owner ? state.unitsById.get(m.owner) : null;
  const partyRingCol = Core.classColor(m.class, m.kind);
  const petRingCol = isTotem ? Core.totemColor(m.name) : Core.classColor((ownU && ownU.class) || m.class, "party");
  const ringCol = m.dead ? "#64748b" : (isHostile ? "#e11d48" : (isPet ? petRingCol : (isParty ? partyRingCol : "#94a3b8")));
  const notchCol = m.dead ? "#64748b" : (fol ? "#fbbf24" : ringCol);

  scratchNorth.set(1, 0, 0).projectOnPlane(p.normal);
  if (scratchNorth.lengthSq() < 1e-6) scratchNorth.set(0, 0, 1); else scratchNorth.normalize();
  scratchEast.crossVectors(scratchNorth, p.normal).normalize();
  scratchDir2.set(m.dirX, 0, m.dirZ).projectOnPlane(p.normal);
  const notch = scratchDir2.lengthSq() > 1e-6 ? Math.atan2(scratchDir2.dot(scratchEast), scratchDir2.dot(scratchNorth)) : 0;
  if (p.cast === cast && p.castProg === castProg && p.aggro === aggro && p.aggroPulse === aggroPulse && p.role === role && p.sel === sel && p.fol === fol && p.dead === !!m.dead &&
      Math.abs(p.notch - notch) < 0.04 && p.color === ringCol && Math.abs(p.boost - boost) < 0.05) {
    return;
  }
  p.cast = cast; p.castProg = castProg; p.aggro = aggro; p.aggroPulse = aggroPulse; p.role = role; p.sel = sel; p.fol = fol; p.dead = !!m.dead; p.notch = notch; p.color = ringCol; p.boost = boost;
  p.glow.material.opacity = fol ? 0.34 : (sel ? 0.16 : 0);

  const g = p.ctx, S = 256, c = 128;
  const isGiantRing = p.radius > 3.0;
  const R = isTotem ? 88 : (isGiantRing ? 104 : 100);
  g.clearRect(0, 0, S, S);
  // Subtle tinted inner disc gives crisp figure-ground contrast without pitch-black holes
  if (!m.dead) {
    g.beginPath(); g.arc(c, c, R - 3, 0, Math.PI * 2);
    g.fillStyle = isHostile
      ? (isGiantRing ? "rgba(225, 29, 72, 0.055)" : "rgba(225, 29, 72, 0.16)")
      : (isTotem ? "rgba(12, 18, 30, 0.22)" : "rgba(10, 15, 28, 0.26)");
    g.fill();
  }
  // Crisp dark backing stroke so bright rings pop cleanly on any floor shade
  g.beginPath(); g.arc(c, c, R, 0, Math.PI * 2);
  g.strokeStyle = "rgba(7, 10, 18, 0.88)"; g.lineWidth = (isGiantRing ? 11 : (isPet ? 11 : 17)) + (isGiantRing ? 1.5 : 4) * boost; g.stroke();
  // Base ring: class colour for party/pets; element colour for totems; crimson double + spiked ring for hostiles
  g.beginPath(); g.arc(c, c, R, 0, Math.PI * 2);
  g.strokeStyle = ringCol; g.lineWidth = (isGiantRing ? 6.5 : (m.rank === "boss" ? 12 : (isPet ? 7 : 10))) + (isGiantRing ? 1.5 : (isPet ? 2 : 3.5)) * boost; g.stroke();
  if (isHostile && !m.dead) {
    g.beginPath(); g.arc(c, c, R - (isGiantRing ? 8.5 : 14), 0, Math.PI * 2);
    g.strokeStyle = isGiantRing ? "rgba(251, 113, 133, 0.72)" : "#fb7185"; g.lineWidth = (isGiantRing ? 2.2 : 4) + boost; g.stroke();
    const spikes = isGiantRing ? 12 : (m.rank === "boss" ? 8 : 4);
    const spLen = isGiantRing ? 9.5 : 14;
    const spAng = isGiantRing ? 0.048 : 0.09;
    for (let si = 0; si < spikes; si++) {
      const a = (si / spikes) * Math.PI * 2;
      g.beginPath();
      g.moveTo(c + Math.cos(a) * (R + 2), c + Math.sin(a) * (R + 2));
      g.lineTo(c + Math.cos(a - spAng) * (R + spLen), c + Math.sin(a - spAng) * (R + spLen));
      g.lineTo(c + Math.cos(a + spAng) * (R + spLen), c + Math.sin(a + spAng) * (R + spLen));
      g.closePath();
      g.fillStyle = "#f43f5e";
      g.fill();
    }
  }

  // Pulsing crimson aggro outer ring on the party member currently targeted by the boss
  if (aggro) {
    const alpha = 0.55 + (aggroPulse / 5) * 0.40;
    g.beginPath(); g.arc(c, c, R + 15, 0, Math.PI * 2);
    g.strokeStyle = `rgba(255, 59, 92, ${alpha.toFixed(2)})`;
    g.lineWidth = 7 + 2 * boost;
    g.stroke();
  }

  // Cast progress arc in school colour (or gold halo when followed/selected)
  if (cast && m.cast) {
    const frac = Math.max(0.06, castProg / 24);
    const scCol = Core.schoolColor(m.cast.school, "#fbbf24");
    g.beginPath();
    g.arc(c, c, R + (aggro ? 22 : 14), -Math.PI * 0.5, -Math.PI * 0.5 + frac * Math.PI * 2);
    g.strokeStyle = scCol;
    g.lineWidth = 7 + 2.5 * boost;
    g.stroke();
  } else if (fol || sel) {
    g.beginPath(); g.arc(c, c, R + (aggro ? 22 : 14), 0, Math.PI * 2);
    g.strokeStyle = fol ? "rgba(251, 191, 36, 0.96)" : "rgba(230, 180, 80, 0.62)";
    g.lineWidth = (fol ? 8 : 5) + 3 * boost;
    g.stroke();
  }

  // Facing triangle notch (omitted on stationary totems)
  if (!isTotem) {
    g.save(); g.translate(c, c); g.rotate(notch);
    g.beginPath(); g.moveTo(R - 4, -8); g.lineTo(R + 12, 0); g.lineTo(R - 4, 8); g.closePath();
    g.fillStyle = notchCol; g.fill();
    g.restore();
  }
  p.tex.needsUpdate = true;
}

// A downward ray finds the floor under the unit; the first visible up-facing hit is the floor (a wall is skipped).
const floorRay = new THREE.Raycaster();
const viewRay = new THREE.Raycaster();
for (const ray of [viewRay, floorRay, caveCeilRay]) ray.layers.enable(COLLISION_LAYER);
const WORLD_UP = new THREE.Vector3(0, 1, 0);
const floorBasis = new THREE.Matrix4();
const floorOrigin = new THREE.Vector3();
const floorDir = new THREE.Vector3(0, -1, 0);
const scratchFloorNorm = new THREE.Vector3();
const floorHits = [], viewHits = [];
const rayLists = { floor: [], snap: [], walkable: [], terrain: [], blockers: [], collision: [], fade: [], ceilings: [] };
const sightCandidates = [];
let rayVersion = -1, sightVersion = -1;

function addPropCollisions(batch, proxies, collision) {
  if (!batch.items.some(item => item.range && proxies.has(item.key))) {
    for (const part of batch.parts) if (part.mesh?.visible) collision.push(part.mesh);
    return;
  }
  // A single draw can contain both matched and unmatched instances. Keep
  // individual ray targets only for the instances without a proxy.
  for (const item of batch.items) {
    if (!item.range || proxies.has(item.key)) continue;
    item.colliders ??= batch.parts.map(part => {
      const mesh = new THREE.Mesh(part.source.geometry, part.source.material);
      mesh.matrixWorld.multiplyMatrices(item.matrix, part.local);
      return mesh;
    });
    for (const mesh of item.colliders) collision.push(mesh);
  }
}

// Raycaster ignores visibility. Flatten once when the scene changes so a cut group
// costs no triangle tests, even when several units probe the same room.
function rebuildRayMeshes() {
  const { floor, snap, walkable, terrain, collision, fade, ceilings } = rayLists;
  for (const list of Object.values(rayLists)) list.length = 0;
  sightCandidates.length = 0;
  const proxies = new Set();
  for (const m of state.navTiles.values()) walkable.push(m);
  const solid = state.walls === "cut" || state.walls === "solid";
  terrainGroup.traverseVisible((m) => {
    if (m.isMesh) { floor.push(m); terrain.push(m); sightCandidates.push(m); }
  });
  modelFloorGroup.traverseVisible((m) => {
    if (!m.isMesh) return;
    floor.push(m);
    snap.push(m);
    if (solid) fade.push(m);
  });
  if (!snap.length) tileGroup.traverseVisible((m) => {
    if (m.isMesh) { floor.push(m); snap.push(m); }
  });
  if (!snap.length && bpGroup.visible) {
    for (const m of state.bpLevels) if (m.visible) snap.push(m);
  }
  vmapGroup.traverseVisible((m) => {
    if (!m.isMesh) return;
    if (m.userData.kind !== "m2") {
      ceilings.push(m);
      floor.push(m);
    }
    if (!solid) return;
    if (!m.layers.test(camera.layers)) {
      proxies.add(m.userData.placementKey);
      collision.push(m);
    } else { sightCandidates.push(m); fade.push(m); }
  });
  wallGroup.traverseVisible((m) => {
    if (m.isMesh) { sightCandidates.push(m); fade.push(m); }
  });
  for (const m of sightCandidates) collision.push(m);
  propGroup.traverseVisible((m) => {
    if (!m.isMesh || m.userData.mergedWmo) return;
    sightCandidates.push(m);
    if (!m.isInstancedMesh && !proxies.has(m.userData.placementKey)) collision.push(m);
    if (m.userData.wmo) fade.push(m);
  });
  if (propGroup.visible) for (const batch of m2Batches.values()) addPropCollisions(batch, proxies, collision);
}

function rayMeshes() {
  if (rayVersion !== geometryVersion) {
    rebuildRayMeshes();
    rayVersion = geometryVersion;
    sightVersion = -1;
  }
  if (sightVersion !== occlusionVersion) {
    rayLists.blockers.length = 0;
    for (const mesh of sightCandidates) if (!state.faded.has(mesh)) rayLists.blockers.push(mesh);
    sightVersion = occlusionVersion;
  }
  return rayLists;
}

function floorAt(x, y, z, outPoint, outNormal) {
  floorOrigin.set(x, y + 0.65, z);
  floorRay.set(floorOrigin, floorDir);
  floorRay.far = 4.5;
  floorHits.length = 0;
  floorRay.intersectObjects(rayMeshes().floor, false, floorHits);
  for (let i = 0; i < floorHits.length; i++) {
    const h = floorHits[i];
    if (h.face) scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
    else scratchFloorNorm.copy(WORLD_UP);
    // Skip M2 doodads/props (barrels, crates, tables) and elevated ledges > 0.40 yd above unit feet so rings stay flat on floors.
    const kind = h.object.userData && h.object.userData.kind;
    if (!Core.isWalkableFloorHit(h.point.y, y, kind, scratchFloorNorm.y)) continue;
    outPoint.copy(h.point);
    outNormal.copy(scratchFloorNorm).normalize();
    return;
  }
  outPoint.set(x, y + 0.02, z);
  outNormal.copy(WORLD_UP);
}

// Ground snap for units with z_approx: true. Snaps onto loaded navmesh nearest the party's current floor Y
// so approximate hostiles never float in upper rooms or open air.
const SNAP_PROBES = [[0, 0], [1.2, 0], [-1.2, 0], [0, 1.2], [0, -1.2]];
function probeUnitFloor(m, partyRefY, targets) {
  let bestY = NaN, bestDist = Infinity;
  for (let pi = 0; pi < SNAP_PROBES.length; pi++) {
    const px = m.x + SNAP_PROBES[pi][0], pz = m.z + SNAP_PROBES[pi][1];
    floorOrigin.set(px, partyRefY + 28, pz);
    floorRay.set(floorOrigin, floorDir);
    floorRay.far = 64;
    floorHits.length = 0;
    floorRay.intersectObjects(targets, false, floorHits);
    for (let i = 0; i < floorHits.length; i++) {
      const h = floorHits[i];
      if (h.face) scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
      else scratchFloorNorm.copy(WORLD_UP);
      if (scratchFloorNorm.y < 0.25) continue;
      const d = Math.abs(h.point.y - partyRefY);
      if (d < bestDist) { bestDist = d; bestY = h.point.y; }
    }
    if (Number.isFinite(bestY)) break;
  }
  return bestY;
}

function snapUnitY(m) {
  if (!m || !m.z_approx) return m ? m.y : 0;
  const { walkable, snap, terrain } = rayMeshes();
  const targets = walkable.length ? walkable : snap;
  const partyRefY = state.cutPlaneInit ? state.cutPlaneY : (state.partyMedianY || m.y);
  if (!targets.length && !terrain.length) return partyRefY;
  const c = zSnapCache.get(m.id);
  if (c && Math.hypot(m.x - c.x, m.z - c.z) <= 0.4 && Math.abs((c.refY || 0) - partyRefY) <= 1.5) return c.y;
  let bestY = targets.length ? probeUnitFloor(m, partyRefY, targets) : NaN;
  if (!Number.isFinite(bestY) && terrain.length) bestY = probeUnitFloor(m, partyRefY, terrain);
  const snappedY = Number.isFinite(bestY) ? bestY : partyRefY;
  if (c) { c.x = m.x; c.z = m.z; c.y = snappedY; c.refY = partyRefY; }
  else zSnapCache.set(m.id, { x: m.x, z: m.z, y: snappedY, refY: partyRefY });
  return snappedY;
}

// Only the floor correction is sampled. Caching an absolute hit would pin the decal
// in place between probes, even as the model moves up a ramp.
function placeRing(rec, now, index) {
  const p = rec.ring, fl = p.floor;
  const pos = rec.group.position;
  const blend = fl.at == null ? 1 : 1 - Math.exp(-(now - fl.at) / 75);
  fl.at = now;
  const vis = rec.vis;
  if (vis.targetX != null) {
    vis.x += (vis.targetX - vis.x) * blend;
    vis.z += (vis.targetZ - vis.z) * blend;
  }
  const x = pos.x + vis.x, z = pos.z + vis.z;
  if (rec.nextFloor == null) rec.nextFloor = now + (index * 113) % 300;
  if (now >= rec.nextFloor) {
    rec.nextFloor = now + 300 - (now - rec.nextFloor) % 300;
    if (rec.floorVersion !== groundVersion ||
        Math.abs(x - rec.floorRefX) + Math.abs(z - rec.floorRefZ) + Math.abs(pos.y - rec.floorRefY) > 0.15) {
      rec.floorVersion = groundVersion;
      rec.floorRefY = pos.y;
      rec.floorRefX = x;
      rec.floorRefZ = z;
      floorAt(x, pos.y, z, fl.point, fl.normal);
      fl.target = fl.point.y - pos.y;
    }
  }
  fl.offset += (fl.target - fl.offset) * blend;
  fl.point.set(x, pos.y + fl.offset, z);
  p.normal.lerp(fl.normal, blend).normalize();
  scratchNorth.set(1, 0, 0).projectOnPlane(p.normal);
  if (scratchNorth.lengthSq() < 1e-6) scratchNorth.set(0, 0, 1); else scratchNorth.normalize();
  scratchEast.crossVectors(scratchNorth, p.normal).normalize();
  floorBasis.makeBasis(scratchEast, scratchNorth, p.normal);
  p.group.position.copy(fl.point);
  p.group.position.y += 0.09;
  p.group.quaternion.setFromRotationMatrix(floorBasis);
  const s = p.radius * 2.55;
  p.mesh.scale.set(s, s, 1);
  p.ghost.scale.set(s, s, 1);
  p.glow.scale.set(p.radius * 3.4, p.radius * 3.4, 1);
  p.shadow.scale.set(p.radius * 2.2, p.radius * 2.2, 1);
}

// A unit is hidden only when both its body centre and head are blocked by visible geometry; faded or hidden-group walls never count.
function blockedFromCamera(target) {
  const origin = camera.position;
  scratchDir.subVectors(target, origin);
  const dist = scratchDir.length();
  if (dist < 0.6) return false;
  scratchDir.divideScalar(dist);
  viewRay.set(origin, scratchDir);
  viewRay.far = dist - 0.35;
  viewHits.length = 0;
  viewRay.intersectObjects(rayMeshes().blockers, false, viewHits);
  for (const h of viewHits) {
    if (h.object.userData.vmap && h.point.y > vmapClip.constant) continue;
    if (h.object.userData.clipped && h.point.y > wmoClip.constant) continue;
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
  if (rec.occGeometry === geometryVersion && rec.occVersion === occlusionVersion &&
      rec.occCamera.distanceToSquared(camera.position) < 0.01 &&
      Math.abs(rec.occClip - vmapClip.constant) < 0.1 && Math.abs(rec.occWmo - wmoClip.constant) < 0.1 &&
      Math.abs(rec.occX - hx) + Math.abs(rec.occY - m.y) + Math.abs(rec.occZ - hz) + Math.abs(rec.occTop - top) < 0.05) {
    return rec.hidden;
  }
  rec.occCamera.copy(camera.position);
  rec.occGeometry = geometryVersion;
  rec.occVersion = occlusionVersion;
  rec.occClip = vmapClip.constant;
  rec.occWmo = wmoClip.constant;
  rec.occX = hx; rec.occY = m.y; rec.occZ = hz; rec.occTop = top;
  return blockedFromCamera(occCentre) && blockedFromCamera(occHead);
}

// updateRings refreshes the decals: the style draw at 10 Hz (the cast marker moves even without a new frame), the
// floor and visibility checks keep their stagger even after a slow frame.
let nextRingDraw = 0;
function updateRings(now) {
  const draw = now >= nextRingDraw;
  if (draw) nextRingDraw = now + 100;
  for (let index = 0; index < sceneUnitsArr.length; index++) {
    const m = sceneUnitsArr[index];
    const rec = markers.get(m.id);
    if (!rec) continue;
    placeRing(rec, now, index);
    if (rec.occAt == null) rec.occAt = now + (index * 193) % 500;
    if (draw) drawRingDecal(rec, m, now);
    if (now >= rec.occAt) {
      rec.occAt = now + 500 - (now - rec.occAt) % 500;
      rec.hidden = hiddenFromCamera(rec, m);
    }
    const hidden = !!rec.hidden;
    // Show class/hostile silhouette ONLY when genuinely blocked by geometry (never self-bleed in open air).
    if (rec.occGroup) rec.occGroup.visible = hidden && !m.dead;
    rec.ring.ghost.visible = hidden && !m.dead;
    rec.ring.shadow.material.opacity = hidden ? 0.22 : 0.52;
    rec.ring.glow.visible = !hidden && ((state.followMode === "unit" && m.id === state.followUnitId) || m.id === state.selected);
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
    if (rec.totemPulse) {
      const hoveredTotem = !!(m.kind === "pet" && m.summon === "totem" && !m.dead && m.id === state.hover && !hidden);
      rec.totemPulse.visible = hoveredTotem;
      if (hoveredTotem) {
        rec.totemPulse.position.copy(rec.ring.group.position);
        rec.totemPulse.position.y += 0.03;
        rec.totemPulse.material.opacity = 0.28 + 0.16 * Math.sin(now * 0.008);
      }
    }
    if (rec.castDisc) rec.castDisc.visible = false;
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
  g.fillStyle = "rgba(15, 20, 32, 0.90)";
  g.beginPath(); g.arc(48, 48, 36, 0, Math.PI * 2); g.fill();
  g.strokeStyle = "rgba(238, 242, 246, 0.72)"; g.fillStyle = "#eef2f6"; g.lineWidth = 4; g.stroke();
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

function drawNameplate(rec, m, nowEpoch, mergeCount, collapsedCount, ownerLabel, collapsedElements) {
  const np = rec.plate;
  if (!np) return;
  const isParty = m.kind === "agent" || m.kind === "party";
  const isPet = m.kind === "pet";
  const hpFrac = Core.fraction(m.hp, m.max_hp);
  const hpPct = isParty ? 100 : Math.round(hpFrac * 100);
  const sel = (m.id === state.selected || m.id === state.hover || m.id === state.popoverUnitId) ? 1 : 0;
  const ownU = isPet && m.owner ? state.unitsById.get(m.owner) : null;
  const ownShort = ownerLabel || (ownU ? Core.shortOwnerName(ownU.name) : "");
  const mc = mergeCount || 0;
  const cc = collapsedCount || 0;
  const elKey = Array.isArray(collapsedElements) && collapsedElements.length ? collapsedElements.join(",") : "";
  const castProg = (m.cast && !m.dead) ? Math.round(Core.castProgress(m.cast, nowEpoch, state.lastFrameEpochMs) * 20) : -1;
  const castName = (m.cast && !m.dead && m.kind === "hostile") ? m.cast.name : "";
  const key = `${m.name}|${m.kind}|${m.summon || ""}|${m.rank}|${hpPct}|${sel}|${ownShort}|${mc}|${cc}|${elKey}|${castProg}|${castName}`;
  if (np.key === key) return;
  np.key = key;

  const g = np.ctx, W = np.canvas.width || 384, H = np.canvas.height || 96;
  g.clearRect(0, 0, W, H);
  const isBoss = m.rank === "boss";
  const isElite = m.rank === "elite" || m.rank === "rare";
  const fam = bodyFont;

  if (isPet) {
    const isTotem = Core.isTotemUnit(m);
    const accent = isTotem ? Core.totemColor(m.name) : Core.classColor((ownU && ownU.class) || m.class, "party");
    g.textAlign = "center";
    g.textBaseline = "middle";
    if (cc >= 2) {
      // Collapsed totem cluster chip: "Lyra: 4 totems" + row of glowing element dots.
      const title = ownShort ? `${ownShort}: ${cc} totems` : `${cc} totems`;
      const elems = Array.isArray(collapsedElements) && collapsedElements.length ? collapsedElements : [Core.totemElement(m.name)];
      const fontPx = title.length > 16 ? 23 : 26;
      g.font = "700 " + fontPx + "px " + fam;
      const w1 = g.measureText(title).width;
      const dotsW = elems.length * 24;
      const boxW = Math.min(W - 24, Math.max(w1, dotsW) + 38);
      const boxH = 68;
      const bx = (W - boxW) * 0.5, by = (H - boxH) * 0.5;
      g.fillStyle = "rgba(10, 15, 26, 0.94)";
      roundRect(g, bx, by, boxW, boxH, 10);
      g.fill();
      g.strokeStyle = "rgba(230, 180, 80, 0.82)";
      g.lineWidth = 3;
      roundRect(g, bx, by, boxW, boxH, 10);
      g.stroke();
      g.fillStyle = "#fde68a";
      g.fillText(title, W / 2, by + 23);
      const dotStep = 24;
      const startX = W / 2 - ((elems.length - 1) * dotStep) * 0.5;
      const dotY = by + 50;
      for (let ei = 0; ei < elems.length; ei++) {
        const dx = startX + ei * dotStep;
        const dCol = Core.TOTEM_COLORS[elems[ei]] || Core.TOTEM_COLORS.neutral;
        g.beginPath();
        g.arc(dx, dotY, 7.5, 0, Math.PI * 2);
        g.fillStyle = dCol;
        g.fill();
        g.lineWidth = 2.5;
        g.strokeStyle = "rgba(7, 10, 18, 0.92)";
        g.stroke();
      }
      np.pillFracW = Math.min(0.96, boxW / W);
      np.tex.needsUpdate = true;
      return;
    }

    // Standard world label for every pet / totem / summon / guardian: own name + quieter owner line.
    const title = Core.cleanText(m.name, 20);
    g.font = (title.length > 15 ? "700 25px " : "700 28px ") + fam;
    g.lineWidth = 7;
    g.strokeStyle = "rgba(7, 10, 18, 0.98)";
    g.strokeText(title, W / 2, 27);
    g.fillStyle = isTotem ? Core.mixHex(accent, "#ffffff", 0.42) : "#f8fafc";
    g.fillText(title, W / 2, 27);
    let maxTW = g.measureText(title).width;
    if (ownShort) {
      g.font = "600 20px " + fam;
      g.lineWidth = 6;
      g.strokeStyle = "rgba(7, 10, 18, 0.96)";
      g.strokeText(ownShort, W / 2, 55);
      g.fillStyle = Core.mixHex(Core.classColor((ownU && ownU.class) || m.class, "party"), "#cbd5e1", 0.38);
      g.fillText(ownShort, W / 2, 55);
      maxTW = Math.max(maxTW, g.measureText(ownShort).width);
    }
    if (hpFrac < 0.99 || sel) {
      const bx = 76, bw = W - 152, by = ownShort ? 73 : 50, bh = 7;
      g.fillStyle = "rgba(8, 11, 18, 0.92)";
      roundRect(g, bx - 1, by - 1, bw + 2, bh + 2, 2);
      g.fill();
      if (hpFrac > 0.01) {
        g.fillStyle = Core.hpColor(hpFrac);
        roundRect(g, bx, by, Math.max(4, bw * hpFrac), bh, 2);
        g.fill();
      }
      maxTW = Math.max(maxTW, bw);
    }
    np.pillFracW = Math.min(0.94, Math.max(0.42, (maxTW + 24) / W));
    np.tex.needsUpdate = true;
    return;
  }

  if (isParty) {
    // Compact party nameplate ON by default: crisp bold name + strong dark halo, merges stacked cluster into "Name +N".
    const shortName = Core.cleanText(m.name.split(/\s+/)[0] || m.name, 14);
    const title = mc > 0 ? `${shortName} +${mc}` : shortName;
    g.font = "700 28px " + fam;
    g.textAlign = "center";
    g.textBaseline = "middle";
    const textW = g.measureText(title).width;
    if (mc > 0) {
      const tw = Math.min(W - 24, textW + 30);
      g.fillStyle = "rgba(15, 20, 32, 0.90)";
      roundRect(g, (W - tw) * 0.5, 20, tw, 38, 7);
      g.fill();
      g.strokeStyle = "rgba(230, 180, 80, 0.65)";
      g.lineWidth = 2.4;
      roundRect(g, (W - tw) * 0.5, 20, tw, 38, 7);
      g.stroke();
    }
    g.lineWidth = 7.5;
    g.strokeStyle = "rgba(7, 10, 18, 0.98)";
    g.strokeText(title, W / 2, 39);
    g.fillStyle = mc > 0 ? "#fde68a" : "#f8fafc";
    g.fillText(title, W / 2, 39);
    if (castProg >= 0 && m.cast) {
      const bx = 76, bw = W - 152, by = 60, bh = 6;
      g.fillStyle = "rgba(8, 11, 18, 0.90)";
      roundRect(g, bx - 1, by - 1, bw + 2, bh + 2, 2);
      g.fill();
      g.fillStyle = Core.schoolColor(m.cast.school, "#e6b450");
      roundRect(g, bx, by, Math.max(4, bw * (castProg / 20)), bh, 2);
      g.fill();
    }
    np.pillFracW = Math.min(0.94, Math.max(0.36, (textW + 28) / W));
    np.tex.needsUpdate = true;
    return;
  }

  // Hostile boss / elite / engaged add: fitted dark rounded backing plate + bold auto-fit name + crimson HP bar.
  const title = Core.cleanText(m.name, 28);
  const weight = isBoss ? "800" : "700";
  let namePx = isBoss ? 30 : (isElite ? 26 : 23);
  const minNamePx = isBoss ? 24 : (isElite ? 21 : 18);
  const maxTextW = W - 36;
  g.textAlign = "center";
  g.textBaseline = "middle";
  g.font = `${weight} ${namePx}px ${fam}`;
  let textW = g.measureText(title).width;
  while (textW > maxTextW && namePx > minNamePx) {
    namePx -= 1;
    g.font = `${weight} ${namePx}px ${fam}`;
    textW = g.measureText(title).width;
  }

  const hasCast = castProg >= 0 && !!m.cast;
  const minBarW = isBoss ? 186 : (isElite ? 148 : 132);
  const bw = Math.min(W - 44, Math.max(minBarW, Math.round(textW + 8)));
  const bx = (W - bw) * 0.5;
  const bh = isBoss ? 11 : (isElite ? 9 : 8);
  const boxW = Math.min(W - 8, Math.max(textW + 30, bw + 22));
  const boxX = (W - boxW) * 0.5;
  const boxTop = isBoss ? 6 : 10;
  const nameY = isBoss ? 28 : 30;
  const by = isBoss ? 48 : 49;
  const boxH = hasCast ? (by + bh + 16 - boxTop) : (by + bh + 9 - boxTop);

  // Dark translucent plate behind text & HP bar ensures crisp contrast on both bright stone and dark voids.
  g.fillStyle = isBoss ? "rgba(7, 10, 18, 0.88)" : (isElite ? "rgba(7, 10, 18, 0.82)" : "rgba(7, 10, 18, 0.76)");
  roundRect(g, boxX, boxTop, boxW, boxH, isBoss ? 9 : 8);
  g.fill();
  g.strokeStyle = sel
    ? "#fbbf24"
    : (isBoss ? "rgba(234, 179, 8, 0.62)" : (isElite ? "rgba(244, 63, 94, 0.52)" : "rgba(255, 255, 255, 0.22)"));
  g.lineWidth = sel ? 2.6 : (isBoss ? 1.8 : 1.4);
  roundRect(g, boxX, boxTop, boxW, boxH, isBoss ? 9 : 8);
  g.stroke();

  g.lineWidth = isBoss ? 7 : 6;
  g.strokeStyle = "rgba(4, 6, 12, 0.98)";
  g.strokeText(title, W / 2, nameY);
  g.fillStyle = isBoss ? "#fef08a" : (isElite ? "#fff1f2" : "#fecaca");
  g.fillText(title, W / 2, nameY);

  g.fillStyle = "rgba(4, 6, 12, 0.94)";
  roundRect(g, bx - 1, by - 1, bw + 2, bh + 2, 3);
  g.fill();
  g.strokeStyle = sel ? "#fbbf24" : (isBoss ? "rgba(232, 196, 106, 0.45)" : "rgba(255, 255, 255, 0.18)");
  g.lineWidth = 1.2;
  roundRect(g, bx - 1, by - 1, bw + 2, bh + 2, 3);
  g.stroke();
  if (hpFrac > 0.005) {
    g.fillStyle = "#e11d48";
    roundRect(g, bx, by, Math.max(4, bw * hpFrac), bh, 2);
    g.fill();
  }
  if (hasCast) {
    const cy = by + bh + 5, ch = 6;
    g.fillStyle = "rgba(4, 6, 12, 0.92)";
    roundRect(g, bx - 1, cy - 1, bw + 2, ch + 2, 2);
    g.fill();
    g.fillStyle = m.cast.interruptible ? "#fbbf24" : Core.schoolColor(m.cast.school, "#ff6b35");
    roundRect(g, bx, cy, Math.max(4, bw * (castProg / 20)), ch, 2);
    g.fill();
  }
  np.pillFracW = Math.min(0.98, boxW / W);
  np.tex.needsUpdate = true;
}

function figureArchetypeSpec(m, kit) {
  const isBoss = m.rank === "boss";
  const isPet = m.kind === "pet";
  const ownU = isPet && m.owner ? state.unitsById.get(m.owner) : null;
  if (isPet) {
    const sil = Core.summonSilhouette(m, ownU);
    if (sil === "totem") {
      return {
        torso: kit.totemPoleGeo, accentGeo: kit.totemTopGeo, accentColor: Core.totemColor(m.name), accentEmissive: 0.52,
        bodyColor: "#7c5332", type: "totem", scale: 0.80, legs: false, left: null, right: null, hover: false,
      };
    }
    if (sil === "imp") {
      return {
        torso: kit.impGeo, accentGeo: kit.impAccentGeo, accentColor: "#ff7838", accentEmissive: 0.72,
        bodyColor: "#d94b43", type: "imp", scale: 0.56, legs: false, left: null, right: null, hover: false,
      };
    }
    if (sil === "voidwalker") {
      return {
        torso: kit.voidwalkerGeo, accentGeo: kit.voidwalkerAccentGeo, accentColor: "#c4b5fd", accentEmissive: 0.58,
        bodyColor: "#5b42c8", type: "voidwalker", scale: 0.68, legs: false, left: null, right: null, hover: true,
      };
    }
    if (sil === "succubus") {
      return {
        torso: kit.succubusGeo, accentGeo: kit.succubusAccentGeo, accentColor: "#f472b6", accentEmissive: 0.42,
        bodyColor: "#a21caf", type: "succubus", scale: 0.62, legs: false, left: null, right: null, hover: false,
      };
    }
    if (sil === "felhunter") {
      return {
        torso: kit.felhunterGeo, accentGeo: kit.felhunterAccentGeo, accentColor: "#2dd4bf", accentEmissive: 0.55,
        bodyColor: "#5b3e82", type: "quadruped", scale: 0.58, legs: true, left: null, right: null, hover: false,
      };
    }
    if (sil === "water_elemental") {
      return {
        torso: kit.waterElemGeo, accentGeo: kit.waterElemAccentGeo, accentColor: "#bae6fd", accentEmissive: 0.62,
        bodyColor: "#38bdf8", type: "water_elemental", scale: 0.68, legs: false, left: null, right: null, hover: true,
      };
    }
    if (sil === "treant") {
      return {
        torso: kit.treantGeo, accentGeo: kit.treantAccentGeo, accentColor: "#4ade80", accentEmissive: 0.36,
        bodyColor: "#7c5433", type: "treant", scale: 0.68, legs: false, left: null, right: null, hover: false,
      };
    }
    if (sil === "cat") {
      return {
        torso: kit.catBodyGeo, accentGeo: null,
        bodyColor: Core.mixHex(Core.classColor((ownU && ownU.class) || m.class, "party"), "#d97706", 0.35),
        type: "quadruped", scale: 0.56, legs: true, left: null, right: null, hover: false,
      };
    }
    if (sil === "wolf" || sil === "beast") {
      return {
        torso: kit.beastBodyGeo, accentGeo: null,
        bodyColor: Core.mixHex(Core.classColor((ownU && ownU.class) || m.class, "party"), "#a17c56", 0.32),
        type: "quadruped", scale: 0.58, legs: true, left: null, right: null, hover: false,
      };
    }
    return {
      torso: kit.elementalGeo, accentGeo: null,
      bodyColor: Core.mixHex(Core.classColor((ownU && ownU.class) || m.class, "party"), "#67e8f9", 0.35),
      type: "elemental", scale: 0.62, legs: false, left: null, right: null, hover: true,
    };
  }
  const arch = Core.creatureArchetype(m);
  if (m.kind === "hostile" && (arch === "dragon" || arch === "whelp")) {
    return {
      torso: kit.dragonBodyGeo,
      accentGeo: kit.dragonAccentGeo,
      accentColor: isBoss ? "#f59e0b" : "#fbbf24",
      accentEmissive: 0.30,
      wingMemColor: isBoss ? "#320d1a" : "#4a1224",
      bodyColor: isBoss ? "#9e1b32" : "#b8243d",
      type: "dragon",
      isWhelp: arch === "whelp",
      legs: true, left: null, right: null, hover: false,
    };
  }
  if (m.kind === "hostile" && arch === "quadruped") {
    return { torso: kit.beastBodyGeo, type: "quadruped", legs: true, left: null, right: null, hover: false };
  }
  if (m.kind === "hostile") {
    if (arch === "elemental") return { torso: kit.elementalGeo, type: "elemental", legs: false, left: null, right: null, hover: true };
    if (arch === "undead") return { torso: kit.torsoKits.undead, type: "undead", legs: true, left: null, right: { geo: kit.wpnAxeRGeo, mat: kit.propMats.steel }, hover: false };
    if (arch === "giant") {
      return {
        torso: kit.torsoKits.warrior,
        type: "giant",
        legs: true,
        left: isBoss ? { geo: kit.wpnShieldLGeo, mat: kit.propMats.steel } : null,
        right: { geo: kit.wpnHammerRGeo, mat: kit.propMats.steel },
        hover: false,
      };
    }
    return {
      torso: isBoss ? kit.torsoKits.warrior : kit.torsoKits.humanoid,
      type: "humanoid",
      legs: true,
      left: isBoss ? { geo: kit.wpnShieldLGeo, mat: kit.propMats.steel } : null,
      right: { geo: isBoss ? kit.wpnHammerRGeo : kit.wpnAxeRGeo, mat: kit.propMats.steel },
      hover: false,
    };
  }
  if (m.kind === "neutral") {
    return { torso: kit.torsoKits.humanoid, type: "humanoid", legs: true, left: null, right: null, hover: false };
  }
  const cls = String(m.class || "").toLowerCase();
  if (cls === "warrior") {
    const tank = m.role_kind === "tank";
    return {
      torso: kit.torsoKits.warrior, type: "warrior", legs: true,
      left: tank ? { geo: kit.wpnShieldLGeo, mat: kit.propMats.steel } : { geo: kit.wpnDaggerGeo, mat: kit.propMats.steel },
      right: { geo: kit.wpnSwordRGeo, mat: kit.propMats.steel },
      hover: false,
    };
  }
  if (cls === "paladin") {
    const tank = m.role_kind === "tank" || m.role_kind === "heal";
    return {
      torso: kit.torsoKits.paladin, type: "paladin", legs: true,
      left: tank ? { geo: kit.wpnShieldLGeo, mat: kit.propMats.holy } : null,
      right: { geo: kit.wpnHammerRGeo, mat: kit.propMats.holy },
      hover: false,
    };
  }
  if (cls === "priest") {
    return { torso: kit.torsoKits.priest, type: "priest", legs: false, left: null, right: { geo: kit.wpnStaffRGeo, mat: kit.propMats.holy }, hover: false };
  }
  if (cls === "mage") {
    return { torso: kit.torsoKits.mage, type: "mage", legs: false, left: null, right: { geo: kit.wpnStaffRGeo, mat: kit.propMats.arcane }, hover: false };
  }
  if (cls === "warlock") {
    return { torso: kit.torsoKits.warlock, type: "warlock", legs: false, left: null, right: { geo: kit.wpnStaffRGeo, mat: kit.propMats.shadow }, hover: false };
  }
  if (cls === "rogue") {
    return {
      torso: kit.torsoKits.rogue, type: "rogue", legs: true,
      left: { geo: kit.wpnDaggerGeo, mat: kit.propMats.steel },
      right: { geo: kit.wpnDaggerGeo, mat: kit.propMats.steel },
      hover: false,
    };
  }
  if (cls === "hunter") {
    return { torso: kit.torsoKits.hunter, type: "hunter", legs: true, left: { geo: kit.wpnBowLGeo, mat: kit.propMats.wood }, right: null, hover: false };
  }
  if (cls === "shaman") {
    return { torso: kit.torsoKits.shaman, type: "shaman", legs: true, left: null, right: { geo: kit.wpnTotemStaffRGeo, mat: kit.propMats.arcane }, hover: false };
  }
  if (cls === "druid") {
    return { torso: kit.torsoKits.druid, type: "druid", legs: true, left: null, right: { geo: kit.wpnStaffRGeo, mat: kit.propMats.nature }, hover: false };
  }
  return { torso: kit.torsoKits.humanoid, type: "humanoid", legs: true, left: null, right: null, hover: false };
}

function totemTint(name) {
  return Core.totemColor(name);
}

function makeMarker(m) {
  const group = new THREE.Group();
  group.userData.uid = m.id;
  const hudGroup = new THREE.Group();
  hudUnitsGroup.add(hudGroup);

  const isBoss = m.rank === "boss";
  const isElite = m.rank === "elite";
  const isParty = m.kind === "agent" || m.kind === "party";
  const isPet = m.kind === "pet";
  const isTotem = Core.isTotemUnit(m);
  const ownU = isPet && m.owner ? state.unitsById.get(m.owner) : null;
  const kit = buildMiniKit();
  const spec = figureArchetypeSpec(m, kit);
  const isDragon = spec.type === "dragon";
  const isBeast = spec.type === "quadruped";
  const scaleSpec = m.kind === "hostile" ? Core.creatureScaleSpec(m) : null;
  const scale = spec.scale || (scaleSpec ? scaleSpec.scale : (isTotem ? 0.80 : (isPet ? 0.62 : (isBoss ? 1.6 : (isElite ? 1.18 : 1.0)))));
  // The ring is a ground decal in the marker group, not a child of the unit: it lies in the floor plane, which the
  // model does not share. The floor ray, the normal and the hidden test live on the ring record.
  const ring = makeRingDecal();
  ring.radius = isTotem ? 0.56 : (scaleSpec ? scaleSpec.ringRadius : Core.ringRadius(1.15 * scale));
  markerGroup.add(ring.group);
  // Glowing cast disc unused (halo drawn cleanly inside drawRingDecal); keep optional hover-pulse ring for totems.
  const castDisc = new THREE.Mesh(
    new THREE.PlaneGeometry(1, 1),
    new THREE.MeshBasicMaterial({ map: castDiscMap(), color: GOLD, transparent: true, opacity: 0.5, depthWrite: false, side: THREE.DoubleSide, fog: false }),
  );
  castDisc.renderOrder = 3;
  castDisc.visible = false;
  ring.group.add(castDisc);

  let totemPulse = null;
  if (isTotem) {
    const tCol = totemTint(m.name);
    totemPulse = new THREE.Mesh(
      new THREE.RingGeometry(11.6, 12.0, 48).rotateX(-Math.PI / 2),
      new THREE.MeshBasicMaterial({ color: tCol, transparent: true, opacity: 0.35, depthWrite: false, side: THREE.DoubleSide, fog: false }),
    );
    totemPulse.renderOrder = 2;
    totemPulse.visible = false;
    markerGroup.add(totemPulse);
  }

  // Calm party ground ring: no second additive floor glow under party units.
  const partyGlow = null;

  const fig = new THREE.Group();
  fig.scale.setScalar(scale);

  let baseDisc = null;
  if (!isTotem && !isDragon) {
    const baseKey = isBoss ? "boss" : (m.kind === "hostile" ? "hostile" : (isParty ? (m.role_kind === "tank" || m.role_kind === "heal" ? m.role_kind : "dps") : "neutral"));
    baseDisc = new THREE.Mesh(kit.baseGeo, kit.baseMats[baseKey]);
    baseDisc.castShadow = true;
    baseDisc.receiveShadow = true;
    fig.add(baseDisc);
  }

  const bodyBase = spec.bodyColor
    ? spec.bodyColor
    : (m.kind === "hostile"
      ? (isBoss ? "#d62839" : (isBeast ? "#be123c" : "#e0384e"))
      : (m.kind === "neutral" ? "#64748b" : Core.classColor(m.class, m.kind)));

  // Material tuned under ACESFilmicToneMapping so shadows carve form while CSS class colours pop over slate stone.
  const bodyMat = new THREE.MeshStandardMaterial({
    color: bodyBase,
    emissive: m.kind === "neutral" ? "#000000" : bodyBase,
    emissiveIntensity: isParty ? 0.34 : (isBoss ? 0.32 : (m.kind === "hostile" || isPet ? 0.26 : 0.04)),
    roughness: isBoss ? 0.36 : (isTotem ? 0.72 : 0.52),
    metalness: isBoss ? 0.24 : 0.08,
    flatShading: isTotem,
    fog: false,
  });

  const bodyPivot = new THREE.Group();
  const body = new THREE.Mesh(spec.torso, bodyMat);
  body.castShadow = true;
  body.receiveShadow = true;
  bodyPivot.add(body);

  let accentMesh = null, accentMat = null;
  if (spec.accentGeo) {
    accentMat = new THREE.MeshStandardMaterial({
      color: spec.accentColor || "#ffffff",
      emissive: spec.accentColor || "#ffffff",
      emissiveIntensity: spec.accentEmissive != null ? spec.accentEmissive : 0.45,
      roughness: 0.34,
      metalness: 0.14,
      fog: false,
    });
    accentMesh = new THREE.Mesh(spec.accentGeo, accentMat);
    accentMesh.castShadow = true;
    accentMesh.receiveShadow = true;
    bodyPivot.add(accentMesh);
  }

  let legL = null, legR = null, armL = null, armR = null, quadLegs = null, wingL = null, wingR = null, wingMemMat = null;
  if (isDragon) {
    quadLegs = [];
    const dCoords = [[0.52, 0.56, -0.35], [0.52, 0.56, 0.35], [-0.34, 0.56, -0.35], [-0.34, 0.56, 0.35]];
    for (const [lx, ly, lz] of dCoords) {
      const lp = new THREE.Group();
      lp.position.set(lx, ly, lz);
      const lm = new THREE.Mesh(kit.dragonLegGeo, bodyMat);
      lm.castShadow = true; lm.receiveShadow = true;
      lp.add(lm);
      bodyPivot.add(lp);
      quadLegs.push(lp);
    }
    wingMemMat = new THREE.MeshStandardMaterial({
      color: spec.wingMemColor || "#320d1a",
      emissive: spec.wingMemColor || "#320d1a",
      emissiveIntensity: 0.22,
      roughness: 0.64,
      metalness: 0.08,
      side: THREE.DoubleSide,
      fog: false,
    });
    wingL = new THREE.Group();
    wingL.position.set(0.44, 0.88, -0.28);
    const wbL = new THREE.Mesh(kit.dragonWingBoneLGeo, bodyMat); wbL.castShadow = true; wbL.receiveShadow = true;
    const wmL = new THREE.Mesh(kit.dragonWingMemLGeo, wingMemMat); wmL.castShadow = true; wmL.receiveShadow = true;
    wingL.add(wbL, wmL);
    wingR = new THREE.Group();
    wingR.position.set(0.44, 0.88, 0.28);
    const wbR = new THREE.Mesh(kit.dragonWingBoneRGeo, bodyMat); wbR.castShadow = true; wbR.receiveShadow = true;
    const wmR = new THREE.Mesh(kit.dragonWingMemRGeo, wingMemMat); wmR.castShadow = true; wmR.receiveShadow = true;
    wingR.add(wbR, wmR);
    bodyPivot.add(wingL, wingR);
  } else if (spec.type === "quadruped") {
    quadLegs = [];
    const coords = [[0.34, 0.44, -0.20], [0.34, 0.44, 0.20], [-0.38, 0.44, -0.20], [-0.38, 0.44, 0.20]];
    for (const [lx, ly, lz] of coords) {
      const lp = new THREE.Group();
      lp.position.set(lx, ly, lz);
      const lm = new THREE.Mesh(kit.beastLegGeo, bodyMat);
      lm.castShadow = true; lm.receiveShadow = true;
      lp.add(lm);
      bodyPivot.add(lp);
      quadLegs.push(lp);
    }
  } else if (!isTotem && !spec.hover && !isPet) {
    if (spec.legs) {
      legL = new THREE.Group(); legL.position.set(0.02, 0.58, -0.16);
      legR = new THREE.Group(); legR.position.set(0.02, 0.58, 0.16);
      const lMesh = new THREE.Mesh(kit.legGeo, bodyMat); lMesh.castShadow = true; lMesh.receiveShadow = true;
      const rMesh = new THREE.Mesh(kit.legGeo, bodyMat); rMesh.castShadow = true; rMesh.receiveShadow = true;
      legL.add(lMesh); legR.add(rMesh);
      bodyPivot.add(legL, legR);
    }
    armL = new THREE.Group(); armL.position.set(0.04, 1.32, -0.35);
    armR = new THREE.Group(); armR.position.set(0.04, 1.32, 0.35);
    const alMesh = new THREE.Mesh(kit.armGeo, bodyMat); alMesh.castShadow = true; alMesh.receiveShadow = true;
    const arMesh = new THREE.Mesh(kit.armGeo, bodyMat); arMesh.castShadow = true; arMesh.receiveShadow = true;
    armL.add(alMesh); armR.add(arMesh);
    if (spec.left) {
      const wl = new THREE.Mesh(spec.left.geo, spec.left.mat);
      wl.castShadow = true;
      armL.add(wl);
    }
    if (spec.right) {
      const wr = new THREE.Mesh(spec.right.geo, spec.right.mat);
      wr.castShadow = true;
      armR.add(wr);
    }
    bodyPivot.add(armL, armR);
  }
  fig.add(bodyPivot);

  // Grey bevelled memorial slab shown smoothly on death while body falls and fades.
  let tomb = null, tombMat = null;
  if (!isTotem) {
    tombMat = kit.tombMat.clone();
    tombMat.transparent = true;
    tombMat.opacity = 0;
    tomb = new THREE.Mesh(kit.tombGeo, tombMat);
    tomb.castShadow = true;
    tomb.receiveShadow = true;
    tomb.visible = false;
    fig.add(tomb);
  }

  // Class/hostile X-ray silhouette shown ONLY when unit is genuinely hidden behind visible walls/terrain.
  const occCol = m.kind === "hostile"
    ? "#e0384e"
    : (isTotem ? totemTint(m.name) : (isPet ? Core.classColor((ownU && ownU.class) || m.class, "party") : Core.classColor(m.class, "party")));
  const occMesh = new THREE.Mesh(spec.torso, new THREE.MeshBasicMaterial({
    color: occCol, transparent: true, opacity: 0.45, depthTest: false, depthWrite: false, side: THREE.FrontSide, fog: false,
  }));
  occMesh.scale.setScalar(0.96);
  occMesh.renderOrder = 8;
  const occGroup = new THREE.Group();
  occGroup.scale.setScalar(scale);
  occGroup.add(occMesh);
  occGroup.visible = false;

  const propMesh = null;

  let crown = null;
  if (isBoss && !isDragon) {
    crown = makeBossCrown(isBeast ? 1.28 : 1.72);
    if (crown.material) crown.material.fog = false;
    fig.add(crown);
  }

  let roleSprite = null;
  if (isParty && m.role_kind) {
    roleSprite = new THREE.Sprite(new THREE.SpriteMaterial({ map: roleGlyphTex(m.role_kind), transparent: true, depthTest: false, toneMapped: false }));
    roleSprite.renderOrder = 8;
    hudGroup.add(roleSprite);
  }

  // World nameplate canvas per unit (party/pets/totems/hostile/boss; hidden for neutral)
  const npCanvas = document.createElement("canvas");
  npCanvas.width = 384; npCanvas.height = 96;
  const npTex = new THREE.CanvasTexture(npCanvas);
  npTex.colorSpace = THREE.SRGBColorSpace;
  const npMat = new THREE.SpriteMaterial({ map: npTex, transparent: true, depthTest: false, toneMapped: false });
  const plateSprite = new THREE.Sprite(npMat);
  plateSprite.renderOrder = 7;
  plateSprite.visible = false;
  const plate = { sprite: plateSprite, canvas: npCanvas, ctx: npCanvas.getContext("2d"), tex: npTex, key: "", pillFracW: 0.84 };

  const unitTop = (isTotem ? 1.50 : (isDragon ? 2.38 : (isBeast ? 1.40 : TOKEN.top))) * scale;
  const label = new THREE.Sprite(labelMaterial(m.name, GOLD_LIGHT));
  label.material.toneMapped = false;
  label.scale.set(4.2, 0.63, 1);
  label.position.y = unitTop + 1.55;
  label.renderOrder = 5;
  label.visible = false;
  const icon = new THREE.Sprite(new THREE.SpriteMaterial({ map: fallbackIconFrame(), transparent: true, depthTest: false, toneMapped: false }));
  icon.scale.set(0.8, 0.8, 1);
  icon.position.set(0.9, unitTop + 0.55, 0);
  icon.renderOrder = 6;
  icon.visible = false;
  // Skull marker shown above a dead unit's grey slab.
  const skull = new THREE.Sprite(new THREE.SpriteMaterial({ map: skullMap(), transparent: true, depthTest: false, toneMapped: false }));
  skull.scale.set(0.85, 0.85, 1);
  skull.position.set(0, 1.15 * scale, 0);
  skull.renderOrder = 10;
  skull.visible = false;
  group.add(fig, occGroup);
  hudGroup.add(icon, label, skull, plateSprite);
  markerGroup.add(group);
  const rec = {
    group, hudGroup, ring, castDisc, totemPulse, partyGlow, fig, bodyPivot, occGroup, baseDisc, body, bodyMat,
    accentMesh, accentMat, tomb, tombMat,
    legL, legR, armL, armR, quadLegs, wingL, wingR, wingMemMat, isWhelp: !!spec.isWhelp, isHover: spec.hover,
    occMesh, propMesh, crown, roleSprite, plate, icon, label, skull,
    scale, baseScale: scale, baseRadius: ring.radius, baseTop: unitTop, baseHeight: unitTop, visMult: 1,
    fallT: m.dead ? 1 : 0, smoothFacing: m.facing || 0, walkPhase: (Math.random() * Math.PI * 2), smoothSpeed: 0,
    phaseSeed: Math.random() * Math.PI * 2, bodyBase,
    occCamera: new THREE.Vector3(),
    name: m.name, kind: m.kind, class: m.class, role_kind: m.role_kind, rank: m.rank || "", body_shape: m.body_shape || "", id: m.id, iconId: 0,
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
  invalidate();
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
  rec.baseRadius = Core.ringRadius(Math.min(size.x, size.z));
  rec.ring.radius = rec.baseRadius * (rec.visMult || 1);
  rec.baseTop = top;
  rec.baseHeight = top;
  rec.top = top * (rec.visMult || 1);
  rec.height = rec.top;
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
  rec.vis.targetX = (box.min.x + box.max.x) / 2 - gp.x;
  rec.vis.targetZ = (box.min.z + box.max.z) / 2 - gp.z;
  rec.top = rec.vis.top = Math.max(1.5, box.max.y - gp.y);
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
  // Visual-only separation nudge (1.4 yd) when living units stack within < 0.8 yd XZ on the same floor.
  const sepOffsets = new Map();
  for (let i = 0; i < models.length; i++) {
    const a = models[i];
    if (a.dead || (a.kind === "pet" && a.summon === "totem")) continue;
    if (sepOffsets.has(a.id)) continue;
    const grp = [a];
    for (let j = i + 1; j < models.length; j++) {
      const b = models[j];
      if (b.dead || (b.kind === "pet" && b.summon === "totem") || sepOffsets.has(b.id)) continue;
      if (Math.abs(a.y - b.y) <= 2.0 && Math.hypot(a.x - b.x, a.z - b.z) < 0.8) grp.push(b);
    }
    if (grp.length > 1) {
      const rad = Math.min(1.4, 0.75 + 0.15 * grp.length);
      for (let k = 0; k < grp.length; k++) {
        const ang = (k / grp.length) * Math.PI * 2 + 0.4;
        sepOffsets.set(grp[k].id, { dx: Math.cos(ang) * rad, dz: Math.sin(ang) * rad });
      }
    }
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
    if (!rec || rec.name !== m.name || rec.kind !== m.kind || rec.class !== m.class || rec.rank !== (m.rank || "") || rec.role_kind !== m.role_kind || rec.body_shape !== (m.body_shape || "")) {
      if (rec) removeMarker(m.id);
      rec = makeMarker(m);
    }
    const sep = sepOffsets.get(m.id);
    const dx = sep ? sep.dx : 0, dz = sep ? sep.dz : 0;
    // Crossing the stack threshold must not teleport a stationary unit.
    const sx = rec.sepX ?? dx, sz = rec.sepZ ?? dz;
    const distance = Math.hypot(dx - sx, dz - sz);
    if (distance > 0.001) motionPending = true;
    const blend = distance > 0 ? Math.min(1, stepDt * 6 / distance) : 1;
    rec.sepX = sx + (dx - sx) * blend;
    rec.sepZ = sz + (dz - sz) * blend;
    rec.group.position.set(m.x + rec.sepX, m.y, m.z + rec.sepZ);
    rec.hudGroup.position.copy(rec.group.position);

    const speed = Core.speedOf(rec.prev, m, (now - rec.prevAt) / 1000);
    rec.prev.x = m.x; rec.prev.y = m.y; rec.prev.z = m.z;
    rec.prevAt = now;
    rec.smoothSpeed += (speed - rec.smoothSpeed) * Math.min(1, stepDt * 8);

    // Smooth facing turn via shortest angular delta
    const targetYaw = m.facing || 0;
    let dyaw = ((targetYaw - rec.smoothFacing + Math.PI) % (Math.PI * 2)) - Math.PI;
    if (dyaw < -Math.PI) dyaw += Math.PI * 2;
    rec.smoothFacing += dyaw * Math.min(1, stepDt * 12);

    rec.fallT = m.dead ? Math.min(1, rec.fallT + stepDt * 2.2) : 0;
    const deadFade = m.dead ? Math.max(0, 1 - Math.max(0, rec.fallT - 0.35) / 0.55) : 1;
    rec.bodyMat.color.set(m.dead ? "#525a66" : rec.bodyBase);
    rec.bodyMat.emissiveIntensity = m.dead ? 0 : (m.kind === "hostile" ? 0.24 : 0.30);
    const wantTrans = deadFade < 0.99;
    if (rec.bodyMat.transparent !== wantTrans) {
      rec.bodyMat.transparent = wantTrans;
      rec.bodyMat.depthWrite = !wantTrans;
      rec.bodyMat.needsUpdate = true;
    }
    rec.bodyMat.opacity = deadFade;
    rec.bodyPivot.visible = deadFade > 0.02;

    if (rec.tomb && rec.tombMat) {
      const tombAlpha = m.dead ? Math.min(1, Math.max(0, (rec.fallT - 0.25) / 0.65)) : 0;
      rec.tomb.visible = tombAlpha > 0.02;
      rec.tombMat.opacity = tombAlpha;
      rec.tomb.scale.setScalar(0.82 + 0.18 * tombAlpha);
    }
    rec.skull.visible = !!(m.dead && rec.fallT > 0.45 && !rec.hidden);
    rec.skull.position.set(0, 0.95 * (rec.scale || 1), 0);

    rec.fig.rotation.y = rec.smoothFacing;
    rec.bodyPivot.rotation.z = rec.fallT * (Math.PI * 0.46);
    rec.bodyPivot.position.y = rec.fallT * 0.28;

    if (!m.dead && rec.bodyPivot.visible) {
      const tSec = now * 0.001 + rec.phaseSeed;
      const moveAmt = Math.min(1, rec.smoothSpeed / 6.5);
      if (rec.isHover) {
        rec.bodyPivot.position.y = 0.14 * Math.sin(tSec * 2.6);
        rec.bodyPivot.rotation.z = -0.14 * moveAmt;
      } else {
        rec.walkPhase += stepDt * (3.5 + rec.smoothSpeed * 1.45);
        const swing = Math.sin(rec.walkPhase) * 0.58 * moveAmt;
        const breath = 1.0 + 0.022 * Math.sin(tSec * 2.3);
        rec.bodyPivot.scale.set(1, breath, 1);
        rec.bodyPivot.position.y = Math.abs(Math.sin(rec.walkPhase)) * 0.06 * moveAmt;
        if (rec.legL && rec.legR) {
          rec.legL.rotation.z = swing;
          rec.legR.rotation.z = -swing;
        }
        if (rec.armL && rec.armR) {
          rec.armL.rotation.z = -swing * 0.85 + (m.cast ? 0.55 : 0);
          rec.armR.rotation.z = swing * 0.85 + (m.cast ? 0.85 + 0.14 * Math.sin(tSec * 6.0) : 0);
        }
        if (rec.quadLegs) {
          rec.quadLegs[0].rotation.z = swing;
          rec.quadLegs[1].rotation.z = -swing;
          rec.quadLegs[2].rotation.z = -swing * 0.9;
          rec.quadLegs[3].rotation.z = swing * 0.9;
        }
        if (rec.wingL && rec.wingR) {
          const flap = rec.isWhelp
            ? Math.sin(tSec * 6.5) * 0.24
            : Math.sin(tSec * 1.8) * (0.08 + 0.14 * moveAmt);
          rec.wingL.rotation.x = flap;
          rec.wingR.rotation.x = -flap;
        }
      }
    }

    if (rec.occGroup) {
      rec.occGroup.rotation.y = rec.fig.rotation.y;
      rec.occGroup.rotation.z = rec.bodyPivot.rotation.z;
      rec.occGroup.position.copy(rec.bodyPivot.position);
    }
    drawNameplate(rec, m, epochNow, rec.mergeCount || 0);
    const cast = m.cast;
    rec.icon.visible = !!(cast && !m.dead && !rec.hidden);
    if (cast && rec.iconId !== cast.id) {
      rec.iconId = cast.id;
      rec.icon.material.map = framedIconTexture(cast.id, (t) => {
        if (rec.iconId === cast.id) {
          invalidate();
          rec.icon.material.map = t;
          rec.icon.material.needsUpdate = true;
        }
      });
      rec.icon.material.needsUpdate = true;
    }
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
  if (state.pendingFollowQuery && state.unitsById.size > 0) {
    const q = state.pendingFollowQuery.toLowerCase();
    let hit = state.unitsById.get(state.pendingFollowQuery) || null;
    if (!hit) {
      for (const u of sceneUnitsArr) {
        if (String(u.name || "").toLowerCase() === q) { hit = u; break; }
      }
    }
    if (!hit) {
      for (const u of sceneUnitsArr) {
        if (String(u.name || "").toLowerCase().startsWith(q)) { hit = u; break; }
      }
    }
    if (hit) {
      state.pendingFollowQuery = "";
      state.followMode = "unit";
      state.followUnitId = hit.id;
      state.selected = hit.id;
      updateFollowBanner();
    }
  }
  if (state.wantShoulderInit && !state.pendingFollowQuery && sceneUnitsArr.length) {
    setViewPreset("shoulder", { persist: false });
  }
  if (state.followMode === "unit" && state.followUnitId && !state.unitsById.has(state.followUnitId)) {
    clearUnitFollow();
  }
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
  const rect = canvasRect;
  const w = rect.width || 700;
  const h = rect.height || 700;
  const perYard = h / (2 * Math.tan((camera.fov * Math.PI) / 360));
  const bossRect = overlay.bossCard.hidden ? null : bossBounds;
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
    // Scale markers with zoom so even without names every combat unit stays legible on screen.
    const isTinyPet = rec.kind === "pet";
    const minTallPx = isTinyPet ? 14 : 24;
    const visMult = Math.max(1, Math.min(4.5, minTallPx / Math.max(0.05, (rec.baseHeight || 1.65) * ppy)));
    rec.visMult = visMult;
    rec.fig.scale.setScalar(rec.baseScale * visMult);
    if (rec.occGroup) rec.occGroup.scale.setScalar(rec.baseScale * visMult);
    if (rec.mini) rec.mini.scale.setScalar(visMult);
    rec.scale = rec.baseScale * visMult;
    rec.ring.radius = rec.baseRadius * visMult;
    rec.top = rec.baseTop * visMult;
    rec.height = rec.baseHeight * visMult;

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
      const isHoveredOrSel = !!(m && (m.id === state.hover || m.id === state.selected || m.id === state.popoverUnitId));
      const isPartyKind = !!(m && (m.kind === "agent" || m.kind === "party"));
      const isPetKind = !!(m && m.kind === "pet");
      const isTotemKind = !!(m && Core.isTotemUnit(m));
      const isBossKind = !!(m && m.rank === "boss");
      const maxPlateDist = (isBossKind || isPartyKind || isHoveredOrSel) ? 180 : 120;
      let showPlate = !!(state.showNames && m && !m.dead && m.kind !== "neutral" && (!rec.hidden || isPartyKind || isHoveredOrSel) && d < maxPlateDist);
      if (showPlate && isPetKind) {
        // Every pet / totem / summon / guardian gets a small world label (subject to declutter & far-zoom totem collapse).
        showPlate = isHoveredOrSel || d < 72;
      } else if (showPlate && isPartyKind) {
        // Party nameplates ON by default (compact name-only; stacked overlaps merge into "Name +N").
        showPlate = true;
      } else if (showPlate && m.kind === "hostile") {
        const engaged = Core.isHostileEngaged(m, sceneUnitsArr, state.unitsById, engPartyIds, engPartyTargets);
        showPlate = Core.shouldShowHostilePlate(m, { engaged, hoveredOrSelected: isHoveredOrSel, dist: d });
      }
      if (!showPlate) {
        rec.plate.sprite.visible = false;
      } else {
        const isBoss = m.rank === "boss";
        const isElite = m.rank === "elite" || m.rank === "rare";
        const isParty = isPartyKind;
        const platePx = isBoss
          ? Math.max(212, Math.min(224, 6.8 * ppy))
          : (isParty
            ? Math.max(122, Math.min(148, 4.3 * ppy))
            : (isPetKind
              ? Math.max(134, Math.min(172, 5.0 * ppy))
              : (isElite
                ? Math.max(178, Math.min(194, 5.7 * ppy))
                : Math.max(150, Math.min(176, 5.0 * ppy)))));
        const plateW = platePx / ppy;
        const plateH = plateW * (96 / 384);
        const py = uiTop + (rec.roleSprite ? (roleW + 0.34) : (isBoss ? 0.78 : (isPetKind ? 0.24 : 0.36))) + plateH * 0.5;
        rec.plate.sprite.scale.set(plateW, plateH, 1);
        projVec.set(m.x + hx + (rec.sepX || 0), m.y + py, m.z + hz + (rec.sepZ || 0)).project(camera);
        if (projVec.z < -1 || projVec.z > 1) {
          rec.plate.sprite.visible = false;
        } else {
          const sx = rect.left + (projVec.x * 0.5 + 0.5) * w;
          const sy = rect.top + (-projVec.y * 0.5 + 0.5) * h;
          const ownU = isPetKind && m.owner ? state.unitsById.get(m.owner) : null;
          let slot = npPool[poolIdx];
          if (!slot) { slot = {}; npPool.push(slot); }
          poolIdx++;
          slot.id = m.id;
          slot.name = m.name;
          slot.rec = rec; slot.m = m;
          slot.kind = m.kind; slot.rank = m.rank || "";
          slot.owner = m.owner || ""; slot.ownerName = ownU ? ownU.name : "";
          slot.element = isTotemKind ? Core.totemElement(m.name) : "";
          slot.wx = m.x + hx + (rec.sepX || 0); slot.wz = m.z + hz + (rec.sepZ || 0);
          slot.party = isParty; slot.pet = isPetKind; slot.totem = isTotemKind; slot.boss = isBoss;
          slot.hovered = m.id === state.hover;
          slot.selected = m.id === state.selected || m.id === state.popoverUnitId;
          slot.followed = state.followMode === "unit" && m.id === state.followUnitId;
          slot.casting = !!(m.cast && !m.dead);
          slot.hx = hx; slot.hz = hz; slot.py = py;
          slot.sx = sx; slot.sy = sy;
          slot.pw = Math.max(54, platePx * (rec.plate.pillFracW || 0.84));
          slot.ph = platePx * (96 / 384) * (isBoss ? 0.92 : 0.84);
          slot.ppy = ppy; slot.dist = d;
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

  // Pure world-label declutter, priority (selected > party > pets > hostiles), close/far totem collapse, & collision avoidance.
  const bossRectArg = bossRect && bossRect.width > 0
    ? { cx: (bossRect.left + bossRect.right) * 0.5, cy: (bossRect.top + bossRect.bottom) * 0.5, w: bossRect.width + 64, h: bossRect.height + 36 }
    : null;
  const plan = Core.planWorldLabels(npList, {
    collapseTotemDist: 34,
    collapseTotemGapPx: 96,
    collapseTotemWorldDist: 4.5,
    bossRect: bossRectArg,
  });
  const epochNow = Date.now();
  npPlaced.length = 0;

  for (let i = 0; i < plan.hiddenIds.length; i++) {
    const rec = markers.get(plan.hiddenIds[i]);
    if (rec && rec.plate) {
      rec.mergeCount = 0;
      rec.collapsedCount = 0;
      rec.collapsedElements = null;
      rec.plate.sprite.visible = false;
    }
  }
  for (let i = 0; i < plan.placed.length; i++) {
    const p = plan.placed[i];
    const slot = p.c;
    const rec = slot.rec;
    const py = slot.py + (p.dyPx || 0) / Math.max(1, slot.ppy);
    rec.plate.sprite.position.set(slot.hx, py, slot.hz);
    rec.plate.sprite.visible = true;
    rec.plate.sprite.material.opacity = p.opacity;
    rec.mergeCount = p.mergeCount || 0;
    rec.collapsedCount = p.collapsedCount || 0;
    rec.collapsedElements = p.collapsedElements || null;
    drawNameplate(rec, slot.m, epochNow, rec.mergeCount, rec.collapsedCount, p.ownerLabel, rec.collapsedElements);
    npPlaced.push({ sx: p.sx, sy: p.sy, pw: p.pw, ph: p.ph });
  }
}

function followedUnit() {
  if (state.followMode !== "unit" || !state.followUnitId) return null;
  return state.unitsById.get(state.followUnitId) || null;
}

function clearUnitFollow() {
  state.followMode = "fight";
  state.followUnitId = "";
  if (state.camPreset === "shoulder") setViewPreset("iso", { persist: false });
  updateFollowBanner();
}

function selectedModel() {
  return state.unitsById.get(state.selected) || followedUnit() || state.agentUnit;
}

function updateFollowBanner() {
  const banner = $("followBanner");
  if (banner) {
    const u = followedUnit();
    if (u) {
      banner.hidden = false;
      banner.textContent = "Following: " + u.name + " · Esc to return";
    } else {
      banner.hidden = true;
      banner.textContent = "";
    }
  }
  updateTargetLabel();
}

function updateTargetLabel() {
  const el = $("target");
  if (!el) return;
  const fu = followedUnit();
  if (fu) { el.textContent = fu.name; return; }
  el.textContent = state.followMode === "party" ? "Party" : "Fight";
}

function selectUnit(id) {
  invalidate();
  state.selected = id || "";
  cam.yawOffset = 0;
  updateTargetLabel();
}

function setFollow(mode, unitId, opts) {
  invalidate();
  opts = opts || {};
  if (mode === "unit" && unitId && state.unitsById.has(unitId)) {
    state.followMode = "unit";
    state.followUnitId = unitId;
    state.selected = unitId;
    if (opts.openPopover) state.popoverUnitId = unitId;
    cam.yawOffset = 0;
    if ($("follow")) $("follow").checked = true;
  } else {
    state.followMode = "fight";
    state.followUnitId = "";
    if (state.camPreset === "shoulder") setViewPreset("iso");
    if ($("follow")) $("follow").checked = true;
  }
  if (!opts.keepZoom) state.zoomMult = 1.0;
  if (state.camPreset === "free" && !opts.skipOverlay) setViewPreset("iso");
  updateFollowBanner();
  if (!opts.skipOverlay) refreshOverlay(state.lastUnits, performance.now());
}

function removeMarkers() {
  invalidate();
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
  if (rec.hudGroup) hudUnitsGroup.remove(rec.hudGroup);
  markerGroup.remove(rec.ring.group);
  rec.castDisc.geometry.dispose();
  rec.castDisc.material.dispose();
  if (rec.totemPulse) {
    markerGroup.remove(rec.totemPulse);
    rec.totemPulse.geometry.dispose();
    rec.totemPulse.material.dispose();
  }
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
  rec.bodyMat.dispose();
  if (rec.accentMat) rec.accentMat.dispose();
  if (rec.wingMemMat) rec.wingMemMat.dispose();
  if (rec.tombMat) rec.tombMat.dispose();
  if (rec.occMesh) rec.occMesh.material.dispose();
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
const fctRateImp = Core.createFCTRateLimiter(6);
const fctRateAll = Core.createFCTRateLimiter(10);
for (let i = 0; i < FCT_POOL_SIZE; i++) {
  const c = document.createElement("canvas");
  c.width = 256; c.height = 96;
  const tex = new THREE.CanvasTexture(c);
  tex.colorSpace = THREE.SRGBColorSpace;
  const mat = new THREE.SpriteMaterial({ map: tex, transparent: true, depthTest: false, opacity: 0, toneMapped: false });
  const sprite = new THREE.Sprite(mat);
  sprite.visible = false;
  sprite.renderOrder = 14;
  hudFctGroup.add(sprite);
  fctPool.push({
    sprite, canvas: c, ctx: c.getContext("2d"), tex, active: false,
    unitId: "", mergeKey: "", isHeal: false, isPartyVictim: false, spellLabel: "",
    amount: 0, count: 1, crit: false, school: "",
    bornMs: 0, firstEventT: 0,
    lane: 0, age: 0, dur: 1.2, baseScale: 1, x0: 0, y0: 0, z0: 0, vx: 0, vy: 2.3,
  });
}

// 1b) Pooled school-coloured projectile tracers, impact flashes, and rising heal glows (capped & gated by Quality).
const TRACER_POOL_SIZE = 14;
const FLASH_POOL_SIZE = 10;
const HEAL_POOL_SIZE = 8;
const tracerGeo = new THREE.ConeGeometry(0.11, 1.05, 6);
tracerGeo.rotateX(Math.PI * 0.5); // align tip forward along +Z lookAt axis
const tracerPool = [];
for (let i = 0; i < TRACER_POOL_SIZE; i++) {
  const mat = new THREE.MeshBasicMaterial({
    color: 0xffffff, transparent: true, opacity: 0.95, blending: THREE.AdditiveBlending,
    depthWrite: false, toneMapped: false, fog: false,
  });
  const streak = new THREE.Mesh(tracerGeo, mat);
  streak.visible = false; streak.renderOrder = 9;
  const orb = new THREE.Sprite(new THREE.SpriteMaterial({
    map: orbMap(), color: 0xffffff, transparent: true, blending: THREE.AdditiveBlending,
    depthWrite: false, toneMapped: false,
  }));
  orb.scale.set(0.75, 0.75, 1);
  orb.visible = false; orb.renderOrder = 10;
  fxGroup.add(streak, orb);
  tracerPool.push({
    active: false, streak, orb, sx: 0, sy: 0, sz: 0, tx: 0, ty: 0, tz: 0, my: 0,
    dstId: "", schoolHex: "#ff6b35", age: 0, dur: 0.3,
  });
}

const flashGeo = new THREE.RingGeometry(0.32, 0.72, 20).rotateX(-Math.PI / 2);
const flashPool = [];
for (let i = 0; i < FLASH_POOL_SIZE; i++) {
  const ring = new THREE.Mesh(flashGeo, new THREE.MeshBasicMaterial({
    color: 0xffffff, transparent: true, opacity: 0, blending: THREE.AdditiveBlending,
    depthWrite: false, side: THREE.DoubleSide, toneMapped: false, fog: false,
  }));
  ring.visible = false; ring.renderOrder = 9;
  const core = new THREE.Sprite(new THREE.SpriteMaterial({
    map: orbMap(), color: 0xffffff, transparent: true, blending: THREE.AdditiveBlending,
    depthWrite: false, toneMapped: false,
  }));
  core.visible = false; core.renderOrder = 10;
  fxGroup.add(ring, core);
  flashPool.push({ active: false, ring, core, dstId: "", age: 0, dur: 0.24 });
}

const healColGeo = new THREE.CylinderGeometry(0.62, 0.42, 1.6, 16, 1, true);
const healRingGeo = new THREE.RingGeometry(0.55, 0.85, 24).rotateX(-Math.PI / 2);
const healPool = [];
for (let i = 0; i < HEAL_POOL_SIZE; i++) {
  const col = new THREE.Mesh(healColGeo, new THREE.MeshBasicMaterial({
    color: 0x4ade80, transparent: true, opacity: 0, blending: THREE.AdditiveBlending,
    depthWrite: false, side: THREE.DoubleSide, toneMapped: false, fog: false,
  }));
  col.visible = false; col.renderOrder = 8;
  const halo = new THREE.Mesh(healRingGeo, new THREE.MeshBasicMaterial({
    color: 0xe8c46a, transparent: true, opacity: 0, blending: THREE.AdditiveBlending,
    depthWrite: false, side: THREE.DoubleSide, toneMapped: false, fog: false,
  }));
  halo.visible = false; halo.renderOrder = 9;
  fxGroup.add(col, halo);
  healPool.push({ active: false, col, halo, dstId: "", x: 0, y: 0, z: 0, age: 0, dur: 0.65 });
}

function clearEffects() {
  invalidate();
  for (const s of fctPool) { s.active = false; s.sprite.visible = false; s.unitId = ""; s.mergeKey = ""; }
  for (const a of arcPool) { a.line.visible = false; a.orb.visible = false; }
  for (const sh of shapePool) { sh.group.visible = false; }
  for (const tr of tracerPool) { tr.active = false; tr.streak.visible = false; tr.orb.visible = false; }
  for (const fl of flashPool) { fl.active = false; fl.ring.visible = false; fl.core.visible = false; }
  for (const hl of healPool) { hl.active = false; hl.col.visible = false; hl.halo.visible = false; }
  threatLines.geometry.setDrawRange(0, 0);
  if (typeof ownerTetherMesh !== "undefined") ownerTetherMesh.geometry.setDrawRange(0, 0);
  if (typeof ownerTetherOrbs !== "undefined") for (const o of ownerTetherOrbs) o.visible = false;
  if (typeof aggroRibbon !== "undefined") aggroRibbon.visible = false;
  state.bossAggroId = "";
  fctMedian.amounts.length = 0;
  fctMedian.median = 100;
  fctRateImp.reset();
  fctRateAll.reset();
}

const vfxColScratch = new THREE.Color();
const vfxLookTarget = new THREE.Vector3();

function spawnImpactFlash(x, y, z, hex, dstId) {
  if (state.quality === "low") return;
  let slot = null;
  for (let i = 0; i < flashPool.length; i++) { if (!flashPool[i].active) { slot = flashPool[i]; break; } }
  if (!slot) {
    slot = flashPool[0];
    for (let i = 1; i < flashPool.length; i++) if (flashPool[i].age > slot.age) slot = flashPool[i];
  }
  invalidate();
  slot.active = true;
  slot.age = 0;
  slot.dur = 0.24;
  slot.dstId = dstId;
  vfxColScratch.set(hex || "#ff6b35").multiplyScalar(1.65);
  slot.ring.material.color.copy(vfxColScratch);
  slot.core.material.color.copy(vfxColScratch);
  slot.ring.position.set(x, y, z);
  slot.core.position.set(x, y + 0.12, z);
  slot.ring.scale.setScalar(0.5);
  slot.core.scale.set(0.95, 0.95, 1);
  slot.ring.visible = true;
  slot.core.visible = true;
}

function spawnCombatVFX(events) {
  if (!events || !events.length) return;
  const low = state.quality === "low";
  let tracersLeft = low ? 2 : 5;
  let healsLeft = low ? 0 : 3;
  for (let i = 0; i < events.length; i++) {
    const ev = events[i];
    if (!ev || !(ev.amount > 0)) continue;
    const dstU = ev.dst ? state.unitsById.get(String(ev.dst)) : null;
    if (!dstU || dstU.dead) continue;
    const dm = markers.get(dstU.id);
    const tx = dstU.x + (dm ? dm.vis.x + dm.sepX : 0);
    const ty = dstU.y + 1.15;
    const tz = dstU.z + (dm ? dm.vis.z + dm.sepZ : 0);

    if (ev.kind === "heal" && healsLeft > 0) {
      healsLeft--;
      let hl = null;
      for (let j = 0; j < healPool.length; j++) {
        if (healPool[j].active && healPool[j].dstId === dstU.id && healPool[j].age < 0.28) { hl = healPool[j]; break; }
      }
      if (!hl) {
        for (let j = 0; j < healPool.length; j++) { if (!healPool[j].active) { hl = healPool[j]; break; } }
      }
      if (hl) {
        hl.active = true;
        hl.age = 0;
        hl.dur = 0.65;
        hl.dstId = dstU.id;
        hl.x = tx; hl.y = dstU.y; hl.z = tz;
        hl.col.visible = true;
        hl.halo.visible = true;
      }
      continue;
    }

    if (ev.kind === "damage" && tracersLeft > 0) {
      const srcU = ev.src ? state.unitsById.get(String(ev.src)) : null;
      if (!srcU || srcU.id === dstU.id) continue;
      const sm = markers.get(srcU.id);
      const sx = srcU.x + (sm ? sm.vis.x + sm.sepX : 0);
      const sy = srcU.y + 1.25;
      const sz = srcU.z + (sm ? sm.vis.z + sm.sepZ : 0);
      const dist = Math.hypot(tx - sx, tz - sz);
      if (!Core.isRangedSpellHit(ev, dist)) continue;
      tracersLeft--;
      let tr = null;
      for (let j = 0; j < tracerPool.length; j++) { if (!tracerPool[j].active) { tr = tracerPool[j]; break; } }
      if (!tr) {
        tr = tracerPool[0];
        for (let j = 1; j < tracerPool.length; j++) if (tracerPool[j].age > tr.age) tr = tracerPool[j];
      }
      const hex = Core.schoolColor(ev.school, "#ff6b35");
      tr.active = true;
      tr.age = 0;
      tr.dur = Math.max(0.22, Math.min(0.42, 0.18 + dist * 0.012));
      tr.sx = sx; tr.sy = sy; tr.sz = sz;
      tr.tx = tx; tr.ty = ty; tr.tz = tz;
      tr.my = Math.max(sy, ty) + Math.min(2.6, 0.55 + dist * 0.09);
      tr.dstId = dstU.id;
      tr.schoolHex = hex;
      vfxColScratch.set(hex).multiplyScalar(1.65);
      tr.streak.material.color.copy(vfxColScratch);
      tr.orb.material.color.copy(vfxColScratch);
      tr.streak.visible = true;
      tr.orb.visible = true;
    }
  }
}

function updateCombatVFX(dt) {
  const low = state.quality === "low";
  for (let i = 0; i < tracerPool.length; i++) {
    const tr = tracerPool[i];
    if (!tr.active) continue;
    tr.age += dt;
    const u = Math.min(1, tr.age / tr.dur);
    const inv = 1 - u;
    const mx = (tr.sx + tr.tx) * 0.5, mz = (tr.sz + tr.tz) * 0.5;
    const px = inv * inv * tr.sx + 2 * inv * u * mx + u * u * tr.tx;
    const py = inv * inv * tr.sy + 2 * inv * u * tr.my + u * u * tr.ty;
    const pz = inv * inv * tr.sz + 2 * inv * u * mz + u * u * tr.tz;
    const nu = Math.min(1, u + 0.06), ninv = 1 - nu;
    vfxLookTarget.set(
      ninv * ninv * tr.sx + 2 * ninv * nu * mx + nu * nu * tr.tx,
      ninv * ninv * tr.sy + 2 * ninv * nu * tr.my + nu * nu * tr.ty,
      ninv * ninv * tr.sz + 2 * ninv * nu * mz + nu * nu * tr.tz,
    );
    tr.streak.position.set(px, py, pz);
    tr.streak.lookAt(vfxLookTarget);
    tr.orb.position.set(px, py, pz);
    if (u >= 1) {
      tr.active = false;
      tr.streak.visible = false;
      tr.orb.visible = false;
      spawnImpactFlash(tr.tx, tr.ty, tr.tz, tr.schoolHex, tr.dstId);
    }
  }
  for (let i = 0; i < flashPool.length; i++) {
    const fl = flashPool[i];
    if (!fl.active) continue;
    fl.age += dt;
    const p = fl.age / fl.dur;
    if (p >= 1 || low) { fl.active = false; fl.ring.visible = false; fl.core.visible = false; continue; }
    const dst = markers.get(fl.dstId);
    if (dst) {
      const feet = dst.ring.floor.point;
      fl.ring.position.set(feet.x, dst.group.position.y + 1.15, feet.z);
      fl.core.position.copy(fl.ring.position);
      fl.core.position.y += 0.12;
    }
    const s = 0.65 + p * 1.45;
    fl.ring.scale.setScalar(s);
    fl.ring.material.opacity = (1 - p) * 0.85;
    const cs = (1.1 - p * 0.45);
    fl.core.scale.set(cs, cs, 1);
    fl.core.material.opacity = (1 - p) * 0.9;
  }
  for (let i = 0; i < healPool.length; i++) {
    const hl = healPool[i];
    if (!hl.active) continue;
    hl.age += dt;
    const p = hl.age / hl.dur;
    if (p >= 1 || low) { hl.active = false; hl.col.visible = false; hl.halo.visible = false; continue; }
    const du = hl.dstId ? state.unitsById.get(hl.dstId) : null;
    const dm = hl.dstId ? markers.get(hl.dstId) : null;
    const feet = dm ? dm.ring.floor.point : du;
    const hx = feet ? feet.x : hl.x;
    const hy = feet ? feet.y : hl.y;
    const hz = feet ? feet.z : hl.z;
    const fade = p < 0.2 ? (p / 0.2) : (1 - (p - 0.2) / 0.8);
    hl.col.position.set(hx, hy + 0.65 + p * 0.85, hz);
    hl.col.material.opacity = fade * 0.34;
    hl.halo.position.set(hx, hy + 0.14 + p * 1.35, hz);
    hl.halo.scale.setScalar(0.85 + p * 0.45);
    hl.halo.material.opacity = fade * 0.55;
  }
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
  const fam = bodyFont;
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

  g.font = (isCrit ? "900 48px " : "700 36px ") + fam;
  const mainW = g.measureText(label).width;
  const cx = countTag ? 128 - 14 : 128;

  if (isCrit) {
    g.lineWidth = 11;
    g.lineJoin = "round";
    g.strokeStyle = "rgba(251, 191, 36, 0.55)";
    g.strokeText(label, cx, yNum);
  }
  g.lineWidth = isCrit ? 7.5 : 6;
  g.lineJoin = "round";
  g.strokeStyle = "rgba(7, 10, 18, 0.96)";
  g.strokeText(label, cx, yNum);
  g.fillStyle = color;
  g.fillText(label, cx, yNum);

  if (countTag) {
    g.font = "700 22px " + fam;
    g.textAlign = "left";
    g.lineWidth = 5;
    g.strokeStyle = "rgba(7, 10, 18, 0.96)";
    const tx = cx + mainW * 0.5 + 3;
    g.strokeText(countTag, tx, yNum + 5);
    g.fillStyle = "#e6b450";
    g.fillText(countTag, tx, yNum + 5);
  }
  slot.tex.needsUpdate = true;
}

function spawnFCTBatch(events) {
  if (!events || !events.length || state.numbersMode === "off") return;
  const items = Core.planFCTBatch(events, state.unitsById, fctMedian, state.numbersMode);
  if (!items.length) return;
  invalidate();
  const nowMs = performance.now();
  const limiter = state.numbersMode === "all" ? fctRateAll : fctRateImp;

  // Prioritize crits and boss abilities first when applying the per-second rate budget.
  items.sort((a, b) => {
    const pa = (a.spellLabel ? 4 : 0) + (a.crit ? 2 : 0) + (a.isPartyVictim ? 1 : 0);
    const pb = (b.spellLabel ? 4 : 0) + (b.crit ? 2 : 0) + (b.isPartyVictim ? 1 : 0);
    return pb - pa || b.amount - a.amount;
  });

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
      merged.dur = 1.15;
      merged.baseScale = Math.max(merged.baseScale, it.relScale);
      drawFCTSlot(merged);
      continue;
    }

    const prio = (it.spellLabel || it.crit) ? 2 : 1;
    if (!limiter.allow(nowMs, prio)) continue;

    // 2) Enforce max 2 live numbers per unit so combat numbers never pile into a cloud.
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
    if (unitCount >= 2 && smallest) {
      if (smallest.crit && !it.crit && it.amount <= smallest.amount) continue;
      slot = smallest;
    } else {
      for (let j = 0; j < fctPool.length; j++) {
        if (!fctPool[j].active) { slot = fctPool[j]; break; }
      }
    }
    if (!slot) continue;

    const rec = markers.get(unit.id);
    const ox = rec ? (rec.vis.x + (rec.sepX || 0)) : 0, oz = rec ? (rec.vis.z + (rec.sepZ || 0)) : 0;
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
    slot.dur = 1.15;
    slot.baseScale = it.relScale;

    drawFCTSlot(slot);

    // Offset floating numbers cleanly sideways so numbers never cover boss/unit nameplates.
    const sideDir = lane % 2 === 0 ? 1 : -1;
    const ang = it.isHeal
      ? (-Math.PI * 0.72 - lane * 0.38)
      : (it.isPartyVictim ? (Math.PI * 0.65 + lane * 0.42) : (-0.25 + sideDir * (1.05 + lane * 0.35)));
    const radOut = 1.85 + (lane % 3) * 0.55;
    const plateOffset = (rec && rec.plate && rec.plate.sprite.visible) ? (unit.rank === "boss" ? 1.95 : 1.45) : 0.95;
    slot.x0 = unit.x + ox + Math.cos(ang) * radOut;
    slot.y0 = unit.y + top + plateOffset + (lane % 3) * 0.50;
    slot.z0 = unit.z + oz + Math.sin(ang) * radOut;
    slot.vx = Math.cos(ang) * 1.10;
    slot.vy = it.crit ? 2.30 : 1.90;
    slot.sprite.position.set(slot.x0, slot.y0, slot.z0);
    slot.sprite.material.opacity = 1;
    slot.sprite.visible = true;
  }
}

const fctProj = new THREE.Vector3();
const fctObstacles = [];

function updateFCT(dt) {
  const rect = canvasRect;
  const wPx = rect.width || 1280;
  const h = rect.height || 700;
  const perYard = h / (2 * Math.tan((camera.fov * Math.PI) / 360));
  fctObstacles.length = 0;
  for (let j = 0; j < npPlaced.length; j++) {
    const np = npPlaced[j];
    fctObstacles.push({ sx: np.sx - rect.left, sy: np.sy - rect.top, pw: np.pw, ph: np.ph });
  }
  const br = bossBounds;
  if (!overlay.bossCard.hidden && br.width > 0) {
    fctObstacles.push({
      sx: (br.left + br.right) * 0.5 - rect.left,
      sy: (br.top + br.bottom) * 0.5 - rect.top,
      pw: br.width + 24,
      ph: br.height + 16,
    });
  }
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
      ? (p < 0.14 ? (0.76 + 0.52 * (p / 0.14)) : (p < 0.34 ? 1.28 - 0.28 * ((p - 0.14) / 0.20) : 1.0))
      : (p < 0.12 ? (0.85 + 0.15 * (p / 0.12)) : 1.0);
    const d = Math.max(1, camera.position.distanceTo(s.sprite.position));
    const ppy = perYard / d;
    const basePx = s.crit
      ? Math.max(54, Math.min(82, 2.55 * ppy))
      : Math.max(40, Math.min(62, 2.05 * ppy));
    const px = basePx * Math.min(1.14, s.baseScale) * pop;
    const phPx = px * (96 / 256);

    // Keep floating combat text clear of top HUD bars, all world name labels, and other active FCT numbers.
    fctProj.copy(s.sprite.position).project(camera);
    if (fctProj.z > -1 && fctProj.z < 1) {
      const rawSx = (fctProj.x * 0.5 + 0.5) * wPx;
      const rawSy = (-fctProj.y * 0.5 + 0.5) * h;
      const bw = px * 0.84, bh = phPx * 0.86;
      const minSy = Math.abs(rawSx - wPx * 0.5) < 310 ? 128 : 56;
      const res = Core.resolveFCTOverlap(rawSx, rawSy, bw, bh, fctObstacles, {
        minSx: bw * 0.5 + 14,
        maxSx: wPx - bw * 0.5 - 14,
        minSy,
        maxSy: h - 36,
      });
      fctObstacles.push({ sx: res.sx, sy: res.sy, pw: bw, ph: bh });
      fctProj.x = (res.sx / wPx) * 2 - 1;
      fctProj.y = 1 - (2 * res.sy) / h;
      s.sprite.position.copy(fctProj.unproject(camera));
    }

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
  const m = new THREE.LineBasicMaterial({ color: GOLD, transparent: true, opacity: 0.78, toneMapped: false, fog: false });
  const line = new THREE.Line(g, m);
  line.visible = false;
  line.renderOrder = 8;
  const orb = new THREE.Sprite(new THREE.SpriteMaterial({ map: orbMap(), color: GOLD, transparent: true, blending: THREE.AdditiveBlending, depthWrite: false, toneMapped: false }));
  orb.scale.set(0.65, 0.65, 1);
  orb.visible = false;
  orb.renderOrder = 9;
  fxGroup.add(line, orb);
  arcPool.push({ line, orb });
}

const castTargetCarrier = { target: "", x: 0, y: 0, z: 0, kind: "" };

function updateCastArcs(now) {
  let idx = 0;
  let partyArcs = 0;
  for (let i = 0; i < sceneUnitsArr.length; i++) {
    const m = sceneUnitsArr[i];
    if (idx >= ARC_POOL_SIZE) break;
    if (!m.cast || m.dead || !m.cast.target) continue;
    const isBossCast = m.rank === "boss" || m.rank === "elite";
    const isPartyCast = m.kind === "agent" || m.kind === "party";
    if (!isBossCast) {
      if (!isPartyCast || partyArcs >= 4) continue;
    }
    castTargetCarrier.target = m.cast.target;
    castTargetCarrier.x = m.x; castTargetCarrier.y = m.y; castTargetCarrier.z = m.z;
    castTargetCarrier.kind = m.kind;
    const t = Core.resolveTarget(castTargetCarrier, sceneUnitsArr, state.unitsById);
    if (!t || t.id === m.id) continue;
    if (!isBossCast) partyArcs++;
    const sm = markers.get(m.id), tm = markers.get(t.id);
    const sx = m.x + (sm ? sm.vis.x + (sm.sepX || 0) : 0), sy = m.y + 1.35, sz = m.z + (sm ? sm.vis.z + (sm.sepZ || 0) : 0);
    const tx = t.x + (tm ? tm.vis.x + (tm.sepX || 0) : 0), ty = t.y + 1.25, tz = t.z + (tm ? tm.vis.z + (tm.sepZ || 0) : 0);
    const dist = Math.hypot(tx - sx, tz - sz);
    const mx = (sx + tx) * 0.5, my = Math.max(sy, ty) + Math.min(isBossCast ? 4.2 : 2.6, (isBossCast ? 1.0 : 0.6) + dist * 0.12), mz = (sz + tz) * 0.5;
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
    const isHealCast = isPartyCast && (t.kind === "agent" || t.kind === "party" || t.kind === "pet");
    const col = isHealCast ? "#4ade80" : Core.schoolColor(m.cast.school, GOLD);
    slot.line.material.color.set(col);
    slot.line.material.opacity = isBossCast ? 0.88 : 0.44;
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
    const orbS = isBossCast ? (0.62 + 0.26 * Math.sin(now * 0.012)) : (0.38 + 0.12 * Math.sin(now * 0.012));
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
  const bgMat = new THREE.MeshBasicMaterial({ color: 0xef4444, transparent: true, opacity: 0.24, depthWrite: false, side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -3, polygonOffsetUnits: -3, fog: false, toneMapped: false });
  const fillMat = new THREE.MeshBasicMaterial({ color: 0xff3b30, transparent: true, opacity: 0.50, depthWrite: false, side: THREE.DoubleSide, polygonOffset: true, polygonOffsetFactor: -4, polygonOffsetUnits: -4, fog: false, toneMapped: false });
  const outMat = new THREE.LineBasicMaterial({ color: 0xff8a80, transparent: true, opacity: 0.95, fog: false, toneMapped: false });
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
  }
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
  }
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
  }
}

const shapeScratch = {};
function updateShapes(now) {
  let idx = 0;
  for (let i = 0; i < sceneUnitsArr.length && idx < SHAPE_POOL_SIZE; i++) {
    const m = sceneUnitsArr[i];
    if (!m.shape || m.dead) continue;
    const rec = markers.get(m.id);
    if (!rec) continue;
    const feet = rec.ring.floor.point;
    const sp = Core.writeShapeParams(shapeScratch, m, m.shape, feet);
    const y = feet.y + 0.08;
    const prog = m.cast ? Core.castProgress(m.cast, Date.now(), state.lastFrameEpochMs) : (0.5 + 0.5 * Math.sin(now * 0.005));
    const fillLen = Math.max(0.4, sp.length * Math.max(0.04, prog));
    const slot = shapePool[idx++];
    const bgPos = slot.bgMesh.geometry.attributes.position;
    const fillPos = slot.fillMesh.geometry.attributes.position;
    const outPos = slot.outline.geometry.attributes.position;
    if (sp.k === "line") {
      writeLineVerts(bgPos, outPos, sp.x, y, sp.z, sp.yaw, sp.length, sp.width, true);
      writeLineVerts(fillPos, outPos, sp.x, y + 0.01, sp.z, sp.yaw, fillLen, sp.width, false);
    } else if (sp.k === "circle") {
      writeCircleVerts(bgPos, outPos, sp.x, y, sp.z, sp.radius, 1, true);
      writeCircleVerts(fillPos, outPos, sp.x, y + 0.01, sp.z, sp.radius, Math.max(0.08, prog), false);
    } else {
      writeConeVerts(bgPos, outPos, sp.x, y, sp.z, sp.yaw, sp.length, sp.angleRad, true);
      writeConeVerts(fillPos, outPos, sp.x, y + 0.01, sp.z, sp.yaw, fillLen, sp.angleRad, false);
    }
    const tris = sp.k === "line" ? 6 : CONE_SEGS * 3;
    slot.bgMesh.geometry.setDrawRange(0, tris);
    slot.fillMesh.geometry.setDrawRange(0, tris);
    slot.outline.geometry.setDrawRange(0, sp.k === "line" ? 4 : CONE_SEGS + (sp.k === "circle" ? 1 : 2));
    slot.bgMesh.geometry.computeBoundingSphere();
    slot.fillMesh.geometry.computeBoundingSphere();
    slot.outline.geometry.computeBoundingSphere();
    slot.group.visible = true;
  }
  for (let i = idx; i < SHAPE_POOL_SIZE; i++) shapePool[i].group.visible = false;
}

// 4) Threat / aggro display (bold boss->tank crimson ground ribbon + loose-add threat lines) & pet/totem owner tethers.
const threatGeo = new THREE.BufferGeometry();
threatGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(THREAT_MAX_LINES * 6), 3));
threatGeo.setAttribute("color", new THREE.BufferAttribute(new Float32Array(THREAT_MAX_LINES * 6), 3));
threatGeo.setDrawRange(0, 0);
const threatLines = new THREE.LineSegments(threatGeo, new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.85, fog: false, toneMapped: false }));
lineGroup.add(threatLines);

// Tapered 3D ground ribbon for boss -> current aggro target so tanking state reads in <1 second.
const aggroRibbonGeo = new THREE.BufferGeometry();
aggroRibbonGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(18), 3));
const aggroRibbon = new THREE.Mesh(
  aggroRibbonGeo,
  new THREE.MeshBasicMaterial({ color: 0xff3b5c, transparent: true, opacity: 0.52, depthWrite: false, side: THREE.DoubleSide, fog: false, toneMapped: false }),
);
aggroRibbon.renderOrder = 4;
aggroRibbon.visible = false;
lineGroup.add(aggroRibbon);

// Owner tether arched 3D dashed ribbon + endpoint glow orbs (visible cleanly even for close 1-2 yd totems).
const TETHER_MAX_QUADS = 128;
const ownerTetherGeo = new THREE.BufferGeometry();
ownerTetherGeo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(TETHER_MAX_QUADS * 18), 3));
ownerTetherGeo.setAttribute("color", new THREE.BufferAttribute(new Float32Array(TETHER_MAX_QUADS * 18), 3));
ownerTetherGeo.setDrawRange(0, 0);
const ownerTetherMesh = new THREE.Mesh(
  ownerTetherGeo,
  new THREE.MeshBasicMaterial({ vertexColors: true, transparent: true, opacity: 0.94, depthTest: false, depthWrite: false, side: THREE.DoubleSide, fog: false, toneMapped: false }),
);
ownerTetherMesh.renderOrder = 11;
lineGroup.add(ownerTetherMesh);

const ownerTetherOrbs = [];
for (let i = 0; i < 12; i++) {
  const sp = new THREE.Sprite(new THREE.SpriteMaterial({
    map: orbMap(), color: GOLD, transparent: true, blending: THREE.AdditiveBlending,
    depthTest: false, depthWrite: false, toneMapped: false,
  }));
  sp.scale.set(0.55, 0.55, 1);
  sp.visible = false;
  sp.renderOrder = 12;
  fxGroup.add(sp);
  ownerTetherOrbs.push(sp);
}
const tmpColor = new THREE.Color();
const tetherTan = new THREE.Vector3();
const tetherView = new THREE.Vector3();
const tetherSide = new THREE.Vector3();
const tetherP0 = new THREE.Vector3();
const tetherP1 = new THREE.Vector3();

function updateOwnerTethers() {
  const focusId = state.hover || state.popoverUnitId || state.selected;
  const focusU = focusId ? state.unitsById.get(String(focusId)) : null;
  const pairs = [];
  if (focusU && !focusU.dead) {
    if (focusU.kind === "pet" && focusU.owner) {
      const own = state.unitsById.get(String(focusU.owner));
      if (own && !own.dead) pairs.push([own, focusU]);
    } else if ((focusU.kind === "agent" || focusU.kind === "party") && (state.hover === focusU.id || state.popoverUnitId === focusU.id)) {
      for (let i = 0; i < sceneUnitsArr.length; i++) {
        const u = sceneUnitsArr[i];
        if (u.kind === "pet" && !u.dead && String(u.owner) === String(focusU.id)) {
          pairs.push([focusU, u]);
        }
      }
    }
  }
  const pos = ownerTetherGeo.attributes.position;
  const col = ownerTetherGeo.attributes.color;
  let quads = 0;
  let orbIdx = 0;
  const STEPS = 14;
  for (let p = 0; p < pairs.length && quads + STEPS <= TETHER_MAX_QUADS; p++) {
    const [own, pet] = pairs[p];
    const om = markers.get(own.id), pm = markers.get(pet.id);
    const sx = own.x + (om ? om.vis.x + (om.sepX || 0) : 0), sy = own.y + 1.15, sz = own.z + (om ? om.vis.z + (om.sepZ || 0) : 0);
    const tx = pet.x + (pm ? pm.vis.x + (pm.sepX || 0) : 0), ty = pet.y + (Core.isTotemUnit(pet) ? 1.12 : 0.92), tz = pet.z + (pm ? pm.vis.z + (pm.sepZ || 0) : 0);
    const dist = Math.hypot(tx - sx, tz - sz);
    // High graceful arch + subtle lateral bow when a totem stands close (1-4 yd) so the tether clears robes, poles & labels.
    const bowAmt = dist < 4.5 ? 0.72 : 0.22;
    const invD = dist > 0.05 ? (1 / dist) : 0;
    const pxBow = invD > 0 ? -(tz - sz) * invD * bowAmt : bowAmt;
    const pzBow = invD > 0 ? (tx - sx) * invD * bowAmt : 0;
    const mx = (sx + tx) * 0.5 + pxBow;
    const my = Math.max(sy, ty) + Math.max(1.45, Math.min(3.2, 1.05 + dist * 0.16));
    const mz = (sz + tz) * 0.5 + pzBow;
    const hex = Core.isTotemUnit(pet) ? Core.totemColor(pet.name) : Core.classColor(own.class, "party");
    tmpColor.set(hex).lerp(new THREE.Color("#fff3c4"), 0.28);

    if (orbIdx + 2 <= ownerTetherOrbs.length) {
      const oA = ownerTetherOrbs[orbIdx++];
      const oB = ownerTetherOrbs[orbIdx++];
      oA.position.set(sx, sy, sz);
      oB.position.set(tx, ty, tz);
      oA.material.color.copy(tmpColor);
      oB.material.color.copy(tmpColor);
      oA.scale.set(0.68, 0.68, 1);
      oB.scale.set(0.74, 0.74, 1);
      oA.visible = true;
      oB.visible = true;
    }

    const halfW = 0.105;
    for (let k = 0; k < STEPS && quads < TETHER_MAX_QUADS; k++) {
      // Alternating billboarded 3D ribbon dashes along the arch.
      if (k % 2 === 1) continue;
      const u0 = k / STEPS, inv0 = 1 - u0;
      const u1 = Math.min(1, (k + 0.78) / STEPS), inv1 = 1 - u1;
      tetherP0.set(
        inv0 * inv0 * sx + 2 * inv0 * u0 * mx + u0 * u0 * tx,
        inv0 * inv0 * sy + 2 * inv0 * u0 * my + u0 * u0 * ty,
        inv0 * inv0 * sz + 2 * inv0 * u0 * mz + u0 * u0 * tz,
      );
      tetherP1.set(
        inv1 * inv1 * sx + 2 * inv1 * u1 * mx + u1 * u1 * tx,
        inv1 * inv1 * sy + 2 * inv1 * u1 * my + u1 * u1 * ty,
        inv1 * inv1 * sz + 2 * inv1 * u1 * mz + u1 * u1 * tz,
      );
      tetherTan.subVectors(tetherP1, tetherP0);
      if (tetherTan.lengthSq() < 1e-6) continue;
      tetherTan.normalize();
      tetherView.subVectors(camera.position, tetherP0).normalize();
      tetherSide.crossVectors(tetherTan, tetherView);
      if (tetherSide.lengthSq() < 1e-5) tetherSide.set(0, 1, 0);
      else tetherSide.normalize();
      tetherSide.multiplyScalar(halfW);

      const vi = quads * 6;
      const ax = tetherP0.x - tetherSide.x, ay = tetherP0.y - tetherSide.y, az = tetherP0.z - tetherSide.z;
      const bx = tetherP0.x + tetherSide.x, by = tetherP0.y + tetherSide.y, bz = tetherP0.z + tetherSide.z;
      const cx = tetherP1.x + tetherSide.x, cy = tetherP1.y + tetherSide.y, cz = tetherP1.z + tetherSide.z;
      const dx = tetherP1.x - tetherSide.x, dy = tetherP1.y - tetherSide.y, dz = tetherP1.z - tetherSide.z;
      pos.setXYZ(vi, ax, ay, az);
      pos.setXYZ(vi + 1, bx, by, bz);
      pos.setXYZ(vi + 2, cx, cy, cz);
      pos.setXYZ(vi + 3, ax, ay, az);
      pos.setXYZ(vi + 4, cx, cy, cz);
      pos.setXYZ(vi + 5, dx, dy, dz);
      for (let v = 0; v < 6; v++) col.setXYZ(vi + v, tmpColor.r, tmpColor.g, tmpColor.b);
      quads++;
    }
  }
  for (let i = orbIdx; i < ownerTetherOrbs.length; i++) ownerTetherOrbs[i].visible = false;
  pos.needsUpdate = true;
  col.needsUpdate = true;
  ownerTetherGeo.setDrawRange(0, quads * 6);
  ownerTetherGeo.computeBoundingSphere();
}

function updateThreatLines() {
  const pos = threatGeo.attributes.position;
  const col = threatGeo.attributes.color;
  const boss = Core.pickBoss(sceneUnitsArr, state.selected);
  let count = 0;
  let ribbonOn = false;
  state.bossAggroId = "";

  if (boss && !boss.dead && boss.target && (boss.rank === "boss" || boss.rank === "elite")) {
    const t = Core.resolveTarget(boss, sceneUnitsArr, state.unitsById);
    if (t && !t.dead && (t.kind === "agent" || t.kind === "party")) {
      state.bossAggroId = t.id;
      const sm = markers.get(boss.id), tm = markers.get(t.id);
      const sx = boss.x + (sm ? sm.vis.x + (sm.sepX || 0) : 0), sz = boss.z + (sm ? sm.vis.z + (sm.sepZ || 0) : 0);
      const tx = t.x + (tm ? tm.vis.x + (tm.sepX || 0) : 0), tz = t.z + (tm ? tm.vis.z + (tm.sepZ || 0) : 0);
      const sy = boss.y + 0.42, ty = t.y + 0.36;
      pos.setXYZ(0, sx, sy + 0.14, sz);
      pos.setXYZ(1, tx, ty + 0.14, tz);
      tmpColor.set("#ff5c77");
      col.setXYZ(0, tmpColor.r, tmpColor.g, tmpColor.b);
      col.setXYZ(1, tmpColor.r, tmpColor.g, tmpColor.b);
      count = 1;

      const dx = tx - sx, dz = tz - sz;
      const len = Math.hypot(dx, dz);
      if (len > 0.6) {
        const nx = (-dz / len), nz = (dx / len);
        const w0 = 0.24, w1 = 0.08;
        const rp = aggroRibbonGeo.attributes.position;
        rp.setXYZ(0, sx - nx * w0, sy, sz - nz * w0);
        rp.setXYZ(1, sx + nx * w0, sy, sz + nz * w0);
        rp.setXYZ(2, tx + nx * w1, ty, tz + nz * w1);
        rp.setXYZ(3, sx - nx * w0, sy, sz - nz * w0);
        rp.setXYZ(4, tx + nx * w1, ty, tz + nz * w1);
        rp.setXYZ(5, tx - nx * w1, ty, tz - nz * w1);
        rp.needsUpdate = true;
        aggroRibbonGeo.computeBoundingSphere();
        ribbonOn = true;
      }
    }
  }
  aggroRibbon.visible = ribbonOn;

  // Also show crisp danger lines when any add/elite targets a non-tank healer/DPS so aggro loss reads immediately.
  for (let i = 0; i < sceneUnitsArr.length && count < 6; i++) {
    const h = sceneUnitsArr[i];
    if (!h || h.kind !== "hostile" || h.dead || !h.target || (boss && h.id === boss.id)) continue;
    const t = Core.resolveTarget(h, sceneUnitsArr, state.unitsById);
    if (!t || t.dead || (t.kind !== "agent" && t.kind !== "party") || t.role_kind === "tank") continue;
    const sm = markers.get(h.id), tm = markers.get(t.id);
    const sx = h.x + (sm ? sm.vis.x + (sm.sepX || 0) : 0), sz = h.z + (sm ? sm.vis.z + (sm.sepZ || 0) : 0);
    const tx = t.x + (tm ? tm.vis.x + (tm.sepX || 0) : 0), tz = t.z + (tm ? tm.vis.z + (tm.sepZ || 0) : 0);
    pos.setXYZ(count * 2, sx, h.y + 0.55, sz);
    pos.setXYZ(count * 2 + 1, tx, t.y + 0.48, tz);
    tmpColor.set("#ff6b6b");
    col.setXYZ(count * 2, tmpColor.r, tmpColor.g, tmpColor.b);
    col.setXYZ(count * 2 + 1, tmpColor.r, tmpColor.g, tmpColor.b);
    count++;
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
  const aGeo = new THREE.CylinderGeometry(34, 35, 1, 48);
  const aPos = aGeo.getAttribute("position");
  const aCount = aPos.count;
  const aCols = new Float32Array(aCount * 3);
  const aAO = new Float32Array(aCount);
  const pillarCoords = [[-18, -18], [18, -18], [-18, 18], [18, 18]];
  const stoneTint = new THREE.Color(0x6c7484);
  for (let i = 0; i < aCount; i++) {
    const vx = aPos.getX(i), vz = aPos.getZ(i);
    let minD = 99;
    for (const [px, pz] of pillarCoords) minD = Math.min(minD, Math.hypot(vx - px, vz - pz));
    const edgeRim = Math.hypot(vx, vz) > 31 ? 0.85 : 1.0;
    aAO[i] = Math.max(0.42, Math.min(1.0, (minD - 1.0) / 3.2) * edgeRim);
    aCols[i * 3] = stoneTint.r; aCols[i * 3 + 1] = stoneTint.g; aCols[i * 3 + 2] = stoneTint.b;
  }
  aGeo.setAttribute("color", new THREE.BufferAttribute(aCols, 3));
  aGeo.setAttribute("aAO", new THREE.BufferAttribute(aAO, 1));
  const arenaFloorMat = new THREE.MeshStandardMaterial({
    vertexColors: true, roughness: 0.90, metalness: 0.04,
  });
  injectArchShader(arenaFloorMat, false);
  const floor = new THREE.Mesh(aGeo, arenaFloorMat);
  floor.position.y = -0.5;
  floor.receiveShadow = true;
  stoneGroup.add(floor);

  const pillarGeo = new THREE.CylinderGeometry(1.1, 1.35, 8, 8);
  const pAO = new Float32Array(pillarGeo.getAttribute("position").count);
  pAO.fill(0.92);
  pillarGeo.setAttribute("aAO", new THREE.BufferAttribute(pAO, 1));
  const pillarMat = new THREE.MeshStandardMaterial({ color: 0x565b66, roughness: 0.88, metalness: 0.05 });
  injectArchShader(pillarMat, true);
  const rimMat = new THREE.MeshStandardMaterial({ color: 0x9c7b38, roughness: 0.45, metalness: 0.45 });
  const rimGeo = new THREE.CylinderGeometry(1.48, 1.54, 0.48, 8);
  for (const [px, pz] of pillarCoords) {
    const p = new THREE.Mesh(pillarGeo, pillarMat);
    p.position.set(px, 4, pz);
    p.castShadow = true; p.receiveShadow = true;
    const base = new THREE.Mesh(rimGeo, rimMat);
    base.position.set(px, 0.24, pz);
    base.castShadow = true; base.receiveShadow = true;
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

// 6) Live run route
const routeState = {
  key: "",
  run: null, ground: -1, nav: [], wmo: [],
  activePath: null, activeLine: null, destination: null, origin: null, nextLeg: 0,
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
  const labeled = isBoss && step.n;
  const W = labeled ? 320 : 128, H = labeled ? 128 : 96;
  const c = document.createElement("canvas");
  c.width = W; c.height = H;
  const g = c.getContext("2d");
  const skipped = !!step.sk;
  const borderCol = skipped ? "#64748b" : (mode === "done" ? "#94a3b8" : (mode === "current" ? "#fbbf24" : "#93c5fd"));
  const fillCol = skipped ? "rgba(15, 23, 42, 0.72)" : (isBoss ? "rgba(32, 18, 12, 0.94)" : "rgba(10, 22, 46, 0.92)");

  const cy = labeled ? 44 : 48, cx = W / 2, rad = isBoss ? 30 : 28;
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
    g.font = "800 28px " + bodyFont;
    g.fillText("☠", cx, cy + 2);
    if (step.n) {
      g.font = "700 22px " + bodyFont;
      const lbl = Core.cleanText(step.n, 24);
      g.lineWidth = 6;
      g.strokeStyle = "rgba(6, 12, 26, 0.96)";
      g.strokeText(lbl, cx, 102);
      g.fillStyle = skipped ? "#94a3b8" : "#fff3cc";
      g.fillText(lbl, cx, 102);
    }
  } else if (step.k === "loot" || step.k === "open") {
    g.fillStyle = borderCol;
    g.font = "700 26px " + bodyFont;
    g.fillText(step.k === "loot" ? "◆" : "⚿", cx, cy + 1);
  } else {
    g.fillStyle = mode === "current" ? "#fff3cc" : borderCol;
    g.font = "800 26px " + bodyFont;
    g.fillText(String(step.i), cx, cy + 1);
  }

  if (isBoss || step.k === "loot" || step.k === "open") {
    g.font = "800 23px " + bodyFont;
    g.lineWidth = 6;
    g.strokeStyle = "#0b1a33";
    g.strokeText(String(step.i), cx + 39, cy - 20);
    g.fillStyle = "#fff3cc";
    g.fillText(String(step.i), cx + 39, cy - 20);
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
  return { tex, centerY: 1 - cy / H };
}

const routeSurfaces = new WeakMap();
function makeRouteSurface(geo, grid) {
  if (!grid) return null;
  const probe = new THREE.BufferGeometry();
  probe.setAttribute("position", geo.attributes.position);
  probe.setIndex(new THREE.BufferAttribute(grid.floorIndex, 1));
  probe.boundingSphere = geo.boundingSphere;
  return { probe, cells: grid.floorCells };
}

function routeSurface(mesh) {
  const geo = mesh.geometry;
  if (!routeSurfaces.has(geo)) routeSurfaces.set(geo, makeRouteSurface(geo, SceneBuild.indexFloor(geo)));
  const grid = routeSurfaces.get(geo);
  // A tilted mesh would turn a vertical world ray into a line across local cells.
  if (!grid || mesh.matrixWorld.elements[4] || mesh.matrixWorld.elements[6]) return mesh;
  const surface = new THREE.Mesh(grid.probe, mesh.material);
  surface.matrixWorld.copy(mesh.matrixWorld);
  const inverse = mesh.matrixWorld.clone().invert();
  const local = new THREE.Vector3();
  surface.userData.kind = mesh.userData.kind;
  surface.layers.mask = mesh.layers.mask;
  surface.raycast = function (raycaster, hits) {
    const { x, z } = local.copy(raycaster.ray.origin).applyMatrix4(inverse);
    for (const [width, cells] of grid.cells) {
      const range = cells.get(Math.floor(x / width) + ":" + Math.floor(z / width));
      if (!range) continue;
      this.geometry.setDrawRange(range[0], range[1]);
      THREE.Mesh.prototype.raycast.call(this, raycaster, hits);
    }
  };
  return surface;
}

// Visual layers can hide a whole storey. Probe the loaded walkable tiles independently of the camera cut.
function snapRunY(wx, wz, refY, normal) {
  if (normal) normal.copy(WORLD_UP);
  floorOrigin.set(wx, refY + 3, wz);
  floorRay.set(floorOrigin, floorDir);
  floorRay.far = 10;
  let bestY = refY, bestD = Infinity;
  for (let pass = 0; pass < 2 && bestD > 0; pass++) {
    const targets = pass ? routeState.wmo : routeState.nav;
    if (!targets.length) continue;
    floorHits.length = 0;
    floorRay.intersectObjects(targets, false, floorHits);
    for (const h of floorHits) {
      if (!h.face) continue;
      scratchFloorNorm.copy(h.face.normal).transformDirection(h.object.matrixWorld);
      if (scratchFloorNorm.y < (pass ? 0.62 : 0.25)) continue;
      // Untagged roof tops also face up. Trust collision faces only within the unit floor tolerance.
      if (pass && !Core.isWalkableFloorHit(h.point.y, refY, h.object.userData.kind, scratchFloorNorm.y)) continue;
      const d = Math.abs(h.point.y - refY);
      if (d >= bestD) continue;
      bestD = d;
      bestY = h.point.y;
      if (normal) normal.copy(scratchFloorNorm);
    }
  }
  return bestY;
}

function appendRouteLeg(vertices, a, b, lift) {
  const distance = Math.hypot(b.x - a.x, b.z - a.z);
  if (!distance) return;
  // Bound the work across a teleport or a malformed plan row.
  const count = Math.min(256, Math.ceil(distance / 2));
  let px = a.x, py = a.y, pz = a.z;
  for (let i = 1; i <= count; i++) {
    const t = i / count;
    const x = a.x + (b.x - a.x) * t, z = a.z + (b.z - a.z) * t;
    const y = i === count ? b.y : snapRunY(x, z, a.y + (b.y - a.y) * t);
    // Adjacent samples can land on disconnected storeys. Leave a gap at the drop.
    if (Math.abs(y - py) <= Math.max(1, distance / count * 1.3)) {
      vertices.push(px, py + lift, pz, x, y + lift, z);
    }
    px = x; py = y; pz = z;
  }
}

function drawRouteLegs(vertices, active) {
  if (!vertices.length) return null;
  const geo = new THREE.BufferGeometry();
  geo.setAttribute("position", new THREE.Float32BufferAttribute(vertices, 3));
  if (active && routeState.activeLine) {
    const line = routeState.activeLine;
    line.geometry.dispose();
    line.geometry = geo;
    line.computeLineDistances();
    return line;
  }
  const opacity = active ? 0.92 : 0.65;
  const mat = new THREE.LineDashedMaterial({
    color: 0xe6b450, dashSize: active ? 1.4 : 1.2, gapSize: active ? 0.7 : 0.75, transparent: true, opacity,
  });
  const line = new THREE.LineSegments(geo, mat);
  line.computeLineDistances();
  line.renderOrder = active ? 4 : 3;
  routeGroup.add(line);
  routeState.mats.push({ mat, base: opacity });
  return line;
}

function clearRunRoute() {
  invalidate();
  while (routeGroup.children.length) {
    const ch = routeGroup.children[0];
    routeGroup.remove(ch);
    if (ch.geometry && !ch.isSprite) ch.geometry.dispose();
    if (ch.material) {
      if (ch.material.map && ch.material.map !== routeState.arrowTex) ch.material.map.dispose();
      ch.material.dispose();
    }
  }
  routeState.key = "";
  routeState.run = null;
  routeState.nav = [];
  routeState.wmo = [];
  routeState.activePath = routeState.activeLine = null;
  routeState.destination = routeState.origin = null;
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
  const key = [run.plan, run.step, run.state, state.sceneKey, groundVersion, JSON.stringify(run.plan_steps)].join("|");
  if (routeState.key === key) return;
  clearRunRoute();
  routeState.key = key;
  routeState.run = run;
  routeState.ground = groundVersion;
  const usable = m => m.isMesh && m.userData.kind !== "m2" && !m.userData.ceiling && !m.geometry.userData.ceiling;
  routeState.nav = Array.from(state.navTiles.values()).filter(usable).map(routeSurface);
  routeState.wmo = state.vmapMeshes.filter(m => m.userData.kind === "wmo" && usable(m)).map(routeSurface);

  const legacyY = state.focusSet ? state.focus.y - 1.5 : (state.scene ? state.scene.low : 0);
  const upcoming = run.plan_steps.filter(s => !s.sk && s.i >= run.step);
  const pins = upcoming.slice(0, 3);
  const boss = upcoming.find(s => s.k === "boss");
  if (boss && !pins.includes(boss)) pins.push(boss);
  const pinsToRender = pins.map(s => {
    const normal = new THREE.Vector3();
    const y = snapRunY(s.wx, s.wz, s.wy ?? legacyY, normal);
    return { s, x: s.wx, y, z: s.wz, normal };
  });
  const curStepPt = pinsToRender[0];
  const futurePts = [];
  for (let i = 1; i < Math.min(3, pinsToRender.length); i++) {
    appendRouteLeg(futurePts, pinsToRender[i - 1], pinsToRender[i], 0.14);
  }
  drawRouteLegs(futurePts, false);

  routeState.destination = curStepPt;
  routeState.nextLeg = 0;
  updateActiveLeg(0);

  const stems = [], colors = [];
  for (const p of pinsToRender) {
    const s = p.s;
    const isCurrent = p === curStepPt;
    const mode = isCurrent ? "current" : "future";
    const isBossRingHere = s.k === "boss" && sceneUnitsArr.some((u) => !u.dead && u.rank === "boss" && Math.hypot(u.x - p.x, u.z - p.z) < 6);
    if (isCurrent && s.r > 0 && !s.sk && !isBossRingHere) {
      const rg = new THREE.RingGeometry(Math.max(0.2, s.r - 0.14), s.r, 36).rotateX(-Math.PI / 2);
      const rm = new THREE.MeshBasicMaterial({ color: 0xe6b450, transparent: true, opacity: 0.16, depthWrite: false, side: THREE.DoubleSide });
      const rMesh = new THREE.Mesh(rg, rm);
      rMesh.position.set(p.x, p.y + 0.08, p.z);
      rMesh.renderOrder = 2;
      routeGroup.add(rMesh);
      routeState.mats.push({ mat: rm, base: 0.16 });
    }
    const nearBoss = s.k === "boss" && sceneUnitsArr.some((u) => !u.dead && u.rank === "boss" && Math.hypot(u.x - p.x, u.z - p.z) < 4);
    const smallSkull = s.k === "boss" && !isCurrent;
    const built = makePinTexture((nearBoss || smallSkull) ? Object.assign({}, s, { n: "" }) : s, mode);
    const spOp = isCurrent ? 0.95 : 0.65;
    const sp = new THREE.Sprite(new THREE.SpriteMaterial({ map: built.tex, transparent: true, depthTest: false, opacity: spOp }));
    const labeled = isCurrent && s.k === "boss" && !nearBoss && s.n;
    const sx = labeled ? 4.8 : (isCurrent ? 2.1 : 1.5);
    const sy = labeled ? 1.92 : (isCurrent ? 1.58 : 1.12);
    sp.center.y = built.centerY;
    sp.scale.set(sx, sy, 1);
    sp.position.set(p.x, p.y + (labeled ? 1.5 : 0.95), p.z);
    sp.renderOrder = nearBoss ? 5 : 8;
    routeGroup.add(sp);
    routeState.mats.push({ mat: sp.material, base: spOp });

    const color = isCurrent ? 0xfbbf24 : 0x93c5fd;
    const base = new THREE.Mesh(
      new THREE.RingGeometry(0.22, 0.33, 24).rotateX(-Math.PI / 2),
      new THREE.MeshBasicMaterial({ color, transparent: true, depthWrite: false, side: THREE.DoubleSide }),
    );
    base.position.set(p.x, p.y + 0.06, p.z);
    base.quaternion.setFromUnitVectors(WORLD_UP, p.normal);
    base.renderOrder = 3;
    routeGroup.add(base);
    routeState.mats.push({ mat: base.material, base: spOp });
    stems.push(p.x, p.y, p.z, p.x, sp.position.y, p.z);
    const tint = new THREE.Color(color);
    colors.push(tint.r, tint.g, tint.b, tint.r, tint.g, tint.b);
    if (isCurrent) {
      routeState.currentPin = sp;
      routeState.currentBaseScale = { x: sx, y: sy };
    }
  }
  if (stems.length) {
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.Float32BufferAttribute(stems, 3));
    geo.setAttribute("color", new THREE.Float32BufferAttribute(colors, 3));
    const mat = new THREE.LineBasicMaterial({ vertexColors: true, transparent: true, depthWrite: false });
    const lines = new THREE.LineSegments(geo, mat);
    lines.renderOrder = 4;
    routeGroup.add(lines);
    routeState.mats.push({ mat, base: 0.9 });
  }
}

const arrowFrom = new THREE.Vector3(), arrowTo = new THREE.Vector3();
// Only the first leg moves while a step is in progress. Keep the pins and future legs intact.
function updateActiveLeg(now) {
  const dest = routeState.destination;
  if (!dest || now < routeState.nextLeg) return;
  routeState.nextLeg = now + 150;
  let n = 0, x = 0, y = 0, z = 0;
  for (const u of sceneUnitsArr) {
    if (u.dead || (u.kind !== "agent" && u.kind !== "party")) continue;
    n++; x += u.x; y += u.y; z += u.z;
  }
  const prev = routeState.origin;
  if (n) {
    x /= n; y /= n; z /= n;
    if (prev && Math.hypot(x - prev.x, y - prev.y, z - prev.z) < 0.5) return;
  } else if (!prev) return;
  routeState.origin = n ? { x, y, z } : null;
  const vertices = [];
  if (n) appendRouteLeg(vertices, { x, y: snapRunY(x, z, y), z }, dest, 0.18);
  const line = drawRouteLegs(vertices, true);
  if (line) routeState.activeLine = line;
  if (routeState.activeLine) routeState.activeLine.visible = !!line;
  routeState.activePath = line ? line.geometry.attributes.position : null;
  const show = !!line && Math.hypot(dest.x - x, dest.z - z) > 1.2;
  if (show && !routeState.arrows.length) {
    const map = arrowSpriteTex();
    for (let k = 0; k < 3; k++) {
      const sp = new THREE.Sprite(new THREE.SpriteMaterial({ map, transparent: true, depthTest: false, opacity: 0.9 }));
      sp.scale.set(1.05, 1.05, 1);
      sp.renderOrder = 6;
      routeGroup.add(sp);
      routeState.arrows.push({ sp, phase: k / 3 });
    }
  }
  for (const item of routeState.arrows) item.sp.visible = show;
}

function tickRouteArrows(now) {
  if (routeState.run && routeState.ground !== groundVersion) updateRunRoute(routeState.run);
  updateActiveLeg(now);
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
  const path = routeState.activePath;
  if (!path) return;
  for (const item of routeState.arrows) {
    const u = ((now * 0.00055) + item.phase) % 1;
    const t = u * path.count / 2, i = Math.floor(t);
    arrowFrom.fromBufferAttribute(path, i * 2);
    arrowTo.fromBufferAttribute(path, i * 2 + 1);
    arrowFrom.y += 0.14;
    arrowTo.y += 0.14;
    item.sp.position.lerpVectors(arrowFrom, arrowTo, t - i);
    // Sprite rotation is screen-relative, even while the camera orbits.
    arrowFrom.project(camera);
    arrowTo.project(camera);
    const dx = (arrowTo.x - arrowFrom.x) * camera.aspect, dy = arrowTo.y - arrowFrom.y;
    item.sp.material.rotation = Math.atan2(-dx, dy);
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

// Smooth perspective presets (350-450 ms damped transitions, never snap):
// - tactical: top-down ~80 deg, north up (+X up on screen => theta = PI)
// - iso:      ~55 deg tactical isometric angle (default)
// - shoulder: low ~25 deg behind followed unit (only active when following a unit)
// - free:     manual orbit/zoom/pan (any drag enters Free and shows Reset view chip)
const CAMERA_MODES = VIEW_PRESETS;
state.unitsById = new Map();
state.flySpeed = 40;
state.keys = state.keys || new Set();

const camScratchDir = new THREE.Vector3();
const camScratchFocus = new THREE.Vector3();
const camScratchClipDir = new THREE.Vector3();
const camScratchWant = new THREE.Vector3();
const camScratchSun = new THREE.Vector3(-14, 96, 18);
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

function wrapAngleDiff(target, cur) {
  let d = (target - cur) % (Math.PI * 2);
  if (d > Math.PI) d -= Math.PI * 2;
  if (d < -Math.PI) d += Math.PI * 2;
  return cur + d;
}

function defaultTankOrFirstUnit() {
  return sceneUnitsArr.find((u) => (u.kind === "party" || u.kind === "agent") && u.role_kind === "tank" && !u.dead)
    || sceneUnitsArr.find((u) => (u.kind === "party" || u.kind === "agent") && !u.dead)
    || sceneUnitsArr[0] || null;
}

function setViewPreset(preset, opts) {
  invalidate();
  opts = opts || {};
  const next = VALID_VIEWS.includes(preset) ? preset : "iso";
  state.wantShoulderInit = false;
  if (next === "shoulder" && !followedUnit()) {
    const tank = defaultTankOrFirstUnit();
    if (!tank) return;
    setFollow("unit", tank.id, { keepZoom: true, skipOverlay: true });
  }
  $("follow").checked = next !== "free";
  if (state.camPreset === next && !opts.force) {
    refreshOverlay(state.lastUnits, performance.now());
    return;
  }
  if (state.camPreset === "shoulder" && next === "free") {
    const u = followedUnit();
    if (u) {
      cam.theta = Core.thirdPersonYaw(u.facing) + cam.yawOffset;
      cam.yawOffset = 0;
    }
  }
  state.camPreset = next;
  if (next === "shoulder") {
    cam.yawOffset = 0;
    state.lastZoom = 0;
    cam.radius = VIEW_PRESETS.shoulder.radius;
  }
  if ($("camera")) $("camera").value = next;
  if (opts.persist !== false) {
    try { localStorage.setItem("fa-dash3d-view", next); } catch (_) { /* ignore */ }
  }
  refreshOverlay(state.lastUnits, performance.now());
}

function switchDragToFree() {
  if (state.camPreset === "shoulder") {
    const u = followedUnit();
    if (u) {
      cam.theta = Core.thirdPersonYaw(u.facing) + cam.yawOffset;
      cam.yawOffset = 0;
    }
  }
  state.focus.copy(cam.target);
  state.focusSet = true;
  setViewPreset("free", { persist: true });
}

function resetToFightView() {
  state.followMode = "fight";
  state.followUnitId = "";
  state.zoomMult = 1.0;
  cam.yawOffset = 0;
  setViewPreset("iso", { force: true });
  updateFollowBanner();
}

function resetPresetKeepFollow() {
  state.zoomMult = 1.0;
  cam.yawOffset = 0;
  setViewPreset("iso", { force: true });
}

function setCameraMode(mode) {
  const mapped = VIEW_ALIASES[mode] || mode;
  setViewPreset(mapped);
}

// Critically damped scalar spring (zero overshoot, smooth ~380-420 ms transition)
const camVel = { fx: 0, fy: 0, fz: 0, tx: 0, ty: 0, tz: 0, r: 0, phi: 0, theta: 0 };
function dampScalar(cur, target, vel, key, smoothTime, dt) {
  const stepDt = Math.min(0.1, Math.max(0.001, dt || 0.016));
  const omega = 2 / Math.max(0.05, smoothTime);
  const x = omega * stepDt;
  const exp = 1 / (1 + x + 0.48 * x * x + 0.235 * x * x * x);
  const change = cur - target;
  if (Math.abs(change) > 0.0005 || Math.abs(vel[key]) > 0.001) motionPending = true;
  const temp = (vel[key] + omega * change) * stepDt;
  vel[key] = (vel[key] - omega * temp) * exp;
  return target + (change + temp) * exp;
}

function resetCamVel() {
  camVel.fx = camVel.fy = camVel.fz = camVel.tx = camVel.ty = camVel.tz = camVel.r = camVel.phi = camVel.theta = 0;
}

// updateCamera pulls focus smoothly (350-450 ms) to Fight bounding box, Party box, or followed unit,
// and transitions smoothly between Tactical / Isometric / Over-shoulder / Free without snapping.
function updateCamera(dt) {
  if (state.camPreset === "free") {
    // Allow optional WASD/QE pan over the scene while keeping orbit/zoom responsive.
    const k = state.keys;
    if (k && k.size) {
      let mx = 0, my = 0, mz = 0;
      const fwdX = -Math.cos(cam.theta), fwdZ = -Math.sin(cam.theta);
      const rgtX = Math.sin(cam.theta), rgtZ = -Math.cos(cam.theta);
      if (k.has("w")) { mx += fwdX; mz += fwdZ; }
      if (k.has("s")) { mx -= fwdX; mz -= fwdZ; }
      if (k.has("d")) { mx += rgtX; mz += rgtZ; }
      if (k.has("a")) { mx -= rgtX; mz -= rgtZ; }
      if (k.has("e")) my += 1;
      if (k.has("q")) my -= 1;
      if (mx || my || mz) {
        const sp = state.flySpeed * (k.has("shift") ? 3 : 1) * dt;
        const len = Math.hypot(mx, my, mz) || 1;
        state.focus.x += (mx / len) * sp;
        state.focus.y += (my / len) * sp;
        state.focus.z += (mz / len) * sp;
        state.focusSet = true;
      }
    }
    cam.target.x = dampScalar(cam.target.x, state.focus.x, camVel, "tx", 0.25, dt);
    cam.target.y = dampScalar(cam.target.y, state.focus.y, camVel, "ty", 0.25, dt);
    cam.target.z = dampScalar(cam.target.z, state.focus.z, camVel, "tz", 0.25, dt);
    return;
  }

  const preset = VIEW_PRESETS[state.camPreset] || VIEW_PRESETS.iso;
  const followOn = $("follow") ? $("follow").checked : true;
  const fUnit = followedUnit();
  let wantR = cam.radius;
  let wantTheta = preset.theta != null ? preset.theta : cam.theta;
  const wantPhi = preset.phi != null ? preset.phi : cam.phi;

  if (state.camPreset === "shoulder" && fUnit) {
    const rec = markers.get(fUnit.id);
    const ox = rec ? rec.vis.x : 0, oz = rec ? rec.vis.z : 0;
    const lookX = fUnit.dirX || Math.cos(fUnit.facing || 0);
    const lookZ = fUnit.dirZ || Math.sin(fUnit.facing || 0);
    camScratchFocus.set(fUnit.x + ox + lookX * 2.0, fUnit.y + 1.5, fUnit.z + oz + lookZ * 2.0);
    state.frameHalfExtent = 4.2;
    state.fightFloorY = fUnit.y;
    wantTheta = Core.thirdPersonYaw(fUnit.facing) + cam.yawOffset;
    if (!state.lastZoom) wantR = preset.radius;
    if (!state.focusSet) {
      state.focus.copy(camScratchFocus);
      cam.target.copy(camScratchFocus);
      cam.phi = wantPhi;
      cam.theta = wantTheta;
      cam.radius = wantR;
      resetCamVel();
    } else {
      state.focus.x = dampScalar(state.focus.x, camScratchFocus.x, camVel, "fx", 0.36, dt);
      state.focus.y = dampScalar(state.focus.y, camScratchFocus.y, camVel, "fy", 0.36, dt);
      state.focus.z = dampScalar(state.focus.z, camScratchFocus.z, camVel, "fz", 0.36, dt);
      if (!state.lastZoom) cam.radius = dampScalar(cam.radius, wantR, camVel, "r", 0.42, dt);
    }
    state.focusSet = true;
  } else if (followOn) {
    if (fUnit) {
      const rec = markers.get(fUnit.id);
      const ox = rec ? rec.vis.x : 0, oz = rec ? rec.vis.z : 0;
      camScratchFocus.set(fUnit.x + ox, fUnit.y + 1.5, fUnit.z + oz);
      state.frameHalfExtent = 4.8;
      state.fightFloorY = fUnit.y;
      wantR = 24 * state.zoomMult;
      if (!state.focusSet) {
        state.focus.copy(camScratchFocus);
        cam.target.copy(camScratchFocus);
        cam.phi = wantPhi;
        if (preset.theta != null) cam.theta = preset.theta;
        cam.radius = wantR;
        resetCamVel();
      } else {
        state.focus.x = dampScalar(state.focus.x, camScratchFocus.x, camVel, "fx", 0.40, dt);
        state.focus.y = dampScalar(state.focus.y, camScratchFocus.y, camVel, "fy", 0.40, dt);
        state.focus.z = dampScalar(state.focus.z, camScratchFocus.z, camVel, "fz", 0.40, dt);
        cam.radius = dampScalar(cam.radius, wantR, camVel, "r", 0.42, dt);
      }
      state.focusSet = true;
    } else {
      const frame = Core.computeAutoFrame(sceneUnitsArr, autoFrameOffset, { mode: state.followMode });
      if (frame) {
        camScratchFocus.set(frame.focus.x, frame.focus.y, frame.focus.z);
        state.frameHalfExtent = frame.halfExtent || 8.0;
        state.fightFloorY = Number.isFinite(frame.floorY) ? frame.floorY : state.partyMedianY;
        const baseR = state.camPreset === "tactical" ? Math.max(20, Math.min(62, frame.radius * 1.18)) : Math.max(18, Math.min(56, frame.radius));
        wantR = Math.max(12, Math.min(110, baseR * state.zoomMult));
        if (!state.focusSet) {
          state.focus.copy(camScratchFocus);
          cam.target.copy(camScratchFocus);
          cam.phi = wantPhi;
          if (preset.theta != null) cam.theta = preset.theta;
          cam.radius = wantR;
          resetCamVel();
        } else {
          state.focus.x = dampScalar(state.focus.x, camScratchFocus.x, camVel, "fx", 0.42, dt);
          state.focus.y = dampScalar(state.focus.y, camScratchFocus.y, camVel, "fy", 0.42, dt);
          state.focus.z = dampScalar(state.focus.z, camScratchFocus.z, camVel, "fz", 0.42, dt);
          cam.radius = dampScalar(cam.radius, wantR, camVel, "r", 0.45, dt);
        }
        state.focusSet = true;
      }
    }
  }

  cam.phi = dampScalar(cam.phi, wantPhi, camVel, "phi", 0.38, dt);
  if (preset.theta != null || state.camPreset === "shoulder") {
    const thetaTarget = wrapAngleDiff(wantTheta, cam.theta);
    cam.theta = dampScalar(cam.theta, thetaTarget, camVel, "theta", 0.38, dt);
  }
  cam.target.x = dampScalar(cam.target.x, state.focus.x, camVel, "tx", 0.35, dt);
  cam.target.y = dampScalar(cam.target.y, state.focus.y, camVel, "ty", 0.35, dt);
  cam.target.z = dampScalar(cam.target.z, state.focus.z, camVel, "tz", 0.35, dt);
}

const cameraRay = new THREE.Raycaster();
cameraRay.layers.enable(COLLISION_LAYER);
let cameraRayTick = 0, cameraRayVersion = -1, cameraLimit = Infinity;

// clipThirdCamera pulls the camera in when the terrain or a wall is between the unit and where the orbit put it, so
// a dungeon corner does not hide the party. It runs every few frames: the ray is cheap but not free.
function clipThirdCamera(target, want) {
  camScratchClipDir.subVectors(want, target);
  const dist = camScratchClipDir.length();
  if (dist < 0.5) return;
  camScratchClipDir.divideScalar(dist);
  if ((cameraRayTick++ & 3) === 0 || cameraRayVersion !== geometryVersion) {
    cameraRayVersion = geometryVersion;
    cameraRay.set(target, camScratchClipDir);
    cameraRay.far = dist;
    camHitBuf.length = 0;
    cameraRay.intersectObjects(rayMeshes().collision, false, camHitBuf);
    cameraLimit = camHitBuf.length ? Math.max(0.8, camHitBuf[0].distance - 0.4) : Infinity;
  }
  if (dist > cameraLimit) want.copy(target).addScaledVector(camScratchClipDir, cameraLimit);
}

const shadowFocus = new THREE.Vector3(), shadowCamera = new THREE.Vector3();
const shadowRotation = new THREE.Quaternion();
let nextShadow = 0;

function updateSun(now) {
  // Ignore the subpixel tail of the damped orbit when deciding to refresh early.
  if (now < nextShadow && shadowFocus.distanceToSquared(state.focus) <= 1 &&
      shadowCamera.distanceToSquared(camera.position) < 0.25 &&
      Math.abs(shadowRotation.dot(camera.quaternion)) > 0.99996) return;
  nextShadow = now + 125;
  shadowFocus.copy(state.focus);
  shadowCamera.copy(camera.position);
  shadowRotation.copy(camera.quaternion);
  renderer.shadowMap.needsUpdate = true;
  sun.target.position.copy(state.focus);
  camScratchSunPos.copy(state.focus).add(camScratchSun);
  sun.position.copy(camScratchSunPos);
  sun.target.updateMatrixWorld();
  const halfBox = Math.max(18, Math.min(54, (state.frameHalfExtent || 12) * 2.15));
  if (Math.abs(sun.shadow.camera.right - halfBox) > 3) {
    sun.shadow.camera.left = -halfBox;
    sun.shadow.camera.right = halfBox;
    sun.shadow.camera.top = halfBox;
    sun.shadow.camera.bottom = -halfBox;
    sun.shadow.camera.updateProjectionMatrix();
  }
}

const cameraFloorRef = new THREE.Vector3();
let cameraFloorVersion = -1, cameraFloorY = -Infinity;

function clipCamAboveFloorAndCut(pos) {
  const minTargetGap = state.camPreset === "shoulder" ? 1.4 : 3.0;
  pos.y = Math.max(pos.y, cam.target.y + minTargetGap);
  if (state.look === "model" && (state.walls === "cut" || state.walls === "solid" || state.walls === "ghost") && state.camPreset !== "shoulder") {
    pos.y = Math.max(pos.y, vmapClip.constant + 1.4);
  }
  const { snap, terrain } = rayMeshes();
  const targets = snap.length ? snap : terrain;
  if (!targets.length) return;
  const movedSq = cameraFloorRef.distanceToSquared(pos);
  if (cameraFloorVersion !== groundVersion || movedSq > 1 || (perfStats.frameCount % 4 === 0 && movedSq > 0.01)) {
    cameraFloorVersion = groundVersion;
    cameraFloorRef.copy(pos);
    floorOrigin.set(pos.x, pos.y + 6, pos.z);
    floorRay.set(floorOrigin, floorDir);
    floorRay.far = 30;
    floorHits.length = 0;
    floorRay.intersectObjects(targets, false, floorHits);
    cameraFloorY = floorHits.length ? floorHits[0].point.y : -Infinity;
  }
  pos.y = Math.max(pos.y, cameraFloorY + (state.camPreset === "shoulder" ? 1.8 : 2.5));
}

function placeCamera(dt) {
  wmoClip.constant = state.focus.y + 6;
  const r = cam.radius, sp = Math.sin(cam.phi), cp = Math.cos(cam.phi);
  camScratchWant.set(
    cam.target.x + r * sp * Math.cos(cam.theta),
    cam.target.y + r * cp,
    cam.target.z + r * sp * Math.sin(cam.theta),
  );
  if (state.camPreset === "shoulder") {
    clipCamAboveFloorAndCut(camScratchWant);
    // Over-shoulder respects cut/occluder rules unless walls are Solid (when Solid pulls inside tight rooms).
    if (state.walls === "solid") clipThirdCamera(cam.target, camScratchWant);
  } else {
    clipCamAboveFloorAndCut(camScratchWant);
  }
  camera.position.copy(camScratchWant);
  camera.lookAt(cam.target);
}

// pickUnit selects the unit nearest a click on screen: projecting every marker is cheaper and steadier than
// raycasting sprites, and it works for a unit whose model is only a figure.
function unitAt(e) {
  const rect = canvasRect;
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
  } else {
    state.popoverUnitId = "";
  }
  refreshOverlay(state.lastUnits, performance.now());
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
      followMode: state.followMode,
      followUnitId: state.followUnitId,
      camPreset: state.camPreset,
    },
  );
}

function updateStatusPill() {
  const pill = $("statusPill");
  const txt = $("statusPillText");
  if (!pill || !txt) return;
  const isLive = state.mode === "live";
  const st = Core.feedStatus(
    state.mode,
    state.answer && state.answer.state,
    isLive ? state.lastFrameRecvEpoch : state.lastFrameMs,
    isLive ? Date.now() : performance.now(),
    state.mode === "demo",
    state.paused,
    isLive ? state.lastFrameAgeMs : 0,
  );
  pill.className = "v3d-pill v3d-pill-" + st.kind;
  txt.textContent = st.label;
  if ($("bar")) $("bar").classList.toggle("is-stale", st.kind === "stale");
}

function applyAnswer(raw) {
  invalidate();
  const ans = Core.normalizeAnswer(raw);
  state.answer = ans;
  const now = performance.now();
  const epochNow = Date.now();
  const isDemo = state.mode === "demo" || ans.demo;
  const map = Core.answerMap(state.map, ans);
  if (!isDemo && map != null && map !== state.map) {
    state.map = map;
    state.sceneKey = "";
    state.scene = null;
    state.navmeshGone = false;
    state.focusSet = state.cutPlaneInit = false;
    resetCamVel();
    liveInterp.clear();
    removeMarkers();
    clearNavTiles();
    clearVmap();
    state.vmapMap = null;
    state.vmapGone = false;
    loadScene3D(map);
    loadVmap(map);
    applyLook();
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
      if (!state.lastFrameRecvEpoch) {
        state.lastFrameRecvEpoch = epochNow;
        state.lastFrameAgeMs = Math.max(0, +(ans.age_ms || 0));
      }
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

  const holdAlive = !isDemo && ans.mode === "live" && ans.state !== "live"
    && markers.size > 0 && state.lastFrameRecvEpoch > 0 && (epochNow - state.lastFrameRecvEpoch) < 15000;

  if (holdAlive) {
    setStatus("Feed interrupted · holding last positions", false);
    updateStatusPill();
    return;
  }

  state.lastUnits = units;
  const agent = updateMarkers(units, 0.016);
  state.agentUnit = agent;
  if (!state.focusSet && sceneUnitsArr.length > 0) {
    const fU = followedUnit();
    const af0 = fU ? null : Core.computeAutoFrame(sceneUnitsArr, autoFrameOffset, { mode: state.followMode });
    if (fU) {
      state.focus.set(fU.x, fU.y + 1.5, fU.z);
      cam.target.copy(state.focus);
      state.cutPlaneY = fU.y;
      state.fightFloorY = fU.y;
      state.cutPlaneInit = true;
      state.focusSet = true;
    } else if (af0) {
      state.focus.set(af0.focus.x, af0.focus.y, af0.focus.z);
      cam.target.copy(state.focus);
      cam.radius = af0.radius;
      state.frameHalfExtent = af0.halfExtent || 8.0;
      state.fightFloorY = af0.floorY;
      state.cutPlaneY = af0.floorY;
      state.cutPlaneInit = true;
      state.focusSet = true;
    } else if (agent) {
      state.focus.set(agent.x, agent.y + 1.5, agent.z);
      state.focusSet = true;
    }
    if (!isDemo && state.focusSet) loadScene(state.focus);
  }
  const fightStartedMs = ans.fight && ans.fight.started_ms ? ans.fight.started_ms : 0;
  const res = eventStore.push(frameEvents, state.unitsById, fightStartedMs);
  fightMeterTracker.push(res.added, units, ans.fight);
  if (res.added.length) {
    spawnFCTBatch(res.added);
    spawnCombatVFX(res.added);
  }
  castTimeline.update(units, res.added, fightStartedMs, epochNow);

  const model = Core.markerModel(units);
  const chosen = model.find((u) => u.id === state.selected) || model.find((u) => u.kind === "agent");
  drawTargetLine(model, chosen);
  updateThreatLines();
  updateRunRoute(ans.run);
  refreshOverlay(state.lastUnits, now);
  if (isDemo) {
    setStatus("Demo fight · " + (state.demoLayout === "dungeon" ? "corridor + boss room" : "5-man encounter"), false);
  } else if (ans.mode === "live") {
    setStatus(Core.statusText("live", ans.state, ans.reason, ans.map), ans.state !== "live");
    if (ans.state !== "live") {
      removeMarkers();
      liveInterp.clear();
      state.lastUnits = [];
      state.agentUnit = null;
      targetLine.visible = false;
    }
  }
  updateStatusPill();
}

function scheduleNextPoll(delayMs) {
  if (state.pollTimer) { clearTimeout(state.pollTimer); state.pollTimer = 0; }
  if (state.mode !== "live") return;
  const gen = state.liveGen;
  state.pollTimer = setTimeout(() => {
    state.pollTimer = 0;
    if (state.mode === "live" && gen === state.liveGen) pollLive(gen);
  }, delayMs != null ? delayMs : POLL_MS);
}

// Independent setTimeout-chained live poll so slow software/headless rendering never starves frame fetches or triggers false STALE.
async function pollLive(gen) {
  if (gen == null) gen = state.liveGen;
  if (state.mode !== "live" || state.polling || gen !== state.liveGen) return;
  if (state.paused) { scheduleNextPoll(); return; }
  state.polling = true;
  state.ctrl = new AbortController();
  const timer = setTimeout(() => state.ctrl.abort(), 5000);
  try {
    const ans = await getJSON(Core.liveURL(state.agent), state.ctrl.signal);
    if (gen !== state.liveGen || state.mode !== "live" || state.paused) return;
    const recvEpoch = Date.now();
    let frameAge = 0;
    if (ans && ans.age_ms != null && Number.isFinite(+ans.age_ms)) {
      frameAge = Math.max(0, +ans.age_ms);
    } else if (ans && ans.at) {
      const parsed = Date.parse(ans.at);
      if (parsed > 0 && Math.abs(recvEpoch - parsed) < 120000) frameAge = Math.max(0, recvEpoch - parsed);
    }
    if (ans && ans.state === "live") {
      state.lastFrameRecvEpoch = recvEpoch;
      state.lastFrameAgeMs = frameAge;
    }
    applyAnswer(ans);
  } catch (err) {
    if (err?.name === "AbortError") return;
    if (gen !== state.liveGen || state.mode !== "live" || state.paused) return;
    const holdAlive = markers.size > 0 && state.lastFrameRecvEpoch > 0 && (Date.now() - state.lastFrameRecvEpoch) < 15000;
    setStatus(Core.statusText("live", "no-serve", String(err.message || err), state.map), !holdAlive);
    if (!holdAlive) {
      removeMarkers();
      liveInterp.clear();
      state.lastUnits = [];
      state.agentUnit = null;
      targetLine.visible = false;
      updateThreatLines();
      overlay.update({ chat: [], events: [], notes: [String(err.message || err)] }, state.selected, { logLines: eventStore.lines });
    }
    updateStatusPill();
  } finally {
    clearTimeout(timer);
    if (state.mode === "live" && gen === state.liveGen) {
      state.polling = false;
      state.lastPoll = performance.now();
      scheduleNextPoll(POLL_MS);
    }
  }
}

async function loadReplay(name) {
  if (!name) return;
  const gen = ++state.liveGen;
  state.record = name;
  setStatus("Loading the run record…", false);
  try {
    const ans = await getJSON(Core.replayURL(name));
    if (gen !== state.liveGen) return;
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
    if (gen !== state.liveGen) return;
    applyAnswer(ans);
    const notes = norm.notes.length ? " · " + norm.notes.join(" · ") : "";
    setStatus(Core.statusText("replay", "live", "", state.map) + notes, false);
  } catch (err) {
    if (gen !== state.liveGen) return;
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
      o.textContent = "Offline";
      o.value = "";
      sel.appendChild(o);
      sel.disabled = true;
      return;
    }
    sel.disabled = false;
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
    o.textContent = "Offline";
    o.value = "";
    sel.replaceChildren(o);
    sel.disabled = true;
  }
}

// ---------------------------------------------------------------- page

const overlay = Overlay.createOverlay(document, $("overlay"), {
  onSelect(id, opts) {
    selectUnit(id);
    if (opts && opts.openPopover) state.popoverUnitId = id;
    refreshOverlay(state.lastUnits, performance.now());
  },
  onHover(id) {
    invalidate();
    state.hover = id || "";
    updateLabels();
  },
  onPartyClick(id) {
    if (state.followMode === "unit" && state.followUnitId === id) {
      setFollow("fight", "");
    } else {
      setFollow("unit", id, { openPopover: true });
    }
  },
  onSetFollow(mode, unitId) {
    setFollow(mode, unitId);
  },
  onSetView(preset) {
    setViewPreset(preset);
  },
  onResetView() {
    resetPresetKeepFollow();
  },
  onCloseSelection() {
    state.popoverUnitId = "";
    refreshOverlay(state.lastUnits, performance.now());
  },
});
const bossPanel = overlay.bossCard.parentElement || overlay.bossCard;
if (typeof ResizeObserver !== "undefined") {
  const observer = new ResizeObserver((entries) => {
    if (entries.some((entry) => entry.target === canvas)) resize();
    else { bossBounds = bossPanel.getBoundingClientRect(); invalidate(); }
  });
  observer.observe(canvas);
  observer.observe(bossPanel);
}
// Capture delegated controls too, including overlay buttons and keyboard shortcuts.
for (const event of ["click", "change", "input", "keydown", "keyup", "wheel", "pointerup"]) {
  document.addEventListener(event, invalidate, true);
}
canvas.addEventListener("pointerleave", invalidate);
document.addEventListener("visibilitychange", () => {
  if (idleTimer !== null) clearTimeout(idleTimer);
  idleTimer = null;
  perfStats.lastActive = null;
  frameDirty = true;
  queueFrame();
});
window.addEventListener("resize", resize);

if ($("followBanner")) {
  $("followBanner").addEventListener("click", () => resetToFightView());
}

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

function localElevOpts() {
  if (!state.focusSet) return null;
  return { focusX: state.focus.x, focusZ: state.focus.z, radius: 95 };
}

function maybeRefreshLocalElevation() {
  if (!state.focusSet || (!state.vmapMeshes.length && !state.navSceneRef)) return;
  if (Number.isFinite(state.elevLocalX) && Math.hypot(state.focus.x - state.elevLocalX, state.focus.z - state.elevLocalZ) < 28) return;
  state.elevLocalX = state.focus.x;
  state.elevLocalZ = state.focus.z;
  const opts = localElevOpts();
  if (state.vmapMeshes.length) {
    const insts = [];
    for (let i = 0; i < state.vmapMeshes.length; i++) {
      const m = state.vmapMeshes[i];
      if (!m || !m.geometry || !m.geometry.attributes || !m.geometry.attributes.position || !m.geometry.index) continue;
      insts.push({ kind: m.userData.kind, positions: m.geometry.attributes.position.array, indices: m.geometry.index.array });
    }
    state.vmapElev = Core.extractElevationInfo({ instances: insts }, null, opts);
  }
  if (state.navSceneRef) {
    state.navElev = Core.extractElevationInfo(null, state.navSceneRef, opts);
  }
  refreshElevationInfo();
}

function refreshElevationInfo() {
  const ve = state.vmapElev, ne = state.navElev;
  let minY = Infinity, maxY = -Infinity;
  const levels = [];
  for (const src of [ve, ne]) {
    if (!src) continue;
    if (Number.isFinite(src.minY) && src.minY < minY) minY = src.minY;
    if (Number.isFinite(src.maxY) && src.maxY > maxY) maxY = src.maxY;
    if (Array.isArray(src.levels)) {
      for (const lv of src.levels) {
        if (!levels.some((e) => Math.abs(e.y - lv.y) < 3.0)) levels.push({ y: lv.y });
      }
    }
  }
  levels.sort((a, b) => a.y - b.y);
  const merged = levels.map((lv, idx) => ({ index: idx, label: "L" + (idx + 1), y: lv.y, minY: lv.y - 1.75, maxY: lv.y + 1.75 }));
  if (!Number.isFinite(minY) || !Number.isFinite(maxY)) {
    const base = Number.isFinite(state.cutPlaneY) ? state.cutPlaneY : 0;
    minY = base - 10; maxY = base + 15;
  }
  state.elevInfo = { minY, maxY, levels: merged };
  // Restore per-map manual height if saved, or gracefully fall back to Auto if saved height is outside this map's vertical range.
  if (state.elevMode === "manual") {
    if (state.map != null && !Number.isFinite(state.elevY)) {
      const savedMapY = parseFloat(savedPref("fa-dash3d-elev-map-" + state.map, ""));
      if (Number.isFinite(savedMapY)) state.elevY = savedMapY;
    }
    if (!Number.isFinite(state.elevY) || state.elevY < minY - 8 || state.elevY > maxY + 10) {
      state.elevMode = "auto";
      state.elevY = NaN;
      archUniforms.uManualBand.value = 0.0;
    }
  }
  const sl = $("elevSlider");
  if (sl) {
    sl.min = String(Math.floor(minY - 2));
    sl.max = String(Math.ceil(maxY + 4));
  }
  syncElevationUI();
}

function persistElevation() {
  try {
    localStorage.setItem("fa-dash3d-elev-mode", state.elevMode);
    if (state.elevMode === "manual" && Number.isFinite(state.elevY)) {
      localStorage.setItem("fa-dash3d-elev-y", String(state.elevY));
      if (state.map != null) localStorage.setItem("fa-dash3d-elev-map-" + state.map, String(state.elevY));
    }
  } catch (_) { /* ignore */ }
}

function syncElevationUI() {
  const autoBtn = $("elevAutoBtn");
  if (autoBtn) autoBtn.classList.toggle("is-active", state.elevMode === "auto");
  const curY = state.elevMode === "manual" && Number.isFinite(state.elevY) ? state.elevY : state.cutPlaneY;
  const lbl = Core.formatElevationLabel(state.elevMode, curY, state.elevInfo ? state.elevInfo.levels : []);
  const zRound = Number.isFinite(curY) ? Math.round(curY * 2) / 2 : 0;
  const zText = (Number.isInteger(zRound) ? String(zRound) : zRound.toFixed(1)) + " yd";
  const tip = (state.elevMode === "auto" ? "Auto-following focus · " : "Manual elevation · ") + lbl + " (world Z " + zText + ")";
  const key = lbl + "|" + zText + "|" + state.elevMode;
  if (key !== state.lastElevText) {
    state.lastElevText = key;
    if ($("elevVal")) {
      $("elevVal").textContent = lbl;
      $("elevVal").title = tip;
    }
    const sl = $("elevSlider");
    if (sl && Number.isFinite(curY)) {
      const lo = parseFloat(sl.min), hi = parseFloat(sl.max);
      if (Number.isFinite(lo) && curY < lo) sl.min = String(Math.floor(curY - 2));
      if (Number.isFinite(hi) && curY > hi) sl.max = String(Math.ceil(curY + 4));
      sl.value = String(zRound);
    }
  }
}

function setElevationAuto() {
  invalidate();
  state.elevMode = "auto";
  state.elevY = NaN;
  archUniforms.uManualBand.value = 0.0;
  persistElevation();
  applyTileVisibility();
  syncElevationUI();
}

function setElevationManual(val) {
  invalidate();
  const y = Math.round((+val || 0) * 2) / 2;
  if (!Number.isFinite(y)) return;
  state.elevMode = "manual";
  state.elevY = y;
  archUniforms.uManualBand.value = 1.0;
  persistElevation();
  applyTileVisibility();
  syncElevationUI();
}

function stepElevationBy(dir) {
  const curY = state.elevMode === "manual" && Number.isFinite(state.elevY) ? state.elevY : state.cutPlaneY;
  const nextY = Core.stepElevation(curY, state.elevInfo, dir, 4.0);
  setElevationManual(nextY);
}

function syncWallsUI() {
  const box = $("wallsBar");
  if (box) {
    for (const btn of box.querySelectorAll("button[data-walls]")) {
      btn.classList.toggle("is-active", btn.getAttribute("data-walls") === state.walls);
    }
  }
  const shownCut = (!state.cutHeightManual && Number.isFinite(state.autoCutHeight))
    ? state.autoCutHeight
    : ((state.vmapIsCave && !state.cutHeightManual) ? (state.caveCutHeight || 11.5) : state.cutHeight);
  const isModel = state.look === "model" && state.vmapMeshes.length > 0;
  if ($("cutHeightRow")) $("cutHeightRow").hidden = !isModel || state.walls !== "cut";
  if ($("cutHeight")) $("cutHeight").value = String(shownCut);
  if ($("cutHeightVal")) $("cutHeightVal").textContent = shownCut + " yd";
  syncElevationUI();
}

function setWallsMode(mode) {
  const m = VALID_WALLS.includes(mode) ? mode : "cut";
  state.walls = m;
  try { localStorage.setItem("fa-dash3d-walls", m); } catch (_) { /* ignore */ }
  syncWallsUI();
  applyTileVisibility();
}

function setCutHeight(val) {
  invalidate();
  const h = Math.max(2, Math.min(15, +val || 6));
  state.cutHeight = h;
  state.cutHeightManual = true;
  try { localStorage.setItem("fa-dash3d-cutheight", String(h)); } catch (_) { /* ignore */ }
  vmapClip.constant = state.cutPlaneY + activeCutHeight();
  archUniforms.uCutY.value = vmapClip.constant;
  syncWallsUI();
}

if ($("wallsBar")) {
  $("wallsBar").addEventListener("click", (e) => {
    const btn = e.target && e.target.closest ? e.target.closest("button[data-walls]") : null;
    if (btn) setWallsMode(btn.getAttribute("data-walls"));
  });
}
if ($("cutHeight")) {
  $("cutHeight").addEventListener("input", (e) => setCutHeight(e.target.value));
}
if ($("elevAutoBtn")) $("elevAutoBtn").addEventListener("click", () => setElevationAuto());
if ($("elevUpBtn")) $("elevUpBtn").addEventListener("click", () => stepElevationBy(1));
if ($("elevDownBtn")) $("elevDownBtn").addEventListener("click", () => stepElevationBy(-1));
if ($("elevSlider")) $("elevSlider").addEventListener("input", (e) => setElevationManual(e.target.value));
syncWallsUI();

function setStatus(text, bad) {
  const pill = $("statusPill");
  if (pill && text) pill.title = text;
  const s = $("status");
  if (!s) return;
  s.hidden = !bad;
  s.textContent = bad ? (text || "") : "";
  s.className = "v3d-status" + (bad ? " bad" : "");
}

function clearFeed() {
  removeMarkers();
  sceneUnitsArr.length = 0;
  liveInterp.clear();
  eventStore.clear();
  castTimeline.clear();
  fightMeterTracker.clear();
  overlay.clearFight();
  clearRunRoute();
  drawPath([]);
  targetLine.visible = false;
  state.answer = null;
  state.lastUnits = [];
  state.hover = state.popoverUnitId = "";
  resetCamVel();
  state.focusSet = state.cutPlaneInit = false;
  state.lastFrameMs = state.lastFrameRecvEpoch = state.lastFrameAgeMs = 0;
  state.fightEndAtMs = 0;
  state.fightEndState = "";
  state.agentUnit = null;
  state.paused = false;
  refreshOverlay([], performance.now());
}

function setMode(mode) {
  if (state.ctrl) state.ctrl.abort();
  if (state.pollTimer) { clearTimeout(state.pollTimer); state.pollTimer = 0; }
  state.liveGen++;
  state.polling = false;
  state.mode = mode === "replay" ? "replay" : (mode === "demo" ? "demo" : "live");
  $("timelinebox").hidden = state.mode !== "replay";
  $("agentbox").hidden = state.mode !== "live";
  $("recordbox").hidden = state.mode !== "replay";
  const isDungeonDemo = state.mode === "demo" && state.demoLayout === "dungeon";
  ensureDemoArena(state.mode === "demo" && !isDungeonDemo);
  clearFeed();
  clearScene3D();
  clearNavTiles();
  clearVmap();
  state.map = state.scene = null;
  state.timeline = Core.newTimeline(0);
  state.timeline.playing = false;
  state.replayFrames = [];
  $("timeline").value = $("timeline").max = "0";
  $("follow").checked = state.camPreset !== "free";
  applyLook();
  state.vmapMap = null;
  state.vmapGone = false;
  state.sceneKey = "";
  state.followMode = initFollowMode;
  state.followUnitId = "";
  if (wantFollowParam && initFollowLower !== "fight" && initFollowLower !== "party") {
    state.pendingFollowQuery = wantFollowParam;
  }
  updateFollowBanner();
  updateStatusPill();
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
    const gen = state.liveGen;
    loadAgents().then(() => { if (state.mode === "live" && gen === state.liveGen) pollLive(gen); });
  } else {
    const gen = state.liveGen;
    loadRecords().then(() => {
      if (gen !== state.liveGen) return;
      const name = state.record || $("record").value;
      if (name) loadReplay(name); else setStatus("Pick a run record to replay", true);
    });
  }
}

$("mode").addEventListener("change", (e) => setMode(e.target.value));
$("agent").addEventListener("change", (e) => {
  if (state.ctrl) state.ctrl.abort();
  if (state.pollTimer) { clearTimeout(state.pollTimer); state.pollTimer = 0; }
  state.liveGen++;
  state.polling = false;
  state.agent = e.target.value;
  state.pendingFollowQuery = "";
  clearFeed();
  if (state.followMode === "unit") clearUnitFollow();
  pollLive(state.liveGen);
});
$("record").addEventListener("change", (e) => loadReplay(e.target.value));
$("play").addEventListener("click", togglePause);
$("speed").addEventListener("change", (e) => { state.timeline = Core.setRate(state.timeline, e.target.value); });
$("timeline").addEventListener("input", (e) => {
  if (!state.replayFrames.length) return;
  state.timeline = Core.seek(state.timeline, parseFloat(e.target.value));
  if (state.timeline.ended) $("play").textContent = "Play";
  applyAnswer(state.answer);
});
$("follow").addEventListener("change", (e) => {
  if (!e.target.checked) {
    setViewPreset("free");
  } else {
    if (state.camPreset === "free") setViewPreset("iso");
    state.focusSet = false;
  }
});
$("walk").addEventListener("change", applyTileVisibility);
$("models").addEventListener("change", applyModelToggle);
if ($("camera")) {
  $("camera").addEventListener("change", (e) => setViewPreset(e.target.value));
  $("camera").value = state.camPreset;
}
$("look").addEventListener("change", (e) => {
  const v = e.target.value;
  state.look = v === "stone" ? "stone" : (v === "model" ? "model" : "blueprint");
  state.lookManual = true;
  applyLook();
});
if ($("quality")) {
  $("quality").value = state.qualityPref;
  $("quality").addEventListener("change", (e) => {
    const q = Core.normalizeQuality(e.target.value);
    try { localStorage.setItem("fa-dash3d-quality", q); } catch (_) {}
    applyQualityTier(q);
  });
}
applyQualityTier(state.qualityPref);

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
const effects = [fctPool, tracerPool, flashPool, healPool];
function hasMotion(now) {
  if (motionPending || (state.mode === "replay" && state.timeline.playing) || (state.camPreset === "free" && state.keys.size) || routeState.currentPin ||
      (state.mode === "demo" && !state.paused) ||
      (!state.paused && state.answer?.state === "live" && liveInterp.moving(now))) return true;
  for (const pool of effects) for (const fx of pool) if (fx.active) return true;
  for (const u of sceneUnitsArr) {
    const r = markers.get(u.id);
    if (!r) continue;
    if (r.occVersion !== occlusionVersion || r.occGeometry !== geometryVersion ||
        r.crown?.visible || r.totemPulse?.visible || r.actions[r.clip]?.isRunning() ||
        (!u.dead && (u.cast || u.shape || r.ring.aggro)) ||
        (!state.paused && (r.smoothSpeed > 0.02 || (u.dead ? r.fallT < 1 : r.isHover || r.wingL))) ||
        (r.vis.targetX != null && Math.abs(r.vis.x - r.vis.targetX) + Math.abs(r.vis.z - r.vis.targetZ) > 0.001) ||
        Math.abs(r.ring.floor.target - r.ring.floor.offset) > 0.001) return true;
  }
  return false;
}

function tick() {
  rafPending = false;
  if (document.visibilityState === "hidden") return;
  const frameT0 = performance.now();
  const dt = Math.min(0.1, clock.getDelta());
  const now = frameT0;
  const dirty = frameDirty;
  frameDirty = motionPending = false;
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
  } else if (state.mode === "replay" && state.timeline.playing) {
    state.timeline = Core.advance(state.timeline, dt);
    $("timeline").value = String(state.timeline.t);
    $("clock").textContent = state.timeline.t.toFixed(1) + " / " + state.timeline.duration.toFixed(1) + " s";
    if (state.timeline.ended) $("play").textContent = "Play";
    applyAnswer(state.answer);
  } else if (state.answer && state.mode === "replay") {
    $("clock").textContent = state.timeline.t.toFixed(1) + " / " + state.timeline.duration.toFixed(1) + " s";
  }

  // Smooth 60 fps live/demo interpolation & capped extrapolation between ~1-2s snapshots.
  if ((state.mode === "live" || state.mode === "demo") && !state.paused && state.answer && state.answer.state === "live") {
    const smoothUnits = liveInterp.sample(now);
    if (smoothUnits.length) {
      state.lastUnits = smoothUnits;
      state.agentUnit = updateMarkers(smoothUnits, dt);
      const chosen = sceneUnitsArr.find((u) => u.id === state.selected) || sceneUnitsArr.find((u) => u.kind === "agent");
      drawTargetLine(sceneUnitsArr, chosen);
      updateThreatLines();
      updateOwnerTethers();
      if (now >= nextHud) {
        nextHud = now + 220;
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
    applyModelToggle();
    updateStatusPill();
  }
  // Smoothly lerp cut-away plane & depth fog to manual elevation band or Auto (followed unit / Fight floor Y).
  const fUnit = followedUnit();
  const autoFloorY = fUnit ? fUnit.y : (Number.isFinite(state.fightFloorY) ? state.fightFloorY : state.partyMedianY);
  const targetFloorY = (state.elevMode === "manual" && Number.isFinite(state.elevY)) ? state.elevY : autoFloorY;
  if ((!state.cutPlaneInit || Math.abs(targetFloorY - state.cutPlaneY) > 15) && (state.elevMode === "manual" || fUnit || sceneUnitsArr.length > 0)) {
    state.cutPlaneY = targetFloorY;
    state.cutPlaneInit = true;
  } else {
    state.cutPlaneY += (targetFloorY - state.cutPlaneY) * Math.min(1, dt * 7);
  }
  if (Math.abs(targetFloorY - state.cutPlaneY) > 0.001) motionPending = true;
  maybeRefreshLocalElevation();
  updateAutoCutHeight(now);
  const clip = state.cutPlaneY + activeCutHeight();
  if (Math.abs(vmapClip.constant - clip) > 0.001) invalidate();
  vmapClip.constant = clip;
  archUniforms.uCutY.value = vmapClip.constant;
  archUniforms.uFocusFloorY.value = state.cutPlaneY;
  syncElevationUI();
  placeCamera(dt);
  updateSun(now);
  sizeOverheads();
  updateRings(now);
  updateOwnerTethers();
  updateCastArcs(now);
  updateCombatVFX(dt);
  updateShapes(now);
  tickRouteArrows(now);
  updateFCT(dt);
  fadeOccluders(now);
  const wasActive = animating;
  animating = hasMotion(now);
  // Idle breathing, aura timers and staggered floor checks share the slow wake-up.
  if (dirty || frameDirty || wasActive || animating || markers.size) {
    postPipeline.renderFrame();
    fpsFrames++;
    perfStats.frameCount++;
  }
  if (typeof window.__v3dPendingSwatch === "function") {
    const fn = window.__v3dPendingSwatch;
    window.__v3dPendingSwatch = null;
    fn();
  }
  const renderMs = performance.now() - frameT0;
  sampleFrame(now, renderMs, animating);
  if (animating || frameDirty) queueFrame();
  else idleTimer = setTimeout(() => { idleTimer = null; queueFrame(); }, 100);
}
tick();

// Read-only diagnostics & ACESFilmic class-colour swatch verifier (window.__v3dTest).
window.__v3dTest = {
  getMetrics() {
    return {
      qualityPref: state.qualityPref,
      quality: state.quality,
      avgFrameMs: +perfStats.avgMs.toFixed(2),
      medianFrameMs: perfStats.samples.slice().sort((a, b) => a - b)[perfStats.samples.length >> 1] || 0,
      autoLevel: state.autoLevel,
      lastRenderMs: +perfStats.lastRenderMs.toFixed(2),
      frames: perfStats.frameCount,
      drawCalls: perfStats.worldCalls || renderer.info.render.calls,
      triangles: perfStats.worldTris || renderer.info.render.triangles,
      aoStatus: aoState.status,
      vmapMeshes: state.vmapMeshes.length,
    };
  },
  setQuality(q) {
    const nq = Core.normalizeQuality(q);
    applyQualityTier(nq);
    return state.quality;
  },
  setHover(id) {
    invalidate();
    state.hover = id || "";
    updateLabels();
    updateOwnerTethers();
  },
  setZoomMult(mult) {
    invalidate();
    state.zoomMult = Math.max(0.4, Math.min(3.5, +mult || 1.0));
  },
  setSimSec(sec) {
    if (state.mode === "demo" && Number.isFinite(+sec)) {
      state.demoSimSec = +sec;
      applyAnswer(state.demoFeed.frameAt(state.demoSimSec, Date.now()));
    }
  },
  getLabelSummary() {
    const out = [];
    for (const [id, rec] of markers) {
      out.push({ id, name: rec.name, kind: rec.kind, visible: !!(rec.plate && rec.plate.sprite.visible), collapsed: rec.collapsedCount || 0, merged: rec.mergeCount || 0 });
    }
    return out;
  },
  runSwatchCheck() {
    invalidate();
    return new Promise((resolve) => {
      const specs = [
        ["warrior", Core.CLASS_COLORS.warrior, false],
        ["paladin", Core.CLASS_COLORS.paladin, false],
        ["hunter", Core.CLASS_COLORS.hunter, false],
        ["rogue", Core.CLASS_COLORS.rogue, false],
        ["priest", Core.CLASS_COLORS.priest, false],
        ["shaman", Core.CLASS_COLORS.shaman, false],
        ["mage", Core.CLASS_COLORS.mage, false],
        ["warlock", Core.CLASS_COLORS.warlock, false],
        ["druid", Core.CLASS_COLORS.druid, false],
        ["hostile", "#c0394b", false],
        ["gold", "#e8c46a", false],
      ];
      const swGroup = new THREE.Group();
      const swGeo = new THREE.BoxGeometry(0.95, 1.35, 0.95);
      const swMats = [];
      const swMeshes = [];
      const fwd = new THREE.Vector3();
      const right = new THREE.Vector3();
      camera.getWorldDirection(fwd);
      right.crossVectors(fwd, WORLD_UP).normalize();
      const center = new THREE.Vector3().copy(camera.position).addScaledVector(fwd, 13);
      for (let i = 0; i < specs.length; i++) {
        const [, hex] = specs[i];
        const col = i - (specs.length - 1) * 0.5;
        const mat = new THREE.MeshStandardMaterial({
          color: hex, emissive: hex, emissiveIntensity: 0.36, roughness: 0.56, metalness: 0.08, fog: false,
        });
        const m = new THREE.Mesh(swGeo, mat);
        m.position.copy(center).addScaledVector(right, col * 1.15);
        m.lookAt(camera.position);
        swGroup.add(m);
        swMats.push(mat);
        swMeshes.push(m);
      }
      scene.add(swGroup);
      window.__v3dPendingSwatch = () => {
        const gl = renderer.getContext();
        const dbW = gl.drawingBufferWidth, dbH = gl.drawingBufferHeight;
        const cw = canvas.clientWidth || 1, ch = canvas.clientHeight || 1;
        const sxRatio = dbW / cw, syRatio = dbH / ch;
        const px = new Uint8Array(4);
        const pProj = new THREE.Vector3();
        const rows = [];
        for (let i = 0; i < specs.length; i++) {
          const [name, hex] = specs[i];
          pProj.copy(swMeshes[i].position).project(camera);
          const x = Math.max(0, Math.min(dbW - 1, Math.round(((pProj.x * 0.5 + 0.5) * cw) * sxRatio)));
          const y = Math.max(0, Math.min(dbH - 1, Math.round(((-pProj.y * 0.5 + 0.5) * ch) * syRatio)));
          gl.readPixels(x, dbH - 1 - y, 1, 1, gl.RGBA, gl.UNSIGNED_BYTE, px);
          const rendered = "#" + [px[0], px[1], px[2]].map((v) => v.toString(16).padStart(2, "0")).join("");
          const tr = parseInt(hex.slice(1, 3), 16), tg = parseInt(hex.slice(3, 5), 16), tb = parseInt(hex.slice(5, 7), 16);
          const dr = Math.abs(px[0] - tr), dg = Math.abs(px[1] - tg), db = Math.abs(px[2] - tb);
          const maxDiff = Math.max(dr, dg, db);
          rows.push({ name, target: hex, rendered, rgb: [px[0], px[1], px[2]], targetRgb: [tr, tg, tb], maxDiff });
        }
        scene.remove(swGroup);
        invalidate();
        swGeo.dispose();
        for (const mt of swMats) mt.dispose();
        resolve(rows);
      };
    });
  },
};

// Live answers come from the dashboard's poll cache; the first one also names the map and the focus.
setInterval(() => {
  if (state.mode === "live") {
    updateStatusPill();
  }
}, 500);
setInterval(() => { if (state.mode === "live") loadAgents(); }, 15000);
