"use strict";
// The 3D view's combat HUD overlay: party frames (left), boss timeline (bottom left), boss/target frame (top centre),
// DPS/HPS meters (right), collapsible & filterable combat log (bottom right), and fight-end banner/recap. Every piece
// of text is set with textContent (Core.setText): names come from a game server and are never markup.
(function (root) {
  const Core = root.View3DCore || (typeof require !== "undefined" ? require("./core.js") : null);
  const SHOWN = 8; // lines of chat the overlay keeps on screen
  const LOG_SHOWN = 40; // lines of combat log kept in the collapsible log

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
    if (s >= 10) return Math.round(s) + "s";
    return s > 0 ? s.toFixed(1) + "s" : "";
  }

  function auraAbbr(name) {
    const clean = Core.cleanText(name || "?", 24);
    const words = clean.split(/\s+/).filter(Boolean);
    if (words.length >= 2) return (words[0][0] + words[1][0]).toUpperCase();
    return clean.slice(0, 2).toUpperCase() || "?";
  }

  function auraTitle(a, leftText) {
    const parts = [a.name];
    if (a.stacks > 1) parts.push(a.stacks + " stacks");
    if (leftText) parts.push(leftText);
    if (a.debuff) parts.push((a.dispel ? a.dispel + " " : "") + "debuff");
    else parts.push("buff");
    return parts.join(" · ");
  }

  function castView(c, text, nowMs, sampleMs) {
    const cm = Core.castModel(c, text);
    if (!cm) return null;
    const progress = Core.castProgress(cm, nowMs, sampleMs);
    const leftMs = Core.castLeftMs(cm, nowMs, sampleMs);
    return {
      id: cm.id,
      name: Core.cleanText(cm.name, 48),
      total: cm.total,
      leftMs,
      leftText: cm.total > 0 ? (leftMs / 1000).toFixed(1) + "s" : "…",
      progress,
      pulse: cm.total === 0,
      channel: cm.channel,
      interruptible: cm.interruptible,
      school: cm.school,
      color: Core.schoolColor(cm.school, "#e8c46a"),
    };
  }

  function frameOf(u, nowMs, sampleMs) {
    const maxHp = Math.max(0, +u.max_hp || 0);
    const hp = Math.max(0, +u.hp || 0);
    const maxPw = Math.max(0, +u.max_power || 0);
    const pw = Math.max(0, +u.power || 0);
    const hpFrac = Core.fraction(hp, maxHp);
    const pwFrac = Core.fraction(pw, maxPw);
    const klass = Core.cleanText(u.class || "", 24).toLowerCase();
    const isPct = (u.kind === "hostile" || u.kind === "neutral") && maxHp === 100;
    return {
      id: String(u.id || ""),
      name: Core.cleanText(u.name || "?", 48),
      kind: u.kind || "neutral",
      class: klass,
      classColor: Core.classColor(klass, u.kind || "neutral"),
      role_kind: Core.roleKind(u.role, klass),
      rank: Core.cleanText(u.rank || "", 16).toLowerCase(),
      level: Math.trunc(+u.level) || 0,
      hp: hpFrac,
      hpPct: maxHp > 0 ? Math.round(hpFrac * 100) + "%" : "",
      isPct,
      power: pwFrac,
      powerColor: Core.powerColor(u.power_type),
      powerType: Core.cleanText(u.power_type || "", 16),
      dead: !!u.dead,
      hpText: isPct ? Math.round(hp) + "%" : (formatShortNum(hp) + "/" + formatShortNum(maxHp)),
      powerText: maxPw > 0 ? formatShortNum(pw) + "/" + formatShortNum(maxPw) : "",
      cast: castView(u.cast_info, u.cast, nowMs, sampleMs),
      auras: Core.normalizeAuras(u.auras).map((a) => {
        const leftText = formatLeftMs(a.left_ms);
        return {
          id: a.id,
          name: a.name,
          abbr: auraAbbr(a.name),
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
    const metric = opts.metric === "hps" ? "hps" : "dps";
    const logFilter = opts.logFilter || "all";
    const units = Array.isArray(answer && answer.units) ? answer.units : [];
    const byId = new Map();
    for (const u of units) if (u && u.id != null) byId.set(String(u.id), u);

    let selected = null, target = null;
    if (selectedId) selected = byId.get(String(selectedId)) || null;
    if (!selected) for (const u of units) if (u && u.kind === "agent") { selected = u; break; }
    if (selected && selected.target) {
      const st = Core.resolveTarget(selected, units, byId);
      if (st) target = st;
      else {
        const safe = Core.safeUnitName(selected.target, byId, null, true);
        if (safe) target = { id: selected.target, name: safe, kind: "neutral", hp: 0, max_hp: 0 };
      }
    }

    const partyRaw = units.filter((u) => u && (u.kind === "agent" || u.kind === "party"));
    const party = partyRaw.map((u, idx) => Object.assign(frameOf(u, nowMs, sampleMs), {
      slot: idx + 1,
      selected: selected && String(selected.id) === String(u.id),
    }));

    const bossRaw = Core.pickBoss(units, selectedId);
    let boss = null;
    if (bossRaw) {
      const bf = frameOf(bossRaw, nowMs, sampleMs);
      const bt = bossRaw.target ? Core.resolveTarget(bossRaw, units, byId) : null;
      boss = Object.assign(bf, {
        selected: selected && String(selected.id) === String(bossRaw.id),
        targetName: bt ? Core.cleanText(bt.name || "?", 32) : (bossRaw.target ? Core.safeUnitName(bossRaw.target, byId, null, true) : ""),
        targetColor: bt ? Core.classColor(bt.class, bt.kind) : "#ede6d6",
      });
    }

    const fightRaw = Core.normalizeFight(answer && answer.fight);
    const fight = fightRaw ? {
      name: fightRaw.name || (boss ? boss.name : "Encounter"),
      state: fightRaw.state,
      started_ms: fightRaw.started_ms,
      elapsed: formatElapsed(fightRaw.started_ms, nowEpoch),
    } : null;

    const meters = Core.normalizeMeters(answer && answer.meters, units, metric);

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
        allEvents.push({
          timeText,
          kind: Core.cleanText(ev.kind || "line", 24).toLowerCase(),
          school: Core.cleanText(ev.school || "", 16).toLowerCase(),
          crit: !!ev.crit,
          text: Core.formatEventText(ev, byId),
        });
      }
    }
    const events = Core.filterEvents(allEvents, logFilter);

    const bossTimeline = Array.isArray(opts.bossTimeline) ? opts.bossTimeline.slice(0, 8) : [];
    const recap = opts.recap || Core.buildFightRecap(fightRaw, answer && answer.meters, allEvents, units, nowEpoch);
    const run = Core.normalizeRun(answer && answer.run);

    return {
      demo: !!(answer && answer.demo),
      selected: selected && frameOf(selected, nowMs, sampleMs),
      target: target && frameOf(target, nowMs, sampleMs),
      party,
      boss,
      fight,
      run,
      meters,
      bossTimeline,
      recap,
      chat: lastLines(answer && answer.chat, SHOWN),
      events,
      allEventsCount: allEvents.length,
      notes: ((answer && answer.notes) || []).map((n) => Core.cleanText(n, 200)),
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

  function makeCastBar(doc, parent, compact) {
    const wrap = el(doc, "div", "v3d-cast" + (compact ? " v3d-cast-sm" : ""), parent);
    const fill = el(doc, "i", "v3d-cast-fill", wrap);
    const row = el(doc, "div", "v3d-cast-row", wrap);
    const spell = el(doc, "span", "v3d-cast-spell", row);
    const badge = el(doc, "span", "v3d-cast-badge", row);
    const time = el(doc, "span", "v3d-cast-time", row);
    wrap.hidden = true;
    return { wrap, fill, spell, badge, time, compact };
  }

  function setCastBar(cb, cast) {
    if (!cb) return;
    cb.wrap.hidden = !cast;
    if (!cast) return;
    cb.fill.style.width = (cast.pulse ? 100 : Math.round(cast.progress * 100)) + "%";
    cb.fill.style.backgroundColor = cast.color;
    cb.wrap.className = "v3d-cast" + (cb.compact ? " v3d-cast-sm" : "") + (cast.pulse ? " is-pulse" : "") + (cast.interruptible ? " is-interruptible" : "");
    Core.setText(cb.spell, cast.name);
    cb.badge.hidden = !cast.interruptible;
    cb.badge.textContent = cast.interruptible ? "INT" : "";
    cb.time.textContent = cast.leftText;
  }

  function renderAuras(doc, container, auras, demo) {
    container.replaceChildren();
    container.hidden = !auras || !auras.length;
    if (!auras || !auras.length) return;
    const max = Math.min(8, auras.length);
    for (let i = 0; i < max; i++) {
      const a = auras[i];
      const chip = el(doc, "span", "v3d-aura " + (a.debuff ? "is-debuff" : "is-buff") + (a.dispel ? " dispel-" + a.dispel : ""), container);
      attr(chip, "title", a.title);
      if (a.dispel) {
        const dot = el(doc, "i", "v3d-aura-dispel", chip);
        attr(dot, "aria-hidden", "true");
      }
      const abbr = el(doc, "span", "v3d-aura-abbr", chip);
      abbr.textContent = a.abbr;
      if (!demo && a.id > 0 && doc.createElement) {
        const img = el(doc, "img", "v3d-aura-img", chip);
        attr(img, "alt", "");
        attr(img, "src", Core.iconURL(0, a.id));
        on(img, "error", () => { img.hidden = true; });
      }
      if (a.stacks > 1) {
        const st = el(doc, "span", "v3d-aura-stack", chip);
        st.textContent = String(a.stacks);
      }
      if (a.leftText) {
        const tm = el(doc, "span", "v3d-aura-time", chip);
        tm.textContent = a.leftText;
      }
    }
  }

  // Build the overlay inside host.
  function createOverlay(doc, host, handlers) {
    handlers = handlers || {};
    let metric = "dps";
    let logFilter = "all";
    let logCollapsed = false;
    let recapDismissed = false;
    let lastFightEndKey = "";
    let lastAnswer = null;
    let lastSelected = "";
    let lastOpts = {};

    host.replaceChildren();

    // Left column: Party frames + Boss timeline
    const leftCol = el(doc, "div", "v3d-hud-left", host);
    const partyPanel = el(doc, "section", "v3d-panel v3d-party-panel", leftCol);
    const partyHead = el(doc, "div", "v3d-panel-head", partyPanel);
    el(doc, "span", "v3d-panel-title", partyHead).textContent = "Party";
    el(doc, "span", "v3d-hotkey-hint", partyHead).textContent = "1-5";
    const partyList = el(doc, "div", "v3d-party-list", partyPanel);

    const timelinePanel = el(doc, "section", "v3d-panel v3d-timeline-panel", leftCol);
    timelinePanel.hidden = true;
    const tlHead = el(doc, "div", "v3d-panel-head", timelinePanel);
    el(doc, "span", "v3d-panel-title", tlHead).textContent = "Boss timeline";
    const tlCount = el(doc, "span", "v3d-win-badge", tlHead);
    const bossTimeline = el(doc, "ol", "v3d-tl-list", timelinePanel);

    // Top centre: Fight banner + Boss frame
    const topCol = el(doc, "div", "v3d-hud-top", host);
    const fightBar = el(doc, "div", "v3d-fight-bar", topCol);
    const fightName = el(doc, "span", "v3d-fight-name", fightBar);
    const fightState = el(doc, "span", "v3d-fight-state", fightBar);
    const fightTimer = el(doc, "span", "v3d-fight-timer", fightBar);
    fightBar.hidden = true;

    const bossCard = el(doc, "section", "v3d-panel v3d-boss-card", topCol);
    bossCard.hidden = true;
    let currentBossId = "";
    on(bossCard, "click", () => { if (currentBossId && handlers.onSelect) handlers.onSelect(currentBossId); });

    const bossHead = el(doc, "div", "v3d-boss-head", bossCard);
    const bossLeft = el(doc, "div", "v3d-boss-id", bossHead);
    const bossRank = el(doc, "span", "v3d-rank-badge", bossLeft);
    const bossName = el(doc, "span", "v3d-boss-name", bossLeft);
    const bossLvl = el(doc, "span", "v3d-boss-lvl", bossLeft);
    const bossTgt = el(doc, "span", "v3d-boss-target", bossHead);

    const bossHpWrap = el(doc, "div", "v3d-bar v3d-boss-hp", bossCard);
    const bossHpFill = el(doc, "i", "", bossHpWrap);
    const bossHpOverlay = el(doc, "div", "v3d-boss-hp-text", bossHpWrap);
    const bossHpVal = el(doc, "span", "", bossHpOverlay);
    const bossHpPct = el(doc, "span", "", bossHpOverlay);

    const bossCast = makeCastBar(doc, bossCard, false);
    const bossAuras = el(doc, "div", "v3d-auras", bossCard);

    // Fight-end banner & recap card (centre)
    const endWrap = el(doc, "div", "v3d-end-wrap", host);
    endWrap.hidden = true;
    const endBanner = el(doc, "div", "v3d-end-banner", endWrap);
    const endBannerText = el(doc, "span", "v3d-end-banner-text", endBanner);
    const recapCard = el(doc, "section", "v3d-panel v3d-recap-card", endWrap);
    const recapHead = el(doc, "div", "v3d-panel-head", recapCard);
    const recapTitle = el(doc, "span", "v3d-panel-title", recapHead);
    const recapDur = el(doc, "span", "v3d-win-badge", recapHead);
    const recapClose = el(doc, "button", "v3d-collapse-btn", recapHead);
    attr(recapClose, "type", "button");
    attr(recapClose, "aria-label", "Dismiss recap");
    recapClose.textContent = "×";
    on(recapClose, "click", () => { recapDismissed = true; endWrap.hidden = true; });
    const recapBody = el(doc, "div", "v3d-recap-body", recapCard);
    const recapDpsList = el(doc, "div", "v3d-recap-dps", recapBody);
    const recapDeaths = el(doc, "div", "v3d-recap-deaths", recapBody);

    // Right column: RUN card + DPS/HPS Meter + Collapsible Filterable Combat Log & Chat
    const rightCol = el(doc, "div", "v3d-hud-right", host);

    const runPanel = el(doc, "section", "v3d-panel v3d-run-panel", rightCol);
    runPanel.hidden = true;
    const runHead = el(doc, "div", "v3d-panel-head v3d-run-head", runPanel);
    const runTitleWrap = el(doc, "span", "v3d-panel-title-wrap", runHead);
    el(doc, "span", "v3d-panel-title", runTitleWrap).textContent = "RUN";
    const runPlan = el(doc, "span", "v3d-run-plan", runTitleWrap);
    const runState = el(doc, "span", "v3d-run-state", runHead);
    const runStep = el(doc, "div", "v3d-run-step", runPanel);
    const runPhaseRow = el(doc, "div", "v3d-run-meta", runPanel);
    const runPhase = el(doc, "span", "v3d-run-phase", runPhaseRow);
    const runNote = el(doc, "span", "v3d-run-note", runPhaseRow);

    const meterPanel = el(doc, "section", "v3d-panel v3d-meter-panel", rightCol);
    const meterHead = el(doc, "div", "v3d-panel-head", meterPanel);
    const meterTitleWrap = el(doc, "span", "v3d-panel-title-wrap", meterHead);
    el(doc, "span", "v3d-panel-title", meterTitleWrap).textContent = "Meters";
    const meterWin = el(doc, "span", "v3d-win-badge", meterTitleWrap);
    const meterTabs = el(doc, "div", "v3d-tabs", meterHead);
    const btnDps = el(doc, "button", "v3d-tab is-active", meterTabs);
    btnDps.textContent = "DPS";
    attr(btnDps, "type", "button");
    const btnHps = el(doc, "button", "v3d-tab", meterTabs);
    btnHps.textContent = "HPS";
    attr(btnHps, "type", "button");
    const meterList = el(doc, "div", "v3d-meter-list", meterPanel);

    const logPanel = el(doc, "section", "v3d-panel v3d-log-panel", rightCol);
    const logHead = el(doc, "div", "v3d-panel-head v3d-log-head", logPanel);
    const logTitleWrap = el(doc, "span", "v3d-panel-title-wrap", logHead);
    el(doc, "span", "v3d-panel-title", logTitleWrap).textContent = "Combat log";
    const logCount = el(doc, "span", "v3d-win-badge", logTitleWrap);
    const logToggle = el(doc, "button", "v3d-collapse-btn", logHead);
    attr(logToggle, "type", "button");
    attr(logToggle, "aria-label", "Toggle combat log");
    logToggle.textContent = "▾";

    const logBody = el(doc, "div", "v3d-log-body", logPanel);
    const logFilters = el(doc, "div", "v3d-log-filters", logBody);
    const filterButtons = [];
    for (const [fk, label] of [["all", "All"], ["damage", "Damage"], ["heals", "Heals"], ["casts", "Casts"], ["deaths", "Deaths"]]) {
      const b = el(doc, "button", "v3d-filter-chip" + (fk === "all" ? " is-active" : ""), logFilters);
      attr(b, "type", "button");
      b.textContent = label;
      on(b, "click", () => {
        logFilter = fk;
        for (const item of filterButtons) item.el.className = "v3d-filter-chip" + (item.k === logFilter ? " is-active" : "");
        if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
      });
      filterButtons.push({ k: fk, el: b });
    }
    const events = el(doc, "ol", "v3d-events", logBody);
    const chatWrap = el(doc, "div", "v3d-chat-wrap", logBody);
    el(doc, "div", "v3d-lines-title", chatWrap).textContent = "Party chat";
    const chat = el(doc, "ol", "v3d-chat", chatWrap);

    on(btnDps, "click", () => {
      metric = "dps";
      btnDps.className = "v3d-tab is-active";
      btnHps.className = "v3d-tab";
      if (handlers.onMetricChange) handlers.onMetricChange(metric);
      if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
    });
    on(btnHps, "click", () => {
      metric = "hps";
      btnHps.className = "v3d-tab is-active";
      btnDps.className = "v3d-tab";
      if (handlers.onMetricChange) handlers.onMetricChange(metric);
      if (lastAnswer) update(lastAnswer, lastSelected, lastOpts);
    });
    on(logToggle, "click", () => {
      logCollapsed = !logCollapsed;
      logBody.hidden = logCollapsed;
      logToggle.textContent = logCollapsed ? "▸" : "▾";
      logPanel.className = "v3d-panel v3d-log-panel" + (logCollapsed ? " is-collapsed" : "");
    });

    function renderParty(party, demo) {
      partyPanel.hidden = !party.length;
      partyList.replaceChildren();
      for (const p of party) {
        const card = el(doc, "div", "v3d-party-card" + (p.selected ? " is-selected" : "") + (p.dead ? " is-dead" : ""), partyList);
        on(card, "click", () => { if (handlers.onSelect) handlers.onSelect(p.id); });

        const top = el(doc, "div", "v3d-party-top", card);
        const left = el(doc, "div", "v3d-party-id", top);
        if (p.slot <= 5) {
          const hk = el(doc, "span", "v3d-slot-key", left);
          hk.textContent = String(p.slot);
        }
        const role = el(doc, "span", "v3d-role-ico v3d-role-" + p.role_kind, left);
        role.textContent = p.role_kind === "tank" ? "T" : (p.role_kind === "heal" ? "H" : "D");
        const nm = el(doc, "span", "v3d-party-name", left);
        Core.setText(nm, p.name);
        nm.style.color = p.dead ? "#6f6857" : p.classColor;
        const pct = el(doc, "span", "v3d-party-hp-txt", top);
        pct.textContent = p.dead ? "DEAD" : (p.hpPct || p.hpText);

        const hpWrap = el(doc, "div", "v3d-bar v3d-hp v3d-bar-party", card);
        const hpFill = el(doc, "i", "", hpWrap);
        hpFill.style.width = Math.round(p.hp * 100) + "%";
        hpFill.style.background = p.dead ? "#52525b" : Core.hpColor(p.hp);

        if (p.powerText) {
          const pwWrap = el(doc, "div", "v3d-bar v3d-power v3d-bar-thin", card);
          const pwFill = el(doc, "i", "", pwWrap);
          pwFill.style.width = Math.round(p.power * 100) + "%";
          pwFill.style.background = p.powerColor;
        }

        if (p.cast && !p.dead) {
          const cb = makeCastBar(doc, card, true);
          setCastBar(cb, p.cast);
        }
        if (p.auras && p.auras.length) {
          const aurasEl = el(doc, "div", "v3d-auras", card);
          renderAuras(doc, aurasEl, p.auras, demo);
        }
      }
    }

    function renderBossTimeline(list) {
      timelinePanel.hidden = !list.length;
      tlCount.textContent = list.length ? String(list.length) : "";
      bossTimeline.replaceChildren();
      for (const it of list) {
        const li = el(doc, "li", "v3d-tl-row is-" + (it.state || "done"), bossTimeline);
        const tm = el(doc, "span", "v3d-tl-time", li);
        tm.textContent = it.timeText || "00:00";
        const sp = el(doc, "span", "v3d-tl-spell", li);
        Core.setText(sp, it.spell);
        if (it.school) sp.style.color = Core.schoolColor(it.school, "");
        const tg = el(doc, "span", "v3d-tl-tgt", li);
        Core.setText(tg, it.targetName ? "→ " + it.targetName : "");
        const st = el(doc, "span", "v3d-tl-state is-" + (it.state || "done"), li);
        st.textContent = it.state === "interrupted" ? "INT" : (it.state === "casting" ? "CAST" : "DONE");
      }
    }

    function renderBoss(boss, fight, demo) {
      topCol.hidden = !boss && !fight;
      fightBar.hidden = !fight;
      if (fight) {
        Core.setText(fightName, fight.name);
        fightState.textContent = fight.state.toUpperCase();
        fightState.className = "v3d-fight-state is-" + fight.state;
        fightTimer.textContent = fight.elapsed;
      }
      bossCard.hidden = !boss;
      currentBossId = boss ? boss.id : "";
      if (!boss) return;

      bossCard.className = "v3d-panel v3d-boss-card" + (boss.selected ? " is-selected" : "") + (boss.dead ? " is-dead" : "");
      bossRank.textContent = boss.rank ? boss.rank.toUpperCase() : "TARGET";
      bossRank.className = "v3d-rank-badge is-" + (boss.rank || "normal");
      Core.setText(bossName, boss.name);
      bossLvl.textContent = boss.level > 0 ? "Lv " + boss.level : "";
      bossLvl.hidden = !(boss.level > 0);
      bossTgt.hidden = !boss.targetName;
      if (boss.targetName) {
        Core.setText(bossTgt, "→ " + boss.targetName);
        bossTgt.style.color = boss.targetColor;
      }
      const pctNum = boss.hp * 100;
      bossHpFill.style.width = pctNum.toFixed(1) + "%";
      bossHpVal.textContent = boss.hpText;
      bossHpPct.textContent = boss.dead ? "DEAD" : (boss.isPct ? "" : pctNum.toFixed(1) + "%");

      setCastBar(bossCast, boss.dead ? null : boss.cast);
      renderAuras(doc, bossAuras, boss.auras, demo);
    }

    function renderMeters(meters) {
      const rows = meters && meters.rows ? meters.rows : [];
      meterPanel.hidden = !rows.length;
      meterWin.textContent = meters && meters.window_s > 0 ? meters.window_s + "s" : "";
      meterList.replaceChildren();
      const maxRows = Math.min(6, rows.length);
      for (let i = 0; i < maxRows; i++) {
        const r = rows[i];
        const row = el(doc, "div", "v3d-meter-row", meterList);
        on(row, "click", () => { if (r.id && handlers.onSelect) handlers.onSelect(r.id); });
        const fill = el(doc, "i", "v3d-meter-fill", row);
        fill.style.width = Math.round(r.pct) + "%";
        fill.style.backgroundColor = Core.classColor(r.class, "party");
        const rank = el(doc, "span", "v3d-meter-rank", row);
        rank.textContent = String(i + 1);
        const nm = el(doc, "span", "v3d-meter-name", row);
        Core.setText(nm, r.name);
        const val = el(doc, "span", "v3d-meter-val", row);
        val.textContent = Math.round(r.value).toLocaleString("en-US") + "/s";
      }
    }

    function renderEnd(recap, recapAgeMs) {
      if (!recap) {
        lastFightEndKey = "";
        recapDismissed = false;
        endWrap.hidden = true;
        return;
      }
      const key = recap.kind + "|" + recap.fightName;
      if (key !== lastFightEndKey) {
        lastFightEndKey = key;
        recapDismissed = false;
      }
      if (recapDismissed) { endWrap.hidden = true; return; }
      endWrap.hidden = false;
      const showBanner = (recapAgeMs == null) || recapAgeMs < 4000;
      endBanner.hidden = !showBanner;
      recapCard.hidden = showBanner;
      if (showBanner) {
        endBanner.className = "v3d-end-banner is-" + recap.kind;
        endBannerText.textContent = recap.title + " — " + recap.durationText;
      } else {
        recapCard.className = "v3d-panel v3d-recap-card is-" + recap.kind;
        recapTitle.textContent = recap.title + " · " + recap.fightName;
        recapDur.textContent = recap.durationText;
        recapDpsList.replaceChildren();
        el(doc, "div", "v3d-lines-title", recapDpsList).textContent = "Top DPS";
        for (let i = 0; i < recap.topDps.length; i++) {
          const r = recap.topDps[i];
          const line = el(doc, "div", "v3d-recap-row", recapDpsList);
          const nm = el(doc, "span", "", line);
          Core.setText(nm, (i + 1) + ". " + r.name);
          nm.style.color = Core.classColor(r.class, "party");
          const vl = el(doc, "span", "v3d-meter-val", line);
          vl.textContent = Math.round(r.dps).toLocaleString("en-US") + "/s";
        }
        recapDeaths.textContent = recap.deaths.length
          ? "Deaths (" + recap.deaths.length + "): " + recap.deaths.join(", ")
          : "Deaths: 0 — clean pull";
      }
    }

    function setLines(list, ol, isLog) {
      ol.replaceChildren();
      for (const line of list) {
        const cls = "v3d-" + (line.kind || "line") + (line.crit ? " is-crit" : "") + (line.school ? " school-" + line.school : "");
        const li = el(doc, "li", cls, ol);
        if (isLog) {
          const tm = el(doc, "span", "v3d-log-time", li);
          tm.textContent = "[" + (line.timeText || "00:00") + "] ";
          const msg = el(doc, "span", "v3d-log-msg", li);
          if (line.school) msg.style.color = line.kind === "heal" ? "#55d078" : Core.schoolColor(line.school, "");
          msg.textContent = line.text;
        } else {
          li.textContent = line.text; // textContent only
        }
      }
    }

    function renderRun(run) {
      runPanel.hidden = !run;
      if (!run) return;
      Core.setText(runPlan, run.planTitle || run.plan || "Dungeon Run");
      const st = run.state || "running";
      runState.textContent = st;
      runState.className = "v3d-run-state is-" + st;
      const stepParts = ["Step " + run.step + "/" + run.steps];
      if (run.kind) stepParts.push(run.kind);
      if (run.label) stepParts.push(run.label);
      Core.setText(runStep, stepParts.join(" · "));
      runPhase.hidden = !run.phase;
      Core.setText(runPhase, run.phase || "");
      runNote.hidden = !run.note;
      Core.setText(runNote, run.note || "");
      attr(runNote, "title", run.note || "");
    }

    function update(answer, selectedId, opts) {
      lastAnswer = answer;
      lastSelected = selectedId;
      lastOpts = opts || {};
      const m = overlayModel(answer, selectedId, Object.assign({}, lastOpts, { metric, logFilter }));
      renderParty(m.party, m.demo);
      renderBossTimeline(m.bossTimeline);
      renderBoss(m.boss, m.fight, m.demo);
      renderRun(m.run);
      renderMeters(m.meters);
      renderEnd(m.recap, lastOpts.recapAgeMs);
      setLines(m.events, events, true);
      logCount.textContent = m.allEventsCount ? String(m.allEventsCount) : "";
      chatWrap.hidden = !m.chat.length;
      setLines(m.chat, chat, false);
      logPanel.hidden = !m.allEventsCount && !m.chat.length;
    }

    return { update, host, bossTimeline, chat, events, partyList, bossCard, runPanel, meterList, endWrap };
  }

  const api = { overlayModel, createOverlay, SHOWN, LOG_SHOWN };
  if (typeof module !== "undefined" && module.exports) module.exports = api; else root.View3DOverlay = api;
})(typeof self !== "undefined" ? self : this);
