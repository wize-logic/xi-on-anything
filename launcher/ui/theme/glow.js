
/* The POL theme's animated background: the wallpaper under a light shader
 * (rays, ring glow, haze, motes). Draws into #glow. Falls back to the plain
 * picture when WebGL fails or motion is reduced. */
"use strict";
/* ---- tweakable constants ---- */
const CFG = {
  speed:        1.0,   /* overall animation speed */
  rayStrength:  0.7,   /* brightness of the light rays */
  rayTurn:      0.018, /* ray rotation, turns per second */
  ringPulse:    0.6,   /* ring breathing strength */
  haze:         1.0,   /* haze drift and colour shift */
  bloom:        1.0,   /* soft glow and glints */
  motes:        28,    /* floating light motes (max 48) */
  parallax:     0.012, /* mouse parallax, in screen widths */
  maxDpr:       1.5,
  deckScale:    0.6    /* Steam Deck: draw at this share of the screen size, the browser stretches it */
};

const IMG = "theme/bg.jpg";
const IMG_ASPECT = 1920 / 1080;

const VS = `attribute vec2 a; varying vec2 v;
void main(){ v = a * .5 + .5; gl_Position = vec4(a, 0., 1.); }`;

const FS = `
precision highp float;
varying vec2 v;
uniform sampler2D tex;
uniform vec2  res;
uniform float t;
uniform vec2  mouse;
uniform float rayStrength, ringPulse, haze, bloom, motes, rayTurn;

const float IA = ${IMG_ASPECT.toFixed(6)};
const float RING_R = 0.327;   /* ring centre radius, image-height units */
const float RING_W = 0.040;

float hash(vec2 p){ p = fract(p * vec2(123.34, 456.21)); p += dot(p, p + 45.32); return fract(p.x * p.y); }
float noise(vec2 p){
  vec2 i = floor(p), f = fract(p); f = f * f * (3. - 2. * f);
  return mix(mix(hash(i), hash(i + vec2(1,0)), f.x),
             mix(hash(i + vec2(0,1)), hash(i + vec2(1,1)), f.x), f.y);
}
float fbm(vec2 p){ return noise(p) * .6 + noise(p * 2.1 + 7.3) * .4; }

void main(){
  vec2 uv = vec2(v.x, 1. - v.y);

  /* cover-fit the image */
  float sa = res.x / res.y;
  vec2 s = sa > IA ? vec2(1., IA / sa) : vec2(sa / IA, 1.);
  vec2 tuv = (uv - .5) * s + .5;

  /* parallax: base layer moves a bit less than the light layer */
  vec2 par = mouse * 0.5;
  vec2 buv = tuv - par * .6;

  /* slow haze drift warps the base image slightly */
  vec2 wp = tuv * 2.2;
  vec2 warp = vec2(fbm(wp + t * .02) - .5, fbm(wp + 9.1 - t * .018) - .5);
  buv += warp * .012 * haze;

  vec3 col = texture2D(tex, clamp(buv, 0., 1.)).rgb;

  /* image-space coordinates, ring at the origin */
  vec2 p = (tuv - .5 - par) * vec2(IA, 1.);
  float r = length(p);
  float ang = atan(p.y, p.x);

  /* colour shift: violet and teal haze breathe slowly */
  float n1 = fbm(p * 1.4 + vec2(t * .015, -t * .01));
  float n2 = fbm(p * 1.1 - vec2(t * .012, t * .017) + 4.);
  vec3 violet = vec3(.55, .38, .85);
  vec3 teal   = vec3(.20, .85, .85);
  float lw = smoothstep(.6, -.9, p.x + p.y * -.5);
  float rw = smoothstep(.1, 1.1, p.x - p.y * .6);
  col += violet * lw * (n1 - .45) * .20 * haze;
  col += teal   * rw * (n2 - .45) * .20 * haze;
  /* very slow overall tide */
  col *= 1. + .035 * sin(t * .13) * haze;

  /* ---- light rays ---- */
  float turn = t * rayTurn * 6.2831853;
  float a = ang + turn;
  float rays = 0.;
  /* a few wide shafts plus finer ones, each with its own slow shimmer */
  for (int i = 0; i < 3; i++){
    float fi = float(i);
    float cnt = 9. + fi * 7.;                       /* shaft count */
    float ph  = a * cnt + fi * 1.7 + t * (.15 + fi * .06) * (mod(fi, 2.) < 1. ? 1. : -1.);
    float shaft = pow(.5 + .5 * cos(ph), 6. + fi * 6.);
    float gate = noise(vec2(a * (3. + fi * 2.) + fi * 5., t * (.12 + fi * .05)));
    gate = smoothstep(.25, .85, gate);
    rays += shaft * gate * (.55 - fi * .12);
  }
  float rr = max(r - (RING_R + RING_W * .6), 0.);
  float radial = exp(-rr * 2.6) * smoothstep(RING_R, RING_R + .09, r);
  radial *= 1. - smoothstep(.55, 1.0, r);
  vec3 rayCol = mix(vec3(.62,.78,1.), vec3(.86,.94,1.), n1);
  col += rayCol * rays * radial * .30 * rayStrength;

  /* ---- ring breathing ---- */
  float breathe = .5 + .5 * sin(t * .42);
  float rad = RING_R + (breathe - .5) * .006 * ringPulse;
  float d = abs(r - rad);
  float ringGlow = exp(-d * d / (RING_W * RING_W * 1.3));
  col += vec3(.60,.75,.98) * ringGlow * (.035 + .05 * breathe * ringPulse) * bloom;
  /* wide halo */
  col += vec3(.45,.62,.95) * exp(-max(r - RING_R, 0.) * 7.) * (.05 + .035 * breathe * ringPulse) * bloom * step(RING_R, r);

  /* ---- travelling glint along the ring ---- */
  float ga = t * .16;
  vec2 gp = vec2(cos(ga), sin(ga)) * rad;
  vec2 q = p - gp;
  float gd = length(q);
  float gl = exp(-gd * gd * 900.) * .55;
  /* soft cross flare */
  float fl = exp(-abs(q.x) * 30.) * exp(-abs(q.y) * 900.) + exp(-abs(q.y) * 30.) * exp(-abs(q.x) * 900.);
  float gv = .6 + .4 * sin(t * .9);
  col += vec3(.88,.95,1.) * (gl + fl * .22) * gv * bloom;
  /* second, fainter glint on the far side */
  vec2 q2 = p + vec2(cos(ga * .7 + 1.), sin(ga * .7 + 1.)) * rad;
  col += vec3(.80,.92,1.) * exp(-dot(q2,q2) * 1200.) * .35 * bloom;

  /* ---- motes (screen space, drift upward slowly) ---- */
  vec2 sp = uv * vec2(sa, 1.);
  float m = 0.;
  for (int i = 0; i < 48; i++){
    if (float(i) >= motes) break;
    float fi = float(i);
    float h1 = hash(vec2(fi, 1.3)), h2 = hash(vec2(fi, 7.7)), h3 = hash(vec2(fi, 3.1));
    float sp_ = .006 + h3 * .012;
    vec2 pos = vec2(fract(h1 + sin(t * .05 + fi) * .02 + mouse.x * (.4 + h3)) * sa,
                    fract(h2 - t * sp_ + mouse.y * (.4 + h3)));
    float size = .0016 + h3 * .0022;
    float tw = .5 + .5 * sin(t * (.4 + h2) + fi * 3.);
    float dd = length(sp - pos);
    m += exp(-dd * dd / (size * size)) * (.25 + .75 * tw) * (.5 + h1 * .5);
    m += exp(-dd * dd / (size * size * 14.)) * .08 * tw;
  }
  col += vec3(.85,.95,1.) * m * .7 * bloom;

  /* gentle vignette keeps edges calm */
  vec2 vq = uv - .5;
  col *= 1. - dot(vq, vq) * .22;

  /* tiny dither against banding in smooth gradients */
  col += (hash(gl_FragCoord.xy + fract(t)) - .5) / 255.;

  gl_FragColor = vec4(col, 1.);
}`;

