// Device REST API client. Authentication is HTTP digest (handled by the
// browser); every state-changing call carries the X-PCD-CSRF header.
export class Api {
  constructor(base = "") {
    this.base = base;
  }
  async req(method, path, body, { raw = false, text = false } = {}) {
    const headers = {};
    if (method !== "GET") headers["X-PCD-CSRF"] = "1";
    let payload;
    if (body !== undefined) {
      if (raw) payload = body;
      else (payload = JSON.stringify(body)), (headers["Content-Type"] = "application/json");
    }
    const r = await fetch(this.base + path, { method, headers, body: payload, credentials: "same-origin", cache: "no-store" });
    const ct = r.headers.get("content-type") || "";
    const data = text ? await r.text() : ct.includes("json") ? await r.json().catch(() => null) : await r.text();
    if (!r.ok && r.status !== 202) {
      const err = new Error((data && data.error) || `HTTP ${r.status}`);
      err.status = r.status;
      err.data = data;
      throw err;
    }
    return data;
  }
  get(p, o) { return this.req("GET", p, undefined, o); }
  put(p, b, o) { return this.req("PUT", p, b, o); }
  post(p, b, o) { return this.req("POST", p, b, o); }
  del(p) { return this.req("DELETE", p); }

  ping() { return this.get("/api/ping"); }
  status() { return this.get("/api/status"); }
  config() { return this.get("/api/config"); }
  saveConfig(cfg) { return this.req("PUT", "/api/config", JSON.stringify(cfg, null, 1), { raw: true }); }
  validate(cfg) { return this.post("/api/config/validate", JSON.stringify(cfg), { raw: true }); }
  states(ids) { return this.get("/api/states?ids=" + encodeURIComponent(ids.join(","))); }
  entities(q, domain) { return this.get(`/api/ha/entities?q=${encodeURIComponent(q || "")}&domain=${encodeURIComponent(domain || "")}`); }
  async testAction(action) {
    const r = await this.post("/api/action/test", action);
    if (!r.id) return { kind: "acked", message: "executed on the device" };
    for (let i = 0; i < 40; i++) {
      await new Promise((res) => setTimeout(res, 250));
      const s = await this.get("/api/action/result?id=" + r.id);
      if (s && s.kind) return s;
    }
    return { kind: "failed", message: "no result" };
  }
}

export async function detectDevice(api) {
  if (location.protocol === "file:" || new URLSearchParams(location.search).has("sim")) return null;
  try {
    const ping = await Promise.race([api.ping(), new Promise((_, rej) => setTimeout(() => rej(new Error("timeout")), 2500))]);
    return ping && ping.ok ? ping : null;
  } catch {
    return null;
  }
}
