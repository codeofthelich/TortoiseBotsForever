import { runInNewContext } from "node:vm";
import * as THREE from "../web/static/view3d/three.module.min.js";
import * as SceneBuild from "../web/static/view3d/scene-build.js";
import { GLTFLoader } from "../web/static/view3d/GLTFLoader.js";
import { mergeGeometries } from "../web/static/view3d/BufferGeometryUtils.js";
import { readFileSync } from "node:fs";

const read = file => readFileSync(new URL("../web/static/view3d/" + file, import.meta.url), "utf8");

// No GPU or DOM required. Keep the real Three.js renderer and its draw counters.
const noop = () => {};
let enumId = 1000;
const gl = new Proxy({
  TRIANGLES: 4, LINES: 1, LINE_STRIP: 3, LINE_LOOP: 2, POINTS: 0,
  getExtension: name => name === "EXT_color_buffer_float" ? {} : null,
  getParameter(key) {
    if (key === gl.VERSION) return "WebGL 2.0";
    if (key === gl.VIEWPORT || key === gl.SCISSOR_BOX) return [0, 0, 640, 480];
    return 16;
  },
  getShaderPrecisionFormat: () => ({ precision: 23 }),
  getProgramParameter: (_, key) => key === gl.LINK_STATUS,
  getShaderInfoLog: () => "", getProgramInfoLog: () => "",
}, {
  get(obj, key) {
    if (key in obj) return obj[key];
    if (/^[A-Z_0-9]+$/.test(key)) return obj[key] = enumId++;
    return key.startsWith("create") ? () => ({}) : noop;
  },
});
const ctx = new Proxy({
  measureText: s => ({ width: s.length * 8 }),
  createLinearGradient: () => ({ addColorStop: noop }),
  createRadialGradient: () => ({ addColorStop: noop }),
}, { get: (obj, key) => obj[key] ?? noop });

export { noop, gl, ctx };

export class Element {
  children = [];
  style = { setProperty: noop };
  classList = { add: noop, remove: noop, toggle: noop };
  dataset = {};
  listeners = {};
  addEventListener(type, fn) { (this.listeners[type] ??= []).push(fn); }
  fire(type, props = {}) {
    const event = { target: this, preventDefault: noop, stopPropagation: noop, ...props };
    for (const fn of this.listeners[type] || []) fn(event);
  }
  setAttribute = noop;
  querySelectorAll = () => [];
  getContext(type) { return type === "2d" ? ctx : gl; }
  getBoundingClientRect() {
    return this.id === "view" ? { left: 0, top: 0, width: 1280, height: 720, right: 1280, bottom: 720 }
      : { left: 400, top: 0, width: 480, height: 94, right: 880, bottom: 94 };
  }
  appendChild(child) { child.parentElement = this; this.children.push(child); return child; }
  replaceChildren(...nodes) { this.text = ""; this.children.length = 0; for (const n of nodes) this.appendChild(n); }
  set textContent(value) { this.replaceChildren(); this.text = String(value); }
  get textContent() { return (this.text || "") + this.children.map(n => n.textContent).join(""); }
  get count() { return 1 + this.children.reduce((n, c) => n + c.count, 0); }
}

export function mountView(options) {
  const ids = new Map();
  for (const [, id, attrs] of read("index.html").matchAll(/\bid="([^"]+)"([^>]*)>/g)) {
    ids.set(id, Object.assign(new Element(), { id, checked: attrs.includes("checked") }));
  }
  const document = { getElementById: id => ids.get(id), createElement: () => new Element(),
    querySelector: () => null, addEventListener: options.on || noop, defaultView: { innerWidth: 1280 } };
  const source = options.source || read("view3d.js");
  const window = Object.assign(new Element(), { devicePixelRatio: 2 });
  const errors = [];
  // Run the browser's data, overlay and render paths with a virtual clock. No startup poll or asset IO.
  const api = runInNewContext(read("core.js") + "\n" + read("overlay.js") + "\n" +
    source.slice(source.indexOf("const Core ="), source.indexOf("const wantDemo = params")) +
    source.slice(source.indexOf("const clock = new THREE.Clock()"), source.indexOf("\ntick();")) + `
    clock.getDelta = step;
    if (!allowFixture) loadScene = loadScene3D = loadVmap = () => {};
    state.assetsGone = true;
    state.mode = "live";
    resize();
    ({ Core, applyAnswer, tick, state, camera, cam, setMode, setFollow, pollLive, markers, eventStore, overlay, npPlaced, npPool, fctObstacles,
       vmapClip, routeState, routeGroup, renderer, buildTiles, buildVmapInstances, sceneUnitsArr,
       resize, perfStats, sun, spawnImpactFlash, applyQualityTier, loadScene, loadVmap, applyTileVisibility, clearNavTiles, clearVmap,
       sampleFrame: typeof sampleFrame === "function" ? sampleFrame : null })`,
    { THREE, SceneBuild, GLTFLoader, mergeGeometries, window, AbortController, setTimeout: noop, clearTimeout: noop, self: window, document, URLSearchParams, atob, btoa,
      Float32Array, Uint8Array, Uint16Array, Uint32Array, ArrayBuffer, DataView,
      location: { search: "?quality=medium&look=model" }, getComputedStyle: () => ({}),
      requestAnimationFrame: noop, step: options.step, performance: { now: options.now },
      Date: class extends Date { static now() { return options.epoch(); } },
      allowFixture: !!options.globals?.fetch, ...options.globals,
      console: { ...console, error(...args) { errors.push(String(args[0])); console.error(...args); } } });
  return { api, window, document, ids, errors };
}
