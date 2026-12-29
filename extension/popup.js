const statusEl = document.getElementById("status");
const detailEl = document.getElementById("detail");
const toggleEl = document.getElementById("toggle");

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
    detailEl.textContent = `译伴 ${res.version || "2.4.0"} 运行中（${modeMap[res.mode] || res.mode}）`;
  } else {
    statusEl.textContent = "未连接";
    detailEl.textContent = "请先启动译伴桌面端并开始翻译；无需使用时可取消勾选。";
  }
});
