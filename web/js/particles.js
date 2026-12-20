// Hand particles: a swirling particle sphere that disperses as the hand rises.
// Input, in order of preference:
//   1. the deck's hand stream  ws://<deck>:81/  (JSON {v, cm, p}), or ?ws=<url>
//   2. mouse / touch height (also when the stream is silent for 2 s), or ?input=mouse
//   3. ?demo=1: a slow automatic rise and fall
// Options: ?n=14000 particles · ?bg=transparent (for keying, e.g. NDI with alpha)
//          ?hud=0 · ?speed=1 · ?value=0..1 (fixed, for previews) · keys: H = HUD, F = full screen, arrows = manual value.
// Everything runs on the GPU; the page needs WebGL2.

const q = new URLSearchParams(location.search);
const N = Math.min(Math.max(parseInt(q.get("n") || "14000", 10) || 14000, 500), 200000);
const SPEED = parseFloat(q.get("speed") || "1") || 1;
const transparent = q.get("bg") === "transparent";
const canvas = document.getElementById("c");
const hud = document.getElementById("hud");
if (q.get("hud") === "0") hud.classList.add("hidden");
if (transparent) document.body.classList.add("transparent");

const gl = canvas.getContext("webgl2", { alpha: transparent, premultipliedAlpha: true, antialias: false });
if (!gl) {
  const e = document.getElementById("err");
  e.style.display = "grid";
  e.textContent = "This page needs WebGL2.";
  throw new Error("WebGL2 unavailable");
}

const VS = `#version 300 es
precision highp float;
in vec4 aSeed;
in float aHue;
uniform float uTime, uSpread, uAspect, uPx;
out vec3 vColor;
out float vAlpha;

vec3 palette(float t) {
  // Blue, violet, magenta, orange, teal: a soft, Apple-like set.
  vec3 c0 = vec3(0.24, 0.55, 1.00), c1 = vec3(0.49, 0.36, 1.00), c2 = vec3(1.00, 0.31, 0.85);
  vec3 c3 = vec3(1.00, 0.62, 0.26), c4 = vec3(0.18, 0.84, 0.79);
  t = fract(t) * 5.0;
  if (t < 1.0) return mix(c0, c1, t);
  if (t < 2.0) return mix(c1, c2, t - 1.0);
  if (t < 3.0) return mix(c2, c3, t - 2.0);
  if (t < 4.0) return mix(c3, c4, t - 3.0);
  return mix(c4, c0, t - 4.0);
}
vec3 flow(vec3 p, float t) {
  return vec3(sin(p.y * 1.7 + t * 0.9) + sin(p.z * 2.3 - t * 0.7),
              sin(p.z * 1.9 + t * 0.8) + sin(p.x * 2.1 + t * 0.6),
              sin(p.x * 1.6 - t * 0.5) + sin(p.y * 2.4 + t * 0.7)) * 0.5;
}
mat3 rotX(float a) { float c = cos(a), s = sin(a); return mat3(1.0, 0.0, 0.0, 0.0, c, s, 0.0, -s, c); }
mat3 rotY(float a) { float c = cos(a), s = sin(a); return mat3(c, 0.0, -s, 0.0, 1.0, 0.0, s, 0.0, c); }

void main() {
  float s = uSpread;
  float k = aSeed.z;                       // how far this particle flies out
  float u = aSeed.x * 2.0 - 1.0;           // uniform on the sphere
  float phi = aSeed.y * 6.2831853;
  phi += uTime * mix(0.55, 0.16, s) * (0.6 + aSeed.w * 0.8);   // swirl, slower when spread
  float sq = sqrt(max(0.0, 1.0 - u * u));
  vec3 p = vec3(sq * cos(phi), u, sq * sin(phi));
  p = rotX((aSeed.w - 0.5) * 1.2) * p;     // tilted orbits
  float r = (0.62 + (k - 0.5) * 0.10) * (1.0 + s * (0.5 + 2.6 * k * k));
  p *= r;
  p += flow(p * (1.4 + s), uTime * 0.6) * (0.03 + 0.42 * s * s) * (0.4 + k);
  p = rotY(uTime * 0.12) * rotX(0.35) * p;
  float z = p.z + 2.6;
  vec2 xy = p.xy / z * 2.2;
  xy.x /= uAspect;
  gl_Position = vec4(xy, 0.0, 1.0);
  float persp = 2.6 / z;
  gl_PointSize = uPx * mix(3.2, 2.1, s) * persp * (0.6 + 0.8 * fract(aSeed.w * 7.13));
  vColor = palette(aHue + phi / 6.2831853 * 0.35 + uTime * 0.02);
  vAlpha = mix(0.85, 0.55, s) * (1.0 - smoothstep(1.6, 5.5, z));   // edges must ascend (GLSL spec)
}`;

const FS = `#version 300 es
precision mediump float;
in vec3 vColor;
in float vAlpha;
out vec4 o;
void main() {
  vec2 d = gl_PointCoord - 0.5;
  float r2 = dot(d, d) * 4.0;
  float a = exp(-r2 * 3.5) * vAlpha;
  vec3 c = mix(vColor, vec3(1.0), exp(-r2 * 18.0) * 0.6);
  o = vec4(c * a, a);   // premultiplied, additive blend
}`;

function shader(type, src) {
  const s = gl.createShader(type);
  gl.shaderSource(s, src);
  gl.compileShader(s);
  if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s));
  return s;
}
const prog = gl.createProgram();
gl.attachShader(prog, shader(gl.VERTEX_SHADER, VS));
gl.attachShader(prog, shader(gl.FRAGMENT_SHADER, FS));
gl.linkProgram(prog);
if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(prog));
gl.useProgram(prog);

