const BRIDGE = "http://127.0.0.1:18432";

async function bridgeFetch(path, options = {}) {
  const controller = new AbortController();
  const timer = setTimeout(() => controller.abort(), options.timeout || 6000);
  try {
    const res = await fetch(`${BRIDGE}${path}`, {
      method: options.method || "GET",
      headers: options.body ? { "Content-Type": "application/json" } : undefined,
      body: options.body ? JSON.stringify(options.body) : undefined,
      signal: controller.signal
    });
    if (!res.ok) return { ok: false, status: res.status };
    return await res.json();
  } catch (e) {
    return { ok: false, error: String(e) };
  } finally {
    clearTimeout(timer);
  }
}

chrome.runtime.onMessage.addListener((msg, sender, sendResponse) => {
  if (!msg || !msg.type) return;
  if (msg.type === "identity") {
    const tabId = sender && sender.tab && typeof sender.tab.id === "number" ? sender.tab.id : 0;
    const frameId = sender && typeof sender.frameId === "number" ? sender.frameId : 0;
    sendResponse({ ok: true, tabId, frameId });
    return true;
  }
  if (msg.type === "health") {
    bridgeFetch("/health", { timeout: 1500 }).then(sendResponse);
    return true;
  }
  if (msg.type === "state") {
    bridgeFetch("/state", { method: "POST", body: msg.payload || {}, timeout: 1200 }).then(sendResponse);
    return true;
  }
  if (msg.type === "translate-fast") {
    bridgeFetch("/translate-fast", {
      method: "POST",
      body: { lines: msg.lines || [], priority: "current" },
      timeout: 6000
    }).then(sendResponse);
    return true;
  }
  if (msg.type === "translate-batch") {
    bridgeFetch("/translate-batch", {
      method: "POST",
      body: { lines: msg.lines || [], priority: "background" },
      timeout: 25000
    }).then(sendResponse);
    return true;
  }
  if (msg.type === "cue") {
    bridgeFetch("/cue", { method: "POST", body: msg.payload || {}, timeout: 1500 }).then(sendResponse);
    return true;
  }
  if (msg.type === "clear") {
    bridgeFetch("/clear", { method: "POST", body: msg.payload || {}, timeout: 1500 }).then(sendResponse);
    return true;
  }
});
