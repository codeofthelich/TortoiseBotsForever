"use strict";
// The 3D view's combat HUD overlay: party frames (left), boss/target frame (top centre), DPS/HPS meters (right),
// collapsible combat log (bottom right), and selected/target inspector frames. Every piece of text is set with
// textContent (Core.setText): names come from a game server and are never markup.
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
      power: pwFrac,
      powerColor: Core.powerColor(u.power_type),
      powerType: Core.cleanText(u.power_type || "", 16),
      dead: !!u.dead,
      hpText: formatShortNum(hp) + "/" + formatShortNum(maxHp),
      powerText: maxPw > 0 ? formatShortNum(pw) + "/" + formatShortNum(maxPw) : "",
      cast: castView(u.cast_info, u.cast, nowMs, sampleMs),
      auras: Core.normalizeAuras(u.auras).map((a) => ({
        id: a.id,
        name: a.name,
        abbr: auraAbbr(a.name),
        stacks: a.stacks,
        left_ms: a.left_ms,
        leftText: formatLeftMs(a.left_ms),
        debuff: a.debuff,
        dispel: a.dispel,
      })),
    };
  }

  function formatElapsed(startedMs, nowEpochMs) {
    if (!(startedMs > 0) || !(nowEpochMs > startedMs)) return "00:00";
    const sec = Math.floor((nowEpochMs - startedMs) / 1000);
    const m = Math.floor(sec / 60);
    const s = sec % 60;
    return String(m).padStart(2, "0") + ":" + String(s).padStart(2, "0");
  }

  // Pure overlay view model for one frame: party frames, boss/target frame, meters, combat log, chat, and
  // selected/target inspector frames.
  function overlayModel(answer, selectedId, opts) {
    opts = opts || {};
    const nowMs = opts.nowMs || Date.now();
    const sampleMs = opts.sampleMs != null ? opts.sampleMs : null;
    const nowEpoch = opts.nowEpochMs || Date.now();
    const metric = opts.metric === "hps" ? "hps" : "dps";
    const units = Array.isArray(answer && answer.units) ? answer.units : [];
    const byId = new Map();
    for (const u of units) if (u && u.id != null) byId.set(String(u.id), u);

    let selected = null, target = null;
    if (selectedId) selected = byId.get(String(selectedId)) || null;
    if (!selected) for (const u of units) if (u && u.kind === "agent") { selected = u; break; }
    if (selected && selected.target) {
      target = byId.get(String(selected.target)) || { id: selected.target, name: selected.target, kind: "neutral", hp: 0, max_hp: 0 };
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
      const bt = bossRaw.target ? byId.get(String(bossRaw.target)) : null;
      boss = Object.assign(bf, {
        selected: selected && String(selected.id) === String(bossRaw.id),
        targetName: bt ? Core.cleanText(bt.name || "?", 32) : (bossRaw.target ? Core.cleanText(bossRaw.target, 32) : ""),
        targetColor: bt ? Core.classColor(bt.class, bt.kind) : "#ede6d6",
      });
    }

    const fightRaw = Core.normalizeFight(answer && answer.fight);
    const fight = fightRaw ? {
      name: fightRaw.name || (boss ? boss.name : "Encounter"),
      state: fightRaw.state,
      elapsed: formatElapsed(fightRaw.started_ms, nowEpoch),
    } : null;

    const meters = Core.normalizeMeters(answer && answer.meters, units, metric);

    let logLines;
    if (Array.isArray(opts.logLines)) {
      logLines = opts.logLines.slice(0, LOG_SHOWN);
    } else {
      const rawEv = Array.isArray(answer && answer.events) ? answer.events : [];
      logLines = [];
      for (let i = rawEv.length - 1; i >= 0 && logLines.length < LOG_SHOWN; i--) {
        const ev = rawEv[i] || {};
        logLines.push({
          kind: Core.cleanText(ev.kind || "line", 24).toLowerCase(),
          school: Core.cleanText(ev.school || "", 16).toLowerCase(),
          crit: !!ev.crit,
          text: Core.formatEventText(ev, byId),
        });
      }
    }

    return {
      demo: !!(answer && answer.demo),
      selected: selected && frameOf(selected, nowMs, sampleMs),
      target: target && frameOf(target, nowMs, sampleMs),
      party,
      boss,
      fight,
      meters,
      chat: lastLines(answer && answer.chat, SHOWN),
      events: logLines,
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

  function frameBlock(doc, parent, title) {
    const box = el(doc, "div", "v3d-frame", parent);
    const head = el(doc, "div", "v3d-frame-head", box);
    const name = el(doc, "span", "v3d-name", head);
    el(doc, "span", "v3d-frame-title", head).textContent = title;
    const hpWrap = el(doc, "div", "v3d-bar v3d-hp", box);
    const hp = el(doc, "i", "", hpWrap);
    const powerWrap = el(doc, "div", "v3d-bar v3d-power", box);
    const power = el(doc, "i", "", powerWrap);
    const text = el(doc, "div", "v3d-small muted", box);
    return { box, name, hp, power, powerWrap, text };
  }

  function makeCastBar(doc, parent, compact) {
    const wrap = el(doc, "div", "v3d-cast" + (compact ? " v3d-cast-sm" : ""), parent);
    const fill = el(doc, "i", "v3d-cast-fill", wrap);
    const row = el(doc, "div", "v3d-cast-row", wrap);
    const spell = el(doc, "span", "v3d-cast-spell", row);
    const badge = el(doc, "span", "v3d-cast-badge", row);
    const time = el(doc, "span", "v3d-cast-time", row);
    wrap.hidden = true;
    return { wrap, fill, spell, badge, time };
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
      attr(chip, "title", a.name + (a.stacks > 1 ? " (" + a.stacks + ")" : "") + (a.leftText ? " · " + a.leftText : ""));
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

  // Build the overlay inside host and return {update(answer, selectedId, opts), host, selected, target, chat, events}.
  function createOverlay(doc, host, handlers) {
    handlers = handlers || {};
    let metric = "dps";
    let logCollapsed = false;
    let lastAnswer = null;
    let lastSelected = "";
    let lastOpts = {};

    host.replaceChildren();

    // Left column: Party frames + Selected/Target inspector
    const leftCol = el(doc, "div", "v3d-hud-left", host);
    const partyPanel = el(doc, "section", "v3d-panel v3d-party-panel", leftCol);
    const partyHead = el(doc, "div", "v3d-panel-head", partyPanel);
    el(doc, "span", "v3d-panel-title", partyHead).textContent = "Party";
    el(doc, "span", "v3d-hotkey-hint", partyHead).textContent = "1-5";
    const partyList = el(doc, "div", "v3d-party-list", partyPanel);

    const frames = el(doc, "div", "v3d-frames", leftCol);
    const selected = frameBlock(doc, frames, "selected");
    const target = frameBlock(doc, frames, "target");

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

    // Right column: DPS/HPS Meter + Collapsible Combat Log & Chat
    const rightCol = el(doc, "div", "v3d-hud-right", host);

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

    function setFrame(b, f) {
      b.box.hidden = !f;
      if (!f) return;
      Core.setText(b.name, f.name);
      b.name.style.color = f.classColor || "";
      b.hp.style.width = Math.round(f.hp * 100) + "%";
      b.power.style.width = Math.round(f.power * 100) + "%";
      b.power.style.background = f.powerColor || "";
      b.powerWrap.hidden = b.powerWrap && !f.powerText;
      b.text.textContent = f.hpText + (f.powerText && b === selected ? " · " + f.powerText : "") + (f.dead ? " · dead" : "");
      b.box.className = "v3d-frame v3d-" + f.kind;
    }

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
          cb.compact = true;
          setCastBar(cb, p.cast);
        }
        if (p.auras && p.auras.length) {
          const aurasEl = el(doc, "div", "v3d-auras", card);
          renderAuras(doc, aurasEl, p.auras, demo);
        }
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
      const rankLabel = boss.rank ? boss.rank.toUpperCase() : "TARGET";
      bossRank.textContent = rankLabel;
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
      bossHpPct.textContent = boss.dead ? "DEAD" : pctNum.toFixed(1) + "%";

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

    function setLines(list, ol, isLog) {
      ol.replaceChildren();
      for (const line of list) {
        const cls = "v3d-" + (line.kind || "line") + (line.crit ? " is-crit" : "") + (line.school ? " school-" + line.school : "");
        const li = el(doc, "li", cls, ol);
        if (isLog && line.school) li.style.color = line.kind === "heal" ? "#55d078" : Core.schoolColor(line.school, "");
        li.textContent = line.text; // textContent only: a name with markup stays text
      }
    }

    function update(answer, selectedId, opts) {
      lastAnswer = answer;
      lastSelected = selectedId;
      lastOpts = opts || {};
      const m = overlayModel(answer, selectedId, Object.assign({}, lastOpts, { metric }));
      setFrame(selected, m.selected);
      setFrame(target, m.target);
      renderParty(m.party, m.demo);
      renderBoss(m.boss, m.fight, m.demo);
      renderMeters(m.meters);
      setLines(m.events, events, true);
      logCount.textContent = m.events.length ? String(m.events.length) : "";
      chatWrap.hidden = !m.chat.length;
      setLines(m.chat, chat, false);
      logPanel.hidden = !m.events.length && !m.chat.length;
    }

    return { update, host, selected, target, chat, events, partyList, bossCard, meterList };
  }

  const api = { overlayModel, createOverlay, SHOWN, LOG_SHOWN };
  if (typeof module !== "undefined" && module.exports) module.exports = api; else root.View3DOverlay = api;
})(typeof self !== "undefined" ? self : this);
