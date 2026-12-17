// Geometry preparation shared by the module worker and the small offline demo.
import * as THREE from "./three.module.min.js";

const heightLow = new THREE.Color(0x25334e), heightMid = new THREE.Color(0x3a4b6c), heightHigh = new THREE.Color(0x7c715b);
const slopeWarm = new THREE.Color(0x9a7f52);
const vmapFloorLight = new THREE.Color(0x6c7484);
const vmapWallMid = new THREE.Color(0x2e3545);
const vmapCeilDark = new THREE.Color(0x1f2532);
const vmapM2Light = new THREE.Color(0x68707e);
const vmapM2Dark = new THREE.Color(0x3a4150);
const BP_EDGE_ICE = new THREE.Color(0x6eb8f0);

// Route probes are vertical. Keep the render index intact and send a second
// index ordered by horizontal cell, so each probe visits just the local faces.
export function indexFloor(geometry) {
  const pos = geometry.attributes.position, index = geometry.index;
  const count = index ? index.count : pos.count;
  if (count < 3 * 256) return null;
  const floorCells = new Map();
  let size = 0;
  for (let i = 0; i + 2 < count; i += 3) {
    const a = index ? index.getX(i) : i;
    const b = index ? index.getX(i + 1) : i + 1;
    const c = index ? index.getX(i + 2) : i + 2;
    const ax = pos.getX(a), bx = pos.getX(b), cx = pos.getX(c);
    const az = pos.getZ(a), bz = pos.getZ(b), cz = pos.getZ(c);
    if ((bz - az) * (cx - ax) <= (bx - ax) * (cz - az)) continue; // vertical or downward-facing
    const minX = Math.min(ax, bx, cx), maxX = Math.max(ax, bx, cx);
    const minZ = Math.min(az, bz, cz), maxZ = Math.max(az, bz, cz);
    // Put long triangles in coarser cells so each face needs at most four entries.
    const width = 2 ** Math.ceil(Math.log2(Math.max(2, maxX - minX, maxZ - minZ)));
    const x0 = Math.floor(minX / width), x1 = Math.floor(maxX / width);
    const z0 = Math.floor(minZ / width), z1 = Math.floor(maxZ / width);
    if (!Number.isSafeInteger(x0) || !Number.isSafeInteger(x1) || !Number.isSafeInteger(z0) || !Number.isSafeInteger(z1)) continue;
    if (!floorCells.has(width)) floorCells.set(width, new Map());
    const cells = floorCells.get(width);
    for (let x = x0; x <= x1; x++) for (let z = z0; z <= z1; z++) {
      const key = x + ":" + z;
      if (!cells.has(key)) cells.set(key, []);
      cells.get(key).push(a, b, c);
      size += 3;
    }
  }
  const floorIndex = new Uint32Array(size);
  let start = 0;
  for (const cells of floorCells.values()) for (const [key, faces] of cells) {
    floorIndex.set(faces, start);
    cells.set(key, [start, faces.length]);
    start += faces.length;
  }
  return { floorIndex, floorCells };
}

function pack(geometry, type, meta = {}) {
  geometry.computeBoundingSphere();
  const sphere = geometry.boundingSphere;
  const data = { type, ...meta, sphere: [...sphere.center, sphere.radius] };
  for (const [name, attr] of Object.entries(geometry.attributes)) data[name] = attr.array;
  if (geometry.index) data.index = geometry.index.array;
  if (type === "vmap") {
    geometry.computeBoundingBox();
    data.bounds = [...geometry.boundingBox.min, ...geometry.boundingBox.max];
  }
  if (type === "tile" || (type === "vmap" && meta.kind === "wmo")) Object.assign(data, indexFloor(geometry));
  return data;
}

function distToSeg2D(px, pz, x0, z0, x1, z1) {
  const dx = x1 - x0, dz = z1 - z0;
  const l2 = dx * dx + dz * dz;
  if (l2 < 1e-6) return Math.hypot(px - x0, pz - z0);
  const t = Math.max(0, Math.min(1, ((px - x0) * dx + (pz - z0) * dz) / l2));
  return Math.hypot(px - (x0 + t * dx), pz - (z0 + t * dz));
}

