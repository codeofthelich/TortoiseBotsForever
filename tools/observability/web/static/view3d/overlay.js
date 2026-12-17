"use strict";
// Combat HUD overlay calibrated to .design-spec.md:
// Top-centre Encounter Bar + 4-chip ability strip, left Party Frame (max 3 debuffs, status HP thresholds),
// right 3-mode Accordion Meter (Damage | Healing | Taken, Fight | 10 s), bottom-centre 1-line Important ticker,
// bottom-right collapsible Log drawer (closed by default), optional Selected-Unit Popover, and Top-bar Run Breadcrumb.
// Every string comes from Core.setText / textContent (never innerHTML).
(function (root) {
  const Core = root.View3DCore || (typeof require !== "undefined" ? require("./core.js") : null);
  const SHOWN = 6;
  const LOG_SHOWN = 40;
  const RACES = { 1: "Human", 2: "Orc", 3: "Dwarf", 4: "Night Elf", 5: "Undead", 6: "Tauren", 7: "Gnome", 8: "Troll", 10: "Blood Elf", 11: "Draenei" };

  function lastLines(list, n) {
    const out = [];
    const src = Array.isArray(list) ? list : [];
    for (let i = Math.max(0, src.length - n); i < src.length; i++) {
      const line = src[i] || {};
      out.push({ kind: line.kind || "", text: Core.cleanText(line.text || "", 200) });
    }
    return out;
  }

  function formatShortNum(n) {
    const v = Math.max(0, +n || 0);
    if (v >= 1000000) return (v / 1000000).toFixed(2) + "M";
    if (v >= 10000) return (v / 1000).toFixed(1) + "k";
    return Math.round(v).toLocaleString("en-US");
  }

  function formatLeftMs(ms) {
    const s = Math.max(0, (+ms || 0) / 1000);
    if (s >= 60) return Math.floor(s / 60) + "m";
    return s > 0 ? Math.max(1, Math.round(s)) + "s" : "";
  }

  function auraShortName(name) {
    const clean = Core.cleanText(name || "?", 24);
    if (clean.length <= 10) return clean;
    const words = clean.split(/\s+/).filter(Boolean);
    if (words.length >= 2 && words[0].length <= 8) return words[0] + "…";
    return clean.slice(0, 9) + "…";
  }

  function auraTitle(a, leftText) {
    const parts = [a.name];
    if (a.stacks > 1) parts.push(a.stacks + " stacks");
    if (leftText) parts.push(leftText);
    if (a.debuff) parts.push((a.dispel ? a.dispel + " " : "") + "debuff");
    else parts.push("buff");
    return parts.join(" · ");
  }

  function castView(c, text, nowMs, sampleMs, targetName) {
    const cm = Core.castModel(c, text);
    if (!cm) return null;
    const progress = Core.castProgress(cm, nowMs, sampleMs);
    const leftMs = Core.castLeftMs(cm, nowMs, sampleMs);
    return {
      id: cm.id,
      name: Core.cleanText(cm.name, 48),
      targetName: targetName ? Core.cleanText(targetName, 24) : "",
      total: cm.total,
      leftMs,
      leftText: cm.total > 0 ? (leftMs / 1000).toFixed(1) + "s" : "…",
      progress,
      pulse: cm.total === 0,
      channel: cm.channel,
      interruptible: cm.interruptible,
      school: cm.school,
      color: Core.schoolColor(cm.school, "#e6b450"),
    };
  }

  function frameOf(u, nowMs, sampleMs, byId, allUnits) {
    const maxHp = Math.max(0, +u.max_hp || 0);
    const hp = Math.max(0, +u.hp || 0);
    const maxPw = Math.max(0, +u.max_power || 0);
    const pw = Math.max(0, +u.power || 0);
    const hpFrac = Core.fraction(hp, maxHp);
    const pwFrac = Core.fraction(pw, maxPw);
    const klass = Core.cleanText(u.class || "", 24).toLowerCase();
    const isPct = (u.kind === "hostile" || u.kind === "neutral" || u.kind === "pet") && maxHp === 100;
    const raceName = RACES[Math.trunc(+u.race) || 0] || "";
    const roleStr = Core.cleanText(u.role || "", 16);
    const roleKind = (u.kind === "agent" && !roleStr) ? "" : Core.roleKind(u.role, klass);
    let castTarget = "";
    const cRaw = u.cast_info || (typeof u.cast === "object" ? u.cast : null);
    const rawTgtId = (cRaw && cRaw.target) || u.target || "";
    if (rawTgtId && byId) {
      const resolved = Core.resolveTarget(Object.assign({}, u, { target: rawTgtId }), allUnits, byId);
      castTarget = resolved ? resolved.name : Core.safeUnitName(rawTgtId, byId, null, true);
    }
    const ownerId = u.owner ? String(u.owner) : "";
    const ownerU = ownerId && byId ? byId.get(ownerId) : null;
    const ownerName = ownerU && ownerU.name ? Core.cleanText(ownerU.name, 28) : "";
    const summonKind = Core.cleanText(u.summon || (u.kind === "pet" ? "pet" : ""), 16).toLowerCase();
    const isTotem = Core.isTotemUnit(u);
    return {
      id: String(u.id || ""),
      name: Core.cleanText(u.name || "?", 48),
      kind: u.kind || "neutral",
      class: klass,
      classColor: Core.classColor(klass, u.kind || "neutral"),
      race: raceName,
      role_kind: roleKind,
      rank: Core.cleanText(u.rank || "", 16).toLowerCase(),
      owner: ownerId,
      ownerName,
      summon: isTotem ? "totem" : summonKind,
      totemElement: isTotem ? Core.totemElement(u.name) : "",
      level: Math.trunc(+u.level) || 0,
      hp: hpFrac,
      hpPct: maxHp > 0 ? Math.round(hpFrac * 100) + "%" : "",
      isPct,
      power: pwFrac,
      maxPower: maxPw,
      powerColor: Core.powerColor(u.power_type),
      powerType: Core.cleanText(u.power_type || "", 16).toLowerCase(),
      dead: !!u.dead,
      hpText: isPct ? Math.round(hp) + "%" : (formatShortNum(hp) + "/" + formatShortNum(maxHp)),
      powerText: maxPw > 0 ? formatShortNum(pw) + "/" + formatShortNum(maxPw) : "",
      cast: castView(u.cast_info, u.cast, nowMs, sampleMs, castTarget),
      auras: Core.normalizeAuras(u.auras).map((a) => {
        const leftText = formatLeftMs(a.left_ms);
        return {
          id: a.id,
          name: a.name,
          abbr: auraShortName(a.name),
          title: auraTitle(a, leftText),
          stacks: a.stacks,
          left_ms: a.left_ms,
          leftText,
          debuff: a.debuff,
          dispel: a.dispel,
        };
      }),
    };
  }

  function formatElapsed(startedMs, nowEpochMs) {
    if (!(startedMs > 0) || !(nowEpochMs > startedMs)) return "00:00";
    return Core.formatMMSS((nowEpochMs - startedMs) / 1000);
  }

  // Pure overlay view model for one frame.
  function overlayModel(answer, selectedId, opts) {
    opts = opts || {};
    const nowMs = opts.nowMs || Date.now();
    const sampleMs = opts.sampleMs != null ? opts.sampleMs : null;
    const nowEpoch = opts.nowEpochMs || Date.now();
    const logFilter = opts.logFilter || "important";
    const units = Array.isArray(answer && answer.units) ? answer.units : [];
    const byId = new Map();
    for (const u of units) if (u && u.id != null) byId.set(String(u.id), u);

    const partyRaw = units.filter((u) => u && (u.kind === "agent" || u.kind === "party"));
    const partyIds = new Set(partyRaw.map((u) => String(u.id)));
    const partyTargets = new Set();
    for (const u of partyRaw) if (u.target != null) partyTargets.add(String(u.target));

    let selected = null, target = null;
    if (selectedId) selected = byId.get(String(selectedId)) || null;
    if (!selected && partyRaw.length) selected = partyRaw.find((u) => u.kind === "agent") || partyRaw[0];
    if (selected && selected.target) {
      const st = Core.resolveTarget(selected, units, byId);
      if (st) target = st;
      else {
        const safe = Core.safeUnitName(selected.target, byId, null, true);
        if (safe) target = { id: selected.target, name: safe, kind: "neutral", hp: 0, max_hp: 0 };
      }
    }

    const popoverUnit = opts.popoverUnitId ? byId.get(String(opts.popoverUnitId)) || null : null;

    const bossRaw = Core.pickBoss(units, selectedId);
    let boss = null;
    let bossTargetId = "";
    if (bossRaw) {
      const bf = frameOf(bossRaw, nowMs, sampleMs, byId, units);
      const bt = bossRaw.target ? Core.resolveTarget(bossRaw, units, byId) : null;
      bossTargetId = bt ? String(bt.id) : "";
      const engaged = Core.isHostileEngaged(bossRaw, units, byId, partyIds, partyTargets);
      const samePackCount = (!bf.rank || bf.rank === "elite")
        ? units.filter((u) => u && u.kind === "hostile" && !u.dead && u.name === bossRaw.name && Core.isHostileEngaged(u, units, byId, partyIds, partyTargets)).length
        : 1;
      boss = Object.assign(bf, {
        selected: selected && String(selected.id) === String(bossRaw.id),
        engaged,
        packCount: samePackCount,
        targetName: bt ? Core.cleanText(bt.name || "?", 32) : (bossRaw.target ? Core.safeUnitName(bossRaw.target, byId, null, true) : ""),
        targetColor: bt ? Core.classColor(bt.class, bt.kind) : "#eef2f6",
      });
    }

    // Check for active combat / engaged hostiles so Encounter Bar hides out of combat.
    const engagedHostiles = units.filter((u) => u && u.kind === "hostile" && !u.dead && Core.isHostileEngaged(u, units, byId, partyIds, partyTargets));
    const fightRaw = Core.normalizeFight(answer && answer.fight);
    const inCombat = !!(fightRaw && fightRaw.state === "combat") || engagedHostiles.length > 0;

    let trash = null;
    if (inCombat && (!boss || (!boss.engaged && (!fightRaw || fightRaw.state === "ended"))) && engagedHostiles.length) {
      const hpSum = engagedHostiles.reduce((s, u) => s + Math.max(0, +u.hp || 0), 0);
      const maxSum = Math.max(1, engagedHostiles.reduce((s, u) => s + Math.max(0, +u.max_hp || 0), 0));
      trash = { count: engagedHostiles.length, hp: hpSum / maxSum };
    }

    const fight = fightRaw ? {
      name: fightRaw.name || (boss ? boss.name : "Encounter"),
      state: fightRaw.state,
      started_ms: fightRaw.started_ms,
      elapsed: formatElapsed(fightRaw.started_ms, nowEpoch),
    } : null;

    // Collect active pets/totems/summons/guardians per owner (never party rows).
    const petByOwner = new Map();
    const ownedByOwner = new Map();
    const elemRank = { fire: 1, earth: 2, water: 3, air: 4, neutral: 5 };
    for (const u of units) {
      if (!u || u.kind !== "pet" || u.dead || !u.owner) continue;
      const sumKind = Core.cleanText(u.summon || "pet", 16).toLowerCase();
      const isTotem = Core.isTotemUnit(u);
      const k = String(u.owner);
      const pf = Core.fraction(+u.hp || 0, +u.max_hp || 100);
      const pct = Math.round(pf * 100);
      if (sumKind === "pet" && !isTotem && !petByOwner.has(k)) {
        petByOwner.set(k, { name: Core.cleanText(u.name || "Pet", 24), frac: pf, pct });
      }
      let list = ownedByOwner.get(k);
      if (!list) { list = []; ownedByOwner.set(k, list); }
      const element = isTotem ? Core.totemElement(u.name) : "";
      list.push({
        id: String(u.id || ""),
        name: Core.cleanText(u.name || "Pet", 32),
        shortName: Core.shortOwnedChipName(u.name || "Pet", isTotem),
        summon: isTotem ? "totem" : sumKind,
        element,
        accent: isTotem ? Core.totemColor(u.name) : Core.hpColor(pf),
        frac: pf,
        pct,
      });
    }
    for (const list of ownedByOwner.values()) {
      list.sort((a, b) => {
        const at = a.summon === "totem" ? 1 : 0;
        const bt = b.summon === "totem" ? 1 : 0;
        if (at !== bt) return at - bt;
        if (at && bt) return (elemRank[a.element] || 5) - (elemRank[b.element] || 5);
        return a.name.localeCompare(b.name);
      });
    }

    const followMode = opts.followMode || "fight";
    const followUnitId = opts.followUnitId ? String(opts.followUnitId) : "";
    const party = partyRaw.map((u, idx) => Object.assign(frameOf(u, nowMs, sampleMs, byId, units), {
      slot: idx + 1,
      selected: selected && String(selected.id) === String(u.id),
      followed: followMode === "unit" && String(u.id) === followUnitId,
      isBossTarget: !!(bossTargetId && String(u.id) === bossTargetId && !u.dead),
      pet: petByOwner.get(String(u.id)) || null,
      owned: ownedByOwner.get(String(u.id)) || [],
    }));

    const metricOpt = opts.metric
      ? { tab: opts.metric, scope: opts.scope || "now", fallbackFight: opts.fallbackFight }
      : { tab: opts.meterTab || "dmg", scope: opts.scope || "fight", fallbackFight: opts.fallbackFight };
    const meters = Core.normalizeMeters(answer && answer.meters, units, metricOpt);

    let allEvents;
    if (Array.isArray(opts.logLines)) {
      allEvents = opts.logLines.slice(0, LOG_SHOWN);
    } else {
      const rawEv = Array.isArray(answer && answer.events) ? answer.events : [];
      allEvents = [];
      for (let i = rawEv.length - 1; i >= 0 && allEvents.length < LOG_SHOWN; i--) {
        const ev = rawEv[i] || {};
        const t = +ev.t || 0;
        let timeText = ev.timeText || "00:00";
        if (!ev.timeText && fightRaw && fightRaw.started_ms > 0 && t >= fightRaw.started_ms) {
          timeText = Core.formatMMSS((t - fightRaw.started_ms) / 1000);
        } else if (!ev.timeText && t > 0 && t < 86400) {
          timeText = Core.formatMMSS(t);
        }
        const kind = Core.cleanText(ev.kind || "line", 24).toLowerCase();
        const srcU = ev.src ? byId.get(String(ev.src)) : null;
        const important = !!(ev.important != null ? ev.important : (
          kind === "death" || kind === "interrupt" || kind === "taunt" || kind === "start" || kind === "kill" || kind === "wipe" ||
          ((kind === "cast" || kind === "cast_start") && srcU && (srcU.rank === "boss" || srcU.rank === "elite"))
        ));
        allEvents.push({
          t,
          timeText,
          kind,
          school: Core.cleanText(ev.school || "", 16).toLowerCase(),
          crit: !!ev.crit,
          important,
          text: Core.formatEventText(ev, byId),
        });
      }
    }
    const events = Core.filterEvents(allEvents, logFilter);
    const importantEvents = Core.filterEvents(allEvents, "important");

    const rawBossTimeline = inCombat && Array.isArray(opts.bossTimeline) ? opts.bossTimeline : [];
    const bossTimeline = [];
    const chipMap = new Map();
    for (const entry of rawBossTimeline) {
      if (!entry) continue;
      const key = (entry.timeText || "") + "|" + entry.spell;
      const prev = chipMap.get(key);
      if (prev) {
        prev.count = (prev.count || 1) + 1;
        if (entry.state === "casting") prev.state = "casting";
      } else if (bossTimeline.length < 4) {
        const clone = Object.assign({}, entry, { count: 1 });
        chipMap.set(key, clone);
        bossTimeline.push(clone);
      }
    }
    const recap = opts.recap || Core.buildFightRecap(fightRaw, answer && answer.meters, allEvents, units, nowEpoch);
    const run = Core.normalizeRun(answer && answer.run);

    return {
      demo: !!(answer && answer.demo),
      hasUnits: units.length > 0,
      inCombat,
      selected: selected && frameOf(selected, nowMs, sampleMs, byId, units),
      popover: popoverUnit && frameOf(popoverUnit, nowMs, sampleMs, byId, units),
      target: target && frameOf(target, nowMs, sampleMs, byId, units),
      party,
      boss,
      trash,
      fight,
      run,
      meters,
      bossTimeline,
      recap,
      chat: lastLines(answer && answer.chat, SHOWN),
      events,
      allEventsCount: allEvents.length,
      importantEvents,
    };
  }

  function el(doc, tag, cls, parent) {
    const e = doc.createElement(tag);
    if (cls) e.className = cls;
    if (parent) parent.appendChild(e);
    return e;
  }

  function attr(e, k, v) { if (e && e.setAttribute) e.setAttribute(k, v); }
  function on(e, ev, fn) { if (e && e.addEventListener) e.addEventListener(ev, fn); }

  function renderDebuffs(doc, container, auras) {
    container.replaceChildren();
    const raw = Array.isArray(auras) ? auras.filter((a) => a && a.debuff) : [];
    const dedup = [];
    const byKey = new Map();
    for (const a of raw) {
      const k = (a.id > 0 ? String(a.id) : a.name.toLowerCase());
      const prev = byKey.get(k);
      if (prev) {
        prev.dupCount++;
        if (a.left_ms > prev.left_ms) { prev.left_ms = a.left_ms; prev.leftText = a.leftText; }
      } else {
        const item = Object.assign({}, a, { dupCount: 1 });
        byKey.set(k, item);
        dedup.push(item);
      }
    }
    container.hidden = !dedup.length;
    if (!dedup.length) return;
    const shown = Math.min(3, dedup.length);
    for (let i = 0; i < shown; i++) {
      const a = dedup[i];
      const badge = el(doc, "span", "v3d-aura" + (a.dispel ? " dispel-" + a.dispel : ""), container);
      attr(badge, "title", a.title);
      const txt = el(doc, "span", "", badge);
      const stkN = Math.max(a.stacks || 1, a.dupCount || 1);
      const timePart = a.leftText ? " " + a.leftText : "";
      const stkPart = stkN > 1 ? "×" + stkN : "";
      txt.textContent = a.abbr + stkPart + timePart;
    }
    if (dedup.length > 3) {
      const more = el(doc, "span", "v3d-aura-more", container);
      more.textContent = "+" + (dedup.length - 3);
    }
  }

  function createOverlay(doc, container, handlers) {
    handlers = handlers || {};
    const host = container;
    let currentBossId = "";
    let logFilter = "important";
    let meterTab = "dmg";
    let meterScope = "fight";
    // Collapse meter automatically only below 1200 px width (keeps Tier 2 visible at 1366x768).
    const vw = (doc && doc.defaultView && typeof doc.defaultView.innerWidth === "number")
      ? doc.defaultView.innerWidth
      : (typeof root.innerWidth === "number" ? root.innerWidth : (typeof globalThis !== "undefined" && typeof globalThis.innerWidth === "number" ? globalThis.innerWidth : 0));
    const defaultCollapsed = vw > 0 && vw < 1200;
    let meterCollapsed = defaultCollapsed;
    let expandedMeterId = "";
    let logOpen = false;
    let lastFightMeters = null;
    let lastFightDurationMs = 0;
    let lastFightName = "";
    let lastAnswer = null;
    let lastSelected = null;
    let lastOpts = {};
    const deadSinceMs = new Map();
    const colorByUnitId = new Map();
    let lastTickerKey = "";
    let lastTickerShownAt = 0;

    // 1. Left column: Compact Party Frame (max 260 px)
    const leftCol = el(doc, "div", "v3d-hud-left", host);
    const partyPanel = el(doc, "section", "v3d-panel v3d-party-panel", leftCol);
    const partyHead = el(doc, "div", "v3d-panel-head", partyPanel);
    el(doc, "span", "v3d-panel-title", partyHead).textContent = "Party";
    const partyList = el(doc, "div", "v3d-party-list", partyPanel);

    // 2. Top-centre column: Encounter Bar (560 px) + 4-chip Ability Strip
    const topCol = el(doc, "div", "v3d-hud-top", host);
    const bossCard = el(doc, "section", "v3d-panel v3d-boss-card", topCol);
    on(bossCard, "click", () => { if (currentBossId && handlers.onSelect) handlers.onSelect(currentBossId, { openPopover: true }); });
    const bossHead = el(doc, "div", "v3d-boss-head", bossCard);
    const bossId = el(doc, "div", "v3d-boss-id", bossHead);
    const bossRank = el(doc, "span", "v3d-rank-badge", bossId);
    const bossName = el(doc, "span", "v3d-boss-name", bossId);
    const fightTimer = el(doc, "span", "v3d-fight-timer", bossHead);
    const bossHpWrap = el(doc, "div", "v3d-bar v3d-boss-hp", bossCard);
    const bossHpFill = el(doc, "i", "", bossHpWrap);
    const bossHpText = el(doc, "div", "v3d-boss-hp-text", bossHpWrap);
    const bossHpVal = el(doc, "span", "", bossHpText);
    const bossHpPct = el(doc, "span", "", bossHpText);
    const bossCastWrap = el(doc, "div", "v3d-boss-cast", bossCard);
    const bossCastFill = el(doc, "i", "v3d-boss-cast-fill", bossCastWrap);
    bossCastWrap.hidden = true;
    const bossCastLabel = el(doc, "div", "v3d-boss-cast-label", bossCard);
    const bossCastName = el(doc, "span", "", bossCastLabel);
    const bossCastTime = el(doc, "span", "", bossCastLabel);
    bossCastLabel.hidden = true;
    const abilityStrip = el(doc, "div", "v3d-ability-strip", topCol);

    // 3. Right column: Accordion Meter (Damage | Healing | Taken, Fight | 10 s)
    const rightCol = el(doc, "div", "v3d-hud-right", host);
    const meterPanel = el(doc, "section", "v3d-panel v3d-meter-panel" + (meterCollapsed ? " is-collapsed" : ""), rightCol);
    const meterHead = el(doc, "div", "v3d-panel-head v3d-meter-head", meterPanel);
    const meterTabs = el(doc, "div", "v3d-tabs", meterHead);
    const meterTabBtns = new Map();
    for (const [k, label] of [["dmg", "Damage"], ["heal", "Healing"], ["taken", "Taken"]]) {
      const b = el(doc, "button", "v3d-tab" + (k === meterTab ? " is-active" : ""), meterTabs);
      b.type = "button";
      b.textContent = label;
      on(b, "click", () => {
        meterTab = k;
        for (const [key, btn] of meterTabBtns) btn.className = "v3d-tab" + (key === meterTab ? " is-active" : "");
        if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
      });
      meterTabBtns.set(k, b);
    }
    const meterCtrl = el(doc, "div", "v3d-meter-ctrl", meterHead);
    const meterScopeBtn = el(doc, "button", "v3d-tab is-active", meterCtrl);
    meterScopeBtn.type = "button";
    meterScopeBtn.textContent = "Fight";
    on(meterScopeBtn, "click", () => {
      meterScope = meterScope === "fight" ? "now" : "fight";
      if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
    });
    const meterCollapseBtn = el(doc, "button", "v3d-collapse-btn", meterCtrl);
    meterCollapseBtn.type = "button";
    meterCollapseBtn.textContent = meterCollapsed ? "+" : "−";
    on(meterCollapseBtn, "click", () => {
      meterCollapsed = !meterCollapsed;
      meterBody.hidden = meterCollapsed;
      meterCollapseBtn.textContent = meterCollapsed ? "+" : "−";
      meterPanel.className = "v3d-panel v3d-meter-panel" + (meterCollapsed ? " is-collapsed" : "");
    });
    const meterBody = el(doc, "div", "v3d-meter-body", meterPanel);
    meterBody.hidden = meterCollapsed;
    const meterMeta = el(doc, "div", "v3d-meter-meta", meterBody);
    const meterList = el(doc, "div", "v3d-meter-list", meterBody);

    // 3b. Compact Camera Follow & Perspective Controls (top-right under Meter, single Follow selector)
    const camPanel = el(doc, "section", "v3d-panel v3d-cam-panel", rightCol);
    attr(camPanel, "aria-label", "Camera follow and perspective");
    const followRow = el(doc, "div", "v3d-cam-row", camPanel);
    el(doc, "span", "v3d-cam-lbl", followRow).textContent = "Follow";
    const followBtnsBox = el(doc, "div", "v3d-cam-btns", followRow);
    const followFightBtn = el(doc, "button", "v3d-cam-btn is-active", followBtnsBox);
    followFightBtn.type = "button";
    followFightBtn.textContent = "Fight";
    attr(followFightBtn, "title", "Frame active fight (F)");
    on(followFightBtn, "click", () => { if (handlers.onSetFollow) handlers.onSetFollow("fight", ""); });
    const followSelect = el(doc, "select", "v3d-cam-select", followBtnsBox);
    attr(followSelect, "aria-label", "Follow one party member");
    on(followSelect, "change", () => {
      const val = followSelect.value;
      if (handlers.onSetFollow) handlers.onSetFollow(val ? "unit" : "fight", val || "");
    });

    const viewRow = el(doc, "div", "v3d-cam-row", camPanel);
    el(doc, "span", "v3d-cam-lbl", viewRow).textContent = "View";
    const viewBtnsBox = el(doc, "div", "v3d-cam-btns", viewRow);
    const viewButtons = new Map();
    const viewDefs = [
      ["tactical", "1 Tac", "Tactical top-down ~80° north up (1)"],
      ["iso", "2 Iso", "Isometric ~55° fight view (2)"],
      ["shoulder", "3 Shld", "Over-shoulder ~25° behind followed unit (3)"],
      ["free", "4 Free", "Free orbit, zoom & pan (4)"],
    ];
    for (const [vk, vlabel, vtitle] of viewDefs) {
      const vb = el(doc, "button", "v3d-cam-btn" + (vk === "iso" ? " is-active" : ""), viewBtnsBox);
      vb.type = "button";
      vb.textContent = vlabel;
      attr(vb, "title", vtitle);
      attr(vb, "data-view", vk);
      on(vb, "click", () => { if (handlers.onSetView) handlers.onSetView(vk); });
      viewButtons.set(vk, vb);
    }
    const resetViewChip = el(doc, "button", "v3d-reset-chip", camPanel);
    resetViewChip.type = "button";
    resetViewChip.textContent = "Reset view";
    resetViewChip.hidden = true;
    attr(resetViewChip, "title", "Return to Fight Isometric view (Esc)");
    on(resetViewChip, "click", () => { if (handlers.onResetView) handlers.onResetView(); });
    let lastFollowSig = "";

    // 4. Bottom-left Selected-Unit Popover (shown ONLY when clicking a unit)
    const selPop = el(doc, "aside", "v3d-panel v3d-sel-pop", host);
    selPop.hidden = true;
    const selHead = el(doc, "div", "v3d-sel-head", selPop);
    const selTitle = el(doc, "span", "v3d-sel-title", selHead);
    const selClose = el(doc, "button", "v3d-sel-close", selHead);
    selClose.type = "button";
    selClose.textContent = "×";
    on(selClose, "click", () => { if (handlers.onCloseSelection) handlers.onCloseSelection(); });
    const selSub = el(doc, "div", "v3d-sel-sub", selPop);
    const selHp = el(doc, "div", "v3d-sel-sub", selPop);
    const selAuras = el(doc, "div", "v3d-sel-sub", selPop);

    // 5. Bottom-centre 1-line Important Ticker (auto-fades after 6 s)
    const ticker = el(doc, "div", "v3d-ticker is-faded", host);

    // 6. Bottom-right Log Button + Collapsible 420 px Drawer (closed by default)
    const logAnchor = el(doc, "div", "v3d-log-anchor", host);
    const logDrawer = el(doc, "section", "v3d-panel v3d-log-drawer", logAnchor);
    logDrawer.hidden = true;
    const logHead = el(doc, "div", "v3d-panel-head", logDrawer);
    const logFilterRow = el(doc, "div", "v3d-tabs", logHead);
    const filterButtons = new Map();
    for (const [k, label] of [["important", "Important"], ["damage", "Damage"], ["heals", "Heals"], ["all", "All"]]) {
      const btn = el(doc, "button", "v3d-tab" + (k === logFilter ? " is-active" : ""), logFilterRow);
      btn.type = "button";
      btn.textContent = label;
      on(btn, "click", () => {
        logFilter = k;
        for (const [fk, fb] of filterButtons) fb.className = "v3d-tab" + (fk === logFilter ? " is-active" : "");
        if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
      });
      filterButtons.set(k, btn);
    }
    const logClose = el(doc, "button", "v3d-collapse-btn", logHead);
    logClose.type = "button";
    logClose.textContent = "×";
    on(logClose, "click", () => { logOpen = false; logDrawer.hidden = true; });
    const events = el(doc, "ol", "v3d-events", logDrawer);
    const chatWrap = el(doc, "div", "v3d-chat-wrap", logDrawer);
    const chat = el(doc, "ul", "v3d-chat", chatWrap);
    const logBtn = el(doc, "button", "v3d-log-toggle", logAnchor);
    logBtn.type = "button";
    const logBtnLabel = el(doc, "span", "", logBtn);
    logBtnLabel.textContent = "Log";
    const logBadge = el(doc, "span", "v3d-log-badge", logBtn);
    on(logBtn, "click", () => {
      logOpen = !logOpen;
      logDrawer.hidden = !logOpen;
    });

    // 7. Center Waiting State + 3s End Banner (NO recap card)
    const waitCenter = el(doc, "div", "v3d-wait-center", host);
    waitCenter.textContent = "Waiting for the party…";
    waitCenter.hidden = true;
    const endWrap = el(doc, "div", "v3d-end-wrap", host);
    endWrap.hidden = true;
    const endBanner = el(doc, "div", "v3d-end-banner", endWrap);
    const endBannerText = el(doc, "div", "v3d-end-banner-text", endBanner);

    function renderRunBreadcrumb(run) {
      if (!doc || typeof doc.getElementById !== "function") return;
      const box = doc.getElementById("runBreadcrumb");
      const txt = doc.getElementById("crumbText");
      const fill = doc.getElementById("crumbFill");
      if (!box || !txt || !fill) return;
      box.hidden = !run;
      if (!run) return;
      const parts = [run.planTitle || run.plan || "Run"];
      if (run.label) parts.push(run.label);
      if (run.steps > 0) parts.push("step " + run.step + "/" + run.steps);
      if (run.kind) parts.push(run.kind);
      if (run.phase) parts.push(run.phase);
      Core.setText(txt, parts.join(" · "));
      const pct = run.steps > 0 ? Math.max(4, Math.min(100, Math.round((run.step / run.steps) * 100))) : 0;
      fill.style.width = pct + "%";
      attr(box, "title", run.note || parts.join(" · "));
    }

    const partyCards = new Map();
    let lastPartySig = "";

    function ensurePartyCard(id) {
      let c = partyCards.get(id);
      if (c) return c;
      const card = el(doc, "div", "v3d-party-card");
      on(card, "click", () => {
        if (handlers.onPartyClick) handlers.onPartyClick(id);
        else if (handlers.onSelect) handlers.onSelect(id, { openPopover: true });
      });
      const top = el(doc, "div", "v3d-party-top", card);
      const idBox = el(doc, "div", "v3d-party-id", top);
      const role = el(doc, "span", "v3d-role-ico", idBox);
      const nm = el(doc, "span", "v3d-party-name", idBox);
      const cross = el(doc, "span", "v3d-aggro-pill", idBox);
      cross.textContent = "AGGRO";
      attr(cross, "title", "Targeted by boss");
      cross.hidden = true;
      const hpTxt = el(doc, "span", "v3d-party-hp-txt", top);

      const hpBar = el(doc, "div", "v3d-bar v3d-bar-party", card);
      const hpFill = el(doc, "i", "", hpBar);

      const mpBar = el(doc, "div", "v3d-bar-mana", card);
      const mpFill = el(doc, "i", "", mpBar);
      mpBar.hidden = true;

      const cst = el(doc, "div", "v3d-party-cast", card);
      cst.hidden = true;

      const debuffWrap = el(doc, "div", "v3d-auras", card);
      debuffWrap.hidden = true;

      const ownedRow = el(doc, "div", "v3d-owned-row", card);
      ownedRow.hidden = true;

      c = { card, role, nm, cross, hpTxt, hpFill, mpBar, mpFill, cst, debuffWrap, ownedRow, auraSig: "", ownedSig: "" };
      partyCards.set(id, c);
      return c;
    }

    function renderParty(party, nowEpoch) {
      partyPanel.hidden = !party.length;
      const sig = party.map((p) => p.id).join("|");
      if (sig !== lastPartySig) {
        lastPartySig = sig;
        for (const id of partyCards.keys()) {
          if (party.some(p => p.id === id)) continue;
          partyCards.delete(id);
          deadSinceMs.delete(id);
          colorByUnitId.delete(id);
        }
        partyList.replaceChildren(...party.map((p) => ensurePartyCard(p.id).card));
      }
      for (const p of party) {
        if (p.class && !colorByUnitId.has(p.id)) colorByUnitId.set(p.id, Core.classColor(p.class, "party"));
        if (p.dead) {
          if (!deadSinceMs.has(p.id)) deadSinceMs.set(p.id, nowEpoch);
        } else {
          deadSinceMs.delete(p.id);
        }
        const c = ensurePartyCard(p.id);
        const lowHp = !p.dead && p.hp < 0.25;
        c.card.className = "v3d-party-card" + (p.followed ? " is-followed" : (p.selected ? " is-selected" : "")) + (p.dead ? " is-dead" : "") + (lowHp ? " is-low-hp" : "");
        c.card.style.borderLeftColor = p.classColor;

        if (p.role_kind) {
          c.role.hidden = false;
          c.role.className = "v3d-role-ico";
          c.role.textContent = p.role_kind === "tank" ? "T" : (p.role_kind === "heal" ? "+" : "D");
        } else {
          c.role.hidden = true;
          c.role.textContent = "";
        }
        Core.setText(c.nm, p.name);
        c.cross.hidden = !p.isBossTarget;

        if (p.dead) {
          const dSec = Math.max(0, Math.round((nowEpoch - (deadSinceMs.get(p.id) || nowEpoch)) / 1000));
          c.hpTxt.textContent = "DEAD " + Core.formatMMSS(dSec);
        } else {
          c.hpTxt.textContent = (lowHp ? "! " : "") + p.hpPct;
        }

        c.hpFill.style.width = Math.round(p.hp * 100) + "%";
        c.hpFill.style.backgroundColor = p.dead ? "#6b7280" : Core.hpColor(p.hp);

        const hasMana = p.powerType === "mana" && p.maxPower > 0;
        c.mpBar.hidden = !hasMana;
        if (hasMana) c.mpFill.style.width = Math.round(p.power * 100) + "%";

        const hasCast = !!(p.cast && !p.dead);
        c.cst.hidden = !hasCast;
        if (hasCast) {
          const tgtTxt = p.cast.targetName && p.cast.targetName !== p.name ? " → " + p.cast.targetName : "";
          Core.setText(c.cst, p.cast.name + tgtTxt + " · " + p.cast.leftText);
        }

        const auraSig = (p.auras || []).filter((a) => a && a.debuff).slice(0, 6).map((a) => a.name + a.stacks + a.leftText).join("|");
        if (auraSig !== c.auraSig) {
          c.auraSig = auraSig;
          renderDebuffs(doc, c.debuffWrap, p.auras);
        }

        const owned = Array.isArray(p.owned) ? p.owned : [];
        c.ownedRow.hidden = !owned.length;
        const ownedSig = owned.map((o) => o.id + ":" + o.shortName + ":" + o.pct + ":" + o.accent).join("|");
        if (ownedSig !== c.ownedSig) {
          c.ownedSig = ownedSig;
          c.ownedRow.replaceChildren();
          const showPctInline = owned.length <= 2;
          const maxChips = Math.min(4, owned.length);
          for (let oi = 0; oi < maxChips; oi++) {
            const o = owned[oi];
            const chip = el(doc, "button", "v3d-owned-chip" + (o.summon === "totem" ? " is-totem" : ""), c.ownedRow);
            chip.type = "button";
            attr(chip, "title", o.name + " · " + o.pct + "% (" + (o.element ? o.element + " totem" : o.summon) + ")");
            on(chip, "click", (ev) => {
              if (ev && ev.stopPropagation) ev.stopPropagation();
              if (handlers.onSelect) handlers.onSelect(o.id, { openPopover: true });
            });
            on(chip, "mouseenter", () => { if (handlers.onHover) handlers.onHover(o.id); });
            on(chip, "mouseleave", () => { if (handlers.onHover) handlers.onHover(""); });
            const dot = el(doc, "i", "v3d-owned-dot", chip);
            dot.style.backgroundColor = o.accent;
            const cnm = el(doc, "span", "v3d-owned-name", chip);
            Core.setText(cnm, o.shortName);
            if (showPctInline || o.pct < 100) {
              const cpct = el(doc, "span", "v3d-owned-pct", chip);
              cpct.textContent = o.pct + "%";
            }
            const bar = el(doc, "span", "v3d-owned-hp", chip);
            const bfill = el(doc, "i", "", bar);
            bfill.style.width = o.pct + "%";
            bfill.style.backgroundColor = Core.hpColor(o.frac);
          }
          if (owned.length > maxChips) {
            const more = el(doc, "span", "v3d-owned-more", c.ownedRow);
            more.textContent = "+" + (owned.length - maxChips);
          }
        }
      }
    }

    let lastAbilitySig = "";
    function renderEncounter(m) {
      const showBoss = !!(m.boss && (m.boss.engaged || (m.fight && m.fight.state !== "ended")));
      const showTrash = !showBoss && !!m.trash;
      topCol.hidden = !showBoss && !showTrash;
      if (topCol.hidden) { currentBossId = ""; return; }

      if (showBoss) {
        const b = m.boss;
        currentBossId = b.id;
        bossCard.className = "v3d-panel v3d-boss-card" + (b.selected ? " is-selected" : "") + (b.dead ? " is-dead" : "");
        bossRank.textContent = b.rank === "boss" ? "Boss" : (b.rank === "elite" ? "Elite" : "Target");
        bossRank.className = "v3d-rank-badge" + (b.rank === "boss" ? " is-boss" : "");
        Core.setText(bossName, b.name + (b.packCount > 1 ? " ×" + b.packCount : ""));
        fightTimer.textContent = m.fight ? m.fight.elapsed : "";
        const pct = Math.round(b.hp * 100);
        bossHpFill.style.width = pct + "%";
        bossHpVal.textContent = (b.dead || b.isPct) ? "" : b.hpText;
        bossHpPct.textContent = b.dead ? "DEAD" : pct + "%";
        const casting = b.cast && !b.dead;
        bossCastWrap.hidden = !casting;
        bossCastLabel.hidden = !casting;
        if (casting) {
          bossCastFill.style.width = (b.cast.pulse ? 100 : Math.round(b.cast.progress * 100)) + "%";
          bossCastFill.style.backgroundColor = b.cast.color;
          bossCastWrap.className = "v3d-boss-cast" + (b.cast.interruptible ? " is-interruptible" : "");
          const bTgt = (b.cast.targetName || b.targetName) ? " → " + (b.cast.targetName || b.targetName) : "";
          Core.setText(bossCastName, (b.cast.interruptible ? "[INT] " : "") + b.cast.name + bTgt);
          bossCastTime.textContent = b.cast.leftText;
        }
      } else {
        const tr = m.trash;
        currentBossId = "";
        bossCard.className = "v3d-panel v3d-boss-card";
        bossRank.textContent = "Trash";
        bossRank.className = "v3d-rank-badge";
        bossName.textContent = tr.count + (tr.count === 1 ? " enemy" : " enemies");
        fightTimer.textContent = m.fight ? m.fight.elapsed : "";
        const pct = Math.round(tr.hp * 100);
        bossHpFill.style.width = pct + "%";
        bossHpVal.textContent = "";
        bossHpPct.textContent = pct + "%";
        bossCastWrap.hidden = true;
        bossCastLabel.hidden = true;
      }

      const chips = m.bossTimeline.slice(0, 4);
      abilityStrip.hidden = !chips.length;
      const abSig = chips.map((c) => (c.timeText || "") + ":" + c.spell + ":" + (c.count || 1) + ":" + (c.state || "")).join("|");
      if (abSig !== lastAbilitySig) {
        lastAbilitySig = abSig;
        abilityStrip.replaceChildren();
        for (const c of chips) {
          const chip = el(doc, "span", "v3d-ability-chip is-" + (c.state || "done"), abilityStrip);
          const tm = el(doc, "span", "", chip);
          tm.textContent = c.timeText || "00:00";
          const sp = el(doc, "span", "v3d-ability-chip-spell", chip);
          Core.setText(sp, c.spell + (c.count > 1 ? " ×" + c.count : ""));
        }
      }
    }

    const meterRows = new Map();
    let lastMeterOrderSig = "";

    function ensureMeterEntry(id) {
      let c = meterRows.get(id);
      if (c) return c;
      const entry = el(doc, "div", "v3d-meter-entry");
      const row = el(doc, "div", "v3d-meter-row", entry);
      on(row, "click", () => {
        expandedMeterId = expandedMeterId === id ? "" : id;
        if (id && handlers.onSelect) handlers.onSelect(id);
        if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
      });
      const fill = el(doc, "i", "v3d-meter-fill", row);
      const rank = el(doc, "span", "v3d-meter-rank", row);
      const nm = el(doc, "span", "v3d-meter-name", row);
      const mainCol = el(doc, "span", "v3d-meter-main", row);
      const rateCol = el(doc, "span", "v3d-meter-rate", row);
      const rateUnit = el(doc, "span", "v3d-meter-unit");
      const shareCol = el(doc, "span", "v3d-meter-share", row);
      const spBox = el(doc, "div", "v3d-meter-spells", entry);
      spBox.hidden = true;
      c = { entry, row, fill, rank, nm, mainCol, rateCol, rateUnit, shareCol, spBox, spellSig: "" };
      meterRows.set(id, c);
      return c;
    }

    function renderMeters(m, rawAnswer) {
      // Cache last fight breakdown so OOC view retains "Last fight · MM:SS".
      const rawFight = rawAnswer && rawAnswer.meters && rawAnswer.meters.fight && Array.isArray(rawAnswer.meters.fight.units) && rawAnswer.meters.fight.units.length
        ? rawAnswer.meters.fight
        : (lastOpts.fallbackFight && Array.isArray(lastOpts.fallbackFight.units) && lastOpts.fallbackFight.units.length ? lastOpts.fallbackFight : null);
      if (rawFight) {
        lastFightMeters = rawFight;
        lastFightDurationMs = rawFight.fight_ms || (rawAnswer && rawAnswer.meters && rawAnswer.meters.last_fight_ms) || 0;
        lastFightName = Core.cleanText(rawFight.name || (m.fight && m.fight.name) || "", 48);
      }
      const effectiveMeters = (m.inCombat || m.meters.rows.length || !lastFightMeters)
        ? m.meters
        : Core.normalizeMeters({ window_s: 10, units: [], fight: lastFightMeters }, null, { tab: meterTab, scope: meterScope });

      const rows = effectiveMeters.rows || [];
      const hasAnyVal = rows.some((r) => r.value > 0);
      meterPanel.hidden = !m.hasUnits && !rows.length;

      const taken = effectiveMeters.tab === "taken";
      const unavailable = taken && !rows.length;
      meterScopeBtn.hidden = unavailable;
      meterScopeBtn.disabled = taken && !effectiveMeters.hasWindowTaken;
      meterScopeBtn.title = meterScopeBtn.disabled ? "Damage taken is only recorded for the full fight" : "";
      meterScopeBtn.textContent = effectiveMeters.scope === "fight" ? "Fight" : "10 s";
      meterScopeBtn.className = "v3d-tab" + (effectiveMeters.scope === "fight" ? " is-active" : "");

      const isHeal = effectiveMeters.tab === "heal";
      const sumRate = taken ? Core.formatCompactNum(rows.reduce((sum, r) => sum + r.taken, 0)) + " taken"
        : Core.formatCompactNum(isHeal ? effectiveMeters.totalHps : effectiveMeters.totalDps) + "/s";
      const endedName = effectiveMeters.fightName || (m.fight && m.fight.name) || lastFightName;
      if (unavailable) {
        meterMeta.textContent = "";
      } else if (!m.inCombat && (effectiveMeters.durationText || lastFightDurationMs > 0) && hasAnyVal) {
        const dur = effectiveMeters.durationText || Core.formatMMSS(lastFightDurationMs / 1000);
        meterMeta.textContent = "Last fight" + (endedName ? " · " + endedName : "") + " · " + dur;
      } else if (m.inCombat && effectiveMeters.scope === "fight") {
        meterMeta.textContent = (m.boss ? m.boss.name + " · " : "") + (effectiveMeters.durationText || (m.fight ? m.fight.elapsed : "00:00")) + " · " + sumRate;
      } else if (m.inCombat) {
        meterMeta.textContent = "Last 10 s · " + sumRate;
      } else {
        meterMeta.textContent = "";
      }

      for (const id of meterRows.keys()) {
        if (hasAnyVal && rows.some(r => r.id === id)) continue;
        meterRows.delete(id);
        if (!partyCards.has(id)) colorByUnitId.delete(id);
      }
      if (!rows.length || !hasAnyVal) {
        lastMeterOrderSig = "";
        const empty = el(doc, "div", "v3d-meter-empty");
        if (!m.inCombat) empty.textContent = "No fight yet";
        else if (unavailable) empty.textContent = "Damage taken unavailable";
        else empty.textContent = isHeal ? "No healing yet" : (taken ? "No damage taken yet" : "No damage yet");
        meterList.replaceChildren(empty);
        return;
      }

      const shown = Math.min(5, rows.length);
      const topRows = rows.slice(0, shown);
      const orderSig = topRows.map((r) => r.id).join("|");
      if (orderSig !== lastMeterOrderSig) {
        lastMeterOrderSig = orderSig;
        meterList.replaceChildren(...topRows.map((r) => ensureMeterEntry(r.id).entry));
      }

      for (let i = 0; i < shown; i++) {
        const r = topRows[i];
        if (!colorByUnitId.has(r.id)) colorByUnitId.set(r.id, Core.classColor(r.class, "party"));
        const rawColor = colorByUnitId.get(r.id);
        const barColor = Core.mixHex(rawColor, "#0f1420", 0.25);
        const isZero = !(r.value > 0);
        const open = !!(expandedMeterId && expandedMeterId === r.id);
        const c = ensureMeterEntry(r.id);

        c.entry.className = "v3d-meter-entry" + (open ? " is-open" : "") + (isZero ? " is-zero" : "");
        attr(c.row, "title", isZero ? (r.name + " · no activity yet") : (r.name + " · " + r.displayValue + " (" + r.sharePct + "% share)"));
        c.fill.style.width = (isZero ? 0 : Math.round(r.pct)) + "%";
        c.fill.style.backgroundColor = barColor;
        c.rank.textContent = String(i + 1);
        Core.setText(c.nm, r.name);

        if (isZero) {
          c.mainCol.textContent = "—";
          c.rateCol.textContent = "";
          c.shareCol.textContent = "";
        } else if (effectiveMeters.scope === "now" && effectiveMeters.tab !== "taken") {
          c.mainCol.textContent = Core.formatCompactNum(isHeal ? r.hps : r.dps);
          c.rateUnit.textContent = "/s";
          if (!c.mainCol.children.length) c.mainCol.appendChild(c.rateUnit);
          c.rateCol.textContent = "";
          c.shareCol.textContent = r.sharePct + "%";
        } else if (effectiveMeters.tab === "taken") {
          c.mainCol.textContent = Core.formatCompactNum(r.taken);
          c.rateCol.textContent = "";
          c.shareCol.textContent = r.sharePct + "%";
        } else {
          c.mainCol.textContent = r.primaryText;
          c.rateCol.textContent = Core.formatCompactNum(isHeal ? r.hps : r.dps);
          c.rateUnit.textContent = "/s";
          if (!c.rateCol.children.length) c.rateCol.appendChild(c.rateUnit);
          c.shareCol.textContent = r.sharePct + "%";
        }

        c.spBox.hidden = !open;
        if (open) {
          const spells = taken ? [] : (isHeal ? r.heal_spells : r.dmg_spells);
          const spSig = effectiveMeters.tab + "|" + spells.slice(0, 5).map((sp) => sp.spell + ":" + sp.amount + ":" + sp.hits + ":" + sp.critPct).join("|");
          if (spSig !== c.spellSig) {
            c.spellSig = spSig;
            c.spBox.replaceChildren();
            if (!spells || !spells.length) {
              const se = el(doc, "div", "v3d-spell-empty", c.spBox);
              se.textContent = "No spell breakdown recorded";
            } else {
              const topSp = Math.max(1, spells[0].amount || 1);
              for (const sp of spells.slice(0, 5)) {
                const srow = el(doc, "div", "v3d-spell-row", c.spBox);
                const sfill = el(doc, "i", "v3d-spell-fill", srow);
                sfill.style.width = Math.round((sp.amount / topSp) * 100) + "%";
                sfill.style.backgroundColor = sp.color || "#cbd5e1";
                const snm = el(doc, "span", "v3d-spell-name", srow);
                Core.setText(snm, sp.spell);
                const meta = el(doc, "span", "v3d-spell-meta", srow);
                meta.textContent = Core.formatCompactNum(sp.amount) + (sp.hits > 0 ? " · " + sp.hits + " hits · " + sp.critPct + "% crit" : "");
              }
            }
          }
        }
      }
    }

    function renderPopover(pop) {
      selPop.hidden = !pop;
      if (!pop) return;
      Core.setText(selTitle, pop.name);
      let clsTxt;
      if (pop.kind === "pet") {
        const sumLabel = pop.summon === "totem"
          ? (pop.totemElement && pop.totemElement !== "neutral" ? pop.totemElement[0].toUpperCase() + pop.totemElement.slice(1) + " Totem" : "Totem")
          : (pop.summon === "guardian" ? "Guardian" : "Pet");
        clsTxt = [sumLabel, pop.ownerName ? "Owner: " + pop.ownerName : ""].filter(Boolean).join(" · ");
      } else {
        clsTxt = [pop.level > 0 ? "Lv " + pop.level : "", pop.race, pop.class || pop.kind].filter(Boolean).join(" · ");
      }
      Core.setText(selSub, clsTxt);
      selHp.textContent = "HP " + pop.hpText + (pop.powerText ? " · " + (pop.powerType || "power") + " " + pop.powerText : "");
      const auraNames = pop.auras.slice(0, 5).map((a) => a.name + (a.stacks > 1 ? " x" + a.stacks : ""));
      Core.setText(selAuras, auraNames.length ? auraNames.join(", ") : "No active auras");
    }

    function renderTicker(importantEvents, nowMs) {
      const top = importantEvents && importantEvents[0];
      if (top) {
        const key = (top.timeText || "") + "|" + (top.kind || "") + "|" + top.text;
        if (key !== lastTickerKey) {
          lastTickerKey = key;
          lastTickerShownAt = nowMs;
          Core.setText(ticker, "[" + (top.timeText || "00:00") + "] " + top.text);
        }
      }
      const alive = !!(lastTickerKey && nowMs - lastTickerShownAt <= 6000);
      ticker.className = "v3d-ticker" + (alive ? "" : " is-faded");
    }

    function renderEnd(recap, recapAgeMs) {
      const show = !!(recap && (recapAgeMs == null || recapAgeMs < 3000));
      endWrap.hidden = !show;
      if (!show) return;
      endBanner.className = "v3d-end-banner is-" + recap.kind;
      endBannerText.textContent = recap.title + " · " + recap.fightName + " · " + recap.durationText;
    }

    let lastLogSig = "";
    let lastChatSig = "";
    function renderLogDrawer(m) {
      logBadge.textContent = String(m.importantEvents.length || m.allEventsCount || 0);
      const lSig = m.events.map((l) => (l.timeText || "") + ":" + (l.kind || "") + ":" + l.text).join("\n");
      if (lSig !== lastLogSig) {
        lastLogSig = lSig;
        events.replaceChildren();
        for (const line of m.events) {
          const cls = "v3d-" + (line.kind || "line") + (line.crit ? " is-crit" : "");
          const li = el(doc, "li", cls, events);
          const tm = el(doc, "span", "v3d-log-time", li);
          tm.textContent = "[" + (line.timeText || "00:00") + "] ";
          const msg = el(doc, "span", "", li);
          if (line.school) msg.style.color = line.kind === "heal" ? "#4ade80" : Core.schoolColor(line.school, "");
          Core.setText(msg, line.text);
        }
      }
      chatWrap.hidden = !m.chat.length;
      const cSig = m.chat.map((c) => c.text).join("\n");
      if (cSig !== lastChatSig) {
        lastChatSig = cSig;
        chat.replaceChildren();
        for (const c of m.chat) {
          el(doc, "li", "", chat).textContent = c.text;
        }
      }
    }

    function renderCameraPanel(m, opts) {
      camPanel.hidden = !m.hasUnits;
      if (!m.hasUnits) return;
      const fMode = opts.followMode || "fight";
      const fId = opts.followUnitId ? String(opts.followUnitId) : "";
      const preset = opts.camPreset || "iso";
      const isUnit = fMode === "unit" && !!fId;
      followFightBtn.className = "v3d-cam-btn" + (fMode === "fight" ? " is-active" : "");
      followSelect.className = "v3d-cam-select" + (isUnit ? " is-active" : "");
      const sig = m.party.map((p) => p.id + ":" + p.name).join("|");
      if (sig !== lastFollowSig) {
        lastFollowSig = sig;
        const optsList = [];
        const defOpt = el(doc, "option", "");
        defOpt.value = "";
        defOpt.textContent = "Member…";
        optsList.push(defOpt);
        for (const p of m.party) {
          const o = el(doc, "option", "");
          o.value = p.id;
          Core.setText(o, p.name);
          optsList.push(o);
        }
        followSelect.replaceChildren(...optsList);
      }
      followSelect.value = isUnit ? fId : "";
      for (const [vk, vb] of viewButtons) {
        vb.disabled = false;
        vb.className = "v3d-cam-btn" + (vk === preset ? " is-active" : "");
      }
      resetViewChip.hidden = preset !== "free";
    }

    function update(answer, selectedId, opts) {
      lastAnswer = answer;
      lastSelected = selectedId;
      lastOpts = opts || {};
      const nowEpoch = lastOpts.nowEpochMs || Date.now();
      const nowMs = lastOpts.nowMs || Date.now();
      const m = overlayModel(answer, selectedId, Object.assign({}, lastOpts, { meterTab, scope: meterScope, logFilter }));

      waitCenter.hidden = m.hasUnits;
      renderRunBreadcrumb(m.run);
      renderParty(m.party, nowEpoch);
      renderEncounter(m);
      renderMeters(m, answer);
      renderCameraPanel(m, lastOpts);
      renderPopover(m.popover);
      renderTicker(m.importantEvents, nowMs);
      renderLogDrawer(m);
      renderEnd(m.recap, lastOpts.recapAgeMs);
    }

    return {
      update,
      clearFight() {
        lastFightMeters = null;
        lastFightDurationMs = 0;
        lastFightName = expandedMeterId = lastTickerKey = "";
        deadSinceMs.clear();
      },
      host,
      bossCard,
      abilityStrip,
      partyList,
      meterPanel,
      meterBody,
      meterList,
      camPanel,
      resetViewChip,
      selPop,
      ticker,
      logDrawer,
      logBtn,
      events,
      chat,
      endWrap,
      waitCenter,
    };
  }

  const api = { overlayModel, createOverlay, SHOWN, LOG_SHOWN };
  if (typeof module !== "undefined" && module.exports) module.exports = api; else root.View3DOverlay = api;
})(typeof self !== "undefined" ? self : this);
