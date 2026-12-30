(() => {
  let enabled = true;
  let lastKey = "";
  let lastSentAt = 0;
  let activeVideoId = "";
  let trackMode = "idle"; // youtube-track | youtube-asr | bilibili-track | vtt-track | web-dom | idle
  let cues = []; // [{start, end, en, zh}]
  const zhCache = new Map();
  const boundVideos = new WeakSet();
  const MAX_CACHE = 800;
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

  chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
    if (msg && msg.type === "diag") {
      let translatedCount = 0;
      for (const c of cues) if (c.zh || zhCache.has(c.en)) translatedCount++;
      const video = document.querySelector("video");
      sendResponse({
        ok: true,
        enabled,
        host: location.hostname,
        trackMode,
        totalCues: cues.length,
        translatedCues: translatedCount,
        cacheSize: zhCache.size,
        playbackRate: video ? Number((video.playbackRate || 1).toFixed(2)) : 1
      });
      return true;
    }
  });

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
    if (location.hostname.includes("bilibili.com")) {
      const m = location.pathname.match(/\/video\/(BV[\w]+)/i);
      const p = new URLSearchParams(location.search).get("p") || "1";
      return m ? `${m[1]}_p${p}` : location.href.split("#")[0];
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
  function endsSentence(text) {
    return /[.!?。！？]["')\]”’]*$/.test(String(text || "").trim());
  }
  function mergeAsrCues(raw) {
    const out = [];
    for (const c of raw) {
      if (!out.length) { out.push({ ...c }); continue; }
      const prev = out[out.length - 1];
      const gap = c.start - prev.end;
      const merged = `${prev.en} ${c.en}`.replace(/\s+/g, " ").trim();
      // Merge rolling ASR snippets into complete, readable clauses (capped at 4.8 s / 115 chars).
      if (prev.en.length < 44 && !endsSentence(prev.en) && gap < 0.65 && merged.length <= 115 && (c.end - prev.start) <= 4.8) {
        prev.en = merged;
        prev.end = Math.max(prev.end, c.end);
        prev.zh = zhCache.get(merged) || "";
      } else {
        out.push({ ...c });
      }
    }
    return out;
  }
  function clampOverlaps(list) {
    for (let i = 0; i + 1 < list.length; i++) {
      if (list[i].end > list[i + 1].start) list[i].end = list[i + 1].start;
    }
    return list;
  }
  function parseVttTime(s) {
    const m = String(s || "").trim().match(/(?:(\d+):)?(\d{2}):(\d{2})[.,](\d{3})/);
    if (!m) return -1;
    const h = Number(m[1] || 0), min = Number(m[2]), sec = Number(m[3]), ms = Number(m[4]);
    return h * 3600 + min * 60 + sec + ms / 1000;
  }
  function parseVtt(raw) {
    const blocks = String(raw || "").replace(/\r\n/g, "\n").split(/\n{2,}/);
    const parsed = [];
    for (const blk of blocks) {
      const lines = blk.split("\n").map((l) => l.trim()).filter(Boolean);
      const tcIdx = lines.findIndex((l) => l.includes("-->"));
      if (tcIdx < 0) continue;
      const parts = lines[tcIdx].split("-->");
      const start = parseVttTime(parts[0]);
      const end = parseVttTime((parts[1] || "").trim().split(/\s+/)[0]);
      if (start < 0 || end <= start) continue;
      const text = lines.slice(tcIdx + 1).join(" ").replace(/<[^>]+>/g, "").replace(/\s+/g, " ").trim();
      if (!text || text === "[Music]" || text === "(Music)") continue;
      parsed.push({ start, end, en: text, zh: zhCache.get(text) || "" });
    }
    return clampOverlaps(parsed);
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
      let parsed = [];
      for (const ev of data.events || []) {
        if (!ev.segs) continue;
        const text = ev.segs.map((s) => s.utf8 || "").join("").replace(/\s+/g, " ").trim();
        if (!text || text === "[Music]" || text === "(Music)" || text === "[Applause]") continue;
        const startSec = (ev.tStartMs || 0) / 1000;
        const durSec = Math.max(0.6, (ev.dDurationMs || 2500) / 1000);
        if (parsed.length && parsed[parsed.length - 1].en === text && startSec - parsed[parsed.length - 1].start < 1.2) {
          parsed[parsed.length - 1].end = Math.max(parsed[parsed.length - 1].end, startSec + durSec);
          continue;
        }
        parsed.push({ start: startSec, end: startSec + durSec, en: text, zh: zhCache.get(text) || "" });
      }
      clampOverlaps(parsed);
      if (picked.kind === "asr") parsed = mergeAsrCues(parsed);
      return parsed.length ? { cues: parsed, mode: picked.kind === "asr" ? "youtube-asr" : "youtube-track" } : null;
    } catch {
      return null;
    }
  }

  async function extractBilibiliTracks() {
    try {
      const m = location.pathname.match(/\/video\/(BV[\w]+)/i);
      if (!m) return null;
      const bvid = m[1];
      const pageNum = Math.max(1, Number(new URLSearchParams(location.search).get("p") || 1));
      const viewResp = await fetch(`https://api.bilibili.com/x/web-interface/view?bvid=${encodeURIComponent(bvid)}`, { credentials: "include" });
      if (!viewResp.ok) return null;
      const viewJson = await viewResp.json();
      const pages = viewJson?.data?.pages || [];
      const cid = (pages[pageNum - 1] && pages[pageNum - 1].cid) || viewJson?.data?.cid;
      if (!cid) return null;
      let subs = [];
      for (const ep of [
        `https://api.bilibili.com/x/player/wbi/v2?bvid=${encodeURIComponent(bvid)}&cid=${cid}`,
        `https://api.bilibili.com/x/player/v2?bvid=${encodeURIComponent(bvid)}&cid=${cid}`
      ]) {
        const pr = await fetch(ep, { credentials: "include" });
        if (!pr.ok) continue;
        const pj = await pr.json();
        const list = pj?.data?.subtitle?.subtitles;
        if (Array.isArray(list) && list.length) { subs = list; break; }
      }
      if (!subs.length) return null;
      const picked =
        subs.find((s) => /^en(-|_|$)/i.test(s.lan || "")) ||
        subs.find((s) => /ai-en/i.test(s.lan || "")) ||
        subs.find((s) => /en/i.test(s.lan || ""));
      if (!picked || !picked.subtitle_url) return null;
      const url = picked.subtitle_url.startsWith("//") ? `https:${picked.subtitle_url}` : picked.subtitle_url;
      const subResp = await fetch(url);
      if (!subResp.ok) return null;
      const subJson = await subResp.json();
      const parsed = [];
      for (const row of subJson.body || []) {
        const text = String(row.content || "").replace(/\s+/g, " ").trim();
        if (!text) continue;
        const start = Number(row.from || 0);
        const end = Math.max(start + 0.5, Number(row.to || start + 2));
        parsed.push({ start, end, en: text, zh: zhCache.get(text) || "" });
      }
      return parsed.length ? { cues: clampOverlaps(parsed), mode: "bilibili-track" } : null;
    } catch {
      return null;
    }
  }

  async function extractHtml5Tracks(video) {
    try {
      const tracks = Array.from(video.querySelectorAll("track")).filter((t) => {
        const kind = (t.kind || "subtitles").toLowerCase();
        return kind === "subtitles" || kind === "captions";
      });
      if (!tracks.length) return null;
      const picked =
        tracks.find((t) => /^en/i.test(t.srclang || "") || /english/i.test(t.label || "")) ||
        tracks[0];
      if (picked.src) {
        const resp = await fetch(picked.src, { credentials: "same-origin" });
        if (resp.ok) {
          const parsed = parseVtt(await resp.text());
          if (parsed.length) return { cues: parsed, mode: "vtt-track" };
        }
      }
      if (picked.track && picked.track.cues && picked.track.cues.length) {
        const parsed = [];
        for (const c of picked.track.cues) {
          const text = String(c.text || "").replace(/<[^>]+>/g, "").replace(/\s+/g, " ").trim();
          if (!text) continue;
          parsed.push({ start: c.startTime, end: c.endTime, en: text, zh: zhCache.get(text) || "" });
        }
        if (parsed.length) return { cues: clampOverlaps(parsed), mode: "vtt-track" };
      }
      return null;
    } catch {
      return null;
    }
  }

  async function pretranslateAround(sec) {
    if (translating || !cues.length) return;
    const video = document.querySelector("video");
    const rate = video ? Math.max(1, Math.min(4, video.playbackRate || 1)) : 1;
    const ahead = Math.round(45 * rate);
    const batch = [];
    const indices = [];
    // Keep batches small (8 lines) so local Qwen2.5-3B finishes swiftly with numbered batching.
    for (let i = 0; i < cues.length && batch.length < 8; i++) {
      if (!cues[i].zh && cues[i].end >= sec - 1 && cues[i].start <= sec + ahead) {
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
  async function ensureTrack(videoId, video) {
    if (trackLoadingFor === videoId || (activeVideoId === videoId && cues.length)) return;
    trackLoadingFor = videoId;
    let loaded = null;
    if (location.hostname.includes("youtube.com")) loaded = await extractYouTubeTracks();
    else if (location.hostname.includes("bilibili.com")) loaded = await extractBilibiliTracks();
    if (!loaded && video) loaded = await extractHtml5Tracks(video);
    if (getVideoId() !== videoId) return;
    if (loaded && loaded.cues.length) {
      cues = loaded.cues;
      trackMode = loaded.mode;
      activeVideoId = videoId;
      await pretranslateAround(video ? video.currentTime : 0);
    } else {
      trackMode = "web-dom";
    }
  }
  async function tick() {
    if (!enabled) return;
    const video = document.querySelector("video");
    if (!video) return;
    if (!boundVideos.has(video)) {
      boundVideos.add(video);
      video.addEventListener("seeked", () => {
        lastKey = "";
        if (cues.length) pretranslateAround(video.currentTime || 0);
      });
    }
    const vid = getVideoId();
    if (vid !== activeVideoId) {
      cues = [];
      trackMode = "idle";
      activeVideoId = vid;
      lastKey = "";
      trackLoadingFor = "";
      ensureTrack(vid, video);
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
            payload: { en: cue.en, zh, prevZh, videoId: vid, time: t, playing, source: trackMode }
          });
        }
        return;
      }
    }
    // DOM / native HTML5 textTracks fallback (instant zero-audio-lag).
    const domEn = readDomCaption();
    if (!domEn) return;
    if (trackMode === "idle") trackMode = "web-dom";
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
    cues = []; activeVideoId = ""; trackLoadingFor = ""; lastKey = ""; trackMode = "idle";
  });
})();
