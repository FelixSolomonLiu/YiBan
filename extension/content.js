(() => {
  let enabled = true;
  let lastKey = "";
  let lastSentAt = 0;
  let activeVideoId = "";
  let cues = []; // [{start, end, en, zh}]
  const zhCache = new Map();
  const MAX_CACHE = 600;
  function cacheSet(k, v) {
    if (!k || !v) return;
    if (zhCache.size >= MAX_CACHE) {
      const oldest = zhCache.keys().next().value;
      if (oldest !== undefined) zhCache.delete(oldest);
    }
    zhCache.set(k, v);
  }
  let translating = false;
  let tickTimer = null;
  let trackLoadingFor = "";

  function loadSetting() {
    if (!chrome.storage?.local) return;
    chrome.storage.local.get({ yibanSyncEnabled: true }, (res) => {
      enabled = !!res.yibanSyncEnabled;
      if (!enabled) clearRemote();
    });
  }
  if (chrome.storage?.onChanged) {
    chrome.storage.onChanged.addListener((changes) => {
      if (changes.yibanSyncEnabled) {
        enabled = !!changes.yibanSyncEnabled.newValue;
        if (!enabled) clearRemote();
        else lastKey = "";
      }
    });
  }

  function send(msg) {
    return new Promise((resolve) => {
      try {
        chrome.runtime.sendMessage(msg, (res) => resolve(res || { ok: false }));
      } catch {
        resolve({ ok: false });
      }
    });
  }
  function clearRemote() {
    lastKey = "";
    send({ type: "clear" });
  }
  function getVideoId() {
    if (location.hostname.includes("youtube.com")) {
      return new URLSearchParams(location.search).get("v") || location.pathname;
    }
    return location.href.split("#")[0];
  }
  function pickEnglishTrack(tracks) {
    if (!Array.isArray(tracks) || !tracks.length) return null;
    const manualEn = tracks.find((t) => (t.languageCode || "").startsWith("en") && t.kind !== "asr");
    if (manualEn) return manualEn;
    const asrEn = tracks.find((t) => (t.languageCode || "").startsWith("en"));
    return asrEn || tracks[0];
  }
  async function extractYouTubeTracks() {
    try {
      const resp = await fetch(location.href, { credentials: "same-origin" });
      if (!resp.ok) return null;
      const html = await resp.text();
      const marker = '"captionTracks":';
      const idx = html.indexOf(marker);
      if (idx < 0) return null;
      const start = html.indexOf("[", idx);
      if (start < 0) return null;
      let depth = 0, end = -1, inStr = false, esc = false;
      for (let i = start; i < html.length; i++) {
        const ch = html[i];
        if (esc) { esc = false; continue; }
        if (ch === "\\") { esc = true; continue; }
        if (ch === '"') { inStr = !inStr; continue; }
        if (inStr) continue;
        if (ch === "[") depth++;
        else if (ch === "]") {
          depth--;
          if (depth === 0) { end = i + 1; break; }
        }
      }
      if (end < 0) return null;
      const tracks = JSON.parse(html.slice(start, end));
      const picked = pickEnglishTrack(tracks);
      if (!picked || !picked.baseUrl) return null;
      const baseUrl = String(picked.baseUrl).replace(/\\u0026/g, "&").replace(/&amp;/g, "&");
      const sep = baseUrl.includes("?") ? "&" : "?";
      const dataResp = await fetch(`${baseUrl}${sep}fmt=json3`, { credentials: "same-origin" });
      if (!dataResp.ok) return null;
      const data = await dataResp.json();
      const parsed = [];
      for (const ev of data.events || []) {
        if (!ev.segs) continue;
        const text = ev.segs.map((s) => s.utf8 || "").join("").replace(/\s+/g, " ").trim();
        if (!text || text === "[Music]" || text === "(Music)" || text === "[Applause]") continue;
        const startSec = (ev.tStartMs || 0) / 1000;
        const durSec = Math.max(0.6, (ev.dDurationMs || 2500) / 1000);
        // Deduplicate rolling ASR events with identical consecutive text.
        if (parsed.length && parsed[parsed.length - 1].en === text && startSec - parsed[parsed.length - 1].start < 1.2) {
          parsed[parsed.length - 1].end = Math.max(parsed[parsed.length - 1].end, startSec + durSec);
          continue;
        }
        parsed.push({ start: startSec, end: startSec + durSec, en: text, zh: zhCache.get(text) || "" });
      }
      // Clamp overlapping auto-caption end times so transitions stay crisp.
      for (let i = 0; i + 1 < parsed.length; i++) {
        if (parsed[i].end > parsed[i + 1].start) parsed[i].end = parsed[i + 1].start;
      }
      return parsed.length ? parsed : null;
    } catch {
      return null;
    }
  }
  async function pretranslateAround(sec) {
    if (translating || !cues.length) return;
    const batch = [];
    const indices = [];
    // Keep batches small (8 lines) so local Qwen2.5-3B returns quickly without hitting timeout.
    for (let i = 0; i < cues.length && batch.length < 8; i++) {
      if (!cues[i].zh && cues[i].end >= sec - 1 && cues[i].start <= sec + 45) {
        if (zhCache.has(cues[i].en)) {
          cues[i].zh = zhCache.get(cues[i].en);
        } else {
          batch.push(cues[i].en);
          indices.push(i);
        }
      }
    }
    if (!batch.length) return;
    translating = true;
    try {
      const res = await send({ type: "translate-batch", lines: batch });
      if (res && res.ok && Array.isArray(res.zh)) {
        res.zh.forEach((z, k) => {
          const text = String(z || "").trim();
          if (text) {
            cacheSet(batch[k], text);
            if (cues[indices[k]]) cues[indices[k]].zh = text;
          }
        });
      }
    } finally {
      translating = false;
    }
  }
  function findActiveCue(t) {
    let idx = -1;
    for (let i = 0; i < cues.length; i++) {
      if (cues[i].start <= t + 0.08 && t <= cues[i].end + 0.12) {
        idx = i;
        break;
      }
      if (cues[i].start > t + 0.12) break;
    }
    return idx;
  }
  function readDomCaption() {
    const selectors = [
      ".ytp-caption-segment",
      ".bpx-player-subtitle-panel-text",
      ".ted-captions__text",
      "[data-purpose='captions-cue-text']"
    ];
    for (const sel of selectors) {
      const nodes = document.querySelectorAll(sel);
      if (nodes.length) {
        const txt = Array.from(nodes).map((n) => (n.textContent || "").trim()).filter(Boolean).join(" ").replace(/\s+/g, " ").trim();
        if (txt) return txt;
      }
    }
    const video = document.querySelector("video");
    if (video && video.textTracks) {
      for (const tr of video.textTracks) {
        if (tr.mode === "showing" && tr.activeCues && tr.activeCues.length) {
          const txt = Array.from(tr.activeCues).map((c) => c.text || "").join(" ").replace(/\s+/g, " ").trim();
          if (txt) return txt;
        }
      }
    }
    return "";
  }
  async function ensureTrack(videoId) {
    if (!location.hostname.includes("youtube.com")) return;
    if (trackLoadingFor === videoId || (activeVideoId === videoId && cues.length)) return;
    trackLoadingFor = videoId;
    const loaded = await extractYouTubeTracks();
    if (getVideoId() !== videoId) return;
    if (loaded) {
      cues = loaded;
      activeVideoId = videoId;
      const v = document.querySelector("video");
      await pretranslateAround(v ? v.currentTime : 0);
    }
  }
  async function tick() {
    if (!enabled) return;
    const video = document.querySelector("video");
    if (!video) return;
    const vid = getVideoId();
    if (vid !== activeVideoId) {
      cues = [];
      activeVideoId = vid;
      lastKey = "";
      trackLoadingFor = "";
      ensureTrack(vid);
    }
    const t = video.currentTime || 0;
    const playing = !video.paused && !video.ended;
    if (cues.length) {
      pretranslateAround(t);
      const idx = findActiveCue(t);
      if (idx >= 0) {
        const cue = cues[idx];
        const prevZh = idx > 0 ? (cues[idx - 1].zh || "") : "";
        if (!cue.zh && !zhCache.has(cue.en)) return;
        const zh = cue.zh || zhCache.get(cue.en);
        const key = `${vid}|${idx}|${zh}`;
        const now = Date.now();
        if (key !== lastKey || (playing && now - lastSentAt > 1200)) {
          lastKey = key;
          lastSentAt = now;
          send({
            type: "cue",
            payload: { en: cue.en, zh, prevZh, videoId: vid, time: t, playing, source: "youtube-track" }
          });
        }
        return;
      }
    }
    // DOM / native HTML5 textTracks fallback (instant zero-audio-lag).
    const domEn = readDomCaption();
    if (!domEn) return;
    let domZh = zhCache.get(domEn) || "";
    if (!domZh && !translating) {
      translating = true;
      try {
        const res = await send({ type: "translate-batch", lines: [domEn] });
        if (res && res.ok && Array.isArray(res.zh) && res.zh[0]) {
          domZh = String(res.zh[0]).trim();
          cacheSet(domEn, domZh);
        }
      } finally {
        translating = false;
      }
    }
    if (!domZh) return;
    const key = `dom|${vid}|${domEn}`;
    const now = Date.now();
    if (key !== lastKey || (playing && now - lastSentAt > 1200)) {
      lastKey = key;
      lastSentAt = now;
      send({
        type: "cue",
        payload: { en: domEn, zh: domZh, prevZh: "", videoId: vid, time: t, playing, source: "web-dom" }
      });
    }
  }

  loadSetting();
  if (!tickTimer) tickTimer = setInterval(tick, 120);
  window.addEventListener("yt-navigate-finish", () => {
    cues = []; activeVideoId = ""; trackLoadingFor = ""; lastKey = "";
  });
})();
