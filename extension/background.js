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

chrome.runtime.onMessage.addListener((msg, _sender, sendResponse) => {
  if (!msg || !msg.type) return;
  if (msg.type === "health") {
    bridgeFetch("/health", { timeout: 1500 }).then(sendResponse);
    return true;
  }
  if (msg.type === "translate-batch") {
    bridgeFetch("/translate-batch", { method: "POST", body: { lines: msg.lines || [] }, timeout: 15000 }).then(sendResponse);
    return true;
  }
  if (msg.type === "cue") {
    bridgeFetch("/cue", { method: "POST", body: msg.payload || {}, timeout: 1500 }).then(sendResponse);
    return true;
  }
  if (msg.type === "clear") {
    bridgeFetch("/clear", { method: "POST", body: {}, timeout: 1500 }).then(sendResponse);
    return true;
  }
});
