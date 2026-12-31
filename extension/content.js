(() => {
  const docId = `d${Math.random().toString(36).slice(2, 8)}`;
  let tabId = 0;
  let sourceId = `tab0-${docId}`;
  let enabled = true;
  let desktopProtocol = 1;
  let desktopCompatMode = true;
  let desktopSettingsRev = 0;
  let desktopTrackAheadSec = 45;
  let desktopOffsetMs = 0;
  let lastHealthAt = 0;
  let lastStateAt = 0;

  let activeVideoId = "";
  let epoch = 1;
  let seq = 0;
  let domUnitSeq = 0;
  let lastDomEn = "";
  let lastSentKey = "";
  let lastSentAt = 0;
  let trackMode = "idle"; // youtube-track | youtube-asr | bilibili-track | vtt-track | web-dom | idle
  let trackLoadingFor = "";
  let cues = []; // [{start, end, en, zh, unitId, rev}]
  const zhCache = new Map();
  const boundVideos = new WeakSet();
  const MAX_CACHE = 800;

  // Separate busy flags so current-cue fast translation NEVER waits behind an 8-line background batch.
  let translatingBatch = false;
  let translatingFast = false;
  let fastInflightKey = "";
  let tickTimer = null;
  let missingCount = 0;
  const missingUnits = new Set();
  const emittedUnits = new Set();

  function cacheKey(videoId, mode, en) {
    return `${videoId}|${mode}|${en}`;
  }
  function cacheGet(videoId, mode, en) {
    const k = cacheKey(videoId, mode, en);
    return zhCache.get(k) || "";
  }
  function cacheSet(videoId, mode, en, zh) {
    if (!en || !zh) return;
    const k = cacheKey(videoId, mode, en);
    if (zhCache.size >= MAX_CACHE && !zhCache.has(k)) {
      const oldest = zhCache.keys().next().value;
      if (oldest !== undefined) zhCache.delete(oldest);
    }
    zhCache.set(k, zh);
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

  async function initIdentity() {
    const idRes = await send({ type: "identity" });
    if (idRes && idRes.ok && typeof idRes.tabId === "number") {
      tabId = idRes.tabId;
      sourceId = `tab${tabId}-${docId}`;
    }
    await refreshHealth();
  }

  async function refreshHealth() {
    lastHealthAt = Date.now();
    const res = await send({ type: "health" });
    if (res && res.ok) {
      desktopProtocol = Number(res.protocol || 1);
      desktopCompatMode = desktopProtocol < 2;
      if (typeof res.settingsRev === "number") desktopSettingsRev = res.settingsRev;
      if (typeof res.trackAheadSec === "number") desktopTrackAheadSec = Math.max(5, Math.min(120, res.trackAheadSec));
      if (typeof res.offsetMs === "number") desktopOffsetMs = Math.max(-2000, Math.min(2000, res.offsetMs));
    }
  }

  function applyDesktopHint(res) {
    if (!res || !res.ok) return;
    if (typeof res.protocol === "number") {
      desktopProtocol = res.protocol;
      desktopCompatMode = desktopProtocol < 2;
    }
    if (typeof res.settingsRev === "number") desktopSettingsRev = res.settingsRev;
    if (typeof res.trackAheadSec === "number") desktopTrackAheadSec = Math.max(5, Math.min(120, res.trackAheadSec));
    if (typeof res.offsetMs === "number") desktopOffsetMs = Math.max(-2000, Math.min(2000, res.offsetMs));
  }

  function bumpEpoch(clearRemoteToo = false) {
    epoch += 1;
    seq = 0;
    lastSentKey = "";
    lastDomEn = "";
    if (clearRemoteToo) clearRemote();
  }

  function clearRemote() {
    lastSentKey = "";
    send({ type: "clear", payload: { protocol: 2, sourceId, epoch } });
  }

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
        else lastSentKey = "";
      }
    });
  }

  function computePreparedSec(sec, rate) {
    if (!cues.length) return 0;
    const effRate = Math.max(0.25, Math.min(4, rate || 1));
    let contiguousEnd = sec;
    let started = false;
    for (let i = 0; i < cues.length; i++) {
      const c = cues[i];
      if (c.end <= sec) continue;
      const hasZh = !!(c.zh || cacheGet(activeVideoId, trackMode, c.en));
      if (!started) {
        if (c.start <= sec + 0.15) {
          if (!hasZh) return 0;
          contiguousEnd = Math.max(contiguousEnd, c.end);
          started = true;
        } else {
          // Normal silent gap before next cue: look at first upcoming cue.
          if (!hasZh) return 0;
          contiguousEnd = Math.max(contiguousEnd, c.end);
          started = true;
        }
      } else {
        if (!hasZh) break; // Stop at first untranslated gap!
        contiguousEnd = Math.max(contiguousEnd, c.end);
      }
    }
    return Math.max(0, Number(((contiguousEnd - sec) / effRate).toFixed(1)));
  }

  if (chrome.runtime?.onMessage) {
    chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
      if (msg && msg.type === "diag") {
        let translatedCount = 0;
        for (const c of cues) if (c.zh || cacheGet(activeVideoId, trackMode, c.en)) translatedCount++;
        const video = document.querySelector("video");
        const sec = video ? Number(video.currentTime || 0) : 0;
        const rate = video ? Number((video.playbackRate || 1).toFixed(2)) : 1;
        sendResponse({
          ok: true,
          enabled,
          protocol: desktopProtocol,
          compatMode: desktopCompatMode,
          sourceId,
          epoch,
          host: location.hostname,
          trackMode,
          totalCues: cues.length,
          translatedCues: translatedCount,
          preparedSec: computePreparedSec(sec, rate),
          missingCount,
          cacheSize: zhCache.size,
          playbackRate: rate,
          offsetMs: desktopOffsetMs,
          settingsRev: desktopSettingsRev
        });
        return true;
      }
    });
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
    return tracks.find((t) => (t.languageCode || "").startsWith("en")) || tracks[0];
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
      if (prev.en.length < 44 && !endsSentence(prev.en) && gap < 0.65 && merged.length <= 115 && (c.end - prev.start) <= 4.8) {
        prev.en = merged;
        prev.end = Math.max(prev.end, c.end);
        prev.zh = "";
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
    return Number(m[1] || 0) * 3600 + Number(m[2]) * 60 + Number(m[3]) + Number(m[4]) / 1000;
  }
  function parseVtt(raw, vid, mode) {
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
      parsed.push({
        start, end, en: text,
        zh: cacheGet(vid, mode, text),
        unitId: `${mode}-${parsed.length + 1}`,
        rev: 1
      });
    }
    return clampOverlaps(parsed);
  }

  async function extractYouTubeTracks(vid) {
    try {
      const resp = await fetch(location.href, { credentials: "same-origin" });
      if (!resp.ok) return null;
      const html = await resp.text();
      const idx = html.indexOf('"captionTracks":');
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
        else if (ch === "]" && --depth === 0) { end = i + 1; break; }
      }
      if (end < 0) return null;
      const picked = pickEnglishTrack(JSON.parse(html.slice(start, end)));
      if (!picked || !picked.baseUrl) return null;
      const baseUrl = String(picked.baseUrl).replace(/\\u0026/g, "&").replace(/&amp;/g, "&");
      const sep = baseUrl.includes("?") ? "&" : "?";
      const dataResp = await fetch(`${baseUrl}${sep}fmt=json3`, { credentials: "same-origin" });
      if (!dataResp.ok) return null;
      const data = await dataResp.json();
      const mode = picked.kind === "asr" ? "youtube-asr" : "youtube-track";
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
        parsed.push({ start: startSec, end: startSec + durSec, en: text, zh: cacheGet(vid, mode, text), unitId: `${mode}-${parsed.length + 1}`, rev: 1 });
      }
      clampOverlaps(parsed);
      if (picked.kind === "asr") {
        parsed = mergeAsrCues(parsed).map((c, i) => ({ ...c, unitId: `${mode}-${i + 1}`, zh: cacheGet(vid, mode, c.en) }));
      }
      return parsed.length ? { cues: parsed, mode } : null;
    } catch {
      return null;
    }
  }

  async function extractBilibiliTracks(vid) {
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
        parsed.push({ start, end, en: text, zh: cacheGet(vid, "bilibili-track", text), unitId: `bili-${parsed.length + 1}`, rev: 1 });
      }
      return parsed.length ? { cues: clampOverlaps(parsed), mode: "bilibili-track" } : null;
    } catch {
      return null;
    }
  }

  async function extractHtml5Tracks(video, vid) {
    try {
      const tracks = Array.from(video.querySelectorAll("track")).filter((t) => {
        const kind = (t.kind || "subtitles").toLowerCase();
        return kind === "subtitles" || kind === "captions";
      });
      if (!tracks.length) return null;
      const picked = tracks.find((t) => /^en/i.test(t.srclang || "") || /english/i.test(t.label || "")) || tracks[0];
      if (picked.src) {
        const resp = await fetch(picked.src, { credentials: "same-origin" });
        if (resp.ok) {
          const parsed = parseVtt(await resp.text(), vid, "vtt-track");
          if (parsed.length) return { cues: parsed, mode: "vtt-track" };
        }
      }
      if (picked.track && picked.track.cues && picked.track.cues.length) {
        const parsed = [];
        for (const c of picked.track.cues) {
          const text = String(c.text || "").replace(/<[^>]+>/g, "").replace(/\s+/g, " ").trim();
          if (!text) continue;
          parsed.push({ start: c.startTime, end: c.endTime, en: text, zh: cacheGet(vid, "vtt-track", text), unitId: `vtt-${parsed.length + 1}`, rev: 1 });
        }
        if (parsed.length) return { cues: clampOverlaps(parsed), mode: "vtt-track" };
      }
      return null;
    } catch {
      return null;
    }
  }

  // Left-closed, right-open interval with single offset application: querySec = currentTime - offsetMs/1000.
  function findActiveCueIndex(mediaSec) {
    const querySec = mediaSec - (desktopCompatMode ? 0 : desktopOffsetMs / 1000);
    for (let i = 0; i < cues.length; i++) {
      if (cues[i].start <= querySec && querySec < cues[i].end) return i;
      if (cues[i].start > querySec) break;
    }
    return -1;
  }

  function emitCue(video, cue, prevZh, source) {
    const playing = !video.paused && !video.ended;
    const t = Number(video.currentTime || 0);
    const rate = Math.max(0.25, Math.min(4, video.playbackRate || 1));
    seq += 1;
    emittedUnits.add(cue.unitId);
    send({
      type: "cue",
      payload: {
        protocol: 2,
        sourceId,
        videoId: activeVideoId,
        epoch,
        seq,
        unitId: cue.unitId,
        revision: cue.rev || 1,
        source,
        time: t,
        startMs: Math.round((cue.start || t) * 1000),
        endMs: Math.round((cue.end || (t + 2)) * 1000),
        playing,
        rate,
        settingsRev: desktopSettingsRev,
        en: cue.en,
        zh: cue.zh,
        prevZh: prevZh || ""
      }
    });
  }

  async function translateCurrentUrgent(video, cueIdx) {
    const cue = cues[cueIdx];
    if (!cue || cue.zh || translatingFast) return;
    const reqEpoch = epoch;
    const reqVid = activeVideoId;
    const reqMode = trackMode;
    const reqText = cue.en;
    const key = `${reqEpoch}|${cue.unitId}|${reqText}`;
    if (fastInflightKey === key) return;
    translatingFast = true;
    fastInflightKey = key;
    try {
      const res = await send({ type: desktopCompatMode ? "translate-batch" : "translate-fast", lines: [reqText] });
      // Re-verify epoch, videoId, and current playback position after await!
      if (reqEpoch !== epoch || reqVid !== activeVideoId || reqMode !== trackMode) return;
      if (res && res.ok && Array.isArray(res.zh) && String(res.zh[0] || "").trim()) {
        const zh = String(res.zh[0]).trim();
        cacheSet(reqVid, reqMode, reqText, zh);
        if (cues[cueIdx] && cues[cueIdx].en === reqText) {
          cues[cueIdx].zh = zh;
          // Only display if the playback clock is STILL inside this cue window!
          const curIdx = findActiveCueIndex(Number(video.currentTime || 0));
          if (curIdx === cueIdx) {
            const prevZh = cueIdx > 0 ? (cues[cueIdx - 1].zh || "") : "";
            lastSentKey = `${reqVid}|${epoch}|${cue.unitId}|${zh}`;
            lastSentAt = Date.now();
            emitCue(video, cues[cueIdx], prevZh, reqMode);
          }
        }
      }
    } finally {
      translatingFast = false;
      fastInflightKey = "";
    }
  }

  async function pretranslateAround(sec, rate) {
    if (translatingBatch || !cues.length) return;
    const effRate = Math.max(0.25, Math.min(4, rate || 1));
    const ahead = desktopTrackAheadSec * effRate;
    const querySec = sec - (desktopCompatMode ? 0 : desktopOffsetMs / 1000);
    const activeIdx = findActiveCueIndex(sec);

    // Priority: next 2 cues after current, then remaining cues in [querySec, querySec + ahead] (max batch 8).
    const candidates = [];
    const startIdx = activeIdx >= 0 ? activeIdx : 0;
    for (let i = startIdx; i < cues.length && candidates.length < 8; i++) {
      const c = cues[i];
      if (c.end < querySec) continue;
      if (c.start > querySec + ahead) break;
      const cached = cacheGet(activeVideoId, trackMode, c.en);
      if (cached) { c.zh = cached; continue; }
      if (!c.zh) {
        if (i === activeIdx && !translatingFast) continue; // Active missing cue goes to urgent lane!
        candidates.push({ idx: i, en: c.en, unitId: c.unitId });
      }
    }
    if (!candidates.length) return;
    const reqEpoch = epoch;
    const reqVid = activeVideoId;
    const reqMode = trackMode;
    const lines = candidates.map((x) => x.en);
    translatingBatch = true;
    try {
      const res = await send({ type: "translate-batch", lines });
      // Strictly reject stale batch responses if user switched video or sought!
      if (reqEpoch !== epoch || reqVid !== activeVideoId || reqMode !== trackMode) return;
      if (res && res.ok && Array.isArray(res.zh) && res.zh.length === lines.length) {
        for (let k = 0; k < candidates.length; k++) {
          const z = String(res.zh[k] || "").trim();
          const cand = candidates[k];
          if (z && cues[cand.idx] && cues[cand.idx].unitId === cand.unitId && cues[cand.idx].en === cand.en) {
            cacheSet(reqVid, reqMode, cand.en, z);
            cues[cand.idx].zh = z;
          }
        }
      }
    } finally {
      translatingBatch = false;
    }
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

  function sendStateHeartbeat(video, isSeek = false) {
    const t = video ? Number(video.currentTime || 0) : 0;
    const rate = video ? Math.max(0.25, Math.min(4, video.playbackRate || 1)) : 1;
    const playing = video ? (!video.paused && !video.ended) : false;
    const buffering = video ? (typeof video.readyState === "number" && video.readyState < 3 && playing) : false;
    const hasTrack = cues.length > 0;
    const healthy = hasTrack && trackMode !== "idle";
    send({
      type: "state",
      payload: {
        protocol: 2,
        sourceId,
        videoId: activeVideoId,
        epoch,
        seq,
        time: t,
        rate,
        playing,
        paused: video ? !!video.paused : true,
        buffering,
        ended: video ? !!video.ended : false,
        pageHidden: typeof document.hidden === "boolean" ? document.hidden : false,
        trackMode,
        trackHealthy: healthy,
        hasTrack,
        preparedSec: computePreparedSec(t, rate),
        seek: isSeek
      }
    }).then(applyDesktopHint);
  }

  async function ensureTrack(videoId, video) {
    if (trackLoadingFor === videoId) return;
    const reqEpoch = epoch;
    trackLoadingFor = videoId;
    let loaded = null;
    if (location.hostname.includes("youtube.com")) loaded = await extractYouTubeTracks(videoId);
    else if (location.hostname.includes("bilibili.com")) loaded = await extractBilibiliTracks(videoId);
    if (!loaded && video) loaded = await extractHtml5Tracks(video, videoId);
    if (getVideoId() !== videoId || reqEpoch !== epoch) return;
    if (loaded && loaded.cues.length) {
      cues = loaded.cues;
      trackMode = loaded.mode;
      activeVideoId = videoId;
      const t = video ? Number(video.currentTime || 0) : 0;
      const rate = video ? Math.max(0.25, Math.min(4, video.playbackRate || 1)) : 1;
      const curIdx = findActiveCueIndex(t);
      if (curIdx >= 0 && !cues[curIdx].zh) translateCurrentUrgent(video, curIdx);
      pretranslateAround(t, rate);
      sendStateHeartbeat(video, false);
    } else {
      trackMode = "web-dom";
    }
  }

  function handleDomFallback(video) {
    const domEn = readDomCaption();
    if (!domEn) {
      if (lastDomEn) {
        lastDomEn = "";
        clearRemote();
      }
      return;
    }
    if (trackMode === "idle") trackMode = "web-dom";
    if (domEn !== lastDomEn) {
      lastDomEn = domEn;
      domUnitSeq += 1;
    }
    const unitId = `dom-${domUnitSeq}`;
    const vid = activeVideoId;
    const cachedZh = cacheGet(vid, "web-dom", domEn);
    if (cachedZh) {
      const key = `dom|${vid}|${epoch}|${unitId}|${cachedZh}`;
      const now = Date.now();
      if (key !== lastSentKey || (!video.paused && !video.ended && now - lastSentAt > 1200)) {
        lastSentKey = key;
        lastSentAt = now;
        emitCue(video, { unitId, start: video.currentTime || 0, end: (video.currentTime || 0) + 2, en: domEn, zh: cachedZh, rev: 1 }, "", "web-dom");
      }
      return;
    }
    if (translatingFast) return;
    const reqEpoch = epoch;
    const reqEn = domEn;
    const reqUnitId = unitId;
    translatingFast = true;
    send({ type: desktopCompatMode ? "translate-batch" : "translate-fast", lines: [reqEn] }).then((res) => {
      translatingFast = false;
      if (reqEpoch !== epoch || vid !== activeVideoId) return;
      if (res && res.ok && Array.isArray(res.zh) && String(res.zh[0] || "").trim()) {
        const zh = String(res.zh[0]).trim();
        cacheSet(vid, "web-dom", reqEn, zh);
        // Critical: re-read LIVE DOM caption right now! Never emit a stale previous sentence!
        const liveNow = readDomCaption();
        if (liveNow !== reqEn) {
          // Immediately trigger fresh translation for the newest live caption!
          handleDomFallback(video);
          return;
        }
        const key = `dom|${vid}|${epoch}|${reqUnitId}|${zh}`;
        lastSentKey = key;
        lastSentAt = Date.now();
        emitCue(video, { unitId: reqUnitId, start: video.currentTime || 0, end: (video.currentTime || 0) + 2, en: reqEn, zh, rev: 1 }, "", "web-dom");
      }
    });
  }

  function tick() {
    if (!enabled) return;
    const now = Date.now();
    if (now - lastHealthAt >= 5000) refreshHealth();
    const video = document.querySelector("video");
    if (!video) return;
    if (!boundVideos.has(video)) {
      boundVideos.add(video);
      video.addEventListener("seeking", () => {
        bumpEpoch(true);
        sendStateHeartbeat(video, true);
      });
      video.addEventListener("seeked", () => {
        const t = Number(video.currentTime || 0);
        const rate = Math.max(0.25, Math.min(4, video.playbackRate || 1));
        sendStateHeartbeat(video, true);
        if (cues.length) {
          const idx = findActiveCueIndex(t);
          if (idx >= 0 && !cues[idx].zh) translateCurrentUrgent(video, idx);
          pretranslateAround(t, rate);
        }
      });
      video.addEventListener("ended", () => {
        clearRemote();
        sendStateHeartbeat(video, false);
      });
      video.addEventListener("ratechange", () => {
        sendStateHeartbeat(video, false);
        if (cues.length) pretranslateAround(Number(video.currentTime || 0), video.playbackRate || 1);
      });
    }
    const vid = getVideoId();
    if (vid !== activeVideoId) {
      cues = [];
      trackMode = "idle";
      activeVideoId = vid;
      trackLoadingFor = "";
      missingCount = 0;
      missingUnits.clear();
      emittedUnits.clear();
      bumpEpoch(true);
      ensureTrack(vid, video);
      sendStateHeartbeat(video, true);
    }
    if (now - lastStateAt >= 500) {
      lastStateAt = now;
      sendStateHeartbeat(video, false);
    }
    const t = Number(video.currentTime || 0);
    const rate = Math.max(0.25, Math.min(4, video.playbackRate || 1));
    const playing = !video.paused && !video.ended;
    if (cues.length) {
      const querySec = t - (desktopCompatMode ? 0 : desktopOffsetMs / 1000);
      const idx = findActiveCueIndex(t);
      // Mark any cue whose window already ended without ever being emitted as a miss (never hide misses).
      for (let i = 0; i < cues.length; i++) {
        if (cues[i].end <= querySec && !emittedUnits.has(cues[i].unitId) && !missingUnits.has(cues[i].unitId)) {
          missingUnits.add(cues[i].unitId);
          missingCount += 1;
        }
        if (cues[i].start > querySec) break;
      }
      if (idx >= 0) {
        const cue = cues[idx];
        const cached = cue.zh || cacheGet(activeVideoId, trackMode, cue.en);
        if (cached) {
          cue.zh = cached;
          const prevZh = idx > 0 ? (cues[idx - 1].zh || cacheGet(activeVideoId, trackMode, cues[idx - 1].en) || "") : "";
          const key = `${vid}|${epoch}|${cue.unitId}|${cached}`;
          if (key !== lastSentKey || (playing && now - lastSentAt > 1200)) {
            lastSentKey = key;
            lastSentAt = now;
            emitCue(video, cue, prevZh, trackMode);
          }
        } else {
          // Track miss on active cue: prioritize urgent lane.
          translateCurrentUrgent(video, idx);
        }
      } else if (lastSentKey && !playing) {
        // Paused: freeze caption.
      } else if (lastSentKey && playing) {
        // Normal silent gap between timeline cues: clear primary cleanly without triggering audio fallback.
        clearRemote();
      }
      pretranslateAround(t, rate);
      return;
    }
    handleDomFallback(video);
  }

  initIdentity();
  loadSetting();
  if (!tickTimer) tickTimer = setInterval(tick, 100);
  window.addEventListener("yt-navigate-finish", () => {
    cues = []; activeVideoId = ""; trackLoadingFor = ""; trackMode = "idle";
    bumpEpoch(true);
  });
})();
