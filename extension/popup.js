const statusEl = document.getElementById("status");
const detailEl = document.getElementById("detail");
const toggleEl = document.getElementById("toggle");
const grantSiteBtn = document.getElementById("grantSite");
const diagBox = document.getElementById("diag");
const diagMode = document.getElementById("diagMode");
const diagProg = document.getElementById("diagProg");
const diagCache = document.getElementById("diagCache");
const diagSrc = document.getElementById("diagSrc");
const diagBar = document.getElementById("diagBar");

const modeLabels = {
  "youtube-track": "YouTube 人工整轨",
  "youtube-asr": "YouTube ASR 合并",
  "bilibili-track": "B站整轨预译",
  "vtt-track": "HTML5 VTT 整轨",
  "web-dom": "DOM 实时快译",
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
    const proto = Number(res.protocol || 1);
    statusEl.textContent = proto >= 2 ? "协议 2 已连" : "兼容旧版";
    statusEl.classList.add(proto >= 2 ? "ok" : "warn");
    const modeMap = { auto: "自动切换", audio: "仅系统声音", web: "仅网页字幕", file: "仅本地文件" };
    const modeText = modeMap[res.sourceMode || res.mode] || res.mode || "auto";
    detailEl.textContent = proto >= 2
      ? `译伴 ${res.version || "3.0.0"} 运行中（${modeText} · 预读 ${res.trackAheadSec || 45}s · 偏移 ${res.offsetMs || 0}ms）`
      : `译伴 ${res.version || "2.6.x"} 旧版兼容模式（不支持心跳与精准偏移）`;
  } else {
    statusEl.textContent = "未连接";
    detailEl.textContent = "请先启动译伴桌面端；无需使用时可取消勾选。";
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
      diagProg.textContent = d.totalCues
        ? `${d.translatedCues}/${d.totalCues} · 已备 ${d.preparedSec || 0}s`
        : "实时句级";
      diagCache.textContent = `${d.playbackRate || 1}× · ${d.offsetMs || 0}ms · ${d.missingCount || 0}`;
      diagSrc.textContent = `${d.sourceId || "-"} #${d.epoch || 0}`;
      const pct = d.totalCues ? Math.min(100, Math.round((d.translatedCues * 100) / d.totalCues)) : 0;
      diagBar.style.width = `${pct}%`;
    });
    if (grantSiteBtn && tab.url && /^https?:\/\//i.test(tab.url) && chrome.permissions) {
      const origin = new URL(tab.url).origin + "/*";
      const builtin = /^https:\/\/(www\.|m\.)?(youtube|ted|bilibili|coursera)\./i.test(tab.url);
      if (!builtin) {
        chrome.permissions.contains({ origins: [origin] }, (has) => {
          if (has) return;
          grantSiteBtn.style.display = "block";
          grantSiteBtn.onclick = () => {
            chrome.permissions.request({ origins: [origin] }, (granted) => {
              if (granted) {
                grantSiteBtn.textContent = "已授权 · 请刷新页面生效";
                grantSiteBtn.disabled = true;
              }
            });
          };
        });
      }
    }
  });
}
