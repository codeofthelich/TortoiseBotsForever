// node view3d_bench.mjs [directory with scene.json and vmap.json] [--baseline <old view3d.js>]
import assert from "node:assert/strict";
import { readFileSync } from "node:fs";
import { join } from "node:path";
import { createHash } from "node:crypto";
import { Worker, parentPort } from "node:worker_threads";
import { mountView } from "./view3d_headless.mjs";

if (parentPort) {
  globalThis.self = globalThis;
  globalThis.postMessage = (msg, transfer) => parentPort.postMessage(msg, transfer);
  await import("../web/static/view3d/scene-worker.js");
  parentPort.on("message", data => self.onmessage({ data }));
} else {
  await benchmark();
}

async function benchmark() {
  const args = process.argv.slice(2);
  const baseline = args.indexOf("--baseline");
  const source = baseline >= 0 ? readFileSync(args.splice(baseline, 2)[1], "utf8") : null;
  let now = 1000, load = false, timer, frame, worker;
  const events = {}, tasks = [];
  const measure = (name, fn) => {
    const start = performance.now();
    fn();
    // Include async continuations (notably the scene swap) in their initiating task.
    if (!source) queueMicrotask(() => process.nextTick(() => tasks.push({ name, ms: performance.now() - start })));
    else tasks.push({ name, ms: performance.now() - start });
  };
  class BrowserWorker {
    constructor() {
      worker = new Worker(new URL(import.meta.url));
      worker.on("message", data => measure("message", () => this.onmessage({ data })));
    }
    postMessage(msg) { worker.postMessage(msg); }
  }
  const files = {};
  const { api, document, ids, window } = mountView({
    source, now: () => load ? performance.now() : now, epoch: Date.now, step: () => 1 / 60,
    on: (type, fn) => { events[type] = fn; },
    globals: {
      Worker: BrowserWorker,
      fetch: async url => {
        const file = url.includes("/vmap?") ? files.vmap : files.scene;
        assert.ok(file && url.startsWith("/api/view3d/"));
        return { ok: true, blob: async () => file, json: async () => JSON.parse(await file.text()) };
      },
      requestAnimationFrame(fn) {
        if (!load) frame = fn;
        else setImmediate(() => measure(fn.name, fn));
      },
      setTimeout(fn, ms) { timer = { fn, when: now + ms }; return 1; },
      clearTimeout() { timer = null; },
    },
  });
  const { state, perfStats } = api;
  function advance(n) {
    const before = perfStats.frameCount;
    for (let i = 0; i < n; i++) {
      now += 1000 / 60;
      if (timer && timer.when <= now + 0.001) { const fn = timer.fn; timer = null; fn(); }
      const next = frame;
      frame = null;
      next?.();
    }
    return perfStats.frameCount - before;
  }
  api.tick();
  advance(120);
  const idle = advance(600);
  document.visibilityState = "hidden";
  events.visibilitychange?.();
  api.resize();
  const hidden = advance(600);
  document.visibilityState = "visible";
  events.visibilitychange?.();
  const resumed = advance(1);
  console.log({ idle, hidden, resumed });
  const push = x => api.applyAnswer({ mode: "live", state: "live", units: [{ kind: "agent", id: "a", x }] });
  push(0);
  advance(180);
  const still = advance(600);
  api.spawnImpactFlash(0, 0, 0, "#ffffff", "a");
  const flashes = advance(12);
  advance(120);
  push(4);
  const moving = advance(60);
  console.log({ still, flashes, moving });
  if (!source) {
    assert.equal(idle, 0);
    assert.equal(hidden, 0);
    assert.equal(resumed, 1);
    assert.ok(still > 0 && still <= 100);
    assert.equal(flashes, 12);
    assert.equal(moving, 60);
    assert.ok(api.markers.get("a").smoothSpeed > 0.02);
    window.fire("keydown", { key: " " });
    advance(180);
    const paused = advance(600);
    console.log({ paused });
    assert.ok(paused > 0 && paused <= 100);
    api.spawnImpactFlash(0, 0, 0, "#ffffff", "a");
    assert.equal(advance(12), 12);
    window.fire("keydown", { key: " " });
    api.applyQualityTier("auto");
    const quality = () => [api.renderer.getPixelRatio(), state.quality, api.sun.shadow.mapSize.width];
    const simulate = (n, dt, cost, active) => {
      for (let i = 0; i < n; i++) api.sampleFrame(now += dt, cost, active);
    };
    simulate(150, 100, 80, false);
    assert.equal(state.autoLevel, 0);
    const steps = [quality()];
    for (let i = 1; i <= 5; i++) {
      simulate(80, 25, 5, true);
      assert.equal(state.autoLevel, i - 1);
      simulate(1, 25, 5, true);
      assert.equal(state.autoLevel, i);
      steps.push(quality());
    }
    assert.deepEqual(steps, [
      [1.25, "high", 2048], [1, "high", 2048], [0.85, "high", 2048],
      [0.85, "medium", 2048], [0.85, "medium", 1024], [0.85, "medium", 512],
    ]);
    assert.equal(ids.get("qualityActive").textContent, "Auto (Low)");
    simulate(625, 16, 8, true);
    assert.equal(state.autoLevel, 5);
    simulate(1, 16, 8, true);
    assert.equal(state.autoLevel, 4);
    assert.equal(ids.get("qualityActive").textContent, "Auto (Med)");
    simulate(2600, 16, 8, true);
    assert.equal(state.autoLevel, 0);
    api.applyQualityTier("medium");
    simulate(800, 30, 30, true);
    simulate(800, 16, 7, true);
    assert.deepEqual(quality(), [1.25, "medium", 1024]);
    console.log("Automatic levels, recovery and manual lock passed", steps);
  }
  const feed = args[0];
  for (const key of ["scene", "vmap"]) {
    files[key] = new Blob([feed ? readFileSync(join(feed, key + ".json")) :
      JSON.stringify(key === "scene" ? api.Core.createDungeonDemoScene() : api.Core.createDungeonDemoVmap())]);
  }
  load = true;
  state.map = feed ? 429 : 389;
  state.assetsGone = true;
  try {
    if (source) {
      for (const [name, build] of [["scene", api.buildTiles], ["vmap", api.buildVmapInstances]]) {
        const text = await files[name].text();
        measure(name, () => build(JSON.parse(text), name));
      }
    } else {
      let request;
      measure("nav request", () => { request = api.loadScene(state.focus); });
      await request;
      assert.ok(state.navTiles.size);
      await new Promise(resolve => setImmediate(resolve));
      state.walls = "floor";
      measure("vmap request", () => { request = api.loadVmap(state.map); });
      await request;
      assert.ok(state.vmapMeshes.length);
      assert.equal(state.vmapEdges.length, 0);
      state.walls = "cut";
      measure("visibility", api.applyTileVisibility);
      const deadline = Date.now() + 30000;
      while (!state.vmapEdges.length && Date.now() < deadline) await new Promise(r => setTimeout(r, 5));
      assert.ok(worker && state.vmapEdges.length === state.vmapMeshes.length);
    }
    await new Promise(resolve => setImmediate(resolve));
    const hash = createHash("sha256");
    const groups = [[...state.navTiles.values()], state.modelFloorMeshes, state.navWalls, state.bpLevels,
      state.bpWalls, state.bpEdgeMeshes, [state.bpConnectors, state.modelFloorEdges].filter(Boolean), state.vmapMeshes, state.vmapEdges];
    for (const group of groups) for (const { geometry } of group) {
      for (const key of Object.keys(geometry.attributes).sort()) hash.update(geometry.attributes[key].array);
      if (geometry.index) hash.update(geometry.index.array);
    }
    const digest = hash.digest("hex");
    console.log("Geometry", groups.map(g => g.length), digest);
    if (!feed) assert.equal(digest, "59868b8a8c8c7d6debfd05219c29c43df2ce0e59b5609861c80bc61272a84a6f");
    const longest = tasks.sort((a, b) => b.ms - a.ms).slice(0, 4);
    console.log("Main thread", tasks.length, "tasks, longest", longest.map(t => [t.name, +t.ms.toFixed(2)]));
    if (!source) {
      const tiles = state.navTiles;
      files.scene = new Blob([JSON.stringify(api.Core.createDungeonDemoScene())]);
      const pending = api.loadScene({ x: 1500, z: 1000 });
      await new Promise(resolve => worker.once("message", resolve));
      state.sceneKey = "changed during build";
      await pending;
      assert.ok(state.navTiles === tiles, "stale scene replaced current tiles");
    }
  } finally { await worker?.terminate(); }
}