const seeds = new Float32Array(N * 4), hues = new Float32Array(N);
for (let i = 0; i < N; i++) {
  seeds.set([Math.random(), Math.random(), Math.random(), Math.random()], i * 4);
  hues[i] = Math.random();
}
const vao = gl.createVertexArray();
gl.bindVertexArray(vao);
function attrib(name, data, size) {
  const b = gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER, b);
  gl.bufferData(gl.ARRAY_BUFFER, data, gl.STATIC_DRAW);
  const loc = gl.getAttribLocation(prog, name);
  gl.enableVertexAttribArray(loc);
  gl.vertexAttribPointer(loc, size, gl.FLOAT, false, 0, 0);
}
attrib("aSeed", seeds, 4);
attrib("aHue", hues, 1);
const U = Object.fromEntries(["uTime", "uSpread", "uAspect", "uPx"].map((n) => [n, gl.getUniformLocation(prog, n)]));
gl.enable(gl.BLEND);
gl.blendFunc(gl.ONE, gl.ONE);

// ------------------------------------------------------------------ input
const hand = { target: 0, value: 0, vel: 0, present: false, cm: null, source: "waiting", lastData: 0 };
const now = () => performance.now();

function deckUrl() {
  if (q.get("ws")) return q.get("ws");
  if (location.protocol === "http:" && location.hostname) return `ws://${location.hostname}:81/`;
  return null;
}
let ws = null, wsDelay = 1000, wsState = "off";
function connect() {
  const url = deckUrl();
  if (!url || q.get("input") === "mouse" || q.has("value") || q.has("demo")) return;
  wsState = "connecting";
  try {
    ws = new WebSocket(url);
  } catch {
    wsState = "error";
    return void setTimeout(connect, wsDelay);
  }
  ws.onopen = () => ((wsState = "connected"), (wsDelay = 1000));
  ws.onmessage = (ev) => {
    try {
      const m = JSON.parse(ev.data);
      hand.present = !!m.p;
      hand.cm = m.p ? m.cm : null;
      hand.target = m.p ? Math.min(Math.max(+m.v || 0, 0), 1) : 0;
      hand.source = "deck";
      hand.lastData = now();
    } catch { /* ignore malformed frames */ }
  };
  ws.onclose = () => {
    wsState = "reconnecting";
    setTimeout(connect, wsDelay);
    wsDelay = Math.min(wsDelay * 2, 10000);
  };
}
connect();

function deckSilent() { return now() - hand.lastData > 2000; }
addEventListener("pointermove", (e) => {
  if (!deckSilent() || q.has("demo")) return;
  hand.target = 1 - e.clientY / innerHeight;
  hand.present = true;
  hand.cm = null;
  hand.source = "mouse";
});
addEventListener("keydown", (e) => {
  if (e.key === "h" || e.key === "H") hud.classList.toggle("hidden");
  if (e.key === "f" || e.key === "F") document.fullscreenElement ? document.exitFullscreen() : document.documentElement.requestFullscreen?.();
  if (e.key === "ArrowUp" || e.key === "ArrowDown") {
    hand.target = Math.min(Math.max(hand.target + (e.key === "ArrowUp" ? 0.05 : -0.05), 0), 1);
    hand.present = true;
    hand.source = "keys";
    hand.lastData = now();
  }
});

// ------------------------------------------------------------------ render
function resize() {
  const dpr = Math.min(devicePixelRatio || 1, 2);
  canvas.width = Math.round(innerWidth * dpr);
  canvas.height = Math.round(innerHeight * dpr);
  gl.viewport(0, 0, canvas.width, canvas.height);
  gl.uniform1f(U.uAspect, canvas.width / canvas.height);
  gl.uniform1f(U.uPx, Math.max(1, Math.min(canvas.width, canvas.height) / 520));
}
addEventListener("resize", resize);
resize();

let last = now(), t = 0;
function frame() {
  const tNow = now();
  const dt = Math.min((tNow - last) / 1000, 0.05);
  last = tNow;
  t += dt * SPEED;
  if (q.has("value")) {
    hand.target = Math.min(Math.max(parseFloat(q.get("value")) || 0, 0), 1);
    hand.present = true;
    hand.source = "fixed";
  } else if (q.has("demo")) {
    hand.target = 0.5 - 0.5 * Math.cos(t * 0.35);
    hand.present = true;
    hand.source = "demo";
  } else if (!hand.present || (hand.source === "deck" && deckSilent())) {
    hand.target = 0.04 + 0.03 * Math.sin(t * 0.8);   // idle: gently breathing sphere
  }
  // Critically damped spring: follows the hand without jitter or overshoot.
  const k = 16, damp = 2 * Math.sqrt(k);
  hand.vel += ((hand.target - hand.value) * k - hand.vel * damp) * dt;
  hand.value = Math.min(Math.max(hand.value + hand.vel * dt, 0), 1);

  gl.clearColor(0, 0, 0, transparent ? 0 : 1);
  gl.clear(gl.COLOR_BUFFER_BIT);
  gl.uniform1f(U.uTime, t);
  gl.uniform1f(U.uSpread, hand.value);
  gl.drawArrays(gl.POINTS, 0, N);

  if (!hud.classList.contains("hidden")) {
    const src = hand.source === "deck" && !deckSilent() ? "deck" : hand.source;
    const cm = hand.cm != null ? `${Math.round(hand.cm)} cm · ` : "";
    hud.textContent = `${src} (stream: ${wsState})  ${hand.present ? cm : "no hand · "}${hand.value.toFixed(2)}\nH: hide · F: full screen`;
  }
  requestAnimationFrame(frame);
}
requestAnimationFrame(frame);