function buildNavWalls(edges, parts) {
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
    parts.push(pack(geo, "wall", { key, cx: sx / list.length, cz: sz / list.length }));
  }
}

function buildTiles(Core, json, opts, parts) {
  const sc = Core.normalizeScene(json);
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
    parts.push(pack(geo, "tile", { key }));

    // Build matching opaque warm-stone floor for Model look (polygonOffset beats coinciding vmap surfaces).
    const mCol = new Float32Array(n * 3);
    for (let i = 0; i < n; i++) {
      const k = Math.max(0, Math.min(1, (t.vertices[i * 3 + 2] - sc.low) / span));
      const wd = nearWallDist(pos[i * 3], pos[i * 3 + 2]);
      const edgeDark = 0.88 + 0.12 * Math.min(1, wd / 1.4);
      const heightShade = 0.90 + 0.10 * k;
      tmp.setHex(0x707888).multiplyScalar(edgeDark * heightShade);
      mCol[i * 3] = tmp.r; mCol[i * 3 + 1] = tmp.g; mCol[i * 3 + 2] = tmp.b;
    }
    const mGeo = geo.clone();
    mGeo.setAttribute("color", new THREE.BufferAttribute(mCol, 3));
    const mAO = new Float32Array(n);
    mAO.fill(1.0);
    mGeo.setAttribute("aAO", new THREE.BufferAttribute(mAO, 1));
    parts.push(pack(mGeo, "modelFloor", { key }));
  }
  const dropEdges = Core.mergeCollinearEdges(edges, 0.8);
  if (dropEdges.length) {
    const ePos = new Float32Array(dropEdges.length * 6);
    for (let i = 0; i < dropEdges.length; i++) {
      const e = dropEdges[i];
      ePos[i * 6] = e.x0; ePos[i * 6 + 1] = e.y0 + 0.03; ePos[i * 6 + 2] = e.z0;
      ePos[i * 6 + 3] = e.x1; ePos[i * 6 + 4] = e.y1 + 0.03; ePos[i * 6 + 5] = e.z1;
    }
    const eGeo = new THREE.BufferGeometry();
    eGeo.setAttribute("position", new THREE.BufferAttribute(ePos, 3));
    parts.push(pack(eGeo, "drop"));
  }
  buildNavWalls(edges, parts);
  buildBlueprintScene(Core, sc, edges, parts);
  const { tiles, ...info } = sc;
  return { info, source: sc, elevation: Core.extractElevationInfo(null, sc, opts) };
}

