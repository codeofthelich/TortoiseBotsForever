import * as coreModule from "./core.js";
import { prepare } from "./scene-build.js";

const Core = self.View3DCore || coreModule.default;
self.onmessage = async ({ data: { id, kind, blob, opts } }) => {
  try {
    const json = JSON.parse(await blob.text());
    if (kind === "index" || kind === "placements") {
      self.postMessage({ id, result: kind === "index" ? Core.normalizeIndex(json) : Core.normalizePlacements(json) });
      return;
    }
    const input = kind === "edges" ? { source: Core.decodeVmapAnswer(json), cave: opts.cave } : json;
    const { parts, source, ...meta } = prepare(Core, kind, input, opts);
    // Keep deserialization bounded too. A large dungeon has thousands of small wall sections.
    for (let i = 0; i < parts.length; i += 64) {
      const batch = parts.slice(i, i + 64);
      const buffers = [];
      for (const part of batch) {
        for (const value of Object.values(part)) if (ArrayBuffer.isView(value)) buffers.push(value.buffer);
      }
      self.postMessage({ id, batch }, buffers);
    }
    // Local elevation refreshes only need the original vertex heights and horizontal positions.
    const tiles = kind === "nav" ? source.tiles.map(t => ({ missing: t.missing, vertices: new Float64Array(t.vertices) })) : [];
    self.postMessage({ id, result: { ...meta, tiles } }, tiles.map(t => t.vertices.buffer));
  } catch (error) {
    self.postMessage({ id, error: String(error) });
  }
};
