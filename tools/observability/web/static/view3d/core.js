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
    pet: "#94a3b8",     // pets, totems and guardians belonging to a party member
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
    physical: "#f1f5f9", fire: "#ff6b35", frost: "#5cc8ff", arcane: "#f472b6",
    nature: "#55d078", shadow: "#a864ff", holy: "#ffe875",
  };
  const HP_STOPS = ["#ef4444", "#f5b041", "#4ade80"]; // critical -> warn -> healthy
  const ROLE_COLORS = { tank: "#60a5fa", heal: "#4ade80", dps: "#94a3b8" };
  const TOTEM_COLORS = { fire: "#ff7034", earth: "#b07b48", water: "#3b9eff", air: "#eef4fb", neutral: "#94a3b8" };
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
  // Status health thresholds (.design-spec.md): healthy green >50%, warn amber 25-50%, crit red <25%.
  function hpColor(f) {
    const v = Math.max(0, Math.min(1, +f || 0));
    if (v > 0.5) return "#4ade80";
    if (v >= 0.25) return "#f5b041";
    return "#ef4444";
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
  function vmapURL(map, bbox) {
    let u = "/api/view3d/vmap?map=" + encodeURIComponent(map);
    if (Array.isArray(bbox) && bbox.length >= 4) u += "&bbox=" + bbox.slice(0, 4).map((v) => (+v || 0).toFixed(1)).join(",");
    return u;
  }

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
    return writeShapeParams({}, unit, s, unit);
  }

  // Marker shapes are already normalized. Only unit-relative shapes move with the rendered footprint.
  function writeShapeParams(out, unit, s, feet) {
    out.k = s.k;
    out.x = feet.x || 0;
    out.z = feet.z || 0;
    if (s.k === "circle") {
      if (s.x != null && s.y != null) {
        out.x = s.x;
        out.z = -s.y;
      }
      out.yaw = 0;
      out.length = out.radius = s.r;
      out.width = s.r * 2;
      out.angleRad = Math.PI * 2;
    } else if (s.k === "line" && s.seg) {
      out.x = s.seg[0];
      out.z = -s.seg[1];
      const dx = s.seg[2] - out.x, dz = -s.seg[3] - out.z;
      out.length = Math.hypot(dx, dz) || s.l;
      out.yaw = Math.atan2(-dz, dx);
      out.width = s.w;
      out.angleRad = 0;
    } else {
      const baseYaw = unit.dirX != null && unit.dirZ != null ? facingYaw(unit.dirX, unit.dirZ) : (unit.facing || 0);
      out.yaw = s.k === "back-cone" ? baseYaw + Math.PI : baseYaw;
      out.length = s.l;
      out.width = s.w;
      out.angleRad = s.a * RAD;
    }
    return out;
  }

  // One marker of a frame in the scene's coordinates, coloured by kind, with its facing as a unit vector.
  function markerModel(units) {
    return (units || []).filter(Boolean).map((u) => {
      const p = worldPos(+u.x || 0, +u.y || 0, +u.z || 0);
      const a = +u.facing || 0;
      const bodyShape = typeof u.shape === "string"
        ? cleanText(u.shape, 24).toLowerCase()
        : (u.body_shape
          ? cleanText(u.body_shape, 24).toLowerCase()
          : (u.shape && typeof u.shape === "object" && typeof u.shape.body === "string"
            ? cleanText(u.shape.body, 24).toLowerCase()
            : ""));
      const rawReach = u.combat_reach != null ? u.combat_reach : (u.reach != null ? u.reach : (u.shape && typeof u.shape === "object" ? u.shape.combat_reach : null));
      const rawBound = u.bounding_radius != null ? u.bounding_radius
        : (u.radius != null ? u.radius
          : (u.footprint != null ? u.footprint
            : (u.shape && typeof u.shape === "object" ? (u.shape.bounding_radius != null ? u.shape.bounding_radius : u.shape.footprint) : null)));
      const rawScale = u.scale != null ? u.scale : (u.size != null ? u.size : (u.shape && typeof u.shape === "object" ? u.shape.scale : null));
      return {
        id: String(u.id || ""), name: u.name || "?", kind: KINDS[u.kind] ? u.kind : "neutral", color: KINDS[u.kind] || KINDS.neutral,
        class: u.class || "", token: tokenColor(u.kind, u.class), role: u.role || "",
        role_kind: (u.kind === "agent" && !cleanText(u.role || "", 16)) ? "" : roleKind(u.role, u.class), rank: cleanText(u.rank || "", 16).toLowerCase(),
        owner: u.owner ? String(u.owner) : "",
        summon: cleanText(u.summon || (u.kind === "pet" ? "pet" : ""), 16).toLowerCase(),
        body_shape: bodyShape,
        creature_type: cleanText(u.creature_type || u.type || "", 24).toLowerCase(),
        combat_reach: numberOrNull(rawReach),
        bounding_radius: numberOrNull(rawBound),
        unit_scale: numberOrNull(rawScale),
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
        body_shape: u.body_shape || o.body_shape || "",
        creature_type: u.creature_type || o.creature_type || "",
        combat_reach: u.combat_reach != null ? u.combat_reach : (o.combat_reach != null ? o.combat_reach : null),
        bounding_radius: u.bounding_radius != null ? u.bounding_radius : (o.bounding_radius != null ? o.bounding_radius : null),
        scale: u.scale != null ? u.scale : (o.scale != null ? o.scale : null),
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
      state: ["combat", "wipe", "kill", "idle", "ended"].includes(st) ? st : "combat",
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
      const z = numberOrNull(s.z ?? s.wy ?? s.height);
      const wp = worldPos(x, y, z);
      planSteps.push({
        i: s.i != null ? (Math.trunc(+s.i) || 0) : idx,
        k: cleanText(s.k || "move", 24).toLowerCase(),
        x, y, z, wx: wp.x, wy: wp.y, wz: wp.z,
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
      state: ["running", "paused", "done", "stopped"].includes(st) ? st : "running",
      step: Math.max(0, Math.trunc(+raw.step) || 0),
      steps: Math.max(planSteps.length, Math.trunc(+raw.steps) || 0),
      leg: typeof raw.leg === "string" ? cleanText(raw.leg, 96) : Math.max(0, Math.trunc(+raw.leg) || 0),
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
      reason: a.reason || "", agent: a.agent || "", map: numberOrNull(a.map), at: a.at || "", age_ms: numberOrNull(a.age_ms),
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
  // Accepts either raw unit fields or an already-normalized cast object passed via fallback argument.
  function castModel(c, text) {
    if (!c && !text) return null;
    if ((!c || typeof c !== "object") && text && typeof text === "object") {
      c = text;
      text = "";
    }
    c = c && typeof c === "object" ? c : {};
    const id = Math.trunc(+c.id) || 0;
    const rawName = c.name ? String(c.name) : (typeof text === "string" ? text : "");
    const total = Math.max(0, Math.trunc(c.total_ms != null ? +c.total_ms : +c.total) || 0);
    const rawLeft = c.left_ms != null ? +c.left_ms : +c.left;
    const left = Math.max(0, Math.min(total || Infinity, Math.trunc(rawLeft) || 0));
    return {
      id, name: rawName || "Casting", left, total, target: c.target ? String(c.target) : "",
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
  // Engaged enemies always beat idle ones; an idle boss never owns the bar while another pack is engaged.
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

    const elites = hostiles.filter((u) => String(u.rank || "").toLowerCase() === "elite");
    const engagedElites = elites.filter((u) => !u.dead && engaged.has(String(u.id)) && dist(u) <= 45);
    if (engagedElites.length) return pickFrom(engagedElites);

    const engagedAny = hostiles.filter((u) => !u.dead && engaged.has(String(u.id)) && dist(u) <= 40);
    if (engagedAny.length) return pickFrom(engagedAny);

    const tank = party.find((u) => roleKind(u.role, u.class) === "tank") || party.find((u) => u.kind === "agent") || party[0];
    const tankTgt = tank ? resolveTarget(tank, list, byId) : null;
    if (tankTgt && tankTgt.kind === "hostile" && !tankTgt.dead) return tankTgt;

    const anyEngaged = engaged.size > 0;
    if (!anyEngaged) {
      const idleBoss = bosses.filter((u) => !u.dead && dist(u) <= 35);
      if (idleBoss.length) return pickFrom(idleBoss);
    }
    return null;
  }

  // Compute auto-frame bounding box & camera radius [18, 40] yd centered on active combat cluster.
  // Excludes separated off-level observer agents or distant stragglers so the fight remains centered.
  function computeAutoFrame(sceneUnits, offsetFn, opts) {
    const list = Array.isArray(sceneUnits) ? sceneUnits : [];
    const mode = opts && opts.mode === "party" ? "party" : "fight";
    const allParty = list.filter((u) => u && (u.kind === "agent" || u.kind === "party"));
    if (!allParty.length) return null;
    const off = typeof offsetFn === "function" ? offsetFn : () => ({ x: 0, z: 0 });
    const pureParty = allParty.filter((u) => u.kind === "party");
    let party = allParty;
    if (pureParty.length > 0 && allParty.length > pureParty.length) {
      let spx = 0, spz = 0;
      const pys = [];
      for (const u of pureParty) {
        const o = off(u);
        spx += (+u.x || 0) + (o ? o.x : 0);
        spz += (+u.z || 0) + (o ? o.z : 0);
        pys.push(+u.y || 0);
      }
      spx /= pureParty.length;
      spz /= pureParty.length;
      pys.sort((a, b) => a - b);
      const medPy = pys[Math.floor(pys.length * 0.5)];
      const filtered = allParty.filter((u) => {
        if (u.kind !== "agent") return true;
        const o = off(u);
        const ux = (+u.x || 0) + (o ? o.x : 0), uz = (+u.z || 0) + (o ? o.z : 0);
        return Math.abs((+u.y || 0) - medPy) <= 8 && Math.hypot(ux - spx, uz - spz) <= 38;
      });
      if (filtered.length) party = filtered;
    }

    const byId = new Map(list.filter((u) => u && u.id != null).map((u) => [String(u.id), u]));
    const partyIds = new Set(party.map((u) => String(u.id)));
    const partyTargets = new Set();
    for (const p of party) {
      const t = resolveTarget(p, list, byId);
      if (t) partyTargets.add(String(t.id));
    }

    // Weight center toward actively fighting party members (casting/injured/targeting hostiles) when spread across floors.
    const activeParty = party.filter((u) => {
      if (u.dead) return false;
      if (u.cast || u.cast_info) return true;
      if (+u.max_hp > 0 && +u.hp < +u.max_hp) return true;
      const t = resolveTarget(u, list, byId);
      return !!(t && t.kind === "hostile");
    });
    const coreParty = activeParty.length >= 2 ? activeParty : party;

    let px = 0, py = 0, pz = 0;
    const partyYs = [];
    for (const u of coreParty) {
      const o = off(u);
      px += (+u.x || 0) + (o ? o.x : 0);
      py += (+u.y || 0);
      pz += (+u.z || 0) + (o ? o.z : 0);
      partyYs.push(+u.y || 0);
    }
    px /= coreParty.length; py /= coreParty.length; pz /= coreParty.length;
    partyYs.sort((a, b) => a - b);
    const partyMedY = partyYs[Math.floor(partyYs.length * 0.5)];

    const sameWingParty = party.filter((u) => {
      const o = off(u);
      const ux = (+u.x || 0) + (o ? o.x : 0), uz = (+u.z || 0) + (o ? o.z : 0);
      return Math.abs((+u.y || 0) - partyMedY) <= 8 && Math.hypot(ux - px, uz - pz) <= 34;
    });
    const framed = (sameWingParty.length ? sameWingParty : coreParty).slice();

    let anyEngaged = false;
    let oocBossFramed = false;
    if (mode === "fight") {
      const boss = pickBoss(list);
      const bossEng = !!(boss && !boss.dead && isHostileEngaged(boss, list, byId, partyIds, partyTargets));
      const framedIds = new Set(framed.map((u) => String(u.id)));
      for (const u of list) {
        if (!u || u.kind !== "hostile" || u.dead) continue;
        const o = off(u);
        const ux = (+u.x || 0) + (o ? o.x : 0), uz = (+u.z || 0) + (o ? o.z : 0);
        const d = Math.hypot(ux - px, uz - pz);
        const dy = Math.abs((+u.y || 0) - partyMedY);
        const eng = isHostileEngaged(u, list, byId, partyIds, partyTargets);
        if (eng) anyEngaged = true;
        const keepBoss = bossEng && boss && String(u.id) === String(boss.id) && d <= 42 && dy <= 10;
        if (keepBoss || (eng && d <= 28 && dy <= 8) || (d <= 16 && dy <= 6)) {
          if (!framedIds.has(String(u.id))) { framed.push(u); framedIds.add(String(u.id)); }
        }
      }
      // Out of combat: frame the party plus the nearest living boss (else elite) within ~60 yd on the same floor
      // so solo/idle views show the boss/encounter ahead instead of hugging the single party unit.
      if (!anyEngaged) {
        let bestBoss = null, bestBossD = Infinity;
        let bestElite = null, bestEliteD = Infinity;
        for (const u of list) {
          if (!u || u.kind !== "hostile" || u.dead) continue;
          const rk = String(u.rank || "").toLowerCase();
          if (rk !== "boss" && rk !== "elite") continue;
          const o = off(u);
          const ux = (+u.x || 0) + (o ? o.x : 0), uz = (+u.z || 0) + (o ? o.z : 0);
          const d = Math.hypot(ux - px, uz - pz);
          const dy = Math.abs((+u.y || 0) - partyMedY);
          if (d > 60 || dy > 14) continue;
          if (rk === "boss" && d < bestBossD) { bestBossD = d; bestBoss = u; }
          else if (rk === "elite" && d < bestEliteD) { bestEliteD = d; bestElite = u; }
        }
        const anchorEnemy = bestBoss || bestElite;
        if (anchorEnemy) {
          oocBossFramed = true;
          if (!framedIds.has(String(anchorEnemy.id))) {
            framed.push(anchorEnemy);
            framedIds.add(String(anchorEnemy.id));
          }
        }
      }
    }

    let minX = Infinity, maxX = -Infinity, minY = Infinity, maxY = -Infinity, minZ = Infinity, maxZ = -Infinity;
    const framedYs = [];
    for (const u of framed) {
      const o = off(u);
      const ux = (+u.x || 0) + (o ? o.x : 0), uy = (+u.y || 0), uz = (+u.z || 0) + (o ? o.z : 0);
      const spec = u.kind === "hostile" ? creatureScaleSpec(u) : null;
      const pad = spec && spec.isGiant ? Math.max(2.0, spec.ringRadius + 1.5) : 0;
      if (ux - pad < minX) minX = ux - pad;
      if (ux + pad > maxX) maxX = ux + pad;
      if (uy < minY) minY = uy;
      if (uy > maxY) maxY = uy;
      if (uz - pad < minZ) minZ = uz - pad;
      if (uz + pad > maxZ) maxZ = uz + pad;
      framedYs.push(uy);
    }
    framedYs.sort((a, b) => a - b);
    const floorY = partyYs.length ? partyMedY : framedYs[Math.floor(framedYs.length * 0.5)];

    const cx = (minX + maxX) * 0.5;
    const cz = (minZ + maxZ) * 0.5;
    const cy = (minY + maxY) * 0.5 + 1.2;
    const halfX = (maxX - minX) * 0.5 + 2.0;
    const halfZ = (maxZ - minZ) * 0.5 + 2.0;
    const halfY = (maxY - minY) * 0.5 + 1.2;
    const halfExtent = Math.max(5.5, halfX, halfZ);
    const maxReach = Math.max(halfX, halfZ, halfY);
    const maxRadius = oocBossFramed ? 56 : 40;
    const radius = Math.max(18, Math.min(maxRadius, maxReach * 1.48 + 4));
    return {
      focus: { x: cx, y: cy, z: cz },
      radius,
      halfExtent,
      minY,
      maxY,
      floorY,
      count: framed.length,
      partyCenter: { x: px, y: py, z: pz },
    };
  }

  function isBeastName(name) {
    return /\b(worg|wolf|wolves|hound|dog|bat|spider|bear|rat|boar|cat|tiger|lion|panther|scorpid|crab|crocolisk|raptor|hyena|crawler|stag)\b/i.test(String(name || ""));
  }

  const DRAGON_BOSS_RE = /\b(onyxia|nefarian|vaelastrasz|chromaggus|broodlord|ebonroc|firemaw|flamegor|azuregos|emeriss|lethon|taerar|ysondre|eranikus|morphaz|hazzas|dreamscythe|weaver|sapphiron|sindragosa|malygos|sartharion|halion|kalecgos|felmyst|nightbane|netherspite|razorgore|gyth|drakkisath)\b/i;
  const DRAGON_WORD_RE = /\b(dragon|drake|wyrm|wyrmkin|drakonid|dragonspawn|proto-?drake)\b/i;
  const WHELP_WORD_RE = /\bwhelp(ling)?s?\b/i;
  const GIANT_BOSS_TABLE = [
    // Raid dragons: real footprint ~10-15 yd across (ringRadius ~5.6-6.8 yd)
    { re: /\b(onyxia|nefarian|vaelastrasz|chromaggus|sapphiron|sindragosa|malygos|sartharion|halion|azuregos|emeriss|lethon|taerar|ysondre)\b/i, archetype: "dragon", scale: 4.1, ringRadius: 6.2 },
    { re: /\b(ebonroc|firemaw|flamegor|eranikus|nightbane|netherspite|felmyst|kalecgos|razorgore|gyth|drakkisath|morphaz|hazzas|dreamscythe|weaver)\b/i, archetype: "dragon", scale: 3.2, ringRadius: 4.4 },
    { re: /\bbroodlord\b/i, archetype: "dragon", scale: 2.8, ringRadius: 3.6 },
    // Colossal elementals & eldritch raid titans
    { re: /\b(ragnaros|supremus|ouro|c'?thun)\b/i, archetype: "elemental", scale: 4.8, ringRadius: 6.2 },
    // Giant raid bosses (Molten Core, Naxx, AQ, TBC)
    { re: /\b(baron\s+geddon|geddon|garr)\b/i, archetype: "elemental", scale: 3.4, ringRadius: 4.2 },
    { re: /\b(gehennas|lucifron|shazzrah|sulfuron|majordomo|golemagg|gruul|magtheridon|patchwerk|thaddius|grobbulus|ossirian)\b/i, archetype: "giant", scale: 3.4, ringRadius: 4.2 },
    { re: /\b(magmadar|gluth|maexxna|anub'?rekhan|princess\s+huhuran|huhuran|kurinnaxx|ayamiss|buru)\b/i, archetype: "quadruped", scale: 3.4, ringRadius: 4.4 },
    // Non-boss giants / core hounds / molten destroyers
    { re: /\b(molten\s+giant|mountain\s+giant|sea\s+giant|stone\s+giant|flesh\s+giant|flesh\s+golem|anubisath|obsidian\s+eradicator)\b/i, archetype: "giant", scale: 2.5, ringRadius: 2.9 },
    { re: /\b(molten\s+destroyer|lava\s+surger|lava\s+annihilator|lava\s+elemental|firesworn)\b/i, archetype: "elemental", scale: 2.4, ringRadius: 2.8 },
    { re: /\b(core\s+hound|ancient\s+core\s+hound)\b/i, archetype: "quadruped", scale: 2.3, ringRadius: 2.7 },
  ];

  function creatureArchetype(unit) {
    if (!unit) return "humanoid";
    const nm = String(unit.name || "");
    const bs = cleanText(typeof unit.shape === "string" ? unit.shape : (unit.body_shape || ""), 24).toLowerCase();
    if (bs === "whelp") return "whelp";
    if (bs === "dragon" || bs === "drake" || bs === "wyrm" || bs === "dragonkin") return "dragon";
    if (bs === "giant" || bs === "colossus" || bs === "golem") return "giant";
    if (bs === "elemental") return "elemental";
    if (bs === "beast" || bs === "quadruped") return "quadruped";
    if (bs === "undead") return "undead";
    if (bs === "humanoid") return "humanoid";

    const ct = String(unit.creature_type || unit.type || "").toLowerCase();
    const isTrigger = /\btrigger\b/i.test(nm);
    if (!isTrigger) {
      if (WHELP_WORD_RE.test(nm)) return "whelp";
      if (ct === "dragonkin" || ct === "dragon" || DRAGON_BOSS_RE.test(nm) || DRAGON_WORD_RE.test(nm)) return "dragon";
      for (let i = 0; i < GIANT_BOSS_TABLE.length; i++) {
        if (GIANT_BOSS_TABLE[i].re.test(nm)) return GIANT_BOSS_TABLE[i].archetype;
      }
      if (ct === "giant" || /\b(giant|colossus|golem|behemoth|titan|ettin)\b/i.test(nm)) return "giant";
    }
    if (ct === "beast" || isBeastName(nm)) return "quadruped";
    if (ct === "undead" || /\b(ghoul|skeleton|skeletal|zombie|wraith|banshee|lich|shade|geist|risen|boneless|haunt|specter|spectre|death|reanimated|plague|bone|tormented|wailing|slavering|arugal|silverlaine)\b/i.test(nm)) return "undead";
    if (ct === "elemental" || /\b(ragnaros|geddon|garr|elemental|voidwalker|infernal|wisp|flame|ember|frost|water|earth|air|storm|tempest|spark|slime|ooze|mutanus|devourer)\b/i.test(nm)) return "elemental";
    return "humanoid";
  }

  // Real-footprint scale & ring radius for creatures/bosses: prefers frame combat_reach / bounding_radius / scale
  // when supplied, else iconic giant/dragon table, while keeping humanoid bosses at the standard 1.6x look.
  function creatureScaleSpec(unit) {
    const isBoss = !!(unit && String(unit.rank || "").toLowerCase() === "boss");
    const isElite = !!(unit && String(unit.rank || "").toLowerCase() === "elite");
    const arch = creatureArchetype(unit);
    const nm = String((unit && unit.name) || "");
    const isTrigger = /\btrigger\b/i.test(nm);

    let scale = isBoss ? 1.6 : (isElite ? 1.18 : 1.0);
    let rRad = ringRadius(1.15 * scale);
    let isGiant = false;

    if (arch === "whelp") {
      scale = 0.62;
      rRad = 0.65;
    } else if (!isTrigger) {
      let matched = null;
      for (let i = 0; i < GIANT_BOSS_TABLE.length; i++) {
        if (GIANT_BOSS_TABLE[i].re.test(nm)) { matched = GIANT_BOSS_TABLE[i]; break; }
      }
      if (matched) {
        scale = matched.scale;
        rRad = matched.ringRadius;
        isGiant = rRad >= 2.2;
      } else if (arch === "dragon") {
        scale = isBoss ? 3.8 : (isElite ? 1.95 : 1.45);
        rRad = isBoss ? 5.2 : (isElite ? 2.5 : 1.8);
        isGiant = rRad >= 2.2;
      } else if (arch === "giant") {
        scale = isBoss ? 3.2 : (isElite ? 2.2 : 1.75);
        rRad = isBoss ? 4.0 : (isElite ? 2.6 : 2.0);
        isGiant = rRad >= 2.2;
      }
    }

    // Frame-supplied footprint overrides (bounding_radius / combat_reach / explicit unit_scale).
    const br = unit ? numberOrNull(unit.bounding_radius != null ? unit.bounding_radius : unit.radius) : null;
    const cr = unit ? numberOrNull(unit.combat_reach != null ? unit.combat_reach : unit.reach) : null;
    const us = unit ? numberOrNull(unit.unit_scale != null ? unit.unit_scale : unit.scale) : null;
    if (br != null && br > 1.5 && !isTrigger) {
      rRad = Math.max(1.2, Math.min(9.5, br));
      const baseScale = arch === "dragon" ? rRad * 0.74 : rRad * 0.80;
      scale = Math.max(1.4, Math.min(6.0, baseScale));
      isGiant = rRad >= 2.2;
    } else if (cr != null && cr > 3.5 && !isTrigger) {
      rRad = Math.max(1.4, Math.min(9.0, cr * 0.55));
      const baseScale = arch === "dragon" ? rRad * 0.74 : rRad * 0.80;
      scale = Math.max(1.4, Math.min(6.0, baseScale));
      isGiant = rRad >= 2.2;
    } else if (us != null && us > 1.6 && !isTrigger) {
      scale = Math.max(1.2, Math.min(6.0, us));
      rRad = Math.max(rRad, Math.min(9.0, scale * 1.25));
      isGiant = rRad >= 2.2;
    }

    return {
      archetype: arch,
      scale,
      ringRadius: rRad,
      isGiant,
      isDragon: arch === "dragon" || arch === "whelp",
      isWhelp: arch === "whelp",
    };
  }

  // Hostile world-label visibility rule: bosses and elites/rares always get a world label (decluttered by
  // planWorldLabels), while normal trash only shows on hover/selection or when engaged.
  function shouldShowHostilePlate(unit, opts) {
    if (!unit || unit.kind !== "hostile" || unit.dead) return false;
    opts = opts || {};
    const dist = opts.dist != null ? +opts.dist : 0;
    const rk = String(unit.rank || "").toLowerCase();
    const isBoss = rk === "boss";
    const isElite = rk === "elite" || rk === "rare";
    const maxDist = isBoss ? 140 : 95;
    if (dist >= maxDist) return false;
    if (opts.hoveredOrSelected || opts.engaged) return true;
    return isBoss || isElite;
  }

  // Classify decoded vmap WMO geometry as natural "cave" vs architectural "masonry" from surface normal distribution:
  // caves have predominantly organic tilted/sloped surfaces with isotropic wall azimuths, whereas masonry dungeons
  // have flat floors/ceilings, plumb walls, and strong 90-degree wall-axis clustering.
  function classifyVmapTerrain(dec) {
    const insts = dec && Array.isArray(dec.instances) ? dec.instances : [];
    let total = 0, flatFloor = 0, tiltedFloor = 0, flatCeil = 0, otherCeil = 0, plumbWall = 0, angledWall = 0, slope = 0;
    let wallAzTotal = 0;
    const azBins = new Uint32Array(36);
    const HALF_PI = Math.PI * 0.5;
    for (let ii = 0; ii < insts.length; ii++) {
      const inst = insts[ii];
      if (!inst || inst.kind !== "wmo" || !inst.positions || !inst.indices) continue;
      const pos = inst.positions, idx = inst.indices;
      const triCount = Math.floor(idx.length / 3);
      const step = Math.max(1, Math.floor(triCount / 12000));
      for (let t = 0; t < triCount; t += step) {
        const i0 = idx[t * 3] * 3, i1 = idx[t * 3 + 1] * 3, i2 = idx[t * 3 + 2] * 3;
        const ux = pos[i1] - pos[i0], uy = pos[i1 + 1] - pos[i0 + 1], uz = pos[i1 + 2] - pos[i0 + 2];
        const vx = pos[i2] - pos[i0], vy = pos[i2 + 1] - pos[i0 + 1], vz = pos[i2 + 2] - pos[i0 + 2];
        const nx = uy * vz - uz * vy;
        const ny = uz * vx - ux * vz;
        const nz = ux * vy - uy * vx;
        const l = Math.hypot(nx, ny, nz);
        if (l < 1e-6) continue;
        const nny = ny / l;
        const absNy = Math.abs(nny);
        total++;
        if (nny >= 0.985) flatFloor++;
        else if (nny >= 0.65) tiltedFloor++;
        else if (nny <= -0.985) flatCeil++;
        else if (nny <= -0.65) otherCeil++;
        else if (absNy < 0.05) plumbWall++;
        else if (absNy < 0.25) angledWall++;
        else slope++;
        if (absNy < 0.65) {
          let ang = Math.atan2(nz / l, nx / l) % HALF_PI;
          if (ang < 0) ang += HALF_PI;
          const b = Math.min(35, Math.floor((ang / HALF_PI) * 36));
          azBins[b]++;
          wallAzTotal++;
        }
      }
    }
    if (total < 40) {
      return { style: "masonry", isCave: false, organicRatio: 0, plumbWallRatio: 0, azTop3: 0, sampled: total };
    }
    let m1 = 0, m2 = 0, m3 = 0;
    for (let b = 0; b < 36; b++) {
      const v = azBins[b];
      if (v >= m1) { m3 = m2; m2 = m1; m1 = v; }
      else if (v >= m2) { m3 = m2; m2 = v; }
      else if (v > m3) { m3 = v; }
    }
    const organicRatio = (tiltedFloor + slope + angledWall + otherCeil) / total;
    const plumbWallRatio = plumbWall / total;
    const azTop3 = wallAzTotal > 0 ? (m1 + m2 + m3) / wallAzTotal : 0;
    const isCave = organicRatio >= 0.64 && plumbWallRatio <= 0.18 && azTop3 <= 0.44;
    return {
      style: isCave ? "cave" : "masonry",
      isCave,
      organicRatio,
      plumbWallRatio,
      azTop3,
      sampled: total,
    };
  }

  // Extract overall walkable elevation bounds and distinct floor/ledge levels from vmap WMO geometry and/or navmesh tiles.
  // Optional opts { focusX, focusZ, radius } scopes sampling to the local dungeon wing (falling back to whole-map if sparse).
  function extractElevationInfo(vmapDec, navScene, opts) {
    opts = opts || {};
    const hasLocal = Number.isFinite(+opts.focusX) && Number.isFinite(+opts.focusZ) && Number.isFinite(+opts.radius) && +opts.radius > 0;
    const fx = hasLocal ? +opts.focusX : 0;
    const fz = hasLocal ? +opts.focusZ : 0;
    const r2 = hasLocal ? (+opts.radius) * (+opts.radius) : Infinity;

    const collect = (useLocal) => {
      let minY = Infinity, maxY = -Infinity, samples = 0;
      const binCounts = new Map();
      const addSampleY = (y, weight) => {
        if (!Number.isFinite(y)) return;
        if (y < minY) minY = y;
        if (y > maxY) maxY = y;
        const b = Math.round(y);
        binCounts.set(b, (binCounts.get(b) || 0) + (weight || 1));
        samples++;
      };

      if (navScene && Array.isArray(navScene.tiles)) {
        for (let ti = 0; ti < navScene.tiles.length; ti++) {
          const t = navScene.tiles[ti];
          if (!t || t.missing || !(Array.isArray(t.vertices) || ArrayBuffer.isView(t.vertices)) || !t.vertices.length) continue;
          const v = t.vertices;
          const step = Math.max(1, Math.floor((v.length / 3) / (useLocal ? 12000 : 4000)));
          for (let i = 0; i + 2 < v.length; i += 3 * step) {
            if (useLocal) {
              const dx = (+v[i] || 0) - fx;
              const dz = (-(+v[i + 1] || 0)) - fz;
              if (dx * dx + dz * dz > r2) continue;
            }
            addSampleY(+v[i + 2], 2);
          }
        }
      }

      if (vmapDec && Array.isArray(vmapDec.instances)) {
        for (let ii = 0; ii < vmapDec.instances.length; ii++) {
          const inst = vmapDec.instances[ii];
          if (!inst || inst.kind !== "wmo" || !inst.positions || !inst.indices) continue;
          const pos = inst.positions, idx = inst.indices;
          const triCount = Math.floor(idx.length / 3);
          const step = Math.max(1, Math.floor(triCount / (useLocal ? 24000 : 8000)));
          for (let t = 0; t < triCount; t += step) {
            const i0 = idx[t * 3] * 3, i1 = idx[t * 3 + 1] * 3, i2 = idx[t * 3 + 2] * 3;
            if (useLocal) {
              const cx = (pos[i0] + pos[i1] + pos[i2]) / 3;
              const cz = (pos[i0 + 2] + pos[i1 + 2] + pos[i2 + 2]) / 3;
              const dx = cx - fx, dz = cz - fz;
              if (dx * dx + dz * dz > r2) continue;
            }
            const ux = pos[i1] - pos[i0], uy = pos[i1 + 1] - pos[i0 + 1], uz = pos[i1 + 2] - pos[i0 + 2];
            const vx = pos[i2] - pos[i0], vy = pos[i2 + 1] - pos[i0 + 1], vz = pos[i2 + 2] - pos[i0 + 2];
            const nx = uy * vz - uz * vy;
            const ny = uz * vx - ux * vz;
            const nz = ux * vy - uy * vx;
            const l = Math.hypot(nx, ny, nz);
            if (l < 1e-6 || ny / l < 0.62) continue;
            const cy = (pos[i0 + 1] + pos[i1 + 1] + pos[i2 + 1]) / 3;
            addSampleY(cy, 1);
          }
        }
      }
      return { minY, maxY, binCounts, samples };
    };

    let res = hasLocal ? collect(true) : collect(false);
    if (hasLocal && res.samples < 20) res = collect(false);
    const { minY, maxY, binCounts } = res;

    if (!Number.isFinite(minY) || !Number.isFinite(maxY)) {
      return { minY: 0, maxY: 0, levels: [] };
    }

    // Find significant local height peaks separated by at least 3.0 yd (floors, galleries, raised platforms, shelves).
    const sortedBins = Array.from(binCounts.entries()).sort((a, b) => b[1] - a[1]);
    const totalW = sortedBins.reduce((s, e) => s + e[1], 0) || 1;
    const minSep = hasLocal ? 3.0 : 3.5;
    const minFrac = hasLocal ? 0.025 : 0.035;
    const peaks = [];
    for (let i = 0; i < sortedBins.length && peaks.length < 8; i++) {
      const [by, bw] = sortedBins[i];
      if (peaks.length > 0 && bw < totalW * minFrac) continue;
      if (peaks.some((p) => Math.abs(p.y - by) < minSep)) continue;
      // Compute weighted mean around peak +-1 yd
      let wSum = 0, ySum = 0;
      for (let d = -1; d <= 1; d++) {
        const c = binCounts.get(by + d) || 0;
        wSum += c; ySum += c * (by + d);
      }
      const meanY = Math.round((wSum > 0 ? ySum / wSum : by) * 2) / 2;
      peaks.push({ y: meanY, weight: wSum });
    }
    peaks.sort((a, b) => a.y - b.y);
    const levels = peaks.map((p, idx) => ({
      index: idx,
      label: "L" + (idx + 1),
      y: p.y,
      minY: p.y - 1.75,
      maxY: p.y + 1.75,
    }));
    return {
      minY: Math.floor(minY * 2) / 2,
      maxY: Math.ceil(maxY * 2) / 2,
      levels,
    };
  }

  // Adaptive automatic dollhouse cut height: keeps tall cave walls visible below the cavern roof, and lifts the
  // masonry cut plane in vaulted halls when nearby elevated balconies/daises hold units below the overhead ceiling
  // so balcony floors are not sliced off into dark voids.
  function computeAutoCutHeight(opts) {
    opts = opts || {};
    const baseCut = Math.max(2, Math.min(15, +opts.baseCut || 4.5));
    const isCave = !!opts.isCave;
    const ceilClearance = opts.ceilClearance != null && Number.isFinite(+opts.ceilClearance) ? +opts.ceilClearance : null;
    const maxUnitDeltaY = opts.maxUnitDeltaY != null && Number.isFinite(+opts.maxUnitDeltaY) ? +opts.maxUnitDeltaY : 0;
    if (isCave) {
      const want = ceilClearance != null ? Math.max(4.5, Math.min(11.5, ceilClearance - 1.8)) : 11.5;
      return Math.round(want * 2) / 2;
    }
    if (maxUnitDeltaY > baseCut - 0.5 && maxUnitDeltaY <= 9.0) {
      const needed = Math.min(10.5, maxUnitDeltaY + 2.0);
      const safeMax = ceilClearance != null ? Math.max(baseCut, ceilClearance - 1.8) : 10.5;
      const want = Math.max(baseCut, Math.min(needed, safeMax));
      return Math.round(want * 2) / 2;
    }
    return Math.round(baseCut * 2) / 2;
  }

  // Step elevation up (dir > 0) or down (dir < 0): snaps to the next detected level if within reach,
  // otherwise steps smoothly by fallbackStep yards clamped to the map's vertical bounds.
  function stepElevation(currentY, info, dir, fallbackStep) {
    const step = Math.max(1, +fallbackStep || 4);
    const cur = Number.isFinite(+currentY) ? +currentY : 0;
    const d = dir >= 0 ? 1 : -1;
    const levels = info && Array.isArray(info.levels) ? info.levels : [];
    const lo = info && Number.isFinite(info.minY) ? info.minY - 2 : cur - 40;
    const hi = info && Number.isFinite(info.maxY) ? info.maxY + 4 : cur + 40;

    if (levels.length >= 2) {
      if (d > 0) {
        for (let i = 0; i < levels.length; i++) {
          if (levels[i].y > cur + 1.5) return Math.max(lo, Math.min(hi, levels[i].y));
        }
      } else {
        for (let i = levels.length - 1; i >= 0; i--) {
          if (levels[i].y < cur - 1.5) return Math.max(lo, Math.min(hi, levels[i].y));
        }
      }
    }
    const next = Math.round((cur + d * step) * 2) / 2;
    return Math.max(lo, Math.min(hi, next));
  }

  function formatElevationLabel(mode, y, levels) {
    const val = Number.isFinite(+y) ? Math.round(+y * 2) / 2 : 0;
    const lvls = Array.isArray(levels) ? levels : [];
    const fmtRel = (rel) => {
      const r = Math.round(rel * 2) / 2;
      const sign = r > 0 ? "+" : "";
      return sign + (Number.isInteger(r) ? String(r) : r.toFixed(1)) + " yd";
    };
    if (lvls.length >= 2) {
      let bestIdx = -1, bestD = Infinity;
      for (let i = 0; i < lvls.length; i++) {
        const dd = Math.abs(lvls[i].y - val);
        if (dd < bestD) { bestD = dd; bestIdx = i; }
      }
      if (bestIdx >= 0 && bestD <= 2.2) {
        return "Floor " + (bestIdx + 1) + " / " + lvls.length;
      }
      return fmtRel(val - lvls[0].y);
    }
    if (lvls.length === 1) {
      const rel = val - lvls[0].y;
      if (Math.abs(rel) < 0.75) return "Floor 1";
      return fmtRel(rel);
    }
    return mode === "auto" ? "Floor 1" : fmtRel(val);
  }

  function isTotemUnit(unit) {
    if (!unit || unit.kind !== "pet") return false;
    return String(unit.summon || "").toLowerCase() === "totem" || /\btotem\b/i.test(String(unit.name || ""));
  }

  function totemElement(name) {
    const s = String(name || "").toLowerCase();
    if (/fire\s*resistance/.test(s)) return "water";
    if (/frost\s*resistance/.test(s)) return "fire";
    if (/nature\s*resistance/.test(s)) return "air";
    if (/fire|searing|magma|flametongue|flame|nova|ember|inferno|wrath\b(?!.*air)/.test(s)) return "fire";
    if (/earth|stone|strength|tremor|claw|skin|bind/.test(s)) return "earth";
    if (/water|mana|healing|disease|poison|cleansing|spring|tide|stream/.test(s)) return "water";
    if (/air|wind|grace|grounding|sentry|tranquil|wrath\s*of\s*air/.test(s)) return "air";
    return "neutral";
  }

  function totemColor(name) {
    return TOTEM_COLORS[totemElement(name)] || TOTEM_COLORS.neutral;
  }

  function summonSilhouette(unit, ownerUnit) {
    if (!unit) return "guardian";
    if (isTotemUnit(unit)) return "totem";
    const nm = String(unit.name || "");
    if (/\b(imp|fire\s*imp|blood\s*imp)\b/i.test(nm)) return "imp";
    if (/(voidwalker|void\s*walker|voidlord|torghast|shadowguard)/i.test(nm)) return "voidwalker";
    if (/(succubus|shivarra|sayyad)/i.test(nm)) return "succubus";
    if (/(felhunter|felhound|fel\s*hound|doomhound)/i.test(nm)) return "felhunter";
    if (/(water\s*elemental|frost\s*elemental|ice\s*elemental)/i.test(nm)) return "water_elemental";
    if (/\b(treant|treants|ancient|sapling|ent)\b|force\s*of\s*nature/i.test(nm)) return "treant";
    if (/\b(wolf|wolves|worg|hound|dog)\b|timber\s*wolf|spirit\s*wolf|feral\s*spirit|dire\s*wolf/i.test(nm)) return "wolf";
    if (/\b(cat|tiger|lion|panther|lynx|saber|sabre|leopard|cougar|cheetah|prowler)\b/i.test(nm)) return "cat";
    if (isBeastName(nm) || /\b(boar|bear|spider|owl|raptor|crab|crocolisk|scorpid|turtle|serpent|hyena|carrion|bat|gorilla|tallstrider|bird|hawk)\b/i.test(nm)) return "beast";
    if (/(elemental|guardian|wisp|infernal)/i.test(nm)) return "guardian";
    const ownCls = String((ownerUnit && ownerUnit.class) || unit.class || "").toLowerCase();
    if (ownCls === "hunter") return "beast";
    if (ownCls === "warlock") return "voidwalker";
    if (ownCls === "mage") return "water_elemental";
    if (ownCls === "druid") return "treant";
    if (ownCls === "shaman") return "wolf";
    return "guardian";
  }

  function shortOwnerName(name) {
    const clean = cleanText(name || "", 24);
    if (!clean) return "";
    const first = clean.split(/\s+/)[0] || clean;
    return first.length > 12 ? first.slice(0, 11) + "…" : first;
  }

  function shortOwnedChipName(name, isTotem) {
    let s = cleanText(name || "Pet", 24);
    if (isTotem) {
      s = s.replace(/\s+totem$/i, "").trim() || s;
      if (s.length > 9) {
        s = s
          .replace(/\bSpring\b/i, "Spr")
          .replace(/\bStream\b/i, "Str")
          .replace(/\bHealing\b/i, "Heal")
          .replace(/\bResistance\b/i, "Res")
          .replace(/\bStrength of\b/i, "Str")
          .replace(/\bGrace of\b/i, "Grace");
      }
    }
    return s.length > 11 ? s.slice(0, 10) + "…" : s;
  }

  function isWalkableFloorHit(hitY, unitY, kind, normalY) {
    if (String(kind || "").toLowerCase() === "m2") return false;
    if ((+normalY || 0) < 0.25) return false;
    const dy = (+hitY || 0) - (+unitY || 0);
    return dy <= 0.40 && dy >= -3.5;
  }

  function labelRectOverlap(ax, ay, aw, ah, bx, by, bw, bh) {
    return Math.abs(ax - bx) < (aw + bw) * 0.52 && Math.abs(ay - by) < (ah + bh) * 0.52;
  }

  // Pure screen-space placement solver so floating combat text never covers world name labels or neighboring FCT.
  function resolveFCTOverlap(sx, sy, bw, bh, obstacles, opts) {
    opts = opts || {};
    const minSx = opts.minSx != null ? +opts.minSx : 48;
    const maxSx = opts.maxSx != null ? +opts.maxSx : 1872;
    const minSy = opts.minSy != null ? +opts.minSy : 56;
    const maxSy = opts.maxSy != null ? +opts.maxSy : 1020;
    const obs = Array.isArray(obstacles) ? obstacles : [];
    const clampX = (v) => Math.max(minSx, Math.min(maxSx, v));
    const clampY = (v) => Math.max(minSy, Math.min(maxSy, v));
    const baseX = clampX(sx), baseY = clampY(sy);

    const overlapArea = (x, y) => {
      let area = 0;
      for (let i = 0; i < obs.length; i++) {
        const o = obs[i];
        const ox = (bw + o.pw) * 0.54 - Math.abs(x - o.sx);
        const oy = (bh + o.ph) * 0.54 - Math.abs(y - o.sy);
        if (ox > 0 && oy > 0) area += ox * oy;
      }
      return area;
    };

    if (overlapArea(baseX, baseY) === 0) return { sx: baseX, sy: baseY, shifted: false };

    const stepX = Math.max(46, bw * 0.78);
    const stepY = Math.max(26, bh * 1.05);
    const probes = [
      [0, -1], [-1, 0], [1, 0], [-1, -1], [1, -1],
      [0, -2], [-1.7, 0], [1.7, 0], [-1.5, -1], [1.5, -1],
      [0, 1], [-1, 1], [1, 1], [-1.7, -1.7], [1.7, -1.7],
      [0, -3], [-2.4, 0], [2.4, 0], [-2.2, -1], [2.2, -1],
      [0, 2], [-1.7, 1.5], [1.7, 1.5],
    ];
    let bestX = baseX, bestY = baseY, bestArea = overlapArea(baseX, baseY);
    for (let i = 0; i < probes.length; i++) {
      const cx = clampX(baseX + probes[i][0] * stepX);
      const cy = clampY(baseY + probes[i][1] * stepY);
      const a = overlapArea(cx, cy);
      if (a === 0) return { sx: cx, sy: cy, shifted: true };
      if (a < bestArea) { bestArea = a; bestX = cx; bestY = cy; }
    }
    return { sx: bestX, sy: bestY, shifted: bestX !== baseX || bestY !== baseY };
  }

  // Pure world-label declutter, priority (selected > party > pets > hostiles), totem-collapse, and zoom-fade planner.
  function planWorldLabels(candidates, opts) {
    opts = opts || {};
    const collapseDist = opts.collapseTotemDist != null ? +opts.collapseTotemDist : 34;
    const collapseGapPx = opts.collapseTotemGapPx != null ? +opts.collapseTotemGapPx : 96;
    const collapseWorldDist = opts.collapseTotemWorldDist != null ? +opts.collapseTotemWorldDist : 4.5;
    const bossRect = opts.bossRect || null;
    const src = Array.isArray(candidates) ? candidates : [];
    const elemRank = { fire: 1, earth: 2, water: 3, air: 4, neutral: 5 };

    // 1) Group living totems by owner to collapse into a single "Owner: N totems" chip with element dots
    //    at far zoom OR whenever an owner's totems stand close enough to crowd/overlap at default zoom.
    const totemsByOwner = new Map();
    for (let i = 0; i < src.length; i++) {
      const c = src[i];
      if (!c || !c.totem) continue;
      const key = c.owner ? String(c.owner) : "__anon__";
      let arr = totemsByOwner.get(key);
      if (!arr) { arr = []; totemsByOwner.set(key, arr); }
      arr.push(c);
    }

    const collapsedMemberIds = new Set();
    const collapsedReps = new Map(); // repId -> { count, ids, elements, sx, sy, dist, ownerLabel, chipTitle }
    for (const [, list] of totemsByOwner) {
      if (list.length < 2) continue;
      // Hovered/selected totems expand individually; remaining unfocused totems of the same owner still collapse if close/far.
      const unfocused = list.filter((c) => !c.hovered && !c.selected);
      if (unfocused.length < 2) continue;
      let sumD = 0, minGap = Infinity, minWorld = Infinity, anyRectOverlap = false;
      for (let i = 0; i < unfocused.length; i++) {
        const a = unfocused[i];
        sumD += (+a.dist || 0);
        for (let j = i + 1; j < unfocused.length; j++) {
          const b = unfocused[j];
          const g = Math.hypot((a.sx || 0) - (b.sx || 0), (a.sy || 0) - (b.sy || 0));
          if (g < minGap) minGap = g;
          if (labelRectOverlap(a.sx || 0, a.sy || 0, a.pw || 80, a.ph || 26, b.sx || 0, b.sy || 0, b.pw || 80, b.ph || 26)) {
            anyRectOverlap = true;
          }
          if (a.wx != null && b.wx != null && a.wz != null && b.wz != null) {
            const wd = Math.hypot(a.wx - b.wx, a.wz - b.wz);
            if (wd < minWorld) minWorld = wd;
          }
        }
      }
      const avgDist = sumD / unfocused.length;
      const shouldCollapse = avgDist >= collapseDist || anyRectOverlap || minGap < collapseGapPx || minWorld <= collapseWorldDist;
      if (!shouldCollapse) continue;
      let sumX = 0, sumY = 0;
      for (let i = 0; i < unfocused.length; i++) { sumX += unfocused[i].sx || 0; sumY += unfocused[i].sy || 0; }
      const cx = sumX / unfocused.length, cy = sumY / unfocused.length;
      let rep = unfocused[0], repDist = Infinity;
      for (let i = 0; i < unfocused.length; i++) {
        const d2 = Math.hypot((unfocused[i].sx || 0) - cx, (unfocused[i].sy || 0) - cy);
        if (d2 < repDist) { repDist = d2; rep = unfocused[i]; }
      }
      const ids = unfocused.map((c) => c.id);
      const elements = unfocused
        .map((c) => c.element || totemElement(c.name || ""))
        .sort((a, b) => (elemRank[a] || 5) - (elemRank[b] || 5));
      for (let i = 0; i < unfocused.length; i++) {
        if (unfocused[i].id !== rep.id) collapsedMemberIds.add(unfocused[i].id);
      }
      const ownerLabel = shortOwnerName(rep.ownerName || "");
      collapsedReps.set(rep.id, {
        count: unfocused.length,
        ids,
        elements,
        sx: rep.sx || 0,
        sy: rep.sy || 0,
        dist: avgDist,
        ownerLabel,
        chipTitle: ownerLabel ? (ownerLabel + ": " + unfocused.length + " totems") : (unfocused.length + " totems"),
      });
    }

    // 2) Build active list and sort by strict priority: selected/hovered > followed > party > pets > hostiles.
    const work = [];
    for (let i = 0; i < src.length; i++) {
      const c = src[i];
      if (!c || collapsedMemberIds.has(c.id)) continue;
      const repInfo = collapsedReps.get(c.id) || null;
      const isSel = !!(c.hovered || c.selected);
      const isParty = !!(c.party || c.kind === "agent" || c.kind === "party");
      const isPet = !!(c.pet || c.kind === "pet");
      const isBoss = !!(c.boss || c.rank === "boss");
      const isElite = c.rank === "elite" || c.rank === "rare";
      const dist = repInfo ? repInfo.dist : (+c.dist || 0);
      let prio = 0;
      if (c.hovered) prio += 5000;
      else if (c.selected) prio += 4200;
      else if (c.followed) prio += 3200;
      if (isParty) prio += 2000 + (c.kind === "agent" ? 120 : 0);
      else if (isPet) prio += 1200 + (repInfo ? 60 : 0);
      else prio += 800 + (isBoss ? 220 : (isElite ? 80 : 0));
      if (c.casting) prio += 40;
      prio -= Math.min(50, dist * 0.5);
      work.push({
        c,
        id: c.id,
        isSel,
        isParty,
        isPet,
        isBoss,
        isElite,
        sx: repInfo ? repInfo.sx : (c.sx || 0),
        sy: repInfo ? repInfo.sy : (c.sy || 0),
        pw: c.pw || 80,
        ph: c.ph || 26,
        dist,
        prio,
        mergeCount: 0,
        collapsedCount: repInfo ? repInfo.count : 0,
        collapsedIds: repInfo ? repInfo.ids : null,
        collapsedElements: repInfo ? repInfo.elements : null,
        chipTitle: repInfo ? repInfo.chipTitle : "",
        ownerLabel: repInfo ? repInfo.ownerLabel : shortOwnerName(c.ownerName || ""),
        dyPx: 0,
        opacity: 1,
        visible: false,
      });
    }
    work.sort((a, b) => b.prio - a.prio);

    const placed = [];
    const hiddenIds = Array.from(collapsedMemberIds);
    const bossCx = bossRect && bossRect.w > 0 ? bossRect.cx : 0;
    const bossCy = bossRect && bossRect.w > 0 ? bossRect.cy : 0;
    const bossW = bossRect && bossRect.w > 0 ? bossRect.w : 0;
    const bossH = bossRect && bossRect.w > 0 ? bossRect.h : 0;

    for (let i = 0; i < work.length; i++) {
      const item = work[i];
      if (item.isParty && !item.isSel) {
        let mergedInto = null;
        for (let j = 0; j < placed.length; j++) {
          const other = placed[j];
          if (other.isParty && !other.isSel && labelRectOverlap(item.sx, item.sy, item.pw, item.ph, other.sx, other.sy, other.pw, other.ph)) {
            mergedInto = other;
            break;
          }
        }
        if (mergedInto) {
          mergedInto.mergeCount++;
          hiddenIds.push(item.id);
          continue;
        }
      }

      const stepY = Math.max(20, item.ph * 1.08);
      const offsets = item.isPet ? [0, -1, 1, -2, 2] : [0, -1, -2, 1];
      let placedOk = false;
      for (let a = 0; a < offsets.length; a++) {
        const dyPx = offsets[a] * stepY;
        const sy = item.sy + dyPx;
        let blocked = bossW > 0 && labelRectOverlap(item.sx, sy, item.pw, item.ph, bossCx, bossCy, bossW, bossH);
        if (!blocked) {
          for (let j = 0; j < placed.length; j++) {
            const other = placed[j];
            if (labelRectOverlap(item.sx, sy, item.pw, item.ph, other.sx, other.sy, other.pw, other.ph)) {
              blocked = true;
              break;
            }
          }
        }
        if (!blocked || (item.isSel && a === offsets.length - 1)) {
          item.sy = sy;
          item.dyPx = -dyPx; // upward world offset when dyPx < 0
          item.visible = true;
          item.opacity = item.isSel
            ? 1.0
            : (item.isBoss
              ? Math.max(0.88, Math.min(1.0, 1.0 - Math.max(0, item.dist - 75) / 220))
              : (item.isElite
                ? Math.max(0.82, Math.min(0.98, 0.98 - Math.max(0, item.dist - 60) / 140))
                : (item.isParty
                  ? Math.max(0.76, Math.min(0.96, 0.96 - Math.max(0, item.dist - 55) / 110))
                  : (item.isPet
                    ? Math.max(0.42, Math.min(0.92, 0.92 - Math.max(0, item.dist - 30) / 60))
                    : Math.max(0.68, Math.min(0.96, 0.96 - Math.max(0, item.dist - 50) / 95))))));
          placed.push(item);
          placedOk = true;
          break;
        }
      }
      if (!placedOk) hiddenIds.push(item.id);
    }

    return { placed, hiddenIds };
  }

  function createFCTRateLimiter(maxPerSec) {
    const cap = Math.max(1, Math.trunc(+maxPerSec) || 6);
    const stamps = [];
    function allow(nowMs, priority) {
      const t = +nowMs || 0;
      while (stamps.length && t - stamps[0] > 1000) stamps.shift();
      const burst = priority >= 2 ? 2 : 0;
      if (stamps.length >= cap + burst) return false;
      stamps.push(t);
      return true;
    }
    function reset() { stamps.length = 0; }
    return { allow, reset };
  }

  const QUALITY_MODES = ["auto", "low", "medium", "high"];
  function normalizeQuality(v) {
    const s = String(v || "").toLowerCase().trim();
    return QUALITY_MODES.includes(s) ? s : "auto";
  }
  // Auto-pick thresholds tuned for hardware GPUs (<22 ms High), iGPUs (22-65 ms Medium), and SW renderers (>65 ms Low).
  function pickQualityForFrameMs(avgMs) {
    const ms = +avgMs;
    if (!Number.isFinite(ms) || ms <= 0) return "medium";
    if (ms < 22) return "high";
    if (ms <= 65) return "medium";
    return "low";
  }
  function isRangedSpellHit(ev, distYards) {
    if (!ev || ev.kind !== "damage" || !(ev.amount > 0)) return false;
    const sp = String(ev.spell || "").trim();
    if (/^(melee|auto\s*attack|attack|swing)$/i.test(sp)) return false;
    const sch = String(ev.school || "").toLowerCase();
    if (sch && sch !== "physical" && (!distYards || distYards > 2.0)) return true;
    return distYards > 4.2 || /\b(bolt|ball|blast|beam|lance|arrow|shot|fireball|frostbolt|smite|burn|wrath|curse|mind|nova|chain|arcane|lightning|coil|spit|acid|spear|dagger\s*throw|throw)\b/i.test(sp);
  }

  // Safely resolve an event/target id into a readable name without ever exposing raw numeric/hex entity IDs.
  function safeUnitName(rawId, unitById, nameCache, fallbackPet) {
    if (rawId == null || rawId === "") return "";
    const key = String(rawId);
    const u = unitById && typeof unitById.get === "function" ? unitById.get(key) : null;
    if (u && u.name) {
      const nm = cleanText(u.name, 32);
      if (u.kind === "pet" && u.owner) {
        const own = unitById && typeof unitById.get === "function" ? unitById.get(String(u.owner)) : null;
        const ownName = own && own.name ? cleanText(own.name, 20) : (nameCache && nameCache.get ? cleanText(nameCache.get(String(u.owner)) || "", 20) : "");
        if (ownName) return nm + " (" + ownName + ")";
      }
      return nm;
    }
    if (nameCache && typeof nameCache.get === "function" && nameCache.has(key)) return cleanText(nameCache.get(key), 32);
    if (/^(\d+|0x[0-9a-f]+)$/i.test(key)) {
      if (fallbackPet !== false && (key.length >= 9 || /^0x/i.test(key))) return "pet";
      return "";
    }
    return cleanText(key, 32);
  }

  // Unique deduplication key for combat events across consecutive frames.
  function eventKey(ev) {
    if (!ev) return "";
    return [ev.t || 0, ev.kind || "", ev.src || "", ev.dst || "", ev.spell_id || 0, ev.amount || 0].join("|");
  }

  function formatEventText(ev, unitById, nameCache) {
    if (!ev) return "";
    if (ev.text) return cleanText(ev.text, 200);
    const src = safeUnitName(ev.src, unitById, nameCache, true);
    const dst = safeUnitName(ev.dst, unitById, nameCache, true);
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

  // Rolling deduplicated event store: newest on top, capped at maxLines, handles poll-time jitter (120ms window)
  // and remembers seen unit names across frames so despawned/dead targets still format cleanly.
  function createEventStore(maxLines) {
    const cap = Math.max(10, maxLines || 80);
    const seenBySig = new Map(); // sig -> recent timestamps[]
    const nameCache = new Map();
    const lines = [];
    let baseT = 0;

    function learnNames(unitById) {
      if (!unitById) return;
      if (typeof unitById.forEach === "function") {
        unitById.forEach((u, k) => { if (u && u.name) nameCache.set(String(u.id || k), cleanText(u.name, 32)); });
      }
      while (nameCache.size > 400) nameCache.delete(nameCache.keys().next().value);
    }

    function push(incoming, unitById, fightStartedMs) {
      learnNames(unitById);
      const added = [];
      for (const raw of Array.isArray(incoming) ? incoming : []) {
        if (!raw || typeof raw !== "object") continue;
        const t = +raw.t || 0;
        const kind = cleanText(raw.kind || "line", 24).toLowerCase();
        const src = raw.src ? String(raw.src) : "";
        const dst = raw.dst ? String(raw.dst) : "";
        const spell = cleanText(raw.spell || "", 48);
        const spellId = Math.trunc(+raw.spell_id) || 0;
        const amount = +raw.amount || 0;
        const crit = !!raw.crit;
        const textKey = raw.text ? cleanText(raw.text, 64) : "";
        const sig = [kind, src, dst, spellId, spell, amount, crit ? 1 : 0, textKey].join("|");

        let times = seenBySig.get(sig);
        if (times && times.some((pt) => Math.abs(pt - t) <= 120)) continue;
        if (!times) {
          times = [];
          seenBySig.set(sig, times);
          if (seenBySig.size > 2000) seenBySig.delete(seenBySig.keys().next().value);
        }
        times.push(t);
        if (times.length > 8) times.shift();

        if (!baseT && t > 1e10) baseT = t;
        const srcU = raw.src ? unitById.get(String(raw.src)) : null;
        const isHostileSrc = !!(srcU && (srcU.rank === "boss" || srcU.rank === "elite"));
        const isImportant =
          kind === "death" || kind === "interrupt" || kind === "taunt" ||
          kind === "start" || kind === "kill" || kind === "wipe" ||
          ((kind === "cast" || kind === "cast_start") && isHostileSrc);
        const ev = {
          t,
          timeText: eventTimeText(t, fightStartedMs || 0, baseT),
          kind,
          src,
          dst,
          spell,
          spell_id: spellId,
          amount,
          hits: Math.max(1, Math.trunc(+raw.hits) || 1),
          crit,
          school: cleanText(raw.school || "", 16).toLowerCase(),
          important: isImportant,
          text: formatEventText(raw, unitById, nameCache),
        };
        added.push(ev);
        lines.unshift(ev);
      }
      if (lines.length > cap) lines.length = cap;
      return { added, lines: lines.slice() };
    }
    function clear() { seenBySig.clear(); nameCache.clear(); lines.length = 0; baseT = 0; }
    return { push, clear, get lines() { return lines.slice(); }, nameCache };
  }

  // Convert freshly added events into merged/filtered FCT spawn items (pure helper so live & Node tests match 1:1).
  // mode: "important" (.design-spec.md default: party dmg >10%, heals >10% on <60%, crits/2x hits, non-Melee boss casts), "all", or "off".
  function planFCTBatch(addedEvents, unitById, medianState, mode) {
    const out = [];
    const filterMode = String(mode || "all").toLowerCase();
    if (filterMode === "off" || !Array.isArray(addedEvents) || !addedEvents.length || !unitById) return out;
    const recent = medianState && Array.isArray(medianState.amounts) ? medianState.amounts : [];
    const byMergeKey = new Map();

    const currentMedian = () => {
      if (!recent.length) return 100;
      const sorted = recent.slice().sort((a, b) => a - b);
      return Math.max(1, sorted[Math.floor(sorted.length * 0.5)]);
    };

    for (let i = 0; i < addedEvents.length; i++) {
      const ev = addedEvents[i];
      if (!ev || (ev.kind !== "damage" && ev.kind !== "heal") || !(ev.amount > 0)) continue;
      const isHeal = ev.kind === "heal";
      const srcU = ev.src ? unitById.get(String(ev.src)) : null;
      const dstU = ev.dst ? unitById.get(String(ev.dst)) : null;
      if (!srcU || !dstU) continue; // skip unresolved pet noise
      if (!isHeal && srcU.kind === "hostile" && dstU.kind === "hostile") continue; // skip mob infighting

      const curMed = currentMedian();
      recent.push(ev.amount);
      if (recent.length > 48) recent.shift();

      const isPartySrc = srcU.kind === "agent" || srcU.kind === "party" || srcU.kind === "pet";
      const isPartyDst = dstU.kind === "agent" || dstU.kind === "party";
      const isBossAbility = !isHeal && isPartyDst && srcU.rank === "boss" && ev.spell && !/^melee$/i.test(ev.spell);

      if (filterMode === "important") {
        const dstMax = Math.max(0, +dstU.max_hp || 0);
        const dstPct = dstMax > 0 ? Math.max(0, (+dstU.hp || 0) / dstMax) : 1;
        const keepPartyHit = !isHeal && isPartyDst && dstMax > 0 && ev.amount >= 0.10 * dstMax;
        const keepTriageHeal = isHeal && dstMax > 0 && ev.amount >= 0.10 * dstMax && dstPct < 0.60;
        const keepCritOrBig = !isHeal && isPartySrc && dstU.kind === "hostile" && (ev.crit || ev.amount >= 2 * curMed);
        if (!keepPartyHit && !keepTriageHeal && !keepCritOrBig && !isBossAbility) continue;
      }

      const evHits = Math.max(1, Math.trunc(+ev.hits) || 1);
      const spellLabel = isBossAbility ? cleanText(ev.spell, 24) : "";
      const mergeKey = (ev.src || "") + "|" + (ev.dst || "") + "|" + (isHeal ? "1" : "0") + (spellLabel ? "|" + spellLabel : "");
      const curT = +ev.t || 0;
      const prev = byMergeKey.get(mergeKey);
      if (prev && Math.abs(curT - prev.t) <= 400) {
        prev.amount += ev.amount;
        prev.count += evHits;
        if (ev.crit) prev.crit = true;
        if (ev.amount >= prev.maxSingle) {
          prev.maxSingle = ev.amount;
          if (ev.school) prev.school = ev.school;
        }
        continue;
      }
      const isPartyVictim = !isHeal && isPartyDst;
      const item = {
        mergeKey,
        t: curT,
        unit: dstU,
        unitId: String(dstU.id),
        isHeal,
        isPartyVictim,
        spellLabel,
        amount: ev.amount,
        maxSingle: ev.amount,
        count: evHits,
        crit: !!ev.crit,
        school: ev.school || "",
      };
      byMergeKey.set(mergeKey, item);
      out.push(item);
    }

    const med = currentMedian();
    if (medianState) medianState.median = med;

    for (let i = 0; i < out.length; i++) {
      const item = out[i];
      const ratio = item.amount / med;
      const clamped = Math.max(0.55, Math.min(2.2, ratio));
      item.relScale = item.crit
        ? Math.max(1.28, Math.min(1.52, 1.24 + 0.16 * clamped))
        : Math.max(0.76, Math.min(1.24, 0.72 + 0.28 * clamped));
    }
    return out;
  }

  function filterEvents(lines, filter) {
    const arr = Array.isArray(lines) ? lines : [];
    const f = String(filter || "all").toLowerCase();
    if (f === "all" || !f) return arr;
    if (f === "important") return arr.filter((e) => e && e.important);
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

  // Merge nearly-collinear degree-2 boundary segments (dot >= 0.985, |dy| <= 0.35 yd) and drop segments < minLen.
  function mergeCollinearEdges(edges, minLen) {
    const minL = minLen == null ? 1.0 : Math.max(0, +minLen || 0);
    if (!Array.isArray(edges) || !edges.length) return [];
    const kOf = (x, y, z) => Math.round(x * 5) + "," + Math.round(y * 3) + "," + Math.round(z * 5);
    const active = new Map();
    const adj = new Map();
    let seq = 0;

    const addAdj = (vk, eid) => {
      let s = adj.get(vk);
      if (!s) { s = new Set(); adj.set(vk, s); }
      s.add(eid);
    };
    const delAdj = (vk, eid) => {
      const s = adj.get(vk);
      if (s) s.delete(eid);
    };

    for (const e of edges) {
      if (!e) continue;
      const ka = kOf(e.x0, e.y0, e.z0), kb = kOf(e.x1, e.y1, e.z1);
      if (ka === kb) continue;
      const id = ++seq;
      active.set(id, { id, ka, kb, x0: e.x0, y0: e.y0, z0: e.z0, x1: e.x1, y1: e.y1, z1: e.z1 });
      addAdj(ka, id);
      addAdj(kb, id);
    }

    for (const vk of [...adj.keys()]) {
      const s = adj.get(vk);
      if (!s || s.size !== 2) continue;
      const it = s.values();
      const e1 = active.get(it.next().value);
      const e2 = active.get(it.next().value);
      if (!e1 || !e2 || e1 === e2) continue;
      // Orient so a -> vk and vk -> b
      const a = e1.kb === vk ? { k: e1.ka, x: e1.x0, y: e1.y0, z: e1.z0 } : { k: e1.kb, x: e1.x1, y: e1.y1, z: e1.z1 };
      const v = e1.kb === vk ? { x: e1.x1, y: e1.y1, z: e1.z1 } : { x: e1.x0, y: e1.y0, z: e1.z0 };
      const b = e2.ka === vk ? { k: e2.kb, x: e2.x1, y: e2.y1, z: e2.z1 } : { k: e2.ka, x: e2.x0, y: e2.y0, z: e2.z0 };
      if (a.k === b.k) continue;
      const dx1 = v.x - a.x, dz1 = v.z - a.z, len1 = Math.hypot(dx1, dz1);
      const dx2 = b.x - v.x, dz2 = b.z - v.z, len2 = Math.hypot(dx2, dz2);
      if (len1 < 1e-4 || len2 < 1e-4) continue;
      const dot = (dx1 * dx2 + dz1 * dz2) / (len1 * len2);
      if (dot < 0.985) continue;
      const t = len1 / (len1 + len2);
      const expY = a.y + (b.y - a.y) * t;
      if (Math.abs(v.y - expY) > 0.35) continue;

      active.delete(e1.id); active.delete(e2.id);
      delAdj(e1.ka, e1.id); delAdj(e1.kb, e1.id);
      delAdj(e2.ka, e2.id); delAdj(e2.kb, e2.id);
      const id = ++seq;
      active.set(id, { id, ka: a.k, kb: b.k, x0: a.x, y0: a.y, z0: a.z, x1: b.x, y1: b.y, z1: b.z });
      addAdj(a.k, id);
      addAdj(b.k, id);
    }

    const out = [];
    for (const e of active.values()) {
      if (Math.hypot(e.x1 - e.x0, e.z1 - e.z0) >= minL) {
        out.push({ x0: e.x0, y0: e.y0, z0: e.z0, x1: e.x1, y1: e.y1, z1: e.z1 });
      }
    }
    return out;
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
          const tgtName = tgt ? cleanText(tgt.name || "?", 24) : safeUnitName(tgtId, byId, null, true);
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

  function formatCompactNum(n) {
    const v = +n || 0;
    if (v >= 1000000) return (v / 1000000).toFixed(2).replace(/\.00$/, "") + "M";
    if (v >= 10000) return (v / 1000).toFixed(1).replace(/\.0$/, "") + "k";
    if (v >= 1000) return (v / 1000).toFixed(1) + "k";
    return String(Math.round(v));
  }

  function normalizeSpellRows(rawList, totalAmt) {
    if (!Array.isArray(rawList) || !rawList.length) return [];
    const total = Math.max(1, +totalAmt || rawList.reduce((s, r) => s + (+r.amount || 0), 0));
    return rawList.filter(Boolean).slice(0, 8).map((s) => {
      const amount = Math.max(0, +s.amount || 0);
      const hits = Math.max(0, Math.trunc(+s.hits) || 0);
      const crits = Math.max(0, Math.trunc(+s.crits) || 0);
      const school = cleanText(s.school || "", 16).toLowerCase();
      return {
        spell: cleanText(s.spell || "Attack", 48),
        school,
        color: schoolColor(school, "#e8c46a"),
        amount,
        hits,
        crits,
        pct: Math.max(0, Math.min(100, (amount / total) * 100)),
        critPct: hits > 0 ? Math.round((crits / hits) * 100) : 0,
      };
    }).sort((a, b) => b.amount - a.amount);
  }

  // Client-side fight meter accumulator fallback when feed frames omit meters.fight.
  function createFightMeterTracker() {
    let fightStartedMs = 0;
    let firstEventMs = 0;
    let lastEventMs = 0;
    const byId = new Map();

    function ensure(id, unit) {
      const key = String(id || "");
      let rec = byId.get(key);
      if (!rec) {
        rec = {
          id: key,
          name: cleanText((unit && unit.name) || key, 32),
          class: cleanText((unit && unit.class) || "", 24).toLowerCase(),
          role: unit ? roleKind(unit.role, unit.class) : "dps",
          damage: 0, healing: 0, overheal: 0, taken: 0, deaths: 0,
          dmgMap: new Map(), healMap: new Map(),
        };
        byId.set(key, rec);
      } else if (unit && unit.name) {
        rec.name = cleanText(unit.name, 32);
        if (unit.class) rec.class = cleanText(unit.class, 24).toLowerCase();
        rec.role = roleKind(unit.role, unit.class || rec.class);
      }
      return rec;
    }

    function addSpell(map, spellName, school, amount, hits, crit) {
      const sp = cleanText(spellName || "Melee", 48) || "Melee";
      let e = map.get(sp);
      if (!e) {
        e = { spell: sp, school: cleanText(school || "", 16).toLowerCase(), amount: 0, hits: 0, crits: 0 };
        map.set(sp, e);
      }
      e.amount += amount;
      e.hits += hits;
      if (crit) e.crits += hits;
      if (school && !e.school) e.school = cleanText(school, 16).toLowerCase();
    }

    function push(addedEvents, units, fight) {
      const started = fight && +fight.started_ms > 0 ? +fight.started_ms : 0;
      if (started && fightStartedMs && started !== fightStartedMs) clear();
      if (started) fightStartedMs = started;
      const uMap = new Map();
      for (const u of Array.isArray(units) ? units : []) {
        if (!u || u.id == null) continue;
        const id = String(u.id);
        uMap.set(id, u);
        if (u.kind === "agent" || u.kind === "party") ensure(id, u);
      }
      // Match the server's whole-fight totals, which include each member's pets.
      function member(id) {
        const u = uMap.get(String(id));
        return u && u.kind === "pet" && u.owner ? uMap.get(String(u.owner)) : u;
      }
      for (const ev of Array.isArray(addedEvents) ? addedEvents : []) {
        if (!ev) continue;
        const t = +ev.t || 0;
        if (t > 0) {
          if (!firstEventMs || t < firstEventMs) firstEventMs = t;
          if (t > lastEventMs) lastEventMs = t;
        }
        const src = member(ev.src);
        const dst = member(ev.dst);
        const amt = Math.max(0, +ev.amount || 0);
        const hits = Math.max(1, Math.trunc(+ev.hits) || 1);
        if (ev.kind === "damage" && amt > 0) {
          if (src && (src.kind === "agent" || src.kind === "party")) {
            const rec = ensure(src.id, src);
            rec.damage += amt;
            addSpell(rec.dmgMap, ev.spell, ev.school, amt, hits, !!ev.crit);
          }
          if (dst && (dst.kind === "agent" || dst.kind === "party")) {
            const rec = ensure(dst.id, dst);
            rec.taken += amt;
          }
        } else if (ev.kind === "heal" && amt > 0) {
          if (src && (src.kind === "agent" || src.kind === "party")) {
            const rec = ensure(src.id, src);
            rec.healing += amt;
            addSpell(rec.healMap, ev.spell, ev.school, amt, hits, !!ev.crit);
          }
        } else if (ev.kind === "death") {
          const deadU = dst || src;
          if (deadU && (deadU.kind === "agent" || deadU.kind === "party")) {
            ensure(deadU.id, deadU).deaths += 1;
          }
        }
      }
    }

    function snapshot(nowEpochMs) {
      const base = fightStartedMs || firstEventMs || 0;
      const now = nowEpochMs || lastEventMs || base;
      const fightMs = base > 0 && now >= base ? Math.max(1000, now - base) : 0;
      const fightSec = Math.max(1, fightMs / 1000);
      const units = [];
      for (const rec of byId.values()) {
        const dmgSpells = [...rec.dmgMap.values()].sort((a, b) => b.amount - a.amount).slice(0, 8);
        const healSpells = [...rec.healMap.values()].sort((a, b) => b.amount - a.amount).slice(0, 8);
        units.push({
          id: rec.id, name: rec.name, class: rec.class, role: rec.role,
          damage: rec.damage, healing: rec.healing, overheal: rec.overheal,
          taken: rec.taken, deaths: rec.deaths,
          dps: +(rec.damage / fightSec).toFixed(1),
          hps: +(rec.healing / fightSec).toFixed(1),
          dmg_spells: dmgSpells,
          heal_spells: healSpells,
        });
      }
      // Roster entries alone must not mask a supplied rolling meter.
      if (!units.some(r => r.damage || r.healing || r.taken || r.deaths)) units.length = 0;
      return { fight_ms: fightMs, units };
    }

    function clear() { fightStartedMs = 0; firstEventMs = 0; lastEventMs = 0; byId.clear(); }
    return { push, snapshot, clear };
  }

  // Normalize meters across the 3 spec modes ("dmg"|"heal"|"taken") & scope ("fight"|"now").
  function normalizeMeters(meters, units, optsOrMetric) {
    let tab = "dmg", scope = "fight", fallbackFight = null;
    if (typeof optsOrMetric === "string") {
      tab = optsOrMetric === "hps" || optsOrMetric === "heal" ? "heal" : (optsOrMetric === "taken" ? "taken" : "dmg");
      scope = "now";
    } else if (optsOrMetric && typeof optsOrMetric === "object") {
      const t = String(optsOrMetric.tab || optsOrMetric.metric || "dmg").toLowerCase();
      if (t === "heal" || t === "hps") tab = "heal";
      else if (t === "taken") tab = "taken";
      else tab = "dmg";
      scope = optsOrMetric.scope === "now" ? "now" : "fight";
      fallbackFight = optsOrMetric.fallbackFight || null;
    }

    let fightSrc = meters && meters.fight && Array.isArray(meters.fight.units) && meters.fight.units.length ? meters.fight : null;
    if (!fightSrc && fallbackFight && Array.isArray(fallbackFight.units) && fallbackFight.units.length) fightSrc = fallbackFight;
    if (!fightSrc) scope = "now";
    // The short window currently carries outgoing damage and healing only.
    const hasWindowTaken = Array.isArray(meters?.units) && meters.units.some(r => r?.taken != null);
    if (tab === "taken" && fightSrc && !hasWindowTaken) scope = "fight";

    let src = scope === "fight" ? fightSrc.units : (meters && Array.isArray(meters.units) ? meters.units : null);
    if (!src || !src.length) {
      src = (Array.isArray(units) ? units : [])
        .filter((u) => u && (u.kind === "agent" || u.kind === "party") && ((+u.dps || 0) > 0 || (+u.hps || 0) > 0))
        .map((u) => ({ id: u.id, name: u.name, class: u.class, role: u.role, dps: +u.dps || 0, hps: +u.hps || 0, dmg: 0, heal: 0 }));
    }

    const fightMs = fightSrc && +fightSrc.fight_ms > 0 ? Math.trunc(+fightSrc.fight_ms) : 0;
    const fightSec = fightMs > 0 ? Math.max(1, fightMs / 1000) : 1;
    const fightName = cleanText((fightSrc && fightSrc.name) || "", 64);
    const rows = src.filter(r => r && (tab !== "taken" || r.taken != null)).map((r) => {
      const damage = Math.max(0, +(r.damage != null ? r.damage : r.dmg) || 0);
      const healing = Math.max(0, +(r.healing != null ? r.healing : r.heal) || 0);
      const taken = Math.max(0, +r.taken || 0);
      const deaths = Math.max(0, Math.trunc(+r.deaths) || 0);
      const dps = +(r.dps != null ? r.dps : (fightMs > 0 ? damage / fightSec : 0)) || 0;
      const hps = +(r.hps != null ? r.hps : (fightMs > 0 ? healing / fightSec : 0)) || 0;
      return {
        id: String(r.id || ""),
        name: cleanText(r.name || "?", 32),
        class: cleanText(r.class || "", 24).toLowerCase(),
        role: cleanText(r.role || "", 16).toLowerCase(),
        dps, hps,
        dmg: damage, damage,
        heal: healing, healing,
        overheal: Math.max(0, +r.overheal || 0),
        taken, deaths,
        dmg_spells: normalizeSpellRows(r.dmg_spells, damage).slice(0, 5),
        heal_spells: normalizeSpellRows(r.heal_spells, healing).slice(0, 5),
      };
    });

    const valFor = (r) => {
      if (tab === "heal") return scope === "now" ? r.hps : (r.healing > 0 ? r.healing : r.hps);
      if (tab === "taken") return r.taken;
      return scope === "now" ? r.dps : (r.damage > 0 ? r.damage : r.dps);
    };
    const rateFor = (r) => (tab === "heal" ? r.hps : (tab === "dmg" ? r.dps : 0));

    rows.sort((a, b) => (valFor(b) - valFor(a)) || (rateFor(b) - rateFor(a)) || (a.name === "?") - (b.name === "?") || a.name.localeCompare(b.name));
    const sumVal = Math.max(1, rows.reduce((s, r) => s + valFor(r), 0));
    const top = rows.length ? Math.max(1, valFor(rows[0])) : 1;
    const totalDps = rows.reduce((s, r) => s + r.dps, 0);
    const totalHps = rows.reduce((s, r) => s + r.hps, 0);

    return {
      window_s: Math.max(0, Math.trunc(+(meters && meters.window_s) || 0)),
      fight_ms: fightMs,
      fightName,
      durationText: fightMs > 0 ? formatMMSS(fightMs / 1000) : "",
      hasWindowTaken,
      hasFightData: !!(meters && meters.fight && Array.isArray(meters.fight.units) && meters.fight.units.length),
      scope,
      metric: tab,
      tab,
      totalDps,
      totalHps,
      rows: rows.map((r) => {
        const v = valFor(r);
        const sharePct = Math.round((v / sumVal) * 100);
        let primaryText = "", secondaryText = "";
        if (scope === "now" && tab !== "taken") {
          const rate = tab === "heal" ? r.hps : r.dps;
          primaryText = formatCompactNum(rate) + "/s";
          secondaryText = sharePct + "%";
        } else if (tab === "taken") {
          primaryText = formatCompactNum(r.taken);
          secondaryText = sharePct + "%";
        } else if (tab === "heal") {
          primaryText = formatCompactNum(r.healing);
          secondaryText = formatCompactNum(r.hps) + "/s";
        } else {
          primaryText = formatCompactNum(r.damage);
          secondaryText = formatCompactNum(r.dps) + "/s";
        }
        const displayValue = primaryText + (secondaryText ? "  " + secondaryText : "");
        return Object.assign({}, r, {
          value: v,
          sharePct,
          primaryText,
          secondaryText,
          displayValue,
          pct: Math.max(0, Math.min(100, (v / top) * 100)),
        });
      }),
    };
  }

  // Pure JS RFC 4648 base64 codec (works identically in browser and Node without Buffer/DOM assumptions).
  const B64_ALPHA = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  const B64_REV = new Int16Array(256).fill(-1);
  for (let i = 0; i < B64_ALPHA.length; i++) B64_REV[B64_ALPHA.charCodeAt(i)] = i;

  function decodeBase64Bytes(b64) {
    const s = String(b64 || "");
    const quads = [];
    for (let i = 0; i < s.length; i++) {
      const code = s.charCodeAt(i);
      if (code === 61) { quads.push(-2); continue; } // '='
      if (code < 256 && B64_REV[code] >= 0) quads.push(B64_REV[code]);
    }
    const len = quads.length;
    if (!len) return new Uint8Array(0);
    let pad = 0;
    if (len >= 1 && quads[len - 1] === -2) pad++;
    if (len >= 2 && quads[len - 2] === -2) pad++;
    const byteLen = Math.max(0, Math.floor((len * 3) / 4) - pad);
    const out = new Uint8Array(byteLen);
    let oi = 0;
    for (let i = 0; i + 3 < len; i += 4) {
      const a = quads[i], b = quads[i + 1];
      const c = quads[i + 2] < 0 ? 0 : quads[i + 2];
      const d = quads[i + 3] < 0 ? 0 : quads[i + 3];
      if (a < 0 || b < 0) break;
      const n = (a << 18) | (b << 12) | (c << 6) | d;
      if (oi < byteLen) out[oi++] = (n >> 16) & 255;
      if (quads[i + 2] >= 0 && oi < byteLen) out[oi++] = (n >> 8) & 255;
      if (quads[i + 3] >= 0 && oi < byteLen) out[oi++] = n & 255;
    }
    return out;
  }

  function encodeBase64Bytes(bytes) {
    const u8 = bytes instanceof Uint8Array ? bytes : new Uint8Array(bytes.buffer, bytes.byteOffset, bytes.byteLength);
    let out = "";
    for (let i = 0; i < u8.length; i += 3) {
      const a = u8[i];
      const hasB = i + 1 < u8.length, b = hasB ? u8[i + 1] : 0;
      const hasC = i + 2 < u8.length, c = hasC ? u8[i + 2] : 0;
      const n = (a << 16) | (b << 8) | c;
      out += B64_ALPHA[(n >> 18) & 63] + B64_ALPHA[(n >> 12) & 63]
        + (hasB ? B64_ALPHA[(n >> 6) & 63] : "=")
        + (hasC ? B64_ALPHA[n & 63] : "=");
    }
    return out;
  }

  function decodeVmapInstance(inst) {
    if (!inst || typeof inst !== "object") return null;
    const vBytes = decodeBase64Bytes(inst.vertices);
    const iBytes = decodeBase64Bytes(inst.indices);
    const vCount = Math.floor(vBytes.byteLength / 12);
    const iCount = Math.floor(iBytes.byteLength / 4);
    if (!vCount || !iCount) return null;

    const vView = new DataView(vBytes.buffer, vBytes.byteOffset, vBytes.byteLength);
    const iView = new DataView(iBytes.buffer, iBytes.byteOffset, iBytes.byteLength);
    const positions = new Float32Array(vCount * 3);
    let minX = Infinity, minY = Infinity, minZ = Infinity;
    let maxX = -Infinity, maxY = -Infinity, maxZ = -Infinity;
    for (let v = 0; v < vCount; v++) {
      const wx = vView.getFloat32(v * 12, true);
      const wy = vView.getFloat32(v * 12 + 4, true);
      const wz = vView.getFloat32(v * 12 + 8, true);
      const p = worldPos(wx, wy, wz);
      positions[v * 3] = p.x; positions[v * 3 + 1] = p.y; positions[v * 3 + 2] = p.z;
      if (p.x < minX) minX = p.x; if (p.x > maxX) maxX = p.x;
      if (p.y < minY) minY = p.y; if (p.y > maxY) maxY = p.y;
      if (p.z < minZ) minZ = p.z; if (p.z > maxZ) maxZ = p.z;
    }
    const indices = new Uint32Array(iCount);
    for (let k = 0; k < iCount; k++) indices[k] = iView.getUint32(k * 4, true);

    let bounds = { minX, minY, minZ, maxX, maxY, maxZ };
    if (Array.isArray(inst.bounds) && inst.bounds.length >= 6) {
      const b = inst.bounds;
      bounds = { minX: +b[0], maxX: +b[3], minY: +b[2], maxY: +b[5], minZ: -b[4], maxZ: -b[1] };
    }
    return {
      id: inst.id != null ? String(inst.id) : "",
      name: cleanText(inst.name || "", 64),
      kind: inst.kind === "m2" ? "m2" : "wmo",
      bounds,
      positions,
      indices,
      triangles: Math.floor(iCount / 3),
    };
  }

  function decodeVmapAnswer(ans) {
    const src = ans && Array.isArray(ans.instances) ? ans.instances : [];
    const instances = [];
    for (let i = 0; i < src.length; i++) {
      const dec = decodeVmapInstance(src[i]);
      if (dec) instances.push(dec);
    }
    return { map: numberOrNull(ans && ans.map), instances, triangles: Math.trunc(+(ans && ans.triangles) || 0) };
  }

  // Synthetic vmap payload for ?demo=1&layout=dungeon built through the exact same binary base64 wire contract.
  function createDungeonDemoVmap() {
    function makeBuilder(id, name, kind) {
      const verts = [], idxs = [];
      let bmin = [Infinity, Infinity, Infinity], bmax = [-Infinity, -Infinity, -Infinity];
      function addVert(x, y, z) {
        bmin[0] = Math.min(bmin[0], x); bmin[1] = Math.min(bmin[1], y); bmin[2] = Math.min(bmin[2], z);
        bmax[0] = Math.max(bmax[0], x); bmax[1] = Math.max(bmax[1], y); bmax[2] = Math.max(bmax[2], z);
        const k = verts.length / 3;
        verts.push(x, y, z);
        return k;
      }
      function addBox(x0, y0, z0, x1, y1, z1) {
        const ax = Math.min(x0, x1), bx = Math.max(x0, x1);
        const ay = Math.min(y0, y1), by = Math.max(y0, y1);
        const az = Math.min(z0, z1), bz = Math.max(z0, z1);
        const p = [
          addVert(ax, ay, az), addVert(bx, ay, az), addVert(bx, by, az), addVert(ax, by, az),
          addVert(ax, ay, bz), addVert(bx, ay, bz), addVert(bx, by, bz), addVert(ax, by, bz),
        ];
        const faces = [
          [0, 3, 2, 1], [4, 5, 6, 7], // bottom, top
          [0, 1, 5, 4], [1, 2, 6, 5], [2, 3, 7, 6], [3, 0, 4, 7],
        ];
        for (const [a, b, c, d] of faces) idxs.push(p[a], p[b], p[c], p[a], p[c], p[d]);
      }
      function addQuadSlope(x0, y0, z0, x1, y1, z1) {
        // Thick deck from (x0..x1) sloping z0 -> z1 over (y0..y1)
        const thick = 0.6;
        const p = [
          addVert(x0, y0, z0), addVert(x1, y0, z1), addVert(x1, y1, z1), addVert(x0, y1, z0),
          addVert(x0, y0, z0 - thick), addVert(x1, y0, z1 - thick), addVert(x1, y1, z1 - thick), addVert(x0, y1, z0 - thick),
        ];
        const faces = [[0, 1, 2, 3], [4, 7, 6, 5], [0, 4, 5, 1], [1, 5, 6, 2], [2, 6, 7, 3], [3, 7, 4, 0]];
        for (const [a, b, c, d] of faces) idxs.push(p[a], p[b], p[c], p[a], p[c], p[d]);
      }
      function finish() {
        const vb = new ArrayBuffer(verts.length * 4), vv = new DataView(vb);
        for (let i = 0; i < verts.length; i++) vv.setFloat32(i * 4, verts[i], true);
        const ib = new ArrayBuffer(idxs.length * 4), iv = new DataView(ib);
        for (let i = 0; i < idxs.length; i++) iv.setUint32(i * 4, idxs[i], true);
        return {
          id, name, kind,
          bounds: [bmin[0], bmin[1], bmin[2], bmax[0], bmax[1], bmax[2]],
          vertices: encodeBase64Bytes(new Uint8Array(vb)),
          indices: encodeBase64Bytes(new Uint8Array(ib)),
          triangles: idxs.length / 3,
        };
      }
      return { addBox, addQuadSlope, finish };
    }

    const wmo = makeBuilder(1001, "Caverns Hall & Archways", "wmo");
    // Floor slabs (corridor + slope + main hall + raised altar dais)
    wmo.addBox(-38, -5.2, -2.2, -22, 5.2, -1.6);
    wmo.addQuadSlope(-22, -5.2, -1.6, -14, 5.2, 0);
    wmo.addBox(-14, -18.2, -0.6, 18.2, 18.2, 0);
    wmo.addQuadSlope(18, -10.2, 0, 21, 10.2, 0.9);
    wmo.addBox(21, -10.2, 0.3, 26.2, 10.2, 0.9);

    // Outer perimeter walls (real architectural thickness & doorway arch)
    wmo.addBox(-38.8, -5.8, -1.8, -22, -5.0, 4.6); // south corridor wall
    wmo.addBox(-38.8, 5.0, -1.8, -22, 5.8, 4.6);  // north corridor wall
    wmo.addBox(-38.8, -5.8, -1.8, -38.0, 5.8, 4.6); // corridor entrance wall
    // Entry threshold arch pillars & lintel above doorway (y in -5..5, x=-15..-13.5)
    wmo.addBox(-15.0, -18.8, -0.2, -13.6, -5.0, 5.2);
    wmo.addBox(-15.0, 5.0, -0.2, -13.6, 18.8, 5.2);
    wmo.addBox(-15.0, -5.4, 3.8, -13.6, 5.4, 5.4); // archway lintel!
    // Main boss chamber outer walls + dais alcoves
    wmo.addBox(-14.2, -18.8, -0.2, 18.4, -18.0, 5.4);
    wmo.addBox(-14.2, 18.0, -0.2, 18.4, 18.8, 5.4);
    wmo.addBox(18.0, -18.8, 0, 18.8, -10.0, 5.4);
    wmo.addBox(18.0, 10.0, 0, 18.8, 18.8, 5.4);
    wmo.addBox(26.0, -10.8, 0.4, 26.8, 10.8, 5.8);
    // Two stepped columns standing in the pillar cutouts [2..6, -10..-6] & [2..6, 6..10] (4.2 yd tall so default 4.5 yd cut keeps stone caps intact)
    for (const cy of [-8, 8]) {
      wmo.addBox(2.0, cy - 2.0, 0, 6.0, cy + 2.0, 0.5);
      wmo.addBox(2.4, cy - 1.6, 0.5, 5.6, cy + 1.6, 3.8);
      wmo.addBox(1.8, cy - 2.2, 3.7, 6.2, cy + 2.2, 4.2);
    }
    // Stacked upper loft / gallery & ceiling slab (tests dollhouse y+6 cutaway!)
    wmo.addBox(2.0, 34.0, 8.0, 22.0, 42.0, 8.6);
    wmo.addBox(2.0, 34.0, 8.6, 22.0, 34.8, 12.2);
    wmo.addBox(-14.0, -18.0, 9.5, 18.0, 18.0, 10.2); // high cavern ceiling (> focus+6 -> clipped!)

    const m2 = makeBuilder(2001, "Dungeon Braziers & Altar", "m2");
    m2.addBox(22.2, -2.0, 0.9, 24.4, 2.0, 2.2); // boss altar slab
    m2.addBox(-12.2, -7.2, 0, -10.6, -5.6, 1.8); // brazier left of archway
    m2.addBox(-12.2, 5.6, 0, -10.6, 7.2, 1.8);  // brazier right of archway
    m2.addBox(-34.0, -4.4, -1.6, -32.4, -2.8, -0.4); // corridor crate
    m2.addBox(-34.0, 2.8, -1.6, -32.4, 4.4, -0.4);

    const i1 = wmo.finish();
    const i2 = m2.finish();
    return { map: 389, instances: [i1, i2], triangles: i1.triangles + i2.triangles };
  }

  // Smooth live position/facing interpolator between ~1-2s snapshots, with velocity extrapolation capped at 1s.
  function createLiveInterpolator() {
    let snapAt = 0, movingUntil = 0;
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
      const dtMs = entries.size ? nowMs - snapAt : 1500;
      const dtSec = Math.max(0.1, dtMs / 1000);
      spanMs = Math.max(250, Math.min(2500, dtMs));
      movingUntil = 0;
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
        if (vx || vy || vz) movingUntil = nowMs + spanMs + 1000;
        else if (from.x !== b.x || from.y !== b.y || from.z !== b.z || from.facing !== b.facing ||
                 from.hp !== b.hp || from.power !== b.power) movingUntil = Math.max(movingUntil, nowMs + spanMs);
        next.set(b.id, { from, to: b, vx, vy, vz });
      }
      entries.clear();
      for (const [k, v] of next) entries.set(k, v);
      snapAt = nowMs;
    }

    function clear() {
      snapAt = movingUntil = 0;
      spanMs = 1500;
      entries.clear();
    }

    return { push, sample: sampleAt, moving: now => now < movingUntil, clear };
  }

  function feedStatus(mode, ansState, lastFrameMs, nowMs, isDemo, paused, frameAgeMs) {
    if (isDemo) return { kind: paused ? "stale" : "demo", label: paused ? "Demo (Paused)" : "Demo", staleSec: 0 };
    if (mode === "replay") return { kind: paused ? "stale" : "live", label: paused ? "Replay (Paused)" : "Replay", staleSec: 0 };
    if (paused) return { kind: "stale", label: "Live (Paused)", staleSec: 0 };
    if (ansState === "no-serve" || !lastFrameMs) return { kind: "nofeed", label: "No feed", staleSec: 0 };
    if (ansState === "waiting") return { kind: "stale", label: "Waiting", staleSec: 0 };
    const elapsed = Math.max(0, nowMs - lastFrameMs);
    const baseAge = (Number.isFinite(frameAgeMs) && frameAgeMs >= 0) ? frameAgeMs : 0;
    const totalAge = elapsed + baseAge;
    if (totalAge > 8000) {
      const s = Math.max(8, Math.round(totalAge / 1000));
      return { kind: "stale", label: "Stale " + s + "s", staleSec: s };
    }
    return { kind: "live", label: "Live", staleSec: 0 };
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
    const ooc = !!(opts && opts.ooc);
    const extraTotems = !!(opts && opts.extraTotems);
    const DURATION = 45;
    const BASE_EPOCH = 1734270000000;
    let lastEmitTick = -1;

    function unitPos(cx, cy, r, ang) {
      return { x: +(cx + Math.cos(ang) * r).toFixed(2), y: +(cy + Math.sin(ang) * r).toFixed(2) };
    }

    function oocFrame(tSec, nowEpochMs) {
      const wall = nowEpochMs || (BASE_EPOCH + Math.round(tSec * 1000));
      const base = dungeon ? { x: -16, y: 0.5 } : { x: -10, y: 0 };
      const units = [
        {
          id: "u-tank", name: "Aldric", kind: "agent", class: "warrior", role: "tank", level: 60, race: 1, gender: 0,
          x: base.x + 2.5, y: base.y, z: 0, facing: 0,
          hp: 6800, max_hp: 6800, power: 0, max_power: 100, power_type: "rage", target: "", action: "",
          auras: [{ id: 1243, name: "Power Word: Fortitude", stacks: 1, left_ms: 1740000, debuff: false, dispel: "magic" }],
        },
        {
          id: "u-heal", name: "Lyra", kind: "party", class: "priest", role: "heal", level: 60, race: 4, gender: 1,
          x: base.x - 2.2, y: base.y + 1.8, z: 0, facing: 0.2,
          hp: 3400, max_hp: 3400, power: 4100, max_power: 4800, power_type: "mana", target: "", action: "",
          cast: "Drink", cast_info: { id: 1137, name: "Drink", left_ms: 12000, total_ms: 20000, cend_ms: wall + 12000, school: "holy" },
          auras: [{ id: 1243, name: "Power Word: Fortitude", stacks: 1, left_ms: 1740000, debuff: false, dispel: "magic" }],
        },
        {
          id: "u-mage", name: "Vaelen", kind: "party", class: "mage", role: "dps", level: 60, race: 10, gender: 0,
          x: base.x - 1.5, y: base.y - 2.2, z: 0, facing: -0.1,
          hp: 2900, max_hp: 2900, power: 4200, max_power: 4200, power_type: "mana", target: "", action: "",
          auras: [{ id: 1459, name: "Arcane Intellect", stacks: 1, left_ms: 1740000, debuff: false, dispel: "magic" }],
        },
        {
          id: "u-rogue", name: "Kaelith", kind: "party", class: "rogue", role: "dps", level: 60, race: 4, gender: 0,
          x: base.x + 1.1, y: base.y - 1.4, z: 0, facing: 0.1,
          hp: 3500, max_hp: 3500, power: 100, max_power: 100, power_type: "energy", target: "", action: "",
          auras: [],
        },
        {
          id: "u-lock", name: "Soren", kind: "party", class: "warlock", role: "dps", level: 60, race: 1, gender: 0,
          x: base.x - 3.0, y: base.y - 0.6, z: 0, facing: 0.05,
          hp: 3200, max_hp: 3200, power: 3650, max_power: 3900, power_type: "mana", target: "", action: "",
          auras: [],
        },
        {
          id: "u-pet-vw", name: "Torghast", kind: "pet", owner: "u-lock", summon: "pet", class: "warlock",
          x: base.x - 1.6, y: base.y + 0.6, z: 0, facing: 0.1, hp: 92, max_hp: 100, target: "",
        },
        {
          id: "u-pet-wolf", name: "Timber Wolf", kind: "pet", owner: "u-tank", summon: "pet", class: "hunter",
          x: base.x + 1.4, y: base.y + 1.5, z: 0, facing: 0.2, hp: 100, max_hp: 100, target: "",
        },
        {
          id: "u-totem-fire", name: "Searing Totem", kind: "pet", owner: "u-heal", summon: "totem", class: "shaman",
          x: base.x - 0.4, y: base.y + 2.5, z: 0, facing: 0, hp: 100, max_hp: 100,
        },
        {
          id: "u-totem-water", name: "Mana Spring Totem", kind: "pet", owner: "u-heal", summon: "totem", class: "shaman",
          x: base.x - 1.2, y: base.y + 2.5, z: 0, facing: 0, hp: 100, max_hp: 100,
        },
        {
          id: "u-guardian", name: "Arcane Guardian", kind: "pet", owner: "u-mage", summon: "guardian", class: "mage",
          x: base.x - 2.6, y: base.y - 1.7, z: 0, facing: -0.2, hp: 96, max_hp: 100,
        },
        {
          id: "u-boss", name: "Mutanus the Devourer", kind: "hostile", rank: "boss", level: 62, display_id: 11262,
          x: dungeon ? 8 : 12, y: 0, z: 0, facing: Math.PI,
          hp: 120000, max_hp: 120000, power: 30000, max_power: 30000, power_type: "mana",
          target: "", dead: false, action: "",
          auras: [],
        },
      ];
      const meters = {
        window_s: 10,
        last_fight_ms: 41000,
        units: [],
        fight: {
          name: "Entry Guard Pack",
          fight_ms: 41000,
          units: [
            { id: "u-mage", name: "Vaelen", class: "mage", role: "dps", damage: 29280, healing: 0, taken: 1420, deaths: 0, dps: 714.1, hps: 0, dmg_spells: [{ spell: "Fireball", school: "fire", amount: 21100, hits: 19, crits: 5 }, { spell: "Fire Blast", school: "fire", amount: 5260, hits: 7, crits: 2 }, { spell: "Ignite", school: "fire", amount: 2920, hits: 14, crits: 0 }], heal_spells: [] },
            { id: "u-rogue", name: "Kaelith", class: "rogue", role: "dps", damage: 26480, healing: 0, taken: 610, deaths: 0, dps: 645.9, hps: 0, dmg_spells: [{ spell: "Melee", school: "physical", amount: 11650, hits: 41, crits: 9 }, { spell: "Sinister Strike", school: "physical", amount: 9010, hits: 18, crits: 4 }, { spell: "Eviscerate", school: "physical", amount: 5820, hits: 5, crits: 2 }], heal_spells: [] },
            { id: "u-lock", name: "Soren", class: "warlock", role: "dps", damage: 24170, healing: 980, taken: 490, deaths: 0, dps: 589.5, hps: 23.9, dmg_spells: [{ spell: "Shadow Bolt", school: "shadow", amount: 16440, hits: 17, crits: 4 }, { spell: "Corruption", school: "shadow", amount: 7730, hits: 14, crits: 0 }], heal_spells: [] },
            { id: "u-tank", name: "Aldric", class: "warrior", role: "tank", damage: 10180, healing: 0, taken: 19840, deaths: 0, dps: 248.3, hps: 0, dmg_spells: [{ spell: "Melee", school: "physical", amount: 5700, hits: 21, crits: 3 }, { spell: "Shield Slam", school: "physical", amount: 4480, hits: 8, crits: 1 }], heal_spells: [] },
            { id: "u-heal", name: "Lyra", class: "priest", role: "heal", damage: 0, healing: 23080, taken: 940, deaths: 0, dps: 0, hps: 562.9, dmg_spells: [], heal_spells: [{ spell: "Greater Heal", school: "holy", amount: 17540, hits: 15, crits: 3 }, { spell: "Renew", school: "holy", amount: 5540, hits: 18, crits: 0 }] },
          ],
        },
      };
      const run = normalizeRun({
        plan: dungeon ? "wailing_caverns" : "training_arena",
        state: "running",
        step: 2,
        steps: 5,
        leg: 2,
        kind: "pull",
        phase: "resting · 1 drinking",
        label: "Entry Guard Pack",
        commander: "Aldric",
        plan_steps: [
          { i: 0, k: "move", x: -34, y: 0, n: "Entry Corridor" },
          { i: 1, k: "pull", x: -16, y: 1, r: 5, n: "Entry Guard Pack" },
          { i: 2, k: "pull", x: -8, y: -11, r: 4.5, sk: true, n: "Optional Patrol" },
          { i: 3, k: "boss", x: 8, y: 0, r: 8, n: "Mutanus the Devourer" },
          { i: 4, k: "loot", x: 23, y: 0, n: "Cleansed Chest" },
        ],
      });
      return {
        mode: "live", state: "live", demo: true, agent: "demo-party", map: 389,
        fight: null,
        run,
        units, meters, events: [],
        chat: [{ t: 1, kind: "chat", text: "Drinking for mana before Mutanus." }],
      };
    }

    function frameAt(tSec, nowEpochMs) {
      if (ooc) return oocFrame(tSec, nowEpochMs);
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
          id: "u-pet-vw", name: "Torghast", kind: "pet", owner: "u-lock", summon: "pet", class: "warlock",
          x: +(bx - 2.2).toFixed(2), y: +(by - 2.4).toFixed(2), z: 0, facing: bossFacing,
          hp: 84, max_hp: 100, target: "u-boss", action: killed ? "" : "attack",
        },
        {
          id: "u-pet-wolf", name: "Timber Wolf", kind: "pet", owner: "u-tank", summon: "pet", class: "hunter",
          x: +(bx - 1.6).toFixed(2), y: +(by + 2.8).toFixed(2), z: 0, facing: faceToward(tankP, bossObj),
          hp: 91, max_hp: 100, target: "u-boss", action: killed ? "" : "attack",
        },
        {
          id: "u-totem-fire", name: "Searing Totem", kind: "pet", owner: "u-heal", summon: "totem", class: "shaman",
          x: +(healP.x + 2.2).toFixed(2), y: +(healP.y - 1.2).toFixed(2), z: 0, facing: 0, hp: 100, max_hp: 100,
        },
        {
          id: "u-totem-water", name: "Mana Spring Totem", kind: "pet", owner: "u-heal", summon: "totem", class: "shaman",
          x: +(healP.x + 1.5).toFixed(2), y: +(healP.y - 2.2).toFixed(2), z: 0, facing: 0, hp: 100, max_hp: 100,
        },
        ...(extraTotems ? [
          {
            id: "u-totem-earth", name: "Tremor Totem", kind: "pet", owner: "u-heal", summon: "totem", class: "shaman",
            x: +(healP.x + 0.4).toFixed(2), y: +(healP.y - 2.0).toFixed(2), z: 0, facing: 0, hp: 100, max_hp: 100,
          },
          {
            id: "u-totem-air", name: "Windfury Totem", kind: "pet", owner: "u-heal", summon: "totem", class: "shaman",
            x: +(healP.x + 1.3).toFixed(2), y: +(healP.y - 0.8).toFixed(2), z: 0, facing: 0, hp: 100, max_hp: 100,
          },
        ] : []),
        {
          id: "u-guardian", name: "Arcane Guardian", kind: "pet", owner: "u-mage", summon: "guardian", class: "mage",
          x: +(mageP.x + 2.0).toFixed(2), y: +(mageP.y + 1.5).toFixed(2), z: 0, facing: faceToward(mageP, bossObj),
          hp: 88, max_hp: 100, target: mageTarget, action: killed ? "" : "attack",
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
          if (tick % 5 === 0) {
            events.push({ t: wall + 35, kind: "damage", src: "u-pet-vw", dst: "u-boss", spell: "Torment", spell_id: 3716, amount: 620, crit: true, school: "shadow" });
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
      const ftSec = Math.max(1, t);
      const dmgMage = Math.round(714 * t * mult);
      const dmgRogue = Math.round(646 * t * mult);
      const dmgLock = Math.round(590 * t * mult);
      const dmgTank = Math.round(248 * t * mult);
      const healPriest = Math.round(563 * t * mult);
      const meters = {
        window_s: 10,
        units: [
          { id: "u-mage", name: "Vaelen", class: "mage", dps: +(714.2 * mult).toFixed(1), hps: 0, dmg: dmgMage, heal: 0 },
          { id: "u-rogue", name: "Kaelith", class: "rogue", dps: +(645.9 * mult).toFixed(1), hps: 0, dmg: dmgRogue, heal: 0 },
          { id: "u-lock", name: "Soren", class: "warlock", dps: +(589.6 * mult).toFixed(1), hps: 0, dmg: dmgLock, heal: 0 },
          { id: "u-tank", name: "Aldric", class: "warrior", dps: +(248.4 * mult).toFixed(1), hps: 0, dmg: dmgTank, heal: 0 },
          { id: "u-heal", name: "Lyra", class: "priest", dps: 0, hps: +(562.8 * mult).toFixed(1), dmg: 0, heal: healPriest },
        ],
        fight: {
          fight_ms: Math.round(ftSec * 1000),
          units: [
            {
              id: "u-mage", name: "Vaelen", class: "mage", role: "dps",
              damage: dmgMage, healing: 0, overheal: 0, taken: Math.round(t * 42), deaths: 0,
              dps: +(dmgMage / ftSec).toFixed(1), hps: 0,
              dmg_spells: [
                { spell: "Fireball", school: "fire", amount: Math.round(dmgMage * 0.72), hits: Math.max(1, Math.round(t / 2)), crits: Math.max(0, Math.round(t / 6)) },
                { spell: "Fire Blast", school: "fire", amount: Math.round(dmgMage * 0.18), hits: Math.max(1, Math.round(t / 6)), crits: 1 },
                { spell: "Ignite", school: "fire", amount: Math.round(dmgMage * 0.10), hits: Math.max(1, Math.round(t / 2)), crits: 0 },
              ],
              heal_spells: [],
            },
            {
              id: "u-rogue", name: "Kaelith", class: "rogue", role: "dps",
              damage: dmgRogue, healing: 0, overheal: 0, taken: Math.round(t * 18), deaths: 0,
              dps: +(dmgRogue / ftSec).toFixed(1), hps: 0,
              dmg_spells: [
                { spell: "Melee", school: "physical", amount: Math.round(dmgRogue * 0.44), hits: Math.max(1, Math.round(t * 1.1)), crits: Math.max(0, Math.round(t / 4)) },
                { spell: "Sinister Strike", school: "physical", amount: Math.round(dmgRogue * 0.34), hits: Math.max(1, Math.round(t / 2.2)), crits: Math.max(0, Math.round(t / 8)) },
                { spell: "Eviscerate", school: "physical", amount: Math.round(dmgRogue * 0.22), hits: Math.max(1, Math.round(t / 7)), crits: 1 },
              ],
              heal_spells: [],
            },
            {
              id: "u-lock", name: "Soren", class: "warlock", role: "dps",
              damage: dmgLock, healing: Math.round(t * 24), overheal: 0, taken: Math.round(t * 15), deaths: 0,
              dps: +(dmgLock / ftSec).toFixed(1), hps: 24,
              dmg_spells: [
                { spell: "Shadow Bolt", school: "shadow", amount: Math.round(dmgLock * 0.68), hits: Math.max(1, Math.round(t / 2.4)), crits: Math.max(0, Math.round(t / 9)) },
                { spell: "Corruption", school: "shadow", amount: Math.round(dmgLock * 0.32), hits: Math.max(1, Math.round(t / 3)), crits: 0 },
              ],
              heal_spells: [{ spell: "Siphon Life", school: "shadow", amount: Math.round(t * 24), hits: Math.max(1, Math.round(t / 3)), crits: 0 }],
            },
            {
              id: "u-tank", name: "Aldric", class: "warrior", role: "tank",
              damage: dmgTank, healing: 0, overheal: 0, taken: Math.round(t * 510), deaths: 0,
              dps: +(dmgTank / ftSec).toFixed(1), hps: 0,
              dmg_spells: [
                { spell: "Melee", school: "physical", amount: Math.round(dmgTank * 0.56), hits: Math.max(1, Math.round(t / 2)), crits: 1 },
                { spell: "Shield Slam", school: "physical", amount: Math.round(dmgTank * 0.44), hits: Math.max(1, Math.round(t / 5)), crits: 0 },
              ],
              heal_spells: [],
            },
            {
              id: "u-heal", name: "Lyra", class: "priest", role: "heal",
              damage: 0, healing: healPriest, overheal: Math.round(healPriest * 0.14), taken: Math.round(t * 28), deaths: 0,
              dps: 0, hps: +(healPriest / ftSec).toFixed(1),
              dmg_spells: [],
              heal_spells: [
                { spell: "Greater Heal", school: "holy", amount: Math.round(healPriest * 0.76), hits: Math.max(1, Math.round(t / 2.5)), crits: Math.max(0, Math.round(t / 8)) },
                { spell: "Renew", school: "holy", amount: Math.round(healPriest * 0.24), hits: Math.max(1, Math.round(t / 3)), crits: 0 },
              ],
            },
          ],
        },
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

  const api = { TILE_YARDS, TILE_GRID, MAX_TILES, SPEEDS, KINDS, CLASS_COLORS, SCHOOL_COLORS, TOTEM_COLORS, worldPos, tileOf, tileExtent, selectTiles, sceneURL, liveURL,
    recordsURL, replayURL, vmapURL, assetURL, indexURL, terrainURL, placementsURL, globalPlacementsURL, modelURL, iconURL, tileKey, tileOfKey,
    miniPath, miniPaths, miniURL, castModel, castProgress, castLeftMs, speedOf, miniClip, thirdPersonYaw, nextUnit,
    tokenColor, unitClassColor, classColor, hpColor, powerColor, schoolColor, roleKind, roleColor, ringRadius, mixHex,
    normalizeIndex, normalizePlacements, availableTiles, normalizeAuras, normalizeShape, shapeParams, writeShapeParams, normalizeFight, normalizeRun, prettifyPlanName,
    markerModel, facingYaw, answerMap, fraction, interpolate, shortAngle, newTimeline, setRate, seek, playPause, advance,
    cleanText, setText, normalizeAnswer, normalizeScene, statusText, recordLabel, pollDue, formatMMSS, formatCompactNum,
    pickBoss, resolveTarget, isHostileEngaged, computeAutoFrame, isBeastName, creatureArchetype, creatureScaleSpec, shouldShowHostilePlate, classifyVmapTerrain, extractElevationInfo, computeAutoCutHeight, stepElevation, formatElevationLabel, isTotemUnit, totemElement, totemColor, summonSilhouette, shortOwnerName, shortOwnedChipName, isWalkableFloorHit, planWorldLabels, resolveFCTOverlap, createFCTRateLimiter, normalizeQuality, pickQualityForFrameMs, isRangedSpellHit, safeUnitName, eventKey, formatEventText, createEventStore, filterEvents, planFCTBatch, extractBoundaryEdges, mergeCollinearEdges, extractVerticalLevels, createCastTimeline, buildFightRecap,
    createFightMeterTracker, normalizeMeters, decodeBase64Bytes, encodeBase64Bytes, decodeVmapInstance, decodeVmapAnswer, createDungeonDemoVmap,
    createLiveInterpolator, feedStatus, createDungeonDemoScene, createDemoFeed };
  if (typeof module !== "undefined" && module.exports) module.exports = api; else root.View3DCore = api;
})(typeof self !== "undefined" ? self : this);