function buildBlueprintScene(Core, sc, edges, parts) {
  const vert = Core.extractVerticalLevels(sc.tiles, 6);
  const levels = vert.levels.length ? vert.levels : [{ index: 0, minY: sc.low, maxY: sc.high, midY: (sc.low + sc.high) * 0.5 }];

  // Group walkable triangles by vertical level + 24x24 yd XZ spatial cell so plates beyond ~65 yd cull cleanly.
  const levelChunks = new Map();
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
      const cx = (p0.x + p1.x + p2.x) / 3;
      const cz = (p0.z + p1.z + p2.z) / 3;
      let bestLi = 0, bestDist = Infinity;
      for (let li = 0; li < levels.length; li++) {
        const d = Math.abs(cy - levels[li].midY);
        if (d < bestDist) { bestDist = d; bestLi = li; }
      }
      const ck = bestLi + ":" + Math.floor(cx / 24) + ":" + Math.floor(cz / 24);
      let cell = levelChunks.get(ck);
      if (!cell) {
        cell = { midY: levels[bestLi].midY, arr: [], sx: 0, sz: 0, n: 0 };
        levelChunks.set(ck, cell);
      }
      cell.arr.push(p0.x, p0.y + 0.015, p0.z, p1.x, p1.y + 0.015, p1.z, p2.x, p2.y + 0.015, p2.z);
      cell.sx += cx; cell.sz += cz; cell.n++;
    }
  }
  for (const cell of levelChunks.values()) {
    if (!cell.arr.length) continue;
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(new Float32Array(cell.arr), 3));
    geo.computeVertexNormals();
    parts.push(pack(geo, "level", { midY: cell.midY, cx: cell.sx / cell.n, cz: cell.sz / cell.n }));
  }

  // Merge collinear wall boundaries and drop < 1.0 yd segments, spatially chunked (24x24 yd) so >60 yd edges hide.
  const bpEdges = Core.mergeCollinearEdges(edges, 1.0);
  if (bpEdges.length) {
    const WALL_H_BP = 1.15;
    const wChunks = new Map();
    const eChunks = new Map();
    for (const e of bpEdges) {
      const mx = (e.x0 + e.x1) * 0.5, my = (e.y0 + e.y1) * 0.5, mz = (e.z0 + e.z1) * 0.5;
      const ck = Math.floor(mx / 16) + ":" + Math.floor(my / 4) + ":" + Math.floor(mz / 16);
      let list = wChunks.get(ck);
      if (!list) { list = []; wChunks.set(ck, list); }
      list.push(e);

      const ek = Math.floor(mx / 24) + ":" + Math.floor(my / 6) + ":" + Math.floor(mz / 24);
      let ecell = eChunks.get(ek);
      if (!ecell) { ecell = { list: [], sx: 0, sy: 0, sz: 0 }; eChunks.set(ek, ecell); }
      ecell.list.push({ e, mx, my, mz });
      ecell.sx += mx; ecell.sy += my; ecell.sz += mz;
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
      parts.push(pack(wGeo, "bpWall", { cx: sx / list.length, cy: sy / list.length, cz: sz / list.length }));
    }

    for (const ecell of eChunks.values()) {
      const len = ecell.list.length;
      const ePos = new Float32Array(len * 12);
      const eCol = new Float32Array(len * 12);
      const eMeta = [];
      let ei = 0;
      for (const item of ecell.list) {
        const e = item.e;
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
        eMeta.push({ mx: item.mx, mz: item.mz, my: item.my });
      }
      const eGeo = new THREE.BufferGeometry();
      eGeo.setAttribute("position", new THREE.BufferAttribute(ePos, 3));
      eGeo.setAttribute("color", new THREE.BufferAttribute(eCol, 3));
      parts.push(pack(eGeo, "bpEdge", { eMeta, cx: ecell.sx / len, cy: ecell.sy / len, cz: ecell.sz / len }));
    }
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
    parts.push(pack(cGeo, "connectors"));
  }
}

function buildVmap(Core, raw, opts, parts) {
  const dec = Core.decodeVmapAnswer(raw);
  const cave = !!Core.classifyVmapTerrain(dec).isCave;
  const elevation = Core.extractElevationInfo(dec, null, opts);
  const tmpCol = new THREE.Color();
  const floorCutNy = cave ? 0.78 : 0.76;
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
      if (isM2) {
        tmpCol.copy(ny > 0.45 ? vmapM2Light : vmapM2Dark);
      } else if (ny >= floorCutNy) {
        tmpCol.copy(vmapFloorLight);
      } else if (ny <= -0.35) {
        tmpCol.copy(vmapCeilDark);
      } else {
        tmpCol.copy(vmapWallMid);
      }
      cols[i * 3] = tmpCol.r; cols[i * 3 + 1] = tmpCol.g; cols[i * 3 + 2] = tmpCol.b;
    }
    geo.setAttribute("color", new THREE.BufferAttribute(cols, 3));
    const vAO = new Float32Array(nVert);
    vAO.fill(1.0);
    geo.setAttribute("aAO", new THREE.BufferAttribute(vAO, 1));
    parts.push(pack(geo, "vmap", { kind: inst.kind, name: inst.name || inst.id }));
  }
  return { source: dec, cave, elevation };
}

function buildEdges(vmap, parts) {
  const threshold = vmap.cave ? 52 : 36;
  for (const inst of vmap.source.instances) {
    const geo = new THREE.BufferGeometry();
    geo.setAttribute("position", new THREE.BufferAttribute(inst.positions, 3));
    geo.setIndex(new THREE.BufferAttribute(inst.indices, 1));
    parts.push(pack(new THREE.EdgesGeometry(geo, inst.kind === "m2" ? 42 : threshold), "edge", { kind: inst.kind }));
  }
  return {};
}

export function prepare(Core, kind, json, opts) {
  const parts = [];
  const meta = kind === "nav" ? buildTiles(Core, json, opts, parts)
    : kind === "vmap" ? buildVmap(Core, json, opts, parts) : buildEdges(json, parts);
  return { ...meta, parts };
}