(function main(){
  const canvas = document.getElementById("glow");
  const reduce = window.matchMedia("(prefers-reduced-motion: reduce)").matches;
  const fail = () => document.documentElement.classList.add("glow-static");

  if (reduce) return fail();
  const gl = canvas.getContext("webgl", { antialias: false, alpha: false, powerPreference: "high-performance" });
  if (!gl) return fail();

  function sh(type, src){
    const s = gl.createShader(type); gl.shaderSource(s, src); gl.compileShader(s);
    if (!gl.getShaderParameter(s, gl.COMPILE_STATUS)) throw new Error(gl.getShaderInfoLog(s));
    return s;
  }
  let prog;
  try {
    prog = gl.createProgram();
    gl.attachShader(prog, sh(gl.VERTEX_SHADER, VS));
    gl.attachShader(prog, sh(gl.FRAGMENT_SHADER, FS));
    gl.linkProgram(prog);
    if (!gl.getProgramParameter(prog, gl.LINK_STATUS)) throw new Error(gl.getProgramInfoLog(prog));
  } catch (e) { console.error(e); return fail(); }
  gl.useProgram(prog);

  const buf = gl.createBuffer();
  gl.bindBuffer(gl.ARRAY_BUFFER, buf);
  gl.bufferData(gl.ARRAY_BUFFER, new Float32Array([-1,-1, 3,-1, -1,3]), gl.STATIC_DRAW);
  const loc = gl.getAttribLocation(prog, "a");
  gl.enableVertexAttribArray(loc);
  gl.vertexAttribPointer(loc, 2, gl.FLOAT, false, 0, 0);

  const U = n => gl.getUniformLocation(prog, n);
  const u = { res: U("res"), t: U("t"), mouse: U("mouse"), tex: U("tex"),
    rayStrength: U("rayStrength"), ringPulse: U("ringPulse"), haze: U("haze"),
    bloom: U("bloom"), motes: U("motes"), rayTurn: U("rayTurn") };

  const tex = gl.createTexture();
  const img = new Image();
  let ready = false, raf = 0, last = 0, time = 0, paused = false;
  let mx = 0, my = 0, tx = 0, ty = 0;
  let frames = 0, fpsT = 0, fps = 0;

  function resize(){
    const deck = document.documentElement.classList.contains("deck");
    const dpr = deck ? CFG.deckScale : Math.min(window.devicePixelRatio || 1, CFG.maxDpr);
    const w = Math.max(1, Math.round(innerWidth * dpr));
    const h = Math.max(1, Math.round(innerHeight * dpr));
    if (canvas.width !== w || canvas.height !== h){
      canvas.width = w; canvas.height = h; gl.viewport(0, 0, w, h);
    }
  }

  function frame(now){
    raf = requestAnimationFrame(frame);
    const dt = Math.min((now - last) / 1000, .1); last = now;
    if (!paused) time += dt * CFG.speed;
    mx += (tx - mx) * Math.min(1, dt * 2.5);
    my += (ty - my) * Math.min(1, dt * 2.5);
    resize();
    gl.uniform2f(u.res, canvas.width, canvas.height);
    gl.uniform1f(u.t, time + 20);
    gl.uniform2f(u.mouse, mx * CFG.parallax, -my * CFG.parallax);
    gl.uniform1f(u.rayStrength, CFG.rayStrength);
    gl.uniform1f(u.ringPulse, CFG.ringPulse);
    gl.uniform1f(u.haze, CFG.haze);
    gl.uniform1f(u.bloom, CFG.bloom);
    gl.uniform1f(u.motes, Math.min(CFG.motes, 48));
    gl.uniform1f(u.rayTurn, CFG.rayTurn);
    gl.drawArrays(gl.TRIANGLES, 0, 3);
    frames++; fpsT += dt;
    if (fpsT >= 1){ frames = 0; fpsT = 0; }
  }

  function start(){ if (!raf && ready){ last = performance.now(); raf = requestAnimationFrame(frame); } }
  function stop(){ if (raf){ cancelAnimationFrame(raf); raf = 0; } }

  document.addEventListener("visibilitychange", () => document.hidden ? stop() : start());
  addEventListener("pointermove", e => { tx = e.clientX / innerWidth - .5; ty = e.clientY / innerHeight - .5; });
  canvas.addEventListener("webglcontextlost", e => { e.preventDefault(); stop(); canvas.classList.remove("on"); });
  canvas.addEventListener("webglcontextrestored", () => location.reload());
  const motion = window.matchMedia("(prefers-reduced-motion: reduce)");
  motion.addEventListener("change", () => location.reload());

  img.onload = () => {
    gl.bindTexture(gl.TEXTURE_2D, tex);
    gl.pixelStorei(gl.UNPACK_FLIP_Y_WEBGL, false);
    gl.texImage2D(gl.TEXTURE_2D, 0, gl.RGB, gl.RGB, gl.UNSIGNED_BYTE, img);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MIN_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_MAG_FILTER, gl.LINEAR);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_S, gl.CLAMP_TO_EDGE);
    gl.texParameteri(gl.TEXTURE_2D, gl.TEXTURE_WRAP_T, gl.CLAMP_TO_EDGE);
    gl.uniform1i(u.tex, 0);
    ready = true;
    canvas.classList.add("on");
    if (!document.hidden) start();
  };
  img.onerror = () => fail();
  img.src = IMG;
})();
