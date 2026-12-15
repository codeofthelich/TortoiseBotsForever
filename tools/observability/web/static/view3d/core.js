"use strict";
// The 3D view's model, kept free of three.js and of the page so a node check can run it (like view.js for the map
// view). Everything here is pure: tile selection, the scene and frame URLs, frame interpolation, the timeline,
// the marker model and the text rules. view3d.js draws what this makes.
(function (root) {
  const TILE_YARDS = 533.3333333, TILE_GRID = 64, MAX_TILES = 49;
  const SPEEDS = [0.5, 1, 2, 4, 8];
  const KINDS = {
    agent: "#ffd257",   // the agent's own character: the one the camera follows
    party: "#5fb3ff",   // its party
    hostile: "#ff5f5f", // creatures that fight the party
    neutral: "#9aa4ad", // anything else
  };
  // The game's class colours, as the raid-replay look uses them on the token ring. A class name is the party row's
  // own word; an unknown one falls back to the kind colour.
  const CLASS_COLORS = {
    warrior: "#c79c6e", paladin: "#f58cba", hunter: "#abd473", rogue: "#fff569", priest: "#ffffff",
    shaman: "#0070de", mage: "#69ccf0", warlock: "#9482c9", druid: "#ff7d0a", "death knight": "#c41f3b",
    deathknight: "#c41f3b", monk: "#00ff96", "demon hunter": "#a330c9", demonhunter: "#a330c9", evoker: "#33937f",
  };
  const POWER_COLORS = { mana: "#4a8cff", rage: "#e5534b", energy: "#e8c46a", focus: "#b07a26", "runic power": "#7fd6e8" };
  const SCHOOL_COLORS = {
    physical: "#f5e6c4", fire: "#ff6b35", frost: "#5cc8ff", arcane: "#d480ff",
    nature: "#55d078", shadow: "#a864ff", holy: "#ffe875",
  };
  const HP_STOPS = ["#e5534b", "#e8c46a", "#55d078"]; // low → mid → full
  const ROLE_COLORS = { tank: "#e8c46a", heal: "#55d078", dps: "#e5534b" };
  const RAD = Math.PI / 180;

  function hexToRgb(h) {
    const n = parseInt(String(h).replace("#", ""), 16);
    return [(n >> 16) & 255, (n >> 8) & 255, n & 255];
  }
  function rgbToHex(r, g, b) {
    return "#" + [r, g, b].map((v) => Math.max(0, Math.min(255, Math.round(v))).toString(16).padStart(2, "0")).join("");
  }
  function mixHex(a, b, f) {
    const A = hexToRgb(a), B = hexToRgb(b), k = Math.max(0, Math.min(1, f));
    return rgbToHex(A[0] + (B[0] - A[0]) * k, A[1] + (B[1] - A[1]) * k, A[2] + (B[2] - A[2]) * k);
  }

  // The token ring colour: a player's class colour, an enemy rose, a neutral or guardian cyan.
  function tokenColor(kind, klass) {
    if (kind === "hostile") return "#fb7185";
    if (kind === "neutral") return "#67e8f9";
    return CLASS_COLORS[String(klass || "").toLowerCase()] || KINDS[kind] || KINDS.neutral;
  }
  // Health fill: red at 0 %, amber at 50 %, green at 100 %.
  function hpColor(f) {
    const v = Math.max(0, Math.min(1, f));
    return v < 0.5 ? mixHex(HP_STOPS[0], HP_STOPS[1], v / 0.5) : mixHex(HP_STOPS[1], HP_STOPS[2], (v - 0.5) / 0.5);
  }
  function powerColor(type) { return POWER_COLORS[String(type || "").toLowerCase()] || POWER_COLORS.mana; }
  function schoolColor(school, fallback) {
    return SCHOOL_COLORS[String(school || "").toLowerCase()] || fallback || "#ede6d6";
  }
  function classColor(klass, kind) {
    return CLASS_COLORS[String(klass || "").toLowerCase()] || KINDS[kind] || KINDS.neutral;
  }

  // The role a ring carries at 12 o'clock: the party slot's own word first, else a class guess (a class can fill two
  // roles; the frame's role wins whenever the run names one).
  function roleKind(role, klass) {
    const r = String(role || "").toLowerCase();
    if (r.startsWith("tank")) return "tank";
    if (r.startsWith("heal") || r === "healer") return "heal";
    if (r.startsWith("dps") || r === "damage") return "dps";
    const c = String(klass || "").toLowerCase();
    if (["warrior", "death knight", "deathknight", "paladin", "druid", "monk", "demon hunter", "demonhunter"].includes(c)) return "tank";
    if (["priest", "shaman", "evoker"].includes(c)) return "heal";
    return "dps";
  }
  function roleColor(role) { return ROLE_COLORS[role] || ROLE_COLORS.dps; }

  // The class colour used only for the facing notch: a player's class colour, the enemy red, the neutral dim gold.
  function unitClassColor(kind, klass) {
    if (kind === "hostile") return "#e5534b";
    if (kind === "neutral") return "#9c9480";
    return CLASS_COLORS[String(klass || "").toLowerCase()] || "#e8c46a";
  }

  // The ground ring's radius from a footprint (the body's narrower horizontal extent): slightly wider than the body,
  // clamped for a tiny or a boss-sized model.
  function ringRadius(footprint) {
    const f = Number.isFinite(footprint) ? footprint : 1.1;
    return Math.max(0.55, Math.min(3.2, f * 0.62));
  }

  // Game coordinates (x north, y west, z up) to the scene's (x north, y up, z east): north is +x and west is -z,
  // so +z is east. One unit is one yard.
  function worldPos(x, y, z) { return { x: x, y: z, z: -y }; }

  // The grid tile holding a game position, as the core names tiles (32 - x/533, 32 - y/533).
  function tileOf(x, y) { return { x: Math.trunc(32 - x / TILE_YARDS), y: Math.trunc(32 - y / TILE_YARDS) }; }

  // The rectangle of a tile in yards.
  function tileExtent(t) {
    return { x0: (31 - t.x) * TILE_YARDS, y0: (31 - t.y) * TILE_YARDS, x1: (32 - t.x) * TILE_YARDS, y1: (32 - t.y) * TILE_YARDS };
  }

  // The tile budget around a focus position: the tiles nearest the focus tile's middle, ties by row then column,
  // inside the 64 x 64 grid. Returns [{x, y}] with x the row and y the column, nearest first.
  function selectTiles(px, py, budget) {
    const n = Math.max(1, Math.min(budget == null ? MAX_TILES : budget, MAX_TILES));
    const f = tileOf(px, py);
    const cx = Math.max(0, Math.min(TILE_GRID - 1, f.x)), cy = Math.max(0, Math.min(TILE_GRID - 1, f.y));
    const out = [];
    for (let x = 0; x < TILE_GRID; x++) {
      for (let y = 0; y < TILE_GRID; y++) {
        const dx = x - cx, dy = y - cy;
        out.push({ x, y, d: dx * dx + dy * dy });
      }
    }
    out.sort((a, b) => a.d - b.d || a.x - b.x || a.y - b.y);
    return out.slice(0, n).map((t) => ({ x: t.x, y: t.y }));
  }

  // The scene request for a map and its tiles (at most MAX_TILES, as the server refuses more).
  function sceneURL(map, tiles) {
    const list = tiles.slice(0, MAX_TILES).map((t) => t.x + ":" + t.y).join(",");
    return "/api/view3d/scene?map=" + encodeURIComponent(map) + "&tiles=" + encodeURIComponent(list);
  }
  function liveURL(id) { return "/api/view3d/live" + (id ? "?id=" + encodeURIComponent(id) : ""); }
  function recordsURL() { return "/api/view3d/records"; }
  function replayURL(name) { return "/api/view3d/replay/" + encodeURIComponent(name); }

  function normalizeAuras(auras) {
    if (!Array.isArray(auras)) return [];
    const out = [];
    for (let i = 0; i < auras.length && out.length < 16; i++) {
      const a = auras[i];
      if (!a || typeof a !== "object") continue;
      out.push({
        id: Math.trunc(+a.id) || 0,
        name: cleanText(a.name || "", 48),
        stacks: Math.max(0, Math.trunc(+a.stacks) || 0),
        left_ms: Math.max(0, Math.trunc(+a.left_ms) || 0),
        debuff: !!a.debuff,
        dispel: cleanText(a.dispel || "", 16).toLowerCase(),
        icon: cleanText(a.icon || "", 64),
      });
    }
    return out;
  }

  // Cluster navigable mesh triangles by height (gap > ~6 yd) and find vertical ramp/stair connectors spanning gaps.
  function extractVerticalLevels(tiles, gapYd) {
    const gap = gapYd == null ? 6 : Math.max(2, +gapYd || 6);
    const tris = [];
    const edgeCounts = new Map();
    const posKey = (x, y, z) => Math.round(x * 20) + "," + Math.round(y * 20) + "," + Math.round(z * 20);
    for (const t of Array.isArray(tiles) ? tiles : []) {
      if (!t || t.missing || !Array.isArray(t.vertices) || !Array.isArray(t.indices)) continue;
      const v = t.vertices, idx = t.indices;
      for (let i = 0; i + 2 < idx.length; i += 3) {
        const pts = [];
        let ok = true;
        for (let k = 0; k < 3; k++) {
          const j = idx[i + k] * 3;
          if (j + 2 >= v.length) { ok = false; break; }
          pts.push(worldPos(v[j], v[j + 1], v[j + 2]));
        }
        if (!ok) continue;
        const cx = (pts[0].x + pts[1].x + pts[2].x) / 3;
        const cy = (pts[0].y + pts[1].y + pts[2].y) / 3;
        const cz = (pts[0].z + pts[1].z + pts[2].z) / 3;
        const minY = Math.min(pts[0].y, pts[1].y, pts[2].y);
        const maxY = Math.max(pts[0].y, pts[1].y, pts[2].y);
        let shared = true;
        const keys = [];
        for (let e = 0; e < 3; e++) {
          const a = pts[e], b = pts[(e + 1) % 3];
          const ka = posKey(a.x, a.y, a.z), kb = posKey(b.x, b.y, b.z);
          if (ka === kb) continue;
          const ek = ka < kb ? ka + "|" + kb : kb + "|" + ka;
          keys.push(ek);
          edgeCounts.set(ek, (edgeCounts.get(ek) || 0) + 1);
        }
        tris.push({ cx, cy, cz, minY, maxY, keys, shared });
      }
    }
    if (!tris.length) return { levels: [], connectors: [] };

    const floorYs = [];
    for (const t of tris) {
      if ((t.maxY - t.minY) < 1.5) floorYs.push(t.cy);
    }
    const sortedY = (floorYs.length ? floorYs : tris.map((t) => t.cy)).sort((a, b) => a - b);
    const breaks = [];
    for (let i = 1; i < sortedY.length; i++) {
      if (sortedY[i] - sortedY[i - 1] > gap) breaks.push((sortedY[i - 1] + sortedY[i]) * 0.5);
    }
    const levels = [];
    const nLevels = breaks.length + 1;
    for (let l = 0; l < nLevels; l++) levels.push({ index: l, minY: Infinity, maxY: -Infinity, sumY: 0, count: 0 });
    for (const t of tris) {
      let li = 0;
      while (li < breaks.length && t.cy > breaks[li]) li++;
      const lv = levels[li];
      if ((t.maxY - t.minY) < 1.5 || floorYs.length === 0) {
        lv.minY = Math.min(lv.minY, t.minY);
        lv.maxY = Math.max(lv.maxY, t.maxY);
        lv.sumY += t.cy;
        lv.count++;
      }
      t.level = li;
    }
    for (const lv of levels) lv.midY = lv.count ? lv.sumY / lv.count : 0;

    // Boundary-less triangles (all edges shared) whose height crosses a cluster break or spans steeply mark stairs/ramps.
    const connectors = [];
    const seenCell = new Set();
    for (const t of tris) {
      if (breaks.length === 0) break;
      const sharedCount = t.keys.reduce((n, k) => n + ((edgeCounts.get(k) || 0) >= 2 ? 1 : 0), 0);
      const crossesBreak = breaks.some((by) => t.minY <= by + 0.5 && t.maxY >= by - 0.5);
      const steep = (t.maxY - t.minY) >= 1.8;
      if (sharedCount < 2 || (!crossesBreak && !steep)) continue;
      let lower = null, upper = null;
      for (const lv of levels) {
        if (!lv.count) continue;
        if (lv.midY <= t.cy + 0.5 && (!lower || lv.midY > lower.midY)) lower = lv;
        if (lv.midY > t.cy - 0.5 && (!upper || lv.midY < upper.midY)) upper = lv;
      }
      if (!lower || !upper || lower.index === upper.index || (upper.midY - lower.midY) < gap * 0.5) continue;
      const ck = Math.round(t.cx / 6) + ":" + Math.round(t.cz / 6) + ":" + lower.index + ":" + upper.index;
      if (seenCell.has(ck)) continue;
      seenCell.add(ck);
      connectors.push({ x: t.cx, z: t.cz, y0: lower.midY, y1: upper.midY, fromLevel: lower.index, toLevel: upper.index });
    }
    return { levels, connectors };
  }

  function normalizeShape(shape) {
    if (!shape || typeof shape !== "object") return null;
    let k = String(shape.k || "").toLowerCase();
    if (k === "aoe") k = "circle";
    if (k !== "cone" && k !== "back-cone" && k !== "line" && k !== "circle") return null;
    const a = Number.isFinite(+shape.a) && +shape.a > 0 ? +shape.a : 90;
    const l = Number.isFinite(+shape.l) && +shape.l > 0 ? +shape.l : 15;
    const r = Number.isFinite(+shape.r) && +shape.r > 0 ? +shape.r : (Number.isFinite(+shape.l) && +shape.l > 0 ? +shape.l : 8);
    const w = Number.isFinite(+shape.w) && +shape.w > 0 ? +shape.w : 6;
    const hasXY = shape.x != null && shape.y != null && Number.isFinite(+shape.x) && Number.isFinite(+shape.y);
    let seg = null;
    if (Array.isArray(shape.seg) && shape.seg.length >= 4) {
      const s0 = +shape.seg[0], s1 = +shape.seg[1], s2 = +shape.seg[2], s3 = +shape.seg[3];
      if (Number.isFinite(s0) && Number.isFinite(s1) && Number.isFinite(s2) && Number.isFinite(s3)) {
        seg = [s0, s1, s2, s3];
      }
    }
    return { k, a, l, r, w, x: hasXY ? +shape.x : null, y: hasXY ? +shape.y : null, seg };
  }

  // Geometry parameters in scene coordinates for a unit's cast shape decal.
  function shapeParams(unit, shape) {
    const s = normalizeShape(shape);
    if (!s || !unit) return null;
    if (s.k === "circle") {
      if (s.x != null && s.y != null) {
        const p = worldPos(s.x, s.y, 0);
        return { k: "circle", x: p.x, z: p.z, yaw: 0, length: s.r, radius: s.r, width: s.r * 2, angleRad: Math.PI * 2 };
      }
      return { k: "circle", x: unit.x || 0, z: unit.z || 0, yaw: 0, length: s.r, radius: s.r, width: s.r * 2, angleRad: Math.PI * 2 };
    }
    if (s.k === "line" && s.seg) {
      const p0 = worldPos(s.seg[0], s.seg[1], 0);
      const p1 = worldPos(s.seg[2], s.seg[3], 0);
      const dx = p1.x - p0.x, dz = p1.z - p0.z;
      const length = Math.hypot(dx, dz) || s.l;
      const yaw = Math.atan2(-dz, dx);
      return { k: "line", x: p0.x, z: p0.z, yaw, length, width: s.w, angleRad: 0 };
    }
    const baseYaw = unit.dirX != null && unit.dirZ != null ? facingYaw(unit.dirX, unit.dirZ) : (unit.facing || 0);
    const yaw = s.k === "back-cone" ? baseYaw + Math.PI : baseYaw;
    return { k: s.k, x: unit.x || 0, z: unit.z || 0, yaw, length: s.l, width: s.w, angleRad: s.a * RAD };
  }

  // One marker of a frame in the scene's coordinates, coloured by kind, with its facing as a unit vector.
  function markerModel(units) {
    return (units || []).filter(Boolean).map((u) => {
      const p = worldPos(+u.x || 0, +u.y || 0, +u.z || 0);
      const a = +u.facing || 0;
      return {
        id: String(u.id || ""), name: u.name || "?", kind: KINDS[u.kind] ? u.kind : "neutral", color: KINDS[u.kind] || KINDS.neutral,
        class: u.class || "", token: tokenColor(u.kind, u.class), role: u.role || "",
        role_kind: roleKind(u.role, u.class), rank: cleanText(u.rank || "", 16).toLowerCase(),
        x: p.x, y: p.y, z: p.z, hp: +u.hp || 0, max_hp: +u.max_hp || 0, power: +u.power || 0, max_power: +u.max_power || 0,
        power_type: u.power_type || "",
        target: u.target ? String(u.target) : "", cast: castModel(u.cast_info, u.cast), action: u.action || "", dead: !!u.dead,
        auras: normalizeAuras(u.auras), shape: normalizeShape(u.shape),
        dps: +u.dps || 0, hps: +u.hps || 0, level: Math.trunc(+u.level) || 0, z_approx: !!u.z_approx,
        display_id: u.display_id || 0, race: u.race || 0, gender: u.gender || 0, facing: a,
        dirX: Math.cos(a), dirZ: -Math.sin(a),
      };
    });
  }

  // The yaw of a three.js rotation.y that turns the scene's +x onto a direction: a yaw t maps +x to
  // (cos t, 0, -sin t), so t = atan2(-dirZ, dirX).
  function facingYaw(dirX, dirZ) { return Math.atan2(-dirZ, dirX); }

  // A number from a JSON field, or null when it is missing or not a number: map 0 is a real map, so only an
  // absent map is "unset".
  function numberOrNull(v) {
    const n = v == null || v === "" ? NaN : +v;
    return Number.isFinite(n) ? n : null;
  }

  // The map a frame belongs to: the answer's map, or the page's current one when the answer carries none.
  function answerMap(prev, ans) {
    const m = ans ? numberOrNull(ans.map) : null;
    if (m != null) return m;
    return prev == null ? null : prev;
  }

  // Health as a 0..1 fraction (0 when the maximum is unknown).
  function fraction(v, max) { return max > 0 ? Math.max(0, Math.min(1, v / max)) : 0; }

  // The frame at time t, interpolating every unit's position, facing and health between its two neighbouring
  // frames. Units of one id are the same unit; a unit missing from one of the two frames keeps the other's
  // place (it has just appeared or gone), so nothing jumps across the map.
  function interpolate(frames, t) {
    if (!frames || !frames.length) return { t: 0, units: [], path: [] };
    let i = 0;
    while (i < frames.length - 1 && frames[i + 1].t <= t) i++;
    const a = frames[i], b = frames[Math.min(i + 1, frames.length - 1)];
    const span = b.t - a.t;
    const f = span > 0 ? Math.max(0, Math.min(1, (t - a.t) / span)) : 0;
    const elapsedMs = Math.max(0, (t - a.t) * 1000);
    const byId = new Map();
    for (const u of a.units || []) if (u) byId.set(String(u.id), { a: u, b: null });
    for (const u of b.units || []) {
      if (!u) continue;
      const cur = byId.get(String(u.id));
      if (cur) cur.b = u; else byId.set(String(u.id), { a: null, b: u });
    }
    const units = [];
    for (const { a: ua, b: ub } of byId.values()) {
      const u = ub || ua, o = ua || ub;
      const ax = +ua?.x || 0, ay = +ua?.y || 0, az = +ua?.z || 0;
      const bx = +ub?.x || 0, by = +ub?.y || 0, bz = +ub?.z || 0;
      const jump = ua && ub ? Math.hypot(bx - ax, by - ay, bz - az) > 40 : false;
      let castInfo = u.cast_info || o.cast_info || null;
      if (ua && ua.cast_info && ub && ub.cast_info && ua.cast_info.name === ub.cast_info.name) {
        const la = +ua.cast_info.left_ms || 0, lb = +ub.cast_info.left_ms || 0;
        if (la > 0 && lb >= 0 && la >= lb) {
          castInfo = Object.assign({}, ub.cast_info, { left_ms: Math.round(la + (lb - la) * f) });
        }
      } else if (castInfo && +castInfo.left_ms > 0 && !ub) {
        castInfo = Object.assign({}, castInfo, { left_ms: Math.max(0, Math.round(+castInfo.left_ms - elapsedMs)) });
      }
      let auras = u.auras || o.auras;
      if (Array.isArray(auras) && elapsedMs > 0 && !ub) {
        auras = auras.map((au) => au && au.left_ms > 0 ? Object.assign({}, au, { left_ms: Math.max(0, Math.round(au.left_ms - elapsedMs)) }) : au);
      }
      units.push({
        id: String(u.id), name: u.name || o.name, kind: u.kind || o.kind, class: u.class || o.class, level: u.level || o.level,
        rank: u.rank || o.rank || "",
        x: ua && ub && !jump ? ax + (bx - ax) * f : (+u.x || 0),
        y: ua && ub && !jump ? ay + (by - ay) * f : (+u.y || 0),
        z: ua && ub && !jump ? az + (bz - az) * f : (+u.z || 0),
        facing: ua && ub ? (ua.facing || 0) + shortAngle(ua.facing || 0, ub.facing || 0) * f : (u.facing || 0),
        hp: ua && ub ? Math.round((+ua.hp || 0) + ((+ub.hp || 0) - (+ua.hp || 0)) * f) : (+u.hp || 0),
        max_hp: u.max_hp, power: ua && ub ? Math.round((+ua.power || 0) + ((+ub.power || 0) - (+ua.power || 0)) * f) : (+u.power || 0),
        max_power: u.max_power, power_type: u.power_type || o.power_type, role: u.role || o.role,
        target: u.target, cast: u.cast || o.cast,
        cast_info: castInfo, action: u.action || o.action,
        auras: auras || [], shape: u.shape || o.shape || null,
        dps: u.dps != null ? u.dps : (o.dps || 0), hps: u.hps != null ? u.hps : (o.hps || 0),
        z_approx: !!(u.z_approx != null ? u.z_approx : o.z_approx),
        display_id: u.display_id || o.display_id || 0, race: u.race || o.race || 0, gender: u.gender || o.gender || 0,
        dead: !!u.dead,
      });
    }
    return { t, units, path: (a.path || []), events: (a.events || []), meters: a.meters || null, fight: a.fight || null };
  }

  // The signed shortest turn from angle a to angle b, in radians.
  function shortAngle(a, b) {
    let d = (b - a) % (2 * Math.PI);
    if (d > Math.PI) d -= 2 * Math.PI;
    if (d < -Math.PI) d += 2 * Math.PI;
    return d;
  }

  // A replay timeline: position in seconds, playing or not, at one of the speeds.
  function newTimeline(duration) {
    return { t: 0, duration: Math.max(0, duration || 0), playing: true, rate: 1, ended: false };
  }
  function setRate(tl, rate) {
    const r = Number(rate);
    let best = SPEEDS[0];
    for (const s of SPEEDS) if (Math.abs(s - r) < Math.abs(best - r)) best = s;
    return Object.assign({}, tl, { rate: best });
  }
  function seek(tl, t) {
    const v = Math.max(0, Math.min(tl.duration, isFinite(t) ? t : 0));
    return Object.assign({}, tl, { t: v, ended: v >= tl.duration, playing: v >= tl.duration ? false : tl.playing });
  }
  function playPause(tl) {
    if (tl.ended) return Object.assign({}, tl, { t: 0, ended: false, playing: true });
    return Object.assign({}, tl, { playing: !tl.playing });
  }
  // Advance by dt real seconds; stops at the end.
  function advance(tl, dt) {
    if (!tl.playing) return tl;
    const t = tl.t + Math.max(0, dt) * tl.rate;
    if (t >= tl.duration) return Object.assign({}, tl, { t: tl.duration, playing: false, ended: true });
    return Object.assign({}, tl, { t });
  }

  // Whether a poll is due: never while another one is in flight, so a slow answer cannot stack a request per frame.
  function pollDue(now, last, inFlight, every) { return !inFlight && now - last >= every; }

  // One line of text as the page shows it: control characters dropped, runs of white space collapsed, at most
  // max runes. Names come from a game server and are untrusted; the page sets every one with textContent.
  function cleanText(s, max) {
    const lim = max || 96;
    let out = "", space = false, n = 0;
    for (const ch of String(s == null ? "" : s)) {
      const c = ch.codePointAt(0);
      if (c < 0x20 || (c >= 0x7f && c <= 0x9f) || c === 0xfffd) { space = out.length > 0; continue; }
      if (c === 0x20 || c === 0x09) { space = out.length > 0; continue; }
      if (space && out.length) out += " ";
      space = false;
      out += ch;
      if (++n >= lim) break;
    }
    return out.trim();
  }

  // Put a line of text into an element the only safe way: textContent, never markup.
  function setText(el, s) { if (el) el.textContent = cleanText(s); return el; }

  function normalizeFight(f) {
    if (!f || typeof f !== "object") return null;
    const st = String(f.state || "").toLowerCase();
    return {
      name: cleanText(f.name || "", 96),
      started_ms: numberOrNull(f.started_ms) || 0,
      state: ["combat", "wipe", "kill", "idle"].includes(st) ? st : "combat",
    };
  }

  function prettifyPlanName(plan) {
    const raw = cleanText(plan || "", 96);
    if (!raw) return "";
    return raw.split(/[_\s-]+/).filter(Boolean).map((w) => w.charAt(0).toUpperCase() + w.slice(1)).join(" ");
  }

  function normalizeRun(raw) {
    if (!raw || typeof raw !== "object") return null;
    const st = String(raw.state || "running").toLowerCase();
    const stepsRaw = Array.isArray(raw.plan_steps) ? raw.plan_steps : [];
    const planSteps = [];
    for (let idx = 0; idx < stepsRaw.length; idx++) {
      const s = stepsRaw[idx];
      if (!s || typeof s !== "object") continue;
      const x = +s.x || 0, y = +s.y || 0;
      const wp = worldPos(x, y, 0);
      planSteps.push({
        i: s.i != null ? (Math.trunc(+s.i) || 0) : idx,
        k: cleanText(s.k || "move", 24).toLowerCase(),
        x, y, wx: wp.x, wz: wp.z,
        r: Number.isFinite(+s.r) && +s.r > 0 ? +s.r : 0,
        e: cleanText(s.e || "", 48),
        n: cleanText(s.n || "", 72),
        c: cleanText(s.c || "", 72),
        sk: !!s.sk,
      });
    }
    const plan = cleanText(raw.plan || "", 96);
    return {
      plan,
      planTitle: prettifyPlanName(plan),
      state: ["running", "paused", "done"].includes(st) ? st : "running",
      step: Math.max(0, Math.trunc(+raw.step) || 0),
      steps: Math.max(planSteps.length, Math.trunc(+raw.steps) || 0),
      leg: Math.max(0, Math.trunc(+raw.leg) || 0),
      kind: cleanText(raw.kind || "", 32).toLowerCase(),
      phase: cleanText(raw.phase || "", 48),
      label: cleanText(raw.label || "", 72),
      note: cleanText(raw.note || "", 180),
      commander: cleanText(raw.commander || "", 48),
      plan_steps: planSteps,
    };
  }

  // What a live or replay answer says, with the missing parts filled in, so the page needs no defensive checks.
  function normalizeAnswer(a) {
    a = a || {};
    const frames = Array.isArray(a.frames) ? a.frames.map((f) => ({
      t: +f.t || 0, units: Array.isArray(f.units) ? f.units : [], path: f.path || [],
      events: Array.isArray(f.events) ? f.events : [], meters: f.meters || null, fight: normalizeFight(f.fight),
      run: normalizeRun(f.run),
    })) : [];
    frames.sort((x, y) => x.t - y.t);
    return {
      mode: a.mode === "replay" ? "replay" : "live", state: a.state || (a.mode === "replay" ? "live" : ""),
      reason: a.reason || "", agent: a.agent || "", map: numberOrNull(a.map), at: a.at || "",
      duration: +a.duration || 0, t: +a.t || 0, units: Array.isArray(a.units) ? a.units : [], frames,
      chat: Array.isArray(a.chat) ? a.chat : [], events: Array.isArray(a.events) ? a.events : [], notes: Array.isArray(a.notes) ? a.notes : [],
      meters: a.meters || null, fight: normalizeFight(a.fight), run: normalizeRun(a.run), demo: !!a.demo,
    };
  }

  // The parsed scene: vertices and indices are arrays and each tile says where it is.
  function normalizeScene(s) {
    s = s || {};
    const tiles = (Array.isArray(s.tiles) ? s.tiles : []).map((t) => {
      const vertices = Array.isArray(t.vertices) ? t.vertices : [];
      let minZ = Infinity, maxZ = -Infinity;
      for (let i = 2; i < vertices.length; i += 3) { minZ = Math.min(minZ, vertices[i]); maxZ = Math.max(maxZ, vertices[i]); }
      return {
        x: +t.x || 0, y: +t.y || 0, missing: !!t.missing, vertices,
        indices: Array.isArray(t.indices) ? t.indices : [],
        min_z: isFinite(minZ) ? minZ : (+t.min_z || 0), max_z: isFinite(maxZ) ? maxZ : (+t.max_z || 0),
        triangles: +t.triangles || 0,
      };
    });
    let lo = Infinity, hi = -Infinity;
    for (const t of tiles) if (!t.missing && t.vertices.length) { lo = Math.min(lo, t.min_z); hi = Math.max(hi, t.max_z); }
    return { map: numberOrNull(s.map), format: s.format || "", tiles, triangles: +s.triangles || 0, truncated: !!s.truncated,
      note: s.note || "", low: isFinite(lo) ? lo : 0, high: isFinite(hi) ? hi : 0 };
  }

  // recordLabel is one entry of the record picker: the name, the map when the record names one (map 0 is a real
  // map: only an absent map is left out) and the start.
  function recordLabel(r) {
    const map = numberOrNull(r && r.map);
    const start = r && r.start ? String(r.start) : "";
    return (r && r.name ? String(r.name) : "") + (map != null ? " · map " + map : "") + (start ? " · " + start : "");
  }

  // The nine commands of the page's status line, so the page and its check agree on the words.
  function statusText(mode, state, reason, map) {
    if (mode === "replay") return "Replay of a recorded run" + (map != null ? " (map " + map + ")" : "");
    switch (state) {
      case "live": return "Live" + (map != null ? " (map " + map + ")" : "");
      case "no-serve": return "No serve: " + (reason || "the serve is not answering");
      case "waiting": return "Waiting: " + (reason || "the serve has not answered yet");
      default: return reason || "Live";
    }
  }

  // The generated scene (`forever-agent scene3d-export`) is one folder per map under /api/view3d/assets, plus the
  // shared wmo/, m2/ and minis/ folders at the export root (a model is the same on every map, so it is stored once).
  // Every name is built from numbers the page itself holds: the route matches the same shape on the server.
  function assetURL(map, path) { return "/api/view3d/assets/" + encodeURIComponent(String(map)) + "/" + path; }
  function indexURL(map) { return assetURL(map, "index.json"); }
  function terrainURL(map, t) { return assetURL(map, "terrain/" + t.x + "_" + t.y + ".glb"); }
  function placementsURL(map, t) { return assetURL(map, "placements/" + t.x + "_" + t.y + ".json"); }
  function globalPlacementsURL(map) { return assetURL(map, "placements/global.json"); }
  function modelURL(map, kind, fdid) { return assetURL(map, (kind === "m2" ? "m2/" : "wmo/") + fdid + ".glb"); }
  // A spell's icon, exported once from the client (scene3d-export --icons); "" when the frame names no spell.
  function iconURL(map, spellId) {
    const id = Math.trunc(+spellId);
    return id > 0 ? "/api/view3d/assets/icons/" + id + ".png" : "";
  }
  function tileKey(t) { return t.x + ":" + t.y; }
  function tileOfKey(key) { const a = String(key).split(":"); return { x: Math.trunc(+a[0]) || 0, y: Math.trunc(+a[1]) || 0 }; }

  // The index.json of an exported map: the tiles that exist, whether the map has a WDT-level WMO (a dungeon),
  // and the file data ids of the WMOs and M2s written so far. Unknown or out-of-range entries are dropped, so
  // the page only asks for names the server's own rule accepts.
  function normalizeIndex(j) {
    j = j || {};
    const seen = new Set(), tiles = [];
    for (const t of Array.isArray(j.tiles) ? j.tiles : []) {
      if (!Array.isArray(t) || t.length < 2) continue;
      const r = Math.trunc(+t[0]), c = Math.trunc(+t[1]);
      const key = r + ":" + c;
      if (!(r >= 0 && r < TILE_GRID && c >= 0 && c < TILE_GRID) || seen.has(key)) continue;
      seen.add(key);
      tiles.push({ x: r, y: c });
    }
    const ids = (v) => {
      const out = [], have = new Set();
      for (const n of Array.isArray(v) ? v : []) {
        const id = Math.trunc(+n);
        if (Number.isFinite(id) && id > 0 && !have.has(id)) { have.add(id); out.push(id); }
      }
      return out;
    };
    return { version: Math.trunc(+j.version) || 0, map: numberOrNull(j.map), global: !!j.global, tiles, wmo: ids(j.wmo), m2: ids(j.m2) };
  }

  // One placement file: [{kind, fdid, pos:[x,y,z], rot:[qx,qy,qz,qw], scale}], already in the scene's frame. A
  // placement with no usable position, rotation or scale gets the identity, so a partly written file still draws.
  function normalizePlacements(j) {
    const out = [];
    const vector = (v, n, fill) => {
      if (!Array.isArray(v) || v.length < n) return fill;
      const a = [];
      for (let i = 0; i < n; i++) {
        const x = +v[i];
        if (!Number.isFinite(x)) return fill;
        a.push(x);
      }
      return a;
    };
    for (const p of Array.isArray(j) ? j : []) {
      if (!p || (p.kind !== "wmo" && p.kind !== "m2")) continue;
      const fdid = Math.trunc(+p.fdid);
      if (!(Number.isFinite(fdid) && fdid > 0)) continue;
      const s = +p.scale;
      out.push({
        kind: p.kind, fdid, pos: vector(p.pos, 3, [0, 0, 0]), rot: vector(p.rot, 4, [0, 0, 0, 1]),
        scale: Number.isFinite(s) && s > 0 ? s : 1,
      });
    }
    return out;
  }

  // Cluster navigable mesh triangles by height (gap > ~6 yd) and find vertical ramp/stair connectors spanning gaps.
  function extractVerticalLevels(tiles, gapYd) {
    const gap = gapYd == null ? 6 : Math.max(2, +gapYd || 6);
    const tris = [];
    const edgeCounts = new Map();
    const posKey = (x, y, z) => Math.round(x * 20) + "," + Math.round(y * 20) + "," + Math.round(z * 20);
    for (const t of Array.isArray(tiles) ? tiles : []) {
      if (!t || t.missing || !Array.isArray(t.vertices) || !Array.isArray(t.indices)) continue;
      const v = t.vertices, idx = t.indices;
      for (let i = 0; i + 2 < idx.length; i += 3) {
        const pts = [];
        let ok = true;
        for (let k = 0; k < 3; k++) {
          const j = idx[i + k] * 3;
          if (j + 2 >= v.length) { ok = false; break; }
          pts.push(worldPos(v[j], v[j + 1], v[j + 2]));
        }
        if (!ok) continue;
        const cx = (pts[0].x + pts[1].x + pts[2].x) / 3;
        const cy = (pts[0].y + pts[1].y + pts[2].y) / 3;
        const cz = (pts[0].z + pts[1].z + pts[2].z) / 3;
        const minY = Math.min(pts[0].y, pts[1].y, pts[2].y);
        const maxY = Math.max(pts[0].y, pts[1].y, pts[2].y);
        let shared = true;
        const keys = [];
        for (let e = 0; e < 3; e++) {
          const a = pts[e], b = pts[(e + 1) % 3];
          const ka = posKey(a.x, a.y, a.z), kb = posKey(b.x, b.y, b.z);
          if (ka === kb) continue;
          const ek = ka < kb ? ka + "|" + kb : kb + "|" + ka;
          keys.push(ek);
          edgeCounts.set(ek, (edgeCounts.get(ek) || 0) + 1);
        }
        tris.push({ cx, cy, cz, minY, maxY, keys, shared });
      }
    }
    if (!tris.length) return { levels: [], connectors: [] };

    const floorYs = [];
    for (const t of tris) {
      if ((t.maxY - t.minY) < 1.5) floorYs.push(t.cy);
    }
    const sortedY = (floorYs.length ? floorYs : tris.map((t) => t.cy)).sort((a, b) => a - b);
    const breaks = [];
    for (let i = 1; i < sortedY.length; i++) {
      if (sortedY[i] - sortedY[i - 1] > gap) breaks.push((sortedY[i - 1] + sortedY[i]) * 0.5);
    }
    const levels = [];
    const nLevels = breaks.length + 1;
    for (let l = 0; l < nLevels; l++) levels.push({ index: l, minY: Infinity, maxY: -Infinity, sumY: 0, count: 0 });
    for (const t of tris) {
      let li = 0;
      while (li < breaks.length && t.cy > breaks[li]) li++;
      const lv = levels[li];
      if ((t.maxY - t.minY) < 1.5 || floorYs.length === 0) {
        lv.minY = Math.min(lv.minY, t.minY);
        lv.maxY = Math.max(lv.maxY, t.maxY);
        lv.sumY += t.cy;
        lv.count++;
      }
      t.level = li;
    }
    for (const lv of levels) lv.midY = lv.count ? lv.sumY / lv.count : 0;

    // Boundary-less triangles (all edges shared) whose height crosses a cluster break or spans steeply mark stairs/ramps.
    const connectors = [];
    const seenCell = new Set();
    for (const t of tris) {
      if (breaks.length === 0) break;
      const sharedCount = t.keys.reduce((n, k) => n + ((edgeCounts.get(k) || 0) >= 2 ? 1 : 0), 0);
      const crossesBreak = breaks.some((by) => t.minY <= by + 0.5 && t.maxY >= by - 0.5);
      const steep = (t.maxY - t.minY) >= 1.8;
      if (sharedCount < 2 || (!crossesBreak && !steep)) continue;
      let lower = null, upper = null;
      for (const lv of levels) {
        if (!lv.count) continue;
        if (lv.midY <= t.cy + 0.5 && (!lower || lv.midY > lower.midY)) lower = lv;
        if (lv.midY > t.cy - 0.5 && (!upper || lv.midY < upper.midY)) upper = lv;
      }
      if (!lower || !upper || lower.index === upper.index || (upper.midY - lower.midY) < gap * 0.5) continue;
      const ck = Math.round(t.cx / 6) + ":" + Math.round(t.cz / 6) + ":" + lower.index + ":" + upper.index;
      if (seenCell.has(ck)) continue;
      seenCell.add(ck);
      connectors.push({ x: t.cx, z: t.cz, y0: lower.midY, y1: upper.midY, fromLevel: lower.index, toLevel: upper.index });
    }
    return { levels, connectors };
  }

  // The selected tiles that index.json says were exported: only those have a terrain GLB to load.
  function availableTiles(index, tiles) {
    if (!index || !Array.isArray(index.tiles)) return [];
    const have = new Set(index.tiles.map(tileKey));
    return tiles.filter((t) => have.has(tileKey(t)));
  }

  // The mini models a unit can draw with. A player or bot (agent/party) is always its race/gender character model and
  // never a creature display: a display id it may carry is the client's character display, not a creature. An NPC or
  // creature (hostile/neutral) is always its display id; a race/gender on a creature is ignored. Missing file = the
  // token.
  function miniPaths(u, map) {
    if (!u) return [];
    const prefix = map === undefined || map === null || map === "" ? "" : String(map) + "/";
    const player = u.kind === "agent" || u.kind === "party";
    if (player) {
      const r = Math.trunc(+u.race), g = Math.trunc(+u.gender);
      if (Number.isFinite(r) && r > 0 && Number.isFinite(g) && g >= 0) return [prefix + "minis/race-" + r + "-" + g + ".glb"];
      return [];
    }
    const d = Math.trunc(+u.display_id);
    return Number.isFinite(d) && d > 0 ? [prefix + "minis/" + d + ".glb"] : [];
  }
  function miniPath(u, map) {
    const p = miniPaths(u, map);
    return p.length ? p[0] : "";
  }
  function miniURL(map, u) {
    const p = miniPath(u, map);
    return p ? "/api/view3d/assets/" + p : "";
  }

  // The spell in hand, as the page draws it: id, readable name, and the timing when the frame carries it.
  function castModel(c, text) {
    if (!c && !text) return null;
    c = c || {};
    const id = Math.trunc(+c.id) || 0;
    const name = c.name ? String(c.name) : (text ? String(text) : "");
    const total = Math.max(0, Math.trunc(+c.total_ms) || 0);
    const left = Math.max(0, Math.min(total || Infinity, Math.trunc(+c.left_ms) || 0));
    return {
      id, name: name || "Casting", left, total, target: c.target ? String(c.target) : "",
      cend_ms: numberOrNull(c.cend_ms) || 0, channel: !!c.channel,
      interruptible: !!c.interruptible, school: cleanText(c.school || "", 16).toLowerCase(),
    };
  }

  // Cast progress 0..1: the real fraction when the frame knows the timing (preferring cend_ms wall-clock when set),
  // else a slow pulse so the bar reads as "casting" without inventing a duration.
  function castProgress(c, nowMs, sampleMs) {
    if (!c) return 0;
    if (c.total > 0) {
      let rem = c.left;
      if (c.cend_ms > 0 && nowMs > 0) rem = Math.max(0, c.cend_ms - nowMs);
      else if (sampleMs != null && nowMs != null) rem = Math.max(0, c.left - Math.max(0, nowMs - sampleMs));
      const frac = Math.max(0, Math.min(1, 1 - rem / c.total));
      return c.channel ? 1 - frac : frac;
    }
    return 0.5 + 0.5 * Math.sin((nowMs || 0) / 320);
  }

  function castLeftMs(c, nowMs, sampleMs) {
    if (!c || !(c.total > 0)) return 0;
    if (c.cend_ms > 0 && nowMs > 0) return Math.max(0, Math.round(c.cend_ms - nowMs));
    if (sampleMs != null && nowMs != null) return Math.max(0, Math.round(c.left - Math.max(0, nowMs - sampleMs)));
    return Math.max(0, Math.round(c.left));
  }

  // Resolve a unit's target (handles both GUID strings and unit name strings from live feeds).
  function resolveTarget(u, units, byId) {
    if (!u || !u.target) return null;
    const key = String(u.target);
    if (byId && byId.has(key)) return byId.get(key);
    const list = Array.isArray(units) ? units : [];
    const exact = [];
    const prefix = [];
    const low = key.toLowerCase();
    for (const cand of list) {
      if (!cand || cand === u) continue;
      const nm = String(cand.name || "");
      if (nm === key) exact.push(cand);
      else if (nm.toLowerCase().startsWith(low)) prefix.push(cand);
    }
    const pool = exact.length ? exact : prefix;
    if (!pool.length) return null;
    const alive = pool.filter((c) => !c.dead);
    const cands = alive.length ? alive : pool;
    const isScene = u.dirX != null;
    let best = cands[0], bestD = Infinity;
    for (const c of cands) {
      const d = isScene
        ? Math.hypot((+c.x || 0) - (+u.x || 0), (+c.z || 0) - (+u.z || 0))
        : Math.hypot((+c.x || 0) - (+u.x || 0), (+c.y || 0) - (+u.y || 0));
      if (d < bestD) { bestD = d; best = c; }
    }
    return best;
  }

  function horizDist(a, b) {
    return (a.dirX != null || b.dirX != null)
      ? Math.hypot((+a.x || 0) - (+b.x || 0), (+a.z || 0) - (+b.z || 0))
      : Math.hypot((+a.x || 0) - (+b.x || 0), (+a.y || 0) - (+b.y || 0));
  }

  function partyAnchor(units) {
    const party = (Array.isArray(units) ? units : []).filter((u) => u && (u.kind === "agent" || u.kind === "party"));
    if (!party.length) return null;
    let sx = 0, sy = 0, sz = 0;
    for (const p of party) { sx += +p.x || 0; sy += +p.y || 0; sz += +p.z || 0; }
    const n = party.length;
    return { x: sx / n, y: sy / n, z: sz / n, dirX: party[0].dirX };
  }

  function isHostileEngaged(u, units, byId, partyIds, partyTargets) {
    if (!u || u.kind !== "hostile") return false;
    if (+u.max_hp > 0 && +u.hp < +u.max_hp) return true;
    if (u.cast || u.cast_info) return true;
    const tgt = resolveTarget(u, units, byId);
    if (tgt && partyIds.has(String(tgt.id))) return true;
    if (partyTargets.has(String(u.id))) return true;
    return false;
  }

  // Pick the primary boss or engaged hostile for the top-centre Boss/Target frame:
  // engaged boss > boss within 35 yd > engaged elite > tank's current hostile target > null (no idle far bosses).
  function pickBoss(units, selectedId) {
    const list = Array.isArray(units) ? units : [];
    const hostiles = list.filter((u) => u && u.kind === "hostile");
    if (!hostiles.length) return null;
    const byId = new Map(list.filter((u) => u && u.id != null).map((u) => [String(u.id), u]));
    const party = list.filter((u) => u && (u.kind === "agent" || u.kind === "party"));
    const partyIds = new Set(party.map((u) => String(u.id)));
    const partyTargets = new Set();
    for (const p of party) {
      const t = resolveTarget(p, list, byId);
      if (t) partyTargets.add(String(t.id));
    }
    const anchor = partyAnchor(list);
    const dist = (u) => (anchor ? horizDist(u, anchor) : 0);

    const engaged = new Set();
    for (const h of hostiles) {
      if (isHostileEngaged(h, list, byId, partyIds, partyTargets)) engaged.add(String(h.id));
    }

    const sel = selectedId ? byId.get(String(selectedId)) : null;
    const selTgt = sel ? resolveTarget(sel, list, byId) : null;
    const pickFrom = (arr) => {
      if (!arr.length) return null;
      const alive = arr.filter((u) => !u.dead);
      const pool = alive.length ? alive : arr;
      if (sel && pool.some((u) => String(u.id) === String(sel.id))) return sel;
      if (selTgt && pool.some((u) => String(u.id) === String(selTgt.id))) return selTgt;
      pool.sort((a, b) => {
        const fa = +a.max_hp > 0 ? +a.hp / +a.max_hp : 1;
        const fb = +b.max_hp > 0 ? +b.hp / +b.max_hp : 1;
        return (fa - fb) || (dist(a) - dist(b));
      });
      return pool[0];
    };

    const bosses = hostiles.filter((u) => String(u.rank || "").toLowerCase() === "boss");
    const engagedBosses = bosses.filter((u) => engaged.has(String(u.id)));
    if (engagedBosses.length) return pickFrom(engagedBosses);

    const nearBosses = bosses.filter((u) => !u.dead && dist(u) <= 35);
    if (nearBosses.length) return pickFrom(nearBosses);

    const elites = hostiles.filter((u) => String(u.rank || "").toLowerCase() === "elite");
    const engagedElites = elites.filter((u) => !u.dead && engaged.has(String(u.id)) && dist(u) <= 45);
    if (engagedElites.length) return pickFrom(engagedElites);

    const tank = party.find((u) => roleKind(u.role, u.class) === "tank") || party.find((u) => u.kind === "agent") || party[0];
    const tankTgt = tank ? resolveTarget(tank, list, byId) : null;
    if (tankTgt && tankTgt.kind === "hostile") return tankTgt;

    const engagedAny = hostiles.filter((u) => !u.dead && engaged.has(String(u.id)) && dist(u) <= 35);
    if (engagedAny.length) return pickFrom(engagedAny);
    return null;
  }

  // Compute auto-frame centroid & camera radius in scene coords over party + engaged/near hostiles (min radius ~25 yd).
  function computeAutoFrame(sceneUnits, offsetFn) {
    const list = Array.isArray(sceneUnits) ? sceneUnits : [];
    const party = list.filter((u) => u && (u.kind === "agent" || u.kind === "party"));
    if (!party.length) return null;
    const byId = new Map(list.filter((u) => u && u.id != null).map((u) => [String(u.id), u]));
    const partyIds = new Set(party.map((u) => String(u.id)));
    const partyTargets = new Set();
    for (const p of party) {
      const t = resolveTarget(p, list, byId);
      if (t) partyTargets.add(String(t.id));
    }
    const off = typeof offsetFn === "function" ? offsetFn : () => ({ x: 0, z: 0 });
    let px = 0, py = 0, pz = 0;
    for (const u of party) {
      const o = off(u);
      px += (+u.x || 0) + o.x;
      py += (+u.y || 0);
      pz += (+u.z || 0) + o.z;
    }
    px /= party.length; py /= party.length; pz /= party.length;

    const framed = party.slice();
    for (const u of list) {
      if (!u || u.kind !== "hostile" || u.dead) continue;
      const o = off(u);
      const d = Math.hypot((+u.x || 0) + o.x - px, (+u.z || 0) + o.z - pz);
      const eng = isHostileEngaged(u, list, byId, partyIds, partyTargets);
      if ((eng && d <= 32) || d <= 18) framed.push(u);
    }

    let cx = 0, cy = 0, cz = 0;
    for (const u of framed) {
      const o = off(u);
      cx += (+u.x || 0) + o.x;
      cy += (+u.y || 0);
      cz += (+u.z || 0) + o.z;
    }
    cx /= framed.length; cy /= framed.length; cz /= framed.length;

    let maxD = 4;
    for (const u of framed) {
      const o = off(u);
      const d = Math.hypot((+u.x || 0) + o.x - cx, (+u.z || 0) + o.z - cz);
      if (d > maxD) maxD = d;
    }
    const radius = Math.max(25, Math.min(50, (maxD + 2.0) * 1.55 + 5));
    return { focus: { x: cx, y: cy + 1.5, z: cz }, radius, count: framed.length };
  }

  function isBeastName(name) {
    return /\b(worg|wolf|wolves|hound|dog|bat|spider|bear|rat|boar|cat|tiger|lion|panther|scorpid|crab|crocolisk|raptor|hyena|crawler|stag)\b/i.test(String(name || ""));
  }

  // Unique deduplication key for combat events across consecutive frames.
  function eventKey(ev) {
    if (!ev) return "";
    return [ev.t || 0, ev.kind || "", ev.src || "", ev.dst || "", ev.spell_id || 0, ev.amount || 0].join("|");
  }

  function formatEventText(ev, unitById) {
    if (!ev) return "";
    if (ev.text) return cleanText(ev.text, 200);
    const nameOf = (id) => {
      if (!id) return "";
      const u = unitById && typeof unitById.get === "function" ? unitById.get(String(id)) : null;
      return cleanText((u && u.name) || String(id), 32);
    };
    const src = nameOf(ev.src);
    const dst = nameOf(ev.dst);
    const spell = cleanText(ev.spell || "", 40);
    const amt = +ev.amount || 0;
    const amtStr = amt > 0 ? amt.toLocaleString("en-US") : "";
    const crit = ev.crit ? "!" : "";
    switch (ev.kind) {
      case "damage":
        return cleanText((src || "?") + (spell ? " " + spell : " hits") + (dst ? " → " + dst : "") + (amtStr ? " -" + amtStr + crit : ""), 200);
      case "heal":
        return cleanText((src || "?") + (spell ? " " + spell : " heals") + (dst ? " → " + dst : "") + (amtStr ? " +" + amtStr + crit : ""), 200);
      case "cast_start":
        return cleanText((src || "?") + " begins " + (spell || "cast") + (dst ? " → " + dst : ""), 200);
      case "cast":
        return cleanText((src || "?") + " casts " + (spell || "spell") + (dst ? " → " + dst : ""), 200);
      case "interrupt":
        return cleanText((src || "?") + " interrupted " + (dst ? dst + "'s " : "") + (spell || "cast") + "!", 200);
      case "taunt":
        return cleanText((src || "?") + " taunts " + (dst || "target"), 200);
      case "death":
        return cleanText((dst || src || "Unit") + " died", 200);
      case "aura":
        return cleanText((dst || src || "Unit") + (spell ? " · " + spell : " aura"), 200);
      default:
        return cleanText([src, spell, dst, amtStr].filter(Boolean).join(" "), 200);
    }
  }

  function formatMMSS(sec) {
    const s = Math.max(0, Math.floor(+sec || 0));
    return String(Math.floor(s / 60)).padStart(2, "0") + ":" + String(s % 60).padStart(2, "0");
  }

  function eventTimeText(tVal, fightStartedMs, fallbackBaseMs) {
    const t = +tVal || 0;
    if (fightStartedMs > 0 && t >= fightStartedMs) return formatMMSS((t - fightStartedMs) / 1000);
    if (t > 0 && t < 86400) return formatMMSS(t);
    if (fallbackBaseMs > 0 && t >= fallbackBaseMs) return formatMMSS((t - fallbackBaseMs) / 1000);
    return "00:00";
  }

  // Rolling deduplicated event store: newest on top, capped at maxLines, with mm:ss fight time prefix.
  function createEventStore(maxLines) {
    const cap = Math.max(10, maxLines || 80);
    const seen = new Set();
    const lines = [];
    let baseT = 0;
    function push(incoming, unitById, fightStartedMs) {
      const added = [];
      for (const raw of Array.isArray(incoming) ? incoming : []) {
        if (!raw || typeof raw !== "object") continue;
        const key = eventKey(raw);
        if (seen.has(key)) continue;
        seen.add(key);
        if (seen.size > 2500) {
          const oldest = seen.values().next().value;
          seen.delete(oldest);
        }
        const t = +raw.t || 0;
        if (!baseT && t > 1e10) baseT = t;
        const ev = {
          t,
          timeText: eventTimeText(t, fightStartedMs || 0, baseT),
          kind: cleanText(raw.kind || "line", 24).toLowerCase(),
          src: raw.src ? String(raw.src) : "",
          dst: raw.dst ? String(raw.dst) : "",
          spell: cleanText(raw.spell || "", 48),
          spell_id: Math.trunc(+raw.spell_id) || 0,
          amount: +raw.amount || 0,
          crit: !!raw.crit,
          school: cleanText(raw.school || "", 16).toLowerCase(),
          text: formatEventText(raw, unitById),
        };
        added.push(ev);
        lines.unshift(ev);
      }
      if (lines.length > cap) lines.length = cap;
      return { added, lines: lines.slice() };
    }
    function clear() { seen.clear(); lines.length = 0; baseT = 0; }
    return { push, clear, get lines() { return lines.slice(); } };
  }

  function filterEvents(lines, filter) {
    const arr = Array.isArray(lines) ? lines : [];
    const f = String(filter || "all").toLowerCase();
    if (f === "all" || !f) return arr;
    if (f === "damage") return arr.filter((e) => e && e.kind === "damage");
    if (f === "heals") return arr.filter((e) => e && e.kind === "heal");
    if (f === "casts") return arr.filter((e) => e && (e.kind === "cast" || e.kind === "cast_start" || e.kind === "interrupt" || e.kind === "taunt"));
    if (f === "deaths") return arr.filter((e) => e && e.kind === "death");
    return arr;
  }

  // Extract navmesh boundary edges (edges used by exactly 1 triangle across all walkable tiles) in scene coords.
  // Drops tiny navmesh noise edges shorter than minLen (default 0.8 yd).
  function extractBoundaryEdges(tiles, minLen) {
    const minL = minLen == null ? 0.8 : Math.max(0, +minLen || 0);
    const edgeMap = new Map();
    const posKey = (x, y, z) => Math.round(x * 20) + "," + Math.round(y * 20) + "," + Math.round(z * 20);
    for (const t of Array.isArray(tiles) ? tiles : []) {
      if (!t || t.missing || !Array.isArray(t.vertices) || !Array.isArray(t.indices)) continue;
      const v = t.vertices, idx = t.indices;
      for (let i = 0; i + 2 < idx.length; i += 3) {
        const tri = [idx[i], idx[i + 1], idx[i + 2]];
        const pts = tri.map((vi) => {
          const j = vi * 3;
          return j + 2 < v.length ? worldPos(v[j], v[j + 1], v[j + 2]) : null;
        });
        if (!pts[0] || !pts[1] || !pts[2]) continue;
        for (let e = 0; e < 3; e++) {
          const a = pts[e], b = pts[(e + 1) % 3];
          const ka = posKey(a.x, a.y, a.z), kb = posKey(b.x, b.y, b.z);
          if (ka === kb) continue;
          const key = ka < kb ? ka + "|" + kb : kb + "|" + ka;
          const prev = edgeMap.get(key);
          if (prev) prev.count++;
          else edgeMap.set(key, { count: 1, x0: a.x, y0: a.y, z0: a.z, x1: b.x, y1: b.y, z1: b.z });
        }
      }
    }
    const out = [];
    for (const e of edgeMap.values()) {
      if (e.count === 1 && Math.hypot(e.x1 - e.x0, e.z1 - e.z0) >= minL) {
        out.push({ x0: e.x0, y0: e.y0, z0: e.z0, x1: e.x1, y1: e.y1, z1: e.z1 });
      }
    }
    return out;
  }

  // Cluster navigable mesh triangles by height (gap > ~6 yd) and find vertical ramp/stair connectors spanning gaps.
  function extractVerticalLevels(tiles, gapYd) {
    const gap = gapYd == null ? 6 : Math.max(2, +gapYd || 6);
    const tris = [];
    const edgeCounts = new Map();
    const posKey = (x, y, z) => Math.round(x * 20) + "," + Math.round(y * 20) + "," + Math.round(z * 20);
    for (const t of Array.isArray(tiles) ? tiles : []) {
      if (!t || t.missing || !Array.isArray(t.vertices) || !Array.isArray(t.indices)) continue;
      const v = t.vertices, idx = t.indices;
      for (let i = 0; i + 2 < idx.length; i += 3) {
        const pts = [];
        let ok = true;
        for (let k = 0; k < 3; k++) {
          const j = idx[i + k] * 3;
          if (j + 2 >= v.length) { ok = false; break; }
          pts.push(worldPos(v[j], v[j + 1], v[j + 2]));
        }
        if (!ok) continue;
        const cx = (pts[0].x + pts[1].x + pts[2].x) / 3;
        const cy = (pts[0].y + pts[1].y + pts[2].y) / 3;
        const cz = (pts[0].z + pts[1].z + pts[2].z) / 3;
        const minY = Math.min(pts[0].y, pts[1].y, pts[2].y);
        const maxY = Math.max(pts[0].y, pts[1].y, pts[2].y);
        let shared = true;
        const keys = [];
        for (let e = 0; e < 3; e++) {
          const a = pts[e], b = pts[(e + 1) % 3];
          const ka = posKey(a.x, a.y, a.z), kb = posKey(b.x, b.y, b.z);
          if (ka === kb) continue;
          const ek = ka < kb ? ka + "|" + kb : kb + "|" + ka;
          keys.push(ek);
          edgeCounts.set(ek, (edgeCounts.get(ek) || 0) + 1);
        }
        tris.push({ cx, cy, cz, minY, maxY, keys, shared });
      }
    }
    if (!tris.length) return { levels: [], connectors: [] };

    const floorYs = [];
    for (const t of tris) {
      if ((t.maxY - t.minY) < 1.5) floorYs.push(t.cy);
    }
    const sortedY = (floorYs.length ? floorYs : tris.map((t) => t.cy)).sort((a, b) => a - b);
    const breaks = [];
    for (let i = 1; i < sortedY.length; i++) {
      if (sortedY[i] - sortedY[i - 1] > gap) breaks.push((sortedY[i - 1] + sortedY[i]) * 0.5);
    }
    const levels = [];
    const nLevels = breaks.length + 1;
    for (let l = 0; l < nLevels; l++) levels.push({ index: l, minY: Infinity, maxY: -Infinity, sumY: 0, count: 0 });
    for (const t of tris) {
      let li = 0;
      while (li < breaks.length && t.cy > breaks[li]) li++;
      const lv = levels[li];
      if ((t.maxY - t.minY) < 1.5 || floorYs.length === 0) {
        lv.minY = Math.min(lv.minY, t.minY);
        lv.maxY = Math.max(lv.maxY, t.maxY);
        lv.sumY += t.cy;
        lv.count++;
      }
      t.level = li;
    }
    for (const lv of levels) lv.midY = lv.count ? lv.sumY / lv.count : 0;

    // Boundary-less triangles (all edges shared) whose height crosses a cluster break or spans steeply mark stairs/ramps.
    const connectors = [];
    const seenCell = new Set();
    for (const t of tris) {
      if (breaks.length === 0) break;
      const sharedCount = t.keys.reduce((n, k) => n + ((edgeCounts.get(k) || 0) >= 2 ? 1 : 0), 0);
      const crossesBreak = breaks.some((by) => t.minY <= by + 0.5 && t.maxY >= by - 0.5);
      const steep = (t.maxY - t.minY) >= 1.8;
      if (sharedCount < 2 || (!crossesBreak && !steep)) continue;
      let lower = null, upper = null;
      for (const lv of levels) {
        if (!lv.count) continue;
        if (lv.midY <= t.cy + 0.5 && (!lower || lv.midY > lower.midY)) lower = lv;
        if (lv.midY > t.cy - 0.5 && (!upper || lv.midY < upper.midY)) upper = lv;
      }
      if (!lower || !upper || lower.index === upper.index || (upper.midY - lower.midY) < gap * 0.5) continue;
      const ck = Math.round(t.cx / 6) + ":" + Math.round(t.cz / 6) + ":" + lower.index + ":" + upper.index;
      if (seenCell.has(ck)) continue;
      seenCell.add(ck);
      connectors.push({ x: t.cx, z: t.cz, y0: lower.midY, y1: upper.midY, fromLevel: lower.index, toLevel: upper.index });
    }
    return { levels, connectors };
  }

  // Track the last ~8 boss/elite casts with fight time, spell, target and casting/done/interrupted state.
  function createCastTimeline(maxEntries) {
    const cap = Math.max(4, maxEntries || 8);
    const items = [];
    const activeByCaster = new Map(); // casterId -> entry
    let baseEpoch = 0;

    function update(units, addedEvents, fightStartedMs, nowEpochMs) {
      const now = nowEpochMs || Date.now();
      if (!baseEpoch) baseEpoch = fightStartedMs || now;
      const started = fightStartedMs || baseEpoch;
      const byId = new Map();
      for (const u of Array.isArray(units) ? units : []) if (u && u.id != null) byId.set(String(u.id), u);

      const interruptedCasters = new Set();
      for (const ev of Array.isArray(addedEvents) ? addedEvents : []) {
        if (ev && ev.kind === "interrupt" && ev.dst) interruptedCasters.add(String(ev.dst));
      }

      for (const id of interruptedCasters) {
        const cur = activeByCaster.get(id);
        if (cur && cur.state === "casting") {
          cur.state = "interrupted";
          activeByCaster.delete(id);
        } else {
          const recent = items.find((it) => it.casterId === id && it.state === "done" && (now - it.updatedMs) < 1200);
          if (recent) recent.state = "interrupted";
        }
      }

      for (const u of byId.values()) {
        if (u.kind !== "hostile") continue;
        const rk = String(u.rank || "").toLowerCase();
        if (rk !== "boss" && rk !== "elite") continue;
        const id = String(u.id);
        const cast = !u.dead ? castModel(u.cast_info, u.cast) : null;
        const cur = activeByCaster.get(id);
        if (cast) {
          const tgtId = cast.target || (u.target ? String(u.target) : "");
          const tgt = tgtId ? resolveTarget(Object.assign({}, u, { target: tgtId }), units, byId) : null;
          const tgtName = tgt ? cleanText(tgt.name || "?", 24) : (tgtId ? cleanText(tgtId, 24) : "");
          if (!cur || cur.spell !== cast.name) {
            if (cur && cur.state === "casting") { cur.state = "done"; cur.updatedMs = now; }
            const entry = {
              casterId: id,
              casterName: cleanText(u.name || "Boss", 28),
              rank: rk,
              spell: cleanText(cast.name, 40),
              school: cast.school || "",
              targetName: tgtName,
              timeText: formatMMSS(Math.max(0, (now - started) / 1000)),
              state: "casting",
              updatedMs: now,
            };
            items.unshift(entry);
            activeByCaster.set(id, entry);
            if (items.length > cap) items.length = cap;
          } else {
            cur.updatedMs = now;
            if (tgtName) cur.targetName = tgtName;
          }
        } else if (cur && cur.state === "casting") {
          cur.state = "done";
          cur.updatedMs = now;
          activeByCaster.delete(id);
        }
      }
      return items.slice();
    }

    function clear() { items.length = 0; activeByCaster.clear(); baseEpoch = 0; }
    return { update, clear, get entries() { return items.slice(); } };
  }

  function buildFightRecap(fight, meters, eventLines, units, nowEpochMs) {
    if (!fight || (fight.state !== "kill" && fight.state !== "wipe")) return null;
    const elapsedSec = fight.started_ms > 0 && nowEpochMs > fight.started_ms ? (nowEpochMs - fight.started_ms) / 1000 : 0;
    const normMeters = normalizeMeters(meters, units, "dps");
    const topDps = normMeters.rows.slice(0, 3);
    const byId = new Map((Array.isArray(units) ? units : []).filter(Boolean).map((u) => [String(u.id), u]));
    const deathNames = [];
    const seenDead = new Set();
    for (const u of byId.values()) {
      if ((u.kind === "agent" || u.kind === "party") && u.dead) {
        const nm = cleanText(u.name || "?", 32);
        if (!seenDead.has(nm)) { seenDead.add(nm); deathNames.push(nm); }
      }
    }
    for (const ev of Array.isArray(eventLines) ? eventLines : []) {
      if (ev && ev.kind === "death") {
        const u = byId.get(String(ev.dst || ev.src || ""));
        if (u && (u.kind === "agent" || u.kind === "party")) {
          const nm = cleanText(u.name || "?", 32);
          if (!seenDead.has(nm)) { seenDead.add(nm); deathNames.push(nm); }
        }
      }
    }
    return {
      kind: fight.state,
      title: fight.state === "kill" ? "VICTORY" : "WIPE",
      fightName: fight.name || "Encounter",
      durationText: formatMMSS(elapsedSec),
      topDps,
      deaths: deathNames,
    };
  }

  // Normalize and sort DPS/HPS meters descending by the chosen metric.
  function normalizeMeters(meters, units, metric) {
    const m = metric === "hps" ? "hps" : "dps";
    let src = meters && Array.isArray(meters.units) ? meters.units : null;
    if (!src || !src.length) {
      src = (Array.isArray(units) ? units : [])
        .filter((u) => u && (u.kind === "agent" || u.kind === "party") && ((+u.dps || 0) > 0 || (+u.hps || 0) > 0))
        .map((u) => ({ id: u.id, name: u.name, class: u.class, dps: +u.dps || 0, hps: +u.hps || 0, dmg: 0, heal: 0 }));
    }
    const rows = src.filter(Boolean).map((r) => ({
      id: String(r.id || ""),
      name: cleanText(r.name || "?", 32),
      class: cleanText(r.class || "", 24).toLowerCase(),
      dps: Math.max(0, +r.dps || 0),
      hps: Math.max(0, +r.hps || 0),
      dmg: Math.max(0, +r.dmg || 0),
      heal: Math.max(0, +r.heal || 0),
    }));
    const secKey = m === "hps" ? "heal" : "dmg";
    rows.sort((a, b) => (b[m] - a[m]) || (b[secKey] - a[secKey]) || a.name.localeCompare(b.name));
    const top = rows.length ? Math.max(1, rows[0][m]) : 1;
    return {
      window_s: Math.max(0, Math.trunc(+(meters && meters.window_s) || 0)),
      metric: m,
      rows: rows.map((r) => Object.assign({}, r, { value: r[m], pct: Math.max(0, Math.min(100, (r[m] / top) * 100)) })),
    };
  }

  // Smooth live position/facing interpolator between ~1-2s snapshots, with velocity extrapolation capped at 1s.
  function createLiveInterpolator() {
    let snapAt = 0;
    let prevSnapAt = 0;
    let spanMs = 1500;
    const entries = new Map();

    function cloneUnit(u) {
      return Object.assign({}, u, {
        id: String(u.id || ""),
        x: +u.x || 0, y: +u.y || 0, z: +u.z || 0,
        facing: +u.facing || 0,
        hp: +u.hp || 0, max_hp: +u.max_hp || 0,
        power: +u.power || 0, max_power: +u.max_power || 0,
      });
    }

    function sampleAt(nowMs) {
      if (!entries.size) return [];
      const elapsed = Math.max(0, nowMs - snapAt);
      const out = [];
      for (const e of entries.values()) {
        const a = e.from, b = e.to;
        let x, y, z, facing, hp, power;
        if (elapsed <= spanMs) {
          const f = spanMs > 0 ? Math.max(0, Math.min(1, elapsed / spanMs)) : 1;
          x = a.x + (b.x - a.x) * f;
          y = a.y + (b.y - a.y) * f;
          z = a.z + (b.z - a.z) * f;
          facing = a.facing + shortAngle(a.facing, b.facing) * f;
          hp = Math.round(a.hp + (b.hp - a.hp) * f);
          power = Math.round(a.power + (b.power - a.power) * f);
        } else {
          const extraSec = Math.min(1.0, (elapsed - spanMs) / 1000);
          x = b.x + e.vx * extraSec;
          y = b.y + e.vy * extraSec;
          z = b.z + e.vz * extraSec;
          facing = b.facing;
          hp = b.hp;
          power = b.power;
        }
        let auras = b.auras;
        if (Array.isArray(auras) && elapsed > 0) {
          auras = auras.map((au) => au && au.left_ms > 0 ? Object.assign({}, au, { left_ms: Math.max(0, Math.round(au.left_ms - elapsed)) }) : au);
        }
        out.push(Object.assign({}, b, { x, y, z, facing, hp, power, auras }));
      }
      return out;
    }

    function push(units, nowMs) {
      const curSample = new Map(sampleAt(nowMs).map((u) => [u.id, u]));
      const dtMs = prevSnapAt > 0 ? nowMs - prevSnapAt : 1500;
      const dtSec = Math.max(0.1, dtMs / 1000);
      spanMs = Math.max(250, Math.min(2500, dtMs));
      const next = new Map();
      for (const raw of Array.isArray(units) ? units : []) {
        if (!raw) continue;
        const b = cloneUnit(raw);
        const prev = entries.get(b.id);
        const vis = curSample.get(b.id);
        let from = vis ? cloneUnit(vis) : cloneUnit(b);
        if (vis && Math.hypot(b.x - vis.x, b.y - vis.y, b.z - vis.z) > 40) from = cloneUnit(b);
        let vx = 0, vy = 0, vz = 0;
        if (prev && prev.to && !b.dead) {
          const dx = b.x - prev.to.x, dy = b.y - prev.to.y, dz = b.z - prev.to.z;
          const dist = Math.hypot(dx, dy, dz);
          if (dist > 0.05 && dist < 40) {
            const speed = Math.min(30, dist / dtSec);
            const scale = speed / dist;
            vx = dx * scale; vy = dy * scale; vz = dz * scale;
          }
        }
        next.set(b.id, { from, to: b, vx, vy, vz });
      }
      entries.clear();
      for (const [k, v] of next) entries.set(k, v);
      prevSnapAt = snapAt || nowMs;
      snapAt = nowMs;
    }

    function clear() {
      snapAt = 0;
      prevSnapAt = 0;
      spanMs = 1500;
      entries.clear();
    }

    return { push, sample: sampleAt, clear };
  }

  function feedStatus(mode, ansState, lastFrameMs, nowMs, isDemo, paused) {
    if (isDemo) return { kind: paused ? "stale" : "demo", label: paused ? "Demo (Paused)" : "Demo" };
    if (mode === "replay") return { kind: paused ? "stale" : "live", label: paused ? "Replay (Paused)" : "Replay" };
    if (ansState === "no-serve" || !lastFrameMs) return { kind: "nofeed", label: "No feed" };
    if (ansState === "waiting") return { kind: "stale", label: "Waiting" };
    if (nowMs - lastFrameMs > 5000) return { kind: "stale", label: "Stale" };
    return { kind: paused ? "stale" : "live", label: paused ? "Live (Paused)" : "Live" };
  }

  // Synthetic walkable dungeon scene (corridor + ramp + pillared boss chamber + elevated dais) for ?demo=1&layout=dungeon.
  function createDungeonDemoScene() {
    const vertices = [];
    const indices = [];
    const ptIndex = new Map();
    function addV(x, y, z) {
      const key = x.toFixed(3) + "," + y.toFixed(3) + "," + z.toFixed(3);
      if (ptIndex.has(key)) return ptIndex.get(key);
      const id = vertices.length / 3;
      vertices.push(x, y, z);
      ptIndex.set(key, id);
      return id;
    }
    function addQuad(x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3) {
      const a = addV(x0, y0, z0), b = addV(x1, y1, z1), c = addV(x2, y2, z2), d = addV(x3, y3, z3);
      indices.push(a, b, c, a, c, d);
    }
    // Corridor south-west: x in [-38, -22], y in [-5, 5], flat z = -1.6
    for (let x = -38; x < -22; x += 4) addQuad(x, -5, -1.6, x + 4, -5, -1.6, x + 4, 5, -1.6, x, 5, -1.6);
    // Ramp up into boss chamber: x in [-22, -14], y in [-5, 5], z from -1.6 to 0
    addQuad(-22, -5, -1.6, -18, -5, -0.8, -18, 5, -0.8, -22, 5, -1.6);
    addQuad(-18, -5, -0.8, -14, -5, 0, -14, 5, 0, -18, 5, -0.8);
    // Boss chamber grid: x in [-14, 18], y in [-18, 18], z = 0, with two 4x4 pillar cutouts at [2..6, -10..-6] and [2..6, 6..10]
    for (let x = -14; x < 18; x += 4) {
      for (let y = -18; y < 18; y += 4) {
        if (x === 2 && (y === -10 || y === 6)) continue; // interior pillar holes!
        addQuad(x, y, 0, x + 4, y, 0, x + 4, y + 4, 0, x, y + 4, 0);
      }
    }
    // North dais ramp + platform: x in [18, 26], y in [-10, 10]
    for (let y = -10; y < 10; y += 4) {
      addQuad(18, y, 0, 21, y, 0.9, 21, y + 4, 0.9, 18, y + 4, 0);
      addQuad(21, y, 0.9, 26, y, 0.9, 26, y + 4, 0.9, 21, y + 4, 0.9);
    }
    // Upper tier mezzanine + ramp (z = 8.4) for multi-level Blueprint view & dashed gold shaft connectors
    addQuad(6, 18, 0, 14, 18, 0, 14, 22, 0, 6, 22, 0);
    addQuad(6, 22, 0, 14, 22, 0, 14, 26, 2.8, 6, 26, 2.8);
    addQuad(6, 26, 2.8, 14, 26, 2.8, 14, 30, 6.2, 6, 30, 6.2);
    addQuad(6, 30, 6.2, 14, 30, 6.2, 14, 34, 8.4, 6, 34, 8.4);
    for (let x = 2; x < 22; x += 4) {
      addQuad(x, 34, 8.4, x + 4, 34, 8.4, x + 4, 42, 8.4, x, 42, 8.4);
    }
    return {
      map: 389,
      format: "forever-v16",
      truncated: false,
      tiles: [{ x: 32, y: 32, min_z: -1.6, max_z: 8.4, triangles: indices.length / 3, vertices, indices }],
      triangles: indices.length / 3,
      note: "",
    };
  }

  // Synthetic 5-man + boss + adds fight for ?demo=1 (no server needed; layout="dungeon" aligns with corridor + room).
  function createDemoFeed(opts) {
    const dungeon = !!(opts && opts.layout === "dungeon");
    const DURATION = 45;
    const BASE_EPOCH = 1734270000000;
    let lastEmitTick = -1;

    function unitPos(cx, cy, r, ang) {
      return { x: +(cx + Math.cos(ang) * r).toFixed(2), y: +(cy + Math.sin(ang) * r).toFixed(2) };
    }

    function frameAt(tSec, nowEpochMs) {
      const t = ((tSec % DURATION) + DURATION) % DURATION;
      const tick = Math.floor(t);
      const wall = nowEpochMs || (BASE_EPOCH + Math.round(t * 1000));
      const killed = t >= 41;
      const bossHp = killed ? 0 : Math.max(1200, Math.round(120000 * (1 - t / 41)));
      const add1Alive = t >= 7 && t < 19;
      const add1Dead = t >= 19 && t < 24;
      const add2Alive = t >= 24 && t < 38;
      const add2Dead = t >= 38 && t < 41;

      const bx = (dungeon ? 8 : 0) + Math.sin(t * 0.25) * 1.2, by = Math.cos(t * 0.2) * 1.0;
      let bossFacing = Math.PI + Math.sin(t * 0.3) * 0.18;
      if (!dungeon) bossFacing = Math.PI * 0.5 + Math.sin(t * 0.3) * 0.15;
      let bossCast = null, bossShape = null;
      const bossTarget = "u-tank";

      const tankP = unitPos(bx, by, 4.5, bossFacing + Math.sin(t * 0.6) * 0.2);
      const rogueP = unitPos(bx, by, 3.8, bossFacing + Math.PI + Math.sin(t * 1.1) * 0.35);
      const healP = dungeon ? { x: -11 + Math.sin(t * 0.35) * 1.2, y: 2.2 + Math.cos(t * 0.3) * 1.0 } : { x: -12 + Math.sin(t * 0.35) * 1.5, y: 10 + Math.cos(t * 0.3) * 1.2 };
      const mageP = dungeon ? { x: -9 + Math.cos(t * 0.4) * 1.3, y: -6.5 + Math.sin(t * 0.45) * 1.2 } : { x: -14 + Math.cos(t * 0.4) * 1.4, y: -8 + Math.sin(t * 0.45) * 1.5 };
      const lockP = dungeon ? { x: -4 + Math.sin(t * 0.3) * 1.1, y: -11 + Math.cos(t * 0.35) * 1.0 } : { x: 11 + Math.sin(t * 0.3) * 1.2, y: -11 + Math.cos(t * 0.35) * 1.2 };

      if (!killed) {
        if (t >= 11 && t < 14) {
          const left = Math.round((14 - t) * 1000);
          bossCast = { id: 23965, name: "Tidal Flame", left_ms: left, total_ms: 3000, cend_ms: wall + left, target: "u-tank", interruptible: false, school: "fire" };
          bossShape = { k: "cone", a: 75, l: 18 };
        } else if (t >= 20 && t < 22.4) {
          const left = Math.round((22.4 - t) * 1000);
          bossCast = { id: 20685, name: "Shadow Nova", left_ms: left, total_ms: 2400, cend_ms: wall + left, target: "", interruptible: true, school: "shadow" };
          bossShape = { k: "back-cone", a: 110, l: 13 };
        } else if (t >= 31 && t < 33.4) {
          const left = Math.round((33.4 - t) * 1000);
          bossCast = { id: 29973, name: "Abyssal Surge", left_ms: left, total_ms: 2400, cend_ms: wall + left, target: "u-mage", interruptible: false, school: "frost" };
          bossShape = { k: "line", w: 5, l: 24, seg: [bx, by, mageP.x, mageP.y] };
          bossFacing = Math.atan2(mageP.y - by, mageP.x - bx);
        } else if (t >= 26 && t < 29.5) {
          const left = Math.round((29.5 - t) * 1000);
          bossCast = { id: 23965, name: "Flame Pool", left_ms: left, total_ms: 3500, cend_ms: wall + left, target: "u-mage", interruptible: false, school: "fire" };
          bossShape = { k: "circle", r: 7.5, x: mageP.x, y: mageP.y };
        }
      }

      const faceToward = (from, to) => Math.atan2(to.y - from.y, to.x - from.x);

      const tankHp = Math.max(1900, Math.round(6800 * (0.68 + 0.25 * Math.sin(t * 0.9))));
      const healCastRem = ((t * 1000) % 2600);
      const healCasting = !killed && healCastRem < 1800;
      const mageCastRem = ((t * 1000 + 600) % 2400);
      const mageCasting = !killed && mageCastRem < 1900;
      const lockCastRem = ((t * 1000 + 1200) % 2700);
      const lockCasting = !killed && lockCastRem < 2100;

      const bossObj = { x: bx, y: by };
      const mageTarget = add1Alive ? "u-add1" : (add2Alive ? "u-add2" : "u-boss");
      const units = [
        {
          id: "u-tank", name: "Aldric", kind: "agent", class: "warrior", role: "tank", level: 60, race: 1, gender: 0,
          x: tankP.x, y: tankP.y, z: 0, facing: faceToward(tankP, bossObj),
          hp: tankHp, max_hp: 6800, power: 45 + Math.round(35 * Math.abs(Math.sin(t * 0.7))), max_power: 100, power_type: "rage",
          target: add1Alive && t < 10 ? "u-add1" : "u-boss", action: killed ? "" : "attack", dps: 248.4, hps: 0,
          auras: [
            { id: 139, name: "Renew", stacks: 1, left_ms: Math.round(9000 - (t * 1000) % 9000), debuff: false, dispel: "magic" },
            { id: 17, name: "Power Word: Shield", stacks: 1, left_ms: Math.round(14000 - (t * 1000) % 14000), debuff: false, dispel: "magic" },
            { id: 23965, name: "Tidal Burn", stacks: t > 14 ? 2 : 1, left_ms: Math.round(11000 - (t * 1000) % 11000), debuff: true, dispel: "magic" },
          ],
        },
        {
          id: "u-heal", name: "Lyra", kind: "party", class: "priest", role: "heal", level: 60, race: 4, gender: 1,
          x: healP.x, y: healP.y, z: 0, facing: faceToward(healP, tankP),
          hp: 3180, max_hp: 3400, power: Math.round(4800 * (0.72 + 0.15 * Math.cos(t * 0.25))), max_power: 4800, power_type: "mana",
          target: "u-tank", action: "", dps: 0, hps: 562.8,
          cast: healCasting ? "Greater Heal" : "",
          cast_info: healCasting ? { id: 2060, name: "Greater Heal", left_ms: Math.round(1800 - healCastRem), total_ms: 1800, cend_ms: wall + Math.round(1800 - healCastRem), target: "u-tank", school: "holy" } : null,
          auras: [
            { id: 1243, name: "Power Word: Fortitude", stacks: 1, left_ms: 1800000, debuff: false, dispel: "magic" },
          ],
        },
        {
          id: "u-mage", name: "Vaelen", kind: "party", class: "mage", role: "dps", level: 60, race: 10, gender: 0,
          x: mageP.x, y: mageP.y, z: 0, facing: faceToward(mageP, bossObj),
          hp: t > 33 && t < 38 ? 1950 : 2840, max_hp: 2900, power: Math.round(4200 * (0.65 + 0.2 * Math.sin(t * 0.2))), max_power: 4200, power_type: "mana",
          target: mageTarget, action: "", dps: 714.2, hps: 0,
          cast: mageCasting ? "Fireball" : "",
          cast_info: mageCasting ? { id: 133, name: "Fireball", left_ms: Math.round(1900 - mageCastRem), total_ms: 1900, cend_ms: wall + Math.round(1900 - mageCastRem), target: mageTarget, school: "fire" } : null,
          auras: [
            { id: 1459, name: "Arcane Intellect", stacks: 1, left_ms: 1800000, debuff: false, dispel: "magic" },
            ...(t > 33 && t < 39 ? [{ id: 29973, name: "Chilled", stacks: 1, left_ms: Math.round((39 - t) * 1000), debuff: true, dispel: "magic" }] : []),
          ],
        },
        {
          id: "u-rogue", name: "Kaelith", kind: "party", class: "rogue", role: "dps", level: 60, race: 4, gender: 0,
          x: rogueP.x, y: rogueP.y, z: 0, facing: faceToward(rogueP, bossObj),
          hp: Math.round(3500 * (0.85 + 0.1 * Math.sin(t * 1.3))), max_hp: 3500, power: Math.round(40 + 60 * Math.abs(Math.sin(t * 1.4))), max_power: 100, power_type: "energy",
          target: "u-boss", action: killed ? "" : "attack", dps: 645.9, hps: 0,
          auras: [
            { id: 5171, name: "Slice and Dice", stacks: 1, left_ms: Math.round(16000 - (t * 1000) % 16000), debuff: false },
          ],
        },
        {
          id: "u-lock", name: "Soren", kind: "party", class: "warlock", role: "dps", level: 60, race: 1, gender: 0,
          x: lockP.x, y: lockP.y, z: 0, facing: faceToward(lockP, bossObj),
          hp: 2980, max_hp: 3200, power: Math.round(3900 * (0.6 + 0.25 * Math.cos(t * 0.18))), max_power: 3900, power_type: "mana",
          target: "u-boss", action: "", dps: 589.6, hps: 0,
          cast: lockCasting ? "Shadow Bolt" : "",
          cast_info: lockCasting ? { id: 686, name: "Shadow Bolt", left_ms: Math.round(2100 - lockCastRem), total_ms: 2100, cend_ms: wall + Math.round(2100 - lockCastRem), target: "u-boss", school: "shadow" } : null,
          auras: [
            { id: 17941, name: "Shadow Trance", stacks: 1, left_ms: 7000, debuff: false },
          ],
        },
        {
          id: "u-boss", name: "Mutanus the Devourer", kind: "hostile", rank: "boss", level: 62, display_id: 11262,
          x: bx, y: by, z: 0, facing: bossFacing,
          hp: bossHp, max_hp: 120000, power: 24000, max_power: 30000, power_type: "mana",
          target: bossTarget, dead: killed, action: killed ? "" : (bossCast ? "" : "attack"),
          cast: bossCast ? bossCast.name : "", cast_info: bossCast, shape: bossShape,
          auras: [
            { id: 7386, name: "Sunder Armor", stacks: 5, left_ms: 24000, debuff: true },
            { id: 172, name: "Corruption", stacks: 1, left_ms: Math.round(15000 - (t * 1000) % 15000), debuff: true, dispel: "magic" },
            { id: 2823, name: "Deadly Poison", stacks: 5, left_ms: Math.round(12000 - (t * 1000) % 12000), debuff: true, dispel: "poison" },
          ],
        },
      ];

      if (add1Alive || add1Dead) {
        const p1 = dungeon
          ? (add1Dead ? { x: -6, y: 2.0 } : { x: -6 - Math.max(0, 12 - t) * 3.0, y: 2.0 - Math.sin(t) * 1.2 })
          : (add1Dead ? { x: 8.5, y: 8.0 } : { x: 8.5 + Math.max(0, 11 - t) * 2.5, y: 8.0 - Math.sin(t) * 1.5 });
        units.push({
          id: "u-add1", name: "Devourer Spawn", kind: "hostile", rank: "elite", level: 60, display_id: 11263,
          x: p1.x, y: p1.y, z: 0, z_approx: dungeon, facing: faceToward(p1, tankP),
          hp: add1Dead ? 0 : Math.max(600, Math.round(12000 * (1 - (t - 7) / 12))), max_hp: 12000,
          target: t < 9 ? "u-heal" : "u-tank", dead: add1Dead, action: add1Dead ? "" : "attack",
        });
      }
      if (add2Alive || add2Dead) {
        const p2 = dungeon
          ? (add2Dead ? { x: -10, y: -1.5 } : { x: -10 - Math.max(0, 28 - t) * 2.5, y: -1.5 + Math.cos(t) * 1.1 })
          : (add2Dead ? { x: -7.5, y: 9.0 } : { x: -7.5 - Math.max(0, 27 - t) * 2.2, y: 9.0 + Math.cos(t) * 1.2 });
        units.push({
          id: "u-add2", name: "Murloc Skirmisher", kind: "hostile", rank: "elite", level: 60, display_id: 1082,
          x: p2.x, y: p2.y, z: 0, z_approx: dungeon, facing: faceToward(p2, tankP),
          hp: add2Dead ? 0 : Math.max(400, Math.round(10000 * (1 - (t - 24) / 14))), max_hp: 10000,
          target: "u-tank", dead: add2Dead, action: add2Dead ? "" : "attack",
        });
      }

      const events = [];
      if (tick !== lastEmitTick) {
        lastEmitTick = tick;
        if (!killed) {
          const critMage = tick % 3 === 0;
          events.push({ t: wall, kind: "damage", src: "u-mage", dst: mageTarget, spell: "Fireball", spell_id: 133, amount: critMage ? 1840 : 920, crit: critMage, school: "fire" });
          events.push({ t: wall + 10, kind: "damage", src: "u-rogue", dst: "u-boss", spell: tick % 4 === 0 ? "Eviscerate" : "Sinister Strike", spell_id: 1752, amount: tick % 4 === 0 ? 1420 : 485, crit: tick % 4 === 0, school: "physical" });
          if (tick % 2 === 0) {
            events.push({ t: wall + 20, kind: "damage", src: "u-lock", dst: "u-boss", spell: "Shadow Bolt", spell_id: 686, amount: tick % 6 === 0 ? 1610 : 790, crit: tick % 6 === 0, school: "shadow" });
            events.push({ t: wall + 30, kind: "heal", src: "u-heal", dst: "u-tank", spell: "Greater Heal", spell_id: 2060, amount: tick % 4 === 0 ? 1890 : 1140, crit: tick % 4 === 0, school: "holy" });
          } else {
            events.push({ t: wall + 25, kind: "damage", src: "u-boss", dst: "u-tank", spell: "Melee", spell_id: 0, amount: 540, crit: false, school: "physical" });
          }
        }
        if (tick === 9) events.push({ t: wall + 40, kind: "taunt", src: "u-tank", dst: "u-add1", spell: "Taunt", spell_id: 355 });
        if (tick === 11) events.push({ t: wall + 45, kind: "cast_start", src: "u-boss", dst: "u-tank", spell: "Tidal Flame", spell_id: 23965, school: "fire" });
        if (tick === 14) events.push({ t: wall + 50, kind: "damage", src: "u-boss", dst: "u-tank", spell: "Tidal Flame", spell_id: 23965, amount: 2150, crit: false, school: "fire" });
        if (tick === 19) events.push({ t: wall + 55, kind: "death", src: "u-mage", dst: "u-add1" });
        if (tick === 20) events.push({ t: wall + 60, kind: "cast_start", src: "u-boss", spell: "Shadow Nova", spell_id: 20685, school: "shadow" });
        if (tick === 22) events.push({ t: wall + 65, kind: "interrupt", src: "u-rogue", dst: "u-boss", spell: "Kick", spell_id: 1766 });
        if (tick === 31) events.push({ t: wall + 70, kind: "cast_start", src: "u-boss", dst: "u-mage", spell: "Abyssal Surge", spell_id: 29973, school: "frost" });
        if (tick === 33) events.push({ t: wall + 75, kind: "damage", src: "u-boss", dst: "u-mage", spell: "Abyssal Surge", spell_id: 29973, amount: 1480, crit: false, school: "frost" });
        if (tick === 38) events.push({ t: wall + 80, kind: "death", src: "u-rogue", dst: "u-add2" });
        if (tick === 41) events.push({ t: wall + 85, kind: "death", src: "u-tank", dst: "u-boss" });
      }

      const mult = Math.max(0.2, Math.min(1.15, t / 12));
      const meters = {
        window_s: 10,
        units: [
          { id: "u-mage", name: "Vaelen", class: "mage", dps: +(714.2 * mult).toFixed(1), hps: 0, dmg: Math.round(714 * t), heal: 0 },
          { id: "u-rogue", name: "Kaelith", class: "rogue", dps: +(645.9 * mult).toFixed(1), hps: 0, dmg: Math.round(646 * t), heal: 0 },
          { id: "u-lock", name: "Soren", class: "warlock", dps: +(589.6 * mult).toFixed(1), hps: 0, dmg: Math.round(590 * t), heal: 0 },
          { id: "u-tank", name: "Aldric", class: "warrior", dps: +(248.4 * mult).toFixed(1), hps: 0, dmg: Math.round(248 * t), heal: 0 },
          { id: "u-heal", name: "Lyra", class: "priest", dps: 0, hps: +(562.8 * mult).toFixed(1), dmg: 0, heal: Math.round(563 * t) },
        ],
      };

      const run = dungeon ? normalizeRun({
        plan: "wailing_caverns",
        state: killed ? "done" : "running",
        step: killed ? 4 : 3,
        steps: 5,
        leg: killed ? 4 : 3,
        kind: killed ? "loot" : "boss",
        phase: killed ? "Loot Room" : (t < 15 ? "Pull Mutanus" : "Burn Phase"),
        label: killed ? "Cleansed Chest" : "Mutanus the Devourer",
        note: "Stack in pit corner; interrupt Shadow Nova; watch Tidal Flame cone & Flame Pool AoE",
        commander: "Aldric",
        plan_steps: [
          { i: 0, k: "move", x: -34, y: 0, n: "Entry Corridor" },
          { i: 1, k: "pull", x: -16, y: 1, r: 5, n: "Entry Guard Pack" },
          { i: 2, k: "pull", x: -8, y: -11, r: 4.5, sk: true, n: "Optional Patrol" },
          { i: 3, k: "boss", x: 8, y: 0, r: 8, n: "Mutanus the Devourer" },
          { i: 4, k: "loot", x: 23, y: 0, n: "Cleansed Chest" },
        ],
      }) : normalizeRun({
        plan: "training_arena",
        state: killed ? "done" : "running",
        step: killed ? 3 : 2,
        steps: 4,
        leg: killed ? 3 : 2,
        kind: killed ? "loot" : "boss",
        phase: killed ? "Collect Loot" : "Boss Encounter",
        label: killed ? "Arena Chest" : "Mutanus the Devourer",
        note: "Demo encounter route — pull adds, interrupt Shadow Nova, spread on AoE",
        commander: "Aldric",
        plan_steps: [
          { i: 0, k: "pull", x: -14, y: 2, r: 5, n: "Vanguard Pull" },
          { i: 1, k: "pull", x: -11, y: -10, r: 4, sk: true, n: "Flank Patrol" },
          { i: 2, k: "boss", x: 0, y: 0, r: 8, n: "Mutanus the Devourer" },
          { i: 3, k: "loot", x: 14, y: 0, n: "Arena Chest" },
        ],
      });

      return {
        mode: "live", state: "live", demo: true, agent: "demo-party", map: 389,
        fight: { name: "Mutanus the Devourer", started_ms: wall - Math.round(t * 1000), state: killed ? "kill" : "combat" },
        run,
        units, meters, events,
        chat: [
          { t: 2, kind: "chat", text: "Pulling Mutanus — stack north, watch Tidal Flame cone" },
          ...(t >= 8 ? [{ t: 8, kind: "chat", text: "Add incoming, taunting off Lyra!" }] : []),
          ...(t >= 22 ? [{ t: 22, kind: "chat", text: "Shadow Nova kicked!" }] : []),
          ...(killed ? [{ t: 41, kind: "chat", text: "Boss down! Clean pull." }] : []),
        ],
      };
    }

    return { DURATION, frameAt };
  }

  // The horizontal speed a unit moved at between two samples, in yards a second.
  function speedOf(prev, cur, dt) {
    if (!prev || !cur || !(dt > 0)) return 0;
    const dx = cur.x - prev.x, dy = cur.y - prev.y, dz = cur.z - prev.z;
    return Math.sqrt(dx * dx + dy * dy + dz * dz) / dt;
  }

  // Which mini clip a unit plays: death, a spell, a melee swing, then walk or run by speed (Idle/Stand when still).
  // The mini's clip names are the exporter's: Stand, Walk, Run, Attack, SpellCast, Death, Dead.
  function miniClip(m, speed) {
    if (m.dead) return "Death";
    if (m.cast) return "SpellCast";
    if (/attack|swing|melee|strike/i.test(m.action || "")) return "Attack";
    if (speed > 4) return "Run";
    if (speed > 0.25) return "Walk";
    return "Stand";
  }

  // The orbit yaw that puts the camera behind a unit whose facing is a (game radians, 0 north, growing west). The
  // scene offset of the camera is (cos yaw, sin yaw) in (x, z); behind means the opposite of (cos a, -sin a).
  function thirdPersonYaw(facing) { return Math.atan2(Math.sin(facing || 0), -Math.cos(facing || 0)); }

  // The unit after id in units, wrapping; id not in the list starts at the first (step 1) or the last (step -1).
  function nextUnit(units, id, step) {
    const list = units || [];
    if (!list.length) return null;
    const s = step < 0 ? -1 : 1;
    let i = list.findIndex((u) => String(u.id) === String(id));
    if (i < 0) i = s > 0 ? -1 : 0;
    return list[(i + s + list.length) % list.length];
  }

  const api = { TILE_YARDS, TILE_GRID, MAX_TILES, SPEEDS, KINDS, CLASS_COLORS, SCHOOL_COLORS, worldPos, tileOf, tileExtent, selectTiles, sceneURL, liveURL,
    recordsURL, replayURL, assetURL, indexURL, terrainURL, placementsURL, globalPlacementsURL, modelURL, iconURL, tileKey, tileOfKey,
    miniPath, miniPaths, miniURL, castModel, castProgress, castLeftMs, speedOf, miniClip, thirdPersonYaw, nextUnit,
    tokenColor, unitClassColor, classColor, hpColor, powerColor, schoolColor, roleKind, roleColor, ringRadius, mixHex,
    normalizeIndex, normalizePlacements, availableTiles, normalizeAuras, normalizeShape, shapeParams, normalizeFight, normalizeRun, prettifyPlanName,
    markerModel, facingYaw, answerMap, fraction, interpolate, shortAngle, newTimeline, setRate, seek, playPause, advance,
    cleanText, setText, normalizeAnswer, normalizeScene, statusText, recordLabel, pollDue, formatMMSS,
    pickBoss, resolveTarget, isHostileEngaged, computeAutoFrame, isBeastName, eventKey, formatEventText, createEventStore, filterEvents, extractBoundaryEdges, extractVerticalLevels, createCastTimeline, buildFightRecap,
    normalizeMeters, createLiveInterpolator, feedStatus, createDungeonDemoScene, createDemoFeed };
  if (typeof module !== "undefined" && module.exports) module.exports = api; else root.View3DCore = api;
})(typeof self !== "undefined" ? self : this);
