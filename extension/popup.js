const statusEl = document.getElementById("status");
const detailEl = document.getElementById("detail");
const toggleEl = document.getElementById("toggle");
const diagBox = document.getElementById("diag");
const diagMode = document.getElementById("diagMode");
const diagProg = document.getElementById("diagProg");
const diagCache = document.getElementById("diagCache");
const diagBar = document.getElementById("diagBar");

const modeLabels = {
  "youtube-track": "YouTube 人工整轨",
  "youtube-asr": "YouTube ASR 合并",
  "bilibili-track": "B站整轨预译",
  "vtt-track": "HTML5 VTT 整轨",
  "web-dom": "DOM 实时回退",
  idle: "等待视频字幕"
};

chrome.storage.local.get({ yibanSyncEnabled: true }, (res) => {
  toggleEl.checked = !!res.yibanSyncEnabled;
});
toggleEl.addEventListener("change", () => {
  chrome.storage.local.set({ yibanSyncEnabled: toggleEl.checked });
});

chrome.runtime.sendMessage({ type: "health" }, (res) => {
  if (res && res.ok) {
    statusEl.textContent = "已连接";
    statusEl.classList.add("ok");
    const modeMap = { auto: "自动双引擎", audio: "仅音频流式", web: "仅网页字幕" };
    detailEl.textContent = `译伴 ${res.version || "2.6.0"} 运行中（${modeMap[res.mode] || res.mode}）`;
  } else {
    statusEl.textContent = "未连接";
    detailEl.textContent = "请先启动译伴桌面端并开始翻译；无需使用时可取消勾选。";
  }
});

if (chrome.tabs?.query) {
  chrome.tabs.query({ active: true, currentWindow: true }, (tabs) => {
    const tab = tabs && tabs[0];
    if (!tab || !tab.id) return;
    chrome.tabs.sendMessage(tab.id, { type: "diag" }, (d) => {
      if (chrome.runtime.lastError || !d || !d.ok) return;
      diagBox.style.display = "block";
      diagMode.textContent = modeLabels[d.trackMode] || d.trackMode || "未知";
      diagProg.textContent = d.totalCues ? `${d.translatedCues} / ${d.totalCues} 条` : "实时句级";
      diagCache.textContent = `${d.cacheSize || 0} 条 · ${d.playbackRate || 1}×`;
      const pct = d.totalCues ? Math.min(100, Math.round((d.translatedCues * 100) / d.totalCues)) : 0;
      diagBar.style.width = `${pct}%`;
    });
  });
}
