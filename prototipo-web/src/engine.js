/*
 * engine.js — Motor eléctrico del emulador de laboratorio del TEC.
 *
 * Métodos (ver ELECTRICAL_ENGINE.md):
 *  - Análisis nodal modificado (MNA) con eliminación gaussiana y pivoteo parcial.
 *  - Régimen DC: capacitores = circuito abierto, inductores = cortocircuito
 *    (conductancia 1e5 S, documentado), diodos por Newton-Raphson.
 *  - Transitorio: integración backward-Euler (estable, L-estable) para C y L,
 *    fuentes variables en el tiempo evaluadas en cada paso, diodo NR por paso.
 *  - Límites de fuente (CV/CC): re-solución con fuente de corriente al limitar.
 *  - Gmin = 1e-12 S a tierra en cada nodo (como SPICE) para nodos flotantes.
 *
 * Carga en el navegador como window.LabEngine y en Node como módulo (tests).
 * Convención: elemento = {id, kind, a, b, ...}. Corriente de elemento = a -> b.
 * Fuente de voltaje: la corriente branch de MNA fluye a->b dentro de la fuente;
 * la corriente *entregada* al circuito por el terminal a es -branch.
 */
(function (root, factory) {
  const api = factory();
  if (typeof module !== 'undefined' && module.exports) module.exports = api;
  root.LabEngine = api;
})(typeof self !== 'undefined' ? self : this, function () {
  'use strict';

  const GMIN = 1e-12;
  const VT = 0.025852; // voltaje térmico a ~300 K

  function sourceValue(el, t) {
    const s = el.source || { type: 'dc', value: el.value || 0 };
    switch (s.type) {
      case 'dc': return s.value;
      case 'step': return t >= (s.t0 || 0) ? s.v1 : s.v0;
      case 'sine': case 'square': case 'triangle': case 'ramp': case 'noise': {
        const f = s.freq || 1000;
        let frac = f * t + ((s.phase || 0) / 360);
        frac = frac - Math.floor(frac);
        const amp = (s.vpp || 0) / 2, off = s.offset || 0;
        if (s.type === 'sine') return off + amp * Math.sin(2 * Math.PI * frac);
        if (s.type === 'square') return off + (frac < (s.duty == null ? 0.5 : s.duty) ? amp : -amp);
        if (s.type === 'triangle') {
          const d = s.duty == null ? 0.5 : s.duty;
          return off + (frac < d ? -amp + 2 * amp * (frac / d) : amp - 2 * amp * ((frac - d) / (1 - d || 1)));
        }
        if (s.type === 'ramp') return off - amp + 2 * amp * frac;
        // noise determinista: hash entero del índice de fase (repetible)
        const n = Math.floor(f * t * 97 + (s.seed || 1) * 131);
        const h = Math.sin(n * 127.1 + (s.seed || 1) * 311.7) * 43758.5453;
        return off + amp * 2 * ((h - Math.floor(h)) - 0.5);
      }
      default: return 0;
    }
  }

  // ---------- Matriz ----------
  function buildIndex(elements) {
    const nodes = new Map(); // nombre -> indice (0 reservado para '0'/GND)
    nodes.set('0', 0);
    const vsrc = [];
    const idx = (n) => {
      if (n === '0' || n == null) return 0;
      if (!nodes.has(n)) nodes.set(n, nodes.size);
      return nodes.get(n);
    };
    for (const e of elements) { idx(e.a); idx(e.b); if (e.kind === 'vsource') vsrc.push(e); }
    return { nodes, vsrc, n: nodes.size };
  }

  function solveLinearRaw(elements, t, opts) {
    opts = opts || {};
    const { nodes, vsrc, n } = buildIndex(elements);
    const m = vsrc.length, N = n + m;
    const A = Array.from({ length: N }, () => new Float64Array(N));
    const rhs = new Float64Array(N);
    const ni = (name) => nodes.get(name == null ? '0' : name) || 0;
    A[0][0] = 1; // nodo de referencia: V=0 fijo
    for (let i = 1; i < n; i++) A[i][i] += GMIN;

    // Fuentes de corriente: I fluye a->b a través de la rama externa.
    const stampI = (a, b, I) => { const ia = ni(a), ib = ni(b); if (ia) rhs[ia] -= I; if (ib) rhs[ib] += I; };
    const stampG = (a, b, G) => {
      const ia = ni(a), ib = ni(b);
      if (ia) A[ia][ia] += G; if (ib) A[ib][ib] += G;
      if (ia && ib) { A[ia][ib] -= G; A[ib][ia] -= G; }
    };

    let iter = 0;
    const diodeV = new Map(); // id -> Vd de la iteración anterior
    for (const e of elements) if (e.kind === 'diode') diodeV.set(e.id, opts.diodeGuess && opts.diodeGuess.has(e.id) ? opts.diodeGuess.get(e.id) : 0);

    let sol = null, converged = true, iterations = 0;
    const maxIter = opts.dc ? 100 : 50;
    for (iter = 0; iter < maxIter; iter++) {
      for (let i = 1; i < N; i++) rhs[i] = 0;
      for (let i = 0; i < N; i++) A[i].fill(0);
      A[0][0] = 1;
      for (let i = 1; i < n; i++) A[i][i] += GMIN;

      for (const e of elements) {
        switch (e.kind) {
          case 'resistor': stampG(e.a, e.b, 1 / e.R); break;
          case 'capacitor': {
            if (opts.dc) break; // abierto en DC
            const G = e.C / opts.dt;
            const vprev = (opts.capState && opts.capState.get(e.id)) || 0;
            stampG(e.a, e.b, G);
            stampI(e.a, e.b, -G * vprev); // I(a->b) = G*(Va-Vb) - G*Vprev
            break;
          }
          case 'inductor': {
            if (opts.dc) { stampG(e.a, e.b, 1e5); break; }
            const G = opts.dt / e.L;
            const iprev = (opts.indState && opts.indState.get(e.id)) || 0;
            stampG(e.a, e.b, G);
            stampI(e.a, e.b, iprev); // I(a->b) = G*(Va-Vb) + Iprev
            break;
          }
          case 'isource': stampI(e.a, e.b, e.I); break;
          case 'vsource': {
            const k = n + vsrc.indexOf(e);
            const ia = ni(e.a), ib = ni(e.b);
            if (ia) { A[ia][k] += 1; A[k][ia] += 1; }
            if (ib) { A[ib][k] -= 1; A[k][ib] -= 1; }
            rhs[k] = sourceValue(e, t);
            break;
          }
          case 'diode': {
            const Is = e.Is || 1e-14, nVt = (e.n || 1) * VT;
            let Vd = diodeV.get(e.id) || 0;
            Vd = Math.max(-50 / nVt * nVt, Math.min(Vd, 2.0)); // clamp exploratorio
            const arg = Math.max(-100, Math.min(100, Vd / nVt));
            const Id = Is * (Math.exp(arg) - 1);
            const Gd = Math.max(Is * Math.exp(arg) / nVt, 1e-12);
            const Ieq = Id - Gd * Vd; // corriente a->b = Gd*(Va-Vb) + Ieq
            stampG(e.a, e.b, Gd);
            stampI(e.a, e.b, Ieq);
            break;
          }
        }
      }
      sol = gauss(A, rhs, N);
      if (!sol) { converged = false; break; }
      // ¿convergen los diodos?
      let done = true; iterations = iter + 1;
      for (const e of elements) {
        if (e.kind !== 'diode') continue;
        const vnew = (sol[ni(e.a)] || 0) - (sol[ni(e.b)] || 0);
        const vold = diodeV.get(e.id) || 0;
        // paso amortiguado cuando el cambio es grande (estabilidad NR)
        let step = vnew - vold;
        const lim = 0.5;
        if (step > lim) step = lim; else if (step < -lim) step = -lim;
        const vnext = vold + step;
        diodeV.set(e.id, vnext);
        if (Math.abs(vnew - vold) > 1e-7 && Math.abs(vnext - vold) > 1e-10) done = false;
        if (Math.abs(vnew - (sol[ni(e.a)] || 0) + vnew) < 0) done = false;
      }
      const hasDiode = elements.some(e => e.kind === 'diode');
      if (!hasDiode) { iterations = 1; break; }
      if (done) break;
      if (iter === maxIter - 1) converged = false;
    }
    if (!sol) return { ok: false, reason: 'singular' };

    const nodeV = {};
    for (const [name, i] of nodes) nodeV[name] = sol[i] || 0;
    const branch = {};
    vsrc.forEach((e, j) => { branch[e.id] = sol[n + j] || 0; });
    return { ok: true, nodeV, branch, converged, iterations, diodeV };
  }

  function gauss(A, b, N) {
    const M = A.map((row, i) => Array.from(row).concat([b[i]]));
    for (let col = 0; col < N; col++) {
      let piv = col, best = Math.abs(M[col][col]);
      for (let r = col + 1; r < N; r++) if (Math.abs(M[r][col]) > best) { best = Math.abs(M[r][col]); piv = r; }
      if (best < 1e-300) return null;
      if (piv !== col) { const tmp = M[col]; M[col] = M[piv]; M[piv] = tmp; }
      const d = M[col][col];
      for (let r = 0; r < N; r++) {
        if (r === col) continue;
        const f = M[r][col] / d;
        if (f === 0) continue;
        for (let c = col; c <= N; c++) M[r][c] -= f * M[col][c];
      }
    }
    const x = new Float64Array(N);
    for (let i = 0; i < N; i++) x[i] = M[i][N] / M[i][i];
    return x;
  }

  // CV/CC: si una fuente limitada entrega más que Ilim, se re-resuelve como
  // fuente de corriente en límite (dirección: entregando al circuito).
  function solveWithLimits(elements, t, opts) {
    let els = elements, replaced = new Map();
    let sol = solveLinearRaw(els, t, opts);
    for (let round = 0; round < 4; round++) {
      let changed = false;
      const next = [];
      for (const e of els) {
        if (e.kind === 'vsource' && e.ilimit != null && !replaced.has(e.id)) {
          const supplied = -(sol.branch[e.id] || 0); // corriente entregada por terminal a
          const Vset = sourceValue(e, t);
          if (Math.abs(supplied) > e.ilimit) {
            // Entregar Ilim en la misma dirección que la demanda, por el terminal a:
            // corriente de rama a->b = -Ilim*sign(supplied).
            next.push({ id: e.id, kind: 'isource', a: e.a, b: e.b, I: -e.ilimit * Math.sign(supplied) });
            replaced.set(e.id, true); changed = true; continue;
          }
        }
        next.push(e);
      }
      if (!changed) break;
      els = next;
      sol = solveLinearRaw(els, t, opts);
      if (!sol.ok) break;
    }
    sol.limited = Array.from(replaced.keys());
    sol.elementsUsed = els;
    return sol;
  }

  function elementCurrents(elements, sol, prev, dt) {
    const out = {};
    const V = (n) => sol.nodeV[n == null ? '0' : n] || 0;
    for (const e of elements) {
      const va = V(e.a), vb = V(e.b);
      switch (e.kind) {
        case 'resistor': out[e.id] = (va - vb) / e.R; break;
        case 'capacitor': out[e.id] = dt ? e.C * ((va - vb) - ((prev && prev.capV && prev.capV.get(e.id)) || 0)) / dt : 0; break;
        case 'inductor': out[e.id] = dt ? ((prev && prev.indI && prev.indI.get(e.id)) || 0) + (dt / e.L) * (va - vb) : (va - vb) * 1e5; break;
        case 'diode': { const Is = e.Is || 1e-14, nVt = (e.n || 1) * VT; out[e.id] = Is * (Math.exp(Math.max(-100, Math.min(100, (va - vb) / nVt))) - 1); break; }
        case 'isource': out[e.id] = e.I; break;
        case 'vsource': out[e.id] = -(sol.branch[e.id] || 0); break;
      }
    }
    return out;
  }

  function solveDC(elements) {
    const sol = solveWithLimits(elements, 0, { dc: true });
    if (!sol.ok) return sol;
    sol.currents = elementCurrents(elements, sol, null, 0);
    // corrientes de fuentes limitadas: recalcular desde elemento usado
    for (const id of sol.limited || []) sol.currents[id] = Math.abs((sol.elementsUsed.find(e => e.id === id) || {}).I || 0);
    return sol;
  }

  function solveTransient(elements, opts) {
    const steps = opts.steps || 500, tEnd = opts.tEnd || 1;
    const dt = tEnd / steps;
    const capV = new Map(), indI = new Map();
    for (const e of elements) {
      if (e.kind === 'capacitor') capV.set(e.id, e.v0 || 0);
      if (e.kind === 'inductor') indI.set(e.id, e.i0 || 0);
    }
    // nodo '0' siempre presente
    const watch = opts.watchNodes || [];
    const traces = {};
    for (const w of watch) traces[w] = new Float64Array(steps + 1);
    const srcTraces = {};
    for (const e of elements) if (e.kind === 'vsource' || e.kind === 'isource') srcTraces[e.id] = new Float64Array(steps + 1);
    const elemTraces = {};
    if (opts.watchElements) for (const id of opts.watchElements) elemTraces[id] = new Float64Array(steps + 1);
    let diodeGuess = new Map(), lastSol = null, limitedSet = new Set();
    for (let s = 0; s <= steps; s++) {
      const t = s * dt;
      const sol = solveWithLimits(elements, t, { dt, capState: capV, indState: indI, diodeGuess });
      if (!sol.ok) return { ok: false, reason: 'singular en t=' + t };
      lastSol = sol;
      (sol.limited || []).forEach(id => limitedSet.add(id));
      if (sol.diodeV) diodeGuess = sol.diodeV;
      const V = (n) => sol.nodeV[n == null ? '0' : n] || 0;
      for (const w of watch) traces[w][s] = V(w);
      for (const id in srcTraces) {
        const el = elements.find(e => e.id === id);
        srcTraces[id][s] = el.kind === 'vsource' ? -(sol.branch[id] || 0) : (sol.limited.includes(id) ? Math.abs(el.ilimit || 0) : el.I);
      }
      if (opts.watchElements) {
        const cur = elementCurrents(elements, sol, { capV, indI }, dt);
        for (const id of opts.watchElements) elemTraces[id][s] = cur[id] || 0;
      }
      for (const e of elements) {
        if (e.kind === 'capacitor') capV.set(e.id, V(e.a) - V(e.b));
        if (e.kind === 'inductor') indI.set(e.id, ((indI.get(e.id)) || 0) + (dt / e.L) * (V(e.a) - V(e.b)));
      }
    }
    return { ok: true, dt, tEnd, steps, traces, srcTraces, elemTraces, final: lastSol, limited: Array.from(limitedSet), capV, indI };
  }

  // Análisis de una traza: RMS, promedio, Vpp, frecuencia por cruces ascendentes.
  function analyzeTrace(y, dt) {
    const n = y.length; if (!n) return {};
    let mean = 0, mn = Infinity, mx = -Infinity;
    for (let i = 0; i < n; i++) { mean += y[i]; mn = Math.min(mn, y[i]); mx = Math.max(mx, y[i]); }
    mean /= n;
    let varAc = 0; for (let i = 0; i < n; i++) varAc += (y[i] - mean) ** 2;
    const rmsAc = Math.sqrt(varAc / n);
    const rms = Math.sqrt(rmsAc * rmsAc + mean * mean);
    let crossings = [];
    for (let i = 1; i < n; i++) {
      if ((y[i - 1] - mean) < 0 && (y[i] - mean) >= 0) {
        const frac = (mean - y[i - 1]) / ((y[i] - y[i - 1]) || 1e-300);
        crossings.push(((i - 1) + frac) * dt);
      }
    }
    let freq = 0, period = 0;
    if (crossings.length >= 2) { period = (crossings[crossings.length - 1] - crossings[0]) / (crossings.length - 1); freq = period ? 1 / period : 0; }
    let duty = 0;
    if (crossings.length >= 2) {
      let hi = 0, cnt = 0;
      for (let i = 0; i < n; i++) { if (y[i] > mean) hi++; cnt++; }
      duty = hi / cnt;
    }
    return { mean, rms, rmsAc, vpp: mx - mn, vmin: mn, vmax: mx, freq, period, duty };
  }

  function acquireScopeChannel(rawTrace, dt, cfg) {
    cfg = cfg || {};
    const n = rawTrace.length;
    const effDt = dt > 0 ? dt : 1e-6;
    const sampleRateHz = 1 / effDt;
    const nyquistHz = 0.5 * sampleRateHz;
    const aliased = !!(cfg.expectedSignalMaxFreqHz > 0 && cfg.expectedSignalMaxFreqHz >= nyquistHz);
    if (!n) return { samples: [], stats: {}, clipped: false, dt: effDt, sampleRateHz, nyquistHz, recordLength: 0, triggered: false, trigIndex: 0, aliased };
    const coupling = cfg.coupling || 'dc';
    const probeScale = cfg.probeScale == null ? 1.0 : cfg.probeScale;
    const vdiv = cfg.voltsPerDiv > 0 ? cfg.voltsPerDiv : 1.0;
    const invert = !!cfg.invert;
    const trigLevel = cfg.trigLevel == null ? 0.0 : cfg.trigLevel;
    const trigSlope = cfg.trigSlope || 'rising';
    if (coupling === 'gnd') {
      const z = new Array(n).fill(0);
      return { samples: z, stats: analyzeTrace(z, effDt), clipped: false, dt: effDt, sampleRateHz, nyquistHz, recordLength: n, triggered: false, trigIndex: 0, aliased };
    }
    let mean = 0;
    for (let i = 0; i < n; i++) mean += rawTrace[i] * probeScale;
    mean /= n;
    const samples = new Array(n);
    for (let i = 0; i < n; i++) {
      let v = rawTrace[i] * probeScale;
      if (coupling === 'ac') v -= mean;
      if (invert) v = -v;
      samples[i] = v;
    }
    if (cfg.bwLimit20MHz && dt > 0) {
      const rc = 1 / (2 * Math.PI * 20e6);
      const alpha = dt / (rc + dt);
      for (let i = 1; i < n; i++) samples[i] = samples[i - 1] + alpha * (samples[i] - samples[i - 1]);
    }
    let triggered = false, trigIndex = 0;
    for (let i = 1; i < n; i++) {
      const hit = trigSlope === 'falling'
        ? (samples[i - 1] > trigLevel && samples[i] <= trigLevel)
        : (samples[i - 1] < trigLevel && samples[i] >= trigLevel);
      if (hit) { triggered = true; trigIndex = i; break; }
    }
    const lsb = (8.0 * vdiv) / 256.0;
    const clipLim = 4.2 * vdiv;
    let clipped = false;
    for (let i = 0; i < n; i++) {
      let v = samples[i];
      if (v > clipLim) { v = clipLim; clipped = true; }
      else if (v < -clipLim) { v = -clipLim; clipped = true; }
      samples[i] = Math.round(v / lsb) * lsb;
    }
    const skip = n > 100 ? Math.floor(n / 100) : 0;
    const stats = dt > 0 && n >= 4 ? analyzeTrace(samples.slice(skip), dt) : {};
    const usableRms = Math.hypot(0.5 * lsb, 3 * Math.max(0, cfg.noiseSigmaDiv || 0) * vdiv);
    if (stats.rmsAc <= usableRms) stats.freq = stats.period = 0;
    return { samples, stats, clipped, dt: effDt, sampleRateHz, nyquistHz, recordLength: n, triggered, trigIndex, aliased };
  }

  function computeFFT(y, dt) {
    const n = y.length;
    if (n < 4 || dt <= 0) return { freqs: [], magDb: [], peakFreq: 0, peakDb: -120 };
    let N = 1;
    while (N * 2 <= n && N < 1024) N *= 2;
    let mean = 0;
    for (let i = 0; i < N; i++) mean += y[i];
    mean /= N;
    const half = N >> 1;
    const freqs = new Array(half + 1), magDb = new Array(half + 1);
    let peakFreq = 0, peakDb = -120;
    for (let k = 0; k <= half; k++) {
      let re = 0, im = 0;
      for (let i = 0; i < N; i++) {
        const w = 0.5 * (1 - Math.cos(2 * Math.PI * i / (N - 1)));
        const val = (y[i] - mean) * w;
        const ang = -2 * Math.PI * k * i / N;
        re += val * Math.cos(ang);
        im += val * Math.sin(ang);
      }
      const mag = (2 * Math.hypot(re, im)) / (N * 0.5);
      const db = 20 * Math.log10(Math.max(mag, 1e-6));
      freqs[k] = k / (N * dt);
      magDb[k] = db;
      if (k > 0 && db > peakDb) { peakDb = db; peakFreq = freqs[k]; }
    }
    return { freqs, magDb, peakFreq, peakDb };
  }

  function dmmShuntOhms(rangeFullScaleA) {
    if (rangeFullScaleA <= 0.0055) return 100.0;
    if (rangeFullScaleA <= 0.55) return 1.0;
    return 0.05;
  }

  function dmmInputOhms(rangeFullScaleV) {
    if (rangeFullScaleV <= 5.5) return 10e6;
    if (rangeFullScaleV <= 55) return 11.1e6;
    if (rangeFullScaleV <= 550) return 10.1e6;
    return 10e6;
  }

  function measureDmm(rawValue, mode, manualFullScale) {
    manualFullScale = manualFullScale || 0;
    const vRanges = [
      { fs: 0.5, res: 1e-5, unit: 'mV', scale: 1000, dec: 2, label: '500 mV' },
      { fs: 5.0, res: 1e-4, unit: 'V', scale: 1, dec: 4, label: '5 V' },
      { fs: 50.0, res: 1e-3, unit: 'V', scale: 1, dec: 3, label: '50 V' },
      { fs: 500.0, res: 1e-2, unit: 'V', scale: 1, dec: 2, label: '500 V' },
      { fs: 1000.0, res: 1e-1, unit: 'V', scale: 1, dec: 1, label: '1000 V' },
    ];
    const iRanges = [
      { fs: 0.0005, res: 1e-8, unit: 'uA', scale: 1e6, dec: 2, label: '500 uA' },
      { fs: 0.005, res: 1e-7, unit: 'mA', scale: 1000, dec: 4, label: '5 mA' },
      { fs: 0.05, res: 1e-6, unit: 'mA', scale: 1000, dec: 3, label: '50 mA' },
      { fs: 0.5, res: 1e-5, unit: 'mA', scale: 1000, dec: 2, label: '500 mA' },
      { fs: 5.0, res: 1e-4, unit: 'A', scale: 1, dec: 4, label: '5 A' },
      { fs: 10.0, res: 1e-3, unit: 'A', scale: 1, dec: 3, label: '10 A' },
    ];
    if (mode === 'ACV') vRanges[4] = { ...vRanges[4], fs: 750, label: '750 V' };
    const limit = fs => fs * (isI && fs === 10 ? 1.20 : 1.02);
    const pick = (list, val) => {
      const av = Math.abs(val);
      if (manualFullScale > 0) return list.find(x => Math.abs(x.fs - manualFullScale) <= x.fs * 0.25) || list[list.length - 1];
      for (let i = 0; i < list.length; i++) {
        const lim = limit(list[i].fs);
        if (av <= lim) return list[i];
      }
      return null;
    };
    const isI = mode === 'DCI' || mode === 'ACI';
    const spec = pick(isI ? iRanges : vRanges, rawValue);
    if (!spec || !Number.isFinite(rawValue) || Math.abs(rawValue) > limit(spec.fs)) {
      return { overload: true, formatted: 'OL', unit: spec ? spec.unit : '', shuntOhms: isI ? 0.05 : 0, inputOhms: isI ? 0 : mode === 'ACV' ? 1e6 : 10e6 };
    }
    let q = Math.round(rawValue / spec.res) * spec.res;
    if (Math.abs(q) < spec.res * 0.5) q = 0;
    return {
      value: q,
      overload: false,
      formatted: (q * spec.scale).toFixed(spec.dec),
      unit: spec.unit,
      fullScale: spec.fs,
      shuntOhms: isI ? dmmShuntOhms(spec.fs) : 0,
      inputOhms: isI ? 0 : mode === 'ACV' ? 1e6 : dmmInputOhms(spec.fs),
    };
  }

  return {
    sourceValue, solveDC, solveTransient, analyzeTrace, elementCurrents,
    acquireScopeChannel, computeFFT, dmmShuntOhms, dmmInputOhms, measureDmm,
    VT, GMIN
  };
});
