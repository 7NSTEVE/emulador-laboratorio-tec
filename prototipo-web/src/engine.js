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
    for (const e of elements) {
      idx(e.a); idx(e.b);
      if (e.c != null) idx(e.c);
      if (e.kind === 'triac') { idx(e.id + '_TRG'); idx(e.id + '_TRA'); }
      if (e.kind === 'vsource') vsrc.push(e);
    }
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

    const stampEntry = (row, col, val) => { if (row > 0 && col > 0) A[row][col] += val; };
    const evalIgbtJs = (e, vge, vce) => {
      const vth = Math.max(0.5, e.vth != null ? e.vth : 4.0);
      const kp = Math.max(1e-4, e.kp != null ? e.kp : 1.0);
      const vKnee = Math.max(0.3, Math.min(3.0, e.vDrop > 0 ? e.vDrop : 1.2));
      const lam = Math.max(0.0, e.lambda || 0.0);
      if (vge <= vth || vce <= 0.0) return { ic: 0.0, gm: 0.0, gce: 0.0 };
      const vov = vge - vth, imos = 0.5 * kp * vov * vov, dimos = kp * vov;
      const kVon = 0.75, kDv = 0.05, z = (vce - kVon) / kDv;
      let vEff = 0.0, dvEff = 0.0;
      if (z > 30.0) { vEff = vce - kVon; dvEff = 1.0; }
      else if (z < -30.0) { const ez = Math.exp(z); vEff = kDv * ez; dvEff = ez; }
      else { const ez = Math.exp(z); vEff = kDv * Math.log1p(ez); dvEff = ez / (1.0 + ez); }
      const th = Math.tanh(Math.max(0.0, Math.min(25.0, vEff / vKnee)));
      const dth = ((1.0 - th * th) / vKnee) * dvEff;
      const early = 1.0 + lam * vce;
      const f = th * early, df = dth * early + th * lam;
      return { ic: imos * f, gm: dimos * f, gce: Math.max(imos * df, 0.0) };
    };
    const softMinJs = (a, b, k = 0.04) => {
      const m = Math.min(a, b);
      const ea = Math.exp(Math.max(-60.0, Math.min(0.0, -(a - m) / k)));
      const eb = Math.exp(Math.max(-60.0, Math.min(0.0, -(b - m) / k)));
      return m - k * Math.log(ea + eb);
    };
    const softMinDerivBJs = (a, b, k = 0.04) => 1.0 / (1.0 + Math.exp(Math.max(-60.0, Math.min(60.0, (b - a) / k))));
    const evalRegulatorJs = (e, vin) => {
      const vDrop = Math.max(0.05, e.vDrop != null ? e.vDrop : 1.7);
      const vReg = Math.max(0.5, e.vReg != null ? e.vReg : 5.0);
      const kS = 0.04, z = (vin - vDrop) / kS;
      let avail = 0.0, dAvail = 0.0;
      if (z > 30.0) { avail = vin - vDrop; dAvail = 1.0; }
      else if (z >= -30.0) { const ez = Math.exp(z); avail = kS * Math.log1p(ez); dAvail = ez / (1.0 + ez); }
      const vOutRel = Math.max(0.0, softMinJs(vReg, avail, kS));
      const dVoutDvin = softMinDerivBJs(vReg, avail, kS) * dAvail;
      let iQ = 0.0, gQ = 0.0;
      if (vin > 0.0) {
        const v2 = vin * vin, den = v2 + 1.0;
        iQ = 0.005 * (v2 / den);
        gQ = 0.005 * (2.0 * vin) / (den * den);
      }
      return { vOutRel, dVoutDvin, iQ, gQ };
    };

    let iter = 0;
    const diodeV = new Map(); // id -> Vd de la iteración anterior
    const igbtV = new Map();
    const regVinV = new Map();
    const regVoutV = new Map();
    const triacLatched = new Map();
    const triacGateV = new Map();
    const triacAnodeV = new Map();
    for (const e of elements) {
      if (e.kind === 'diode' || e.kind === 'schottky') diodeV.set(e.id, opts.diodeGuess && opts.diodeGuess.has(e.id) ? opts.diodeGuess.get(e.id) : 0);
      if (e.kind === 'igbt') igbtV.set(e.id, [e.vth != null ? e.vth : 4.0, 2.0]);
      if (e.kind === 'regulator') { regVinV.set(e.id, 0.0); regVoutV.set(e.id, 0.0); }
      if (e.kind === 'triac') {
        const latched = !!(opts.triacState && opts.triacState.get(e.id));
        triacLatched.set(e.id, latched);
        triacGateV.set(e.id, 0.0);
        const traKey = e.id + '_TRA';
        triacAnodeV.set(e.id, (latched && opts.diodeGuess && opts.diodeGuess.has(traKey)) ? opts.diodeGuess.get(traKey) : (latched ? 0.75 : 0.0));
      }
    }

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
          case 'diode':
          case 'schottky': {
            const isSch = e.kind === 'schottky';
            const Is = e.Is || (isSch ? 2e-5 : 2.52e-9), nVt = (e.n || (isSch ? 1.08 : 1.752)) * VT;
            let Vd = diodeV.get(e.id) || 0;
            Vd = Math.max(-50.0, Math.min(Vd, 5.0)); // rango amplio compatible con LEDs y PIV
            const arg = Math.max(-100, Math.min(100, Vd / nVt));
            const Id = Is * (Math.exp(arg) - 1);
            const Gd = Math.max(Is * Math.exp(arg) / nVt, 1e-12);
            const Ieq = Id - Gd * Vd; // corriente a->b = Gd*(Va-Vb) + Ieq
            stampG(e.a, e.b, Gd);
            stampI(e.a, e.b, Ieq);
            break;
          }
          case 'igbt': {
            const [vge0, vce0] = igbtV.get(e.id);
            const ig = evalIgbtJs(e, vge0, vce0);
            const iC = ni(e.a), iG = ni(e.b), iE = ni(e.c);
            stampEntry(iC, iC, ig.gce); stampEntry(iC, iG, ig.gm); stampEntry(iC, iE, -(ig.gce + ig.gm));
            stampEntry(iE, iC, -ig.gce); stampEntry(iE, iG, -ig.gm); stampEntry(iE, iE, ig.gce + ig.gm);
            const ieq = ig.ic - ig.gm * vge0 - ig.gce * vce0;
            if (iC) rhs[iC] -= ieq;
            if (iE) rhs[iE] += ieq;
            stampG(e.a, e.c, 1e-11);
            stampG(e.b, e.c, 1e-11);
            break;
          }
          case 'regulator': {
            const vin0 = regVinV.get(e.id) || 0.0;
            const vout0 = regVoutV.get(e.id) || 0.0;
            const reg = evalRegulatorJs(e, vin0);
            const rOut = Math.max(0.01, (e.rout > 0 && e.rout < 5.0) ? e.rout : 0.02);
            const gOut = 1.0 / rOut;
            const vErr0 = reg.vOutRel - vout0;
            let iPass0 = 0.0, gEff = 0.0;
            if (vErr0 > 0.0) {
              const kE = 0.002, den = vErr0 + kE;
              iPass0 = gOut * (vErr0 * vErr0) / den;
              gEff = gOut * ((vErr0 * vErr0 + 2.0 * kE * vErr0) / (den * den));
            }
            const iIn = ni(e.a), iGnd = ni(e.b), iOut = ni(e.c);
            const iEq = iPass0 - gEff * (reg.dVoutDvin * vin0 + vErr0 - reg.vOutRel);
            stampEntry(iOut, iOut, gEff);
            stampEntry(iOut, iGnd, -gEff * (1.0 - reg.dVoutDvin));
            stampEntry(iOut, iIn, -gEff * reg.dVoutDvin);
            if (iOut) rhs[iOut] += iEq;
            stampEntry(iIn, iOut, -gEff);
            stampEntry(iIn, iGnd, gEff * (1.0 - reg.dVoutDvin));
            stampEntry(iIn, iIn, gEff * reg.dVoutDvin);
            if (iIn) rhs[iIn] -= iEq;
            stampG(e.c, e.b, 2e-4);
            stampG(e.a, e.b, 1e-4 + reg.gQ);
            stampI(e.a, e.b, reg.iQ - reg.gQ * vin0);
            break;
          }
        case 'triac': {
            const gInt = e.id + '_TRG', aInt = e.id + '_TRA';
            if (e.c) stampG(e.c, gInt, 1.0 / 20.0);
            else stampG(gInt, e.b, 1e-4);
            const nVtG = 1.8 * VT, vG = Math.max(-15, Math.min(15, triacGateV.get(e.id) || 0));
            const ePosG = Math.exp(Math.max(-80, Math.min(40, vG / nVtG)));
            const eNegG = Math.exp(Math.max(-80, Math.min(40, -vG / nVtG)));
            const iDg = 1e-11 * (ePosG - eNegG), gDg = Math.max(1e-11 * (ePosG + eNegG) / nVtG, 1e-9);
            stampG(gInt, e.b, gDg + 1e-5);
            stampI(gInt, e.b, iDg - gDg * vG);
            stampG(e.a, e.b, 1e-7);
            if (triacLatched.get(e.id)) {
              const rOn = Math.max(0.05, (e.rOn > 0 && e.rOn < 10) ? e.rOn : 0.5);
              stampG(e.a, aInt, 1.0 / rOn);
              const nVtA = 1.6 * VT, vA = Math.max(-10, Math.min(10, triacAnodeV.get(e.id) || 0));
              const ePosA = Math.exp(Math.max(-80, Math.min(40, vA / nVtA)));
              const eNegA = Math.exp(Math.max(-80, Math.min(40, -vA / nVtA)));
              const iDa = 1e-12 * (ePosA - eNegA), gDa = Math.max(1e-12 * (ePosA + eNegA) / nVtA, 1e-9);
              stampG(aInt, e.b, gDa);
              stampI(aInt, e.b, iDa - gDa * vA);
            } else {
              stampG(e.a, aInt, 1.0);
            }
            break;
          }
        }
      }
      sol = gauss(A, rhs, N);
      if (!sol) { converged = false; break; }
      // ¿convergen los semiconductores no lineales?
      let done = true; iterations = iter + 1;
      for (const e of elements) {
        if (e.kind === 'diode' || e.kind === 'schottky') {
          const vnew = (sol[ni(e.a)] || 0) - (sol[ni(e.b)] || 0);
          const vold = diodeV.get(e.id) || 0;
          let step = Math.max(-0.5, Math.min(0.5, vnew - vold));
          const vnext = vold + step;
          diodeV.set(e.id, vnext);
          if (Math.abs(vnew - vold) > 1e-7 && Math.abs(vnext - vold) > 1e-10) done = false;
        } else if (e.kind === 'igbt') {
          const vgeNew = (sol[ni(e.b)] || 0) - (sol[ni(e.c)] || 0);
          const vceNew = (sol[ni(e.a)] || 0) - (sol[ni(e.c)] || 0);
          const cur = igbtV.get(e.id);
          const d1 = vgeNew - cur[0], d2 = vceNew - cur[1];
          cur[0] += Math.max(-0.6, Math.min(0.6, d1));
          cur[1] += Math.max(-0.8, Math.min(0.8, d2));
          if (Math.abs(d1) > 1e-7 || Math.abs(d2) > 1e-7) done = false;
        } else if (e.kind === 'regulator') {
          const vinNew = (sol[ni(e.a)] || 0) - (sol[ni(e.b)] || 0);
          const voutNew = (sol[ni(e.c)] || 0) - (sol[ni(e.b)] || 0);
          const curIn = regVinV.get(e.id) || 0;
          const curOut = regVoutV.get(e.id) || 0;
          const dvIn = vinNew - curIn, dvOut = voutNew - curOut;
          regVinV.set(e.id, curIn + Math.max(-3.0, Math.min(3.0, dvIn)));
          regVoutV.set(e.id, curOut + Math.max(-3.0, Math.min(3.0, dvOut)));
          if (Math.abs(dvIn) > 1e-7 || Math.abs(dvOut) > 1e-7) done = false;
        } else if (e.kind === 'triac') {
          const gInt = e.id + '_TRG', aInt = e.id + '_TRA';
          const vgNew = (sol[ni(gInt)] || 0) - (sol[ni(e.b)] || 0);
          const dvg = vgNew - (triacGateV.get(e.id) || 0);
          triacGateV.set(e.id, (triacGateV.get(e.id) || 0) + Math.max(-0.35, Math.min(0.35, dvg)));
          if (Math.abs(dvg) > 1e-7) done = false;
          const vmt = (sol[ni(e.a)] || 0) - (sol[ni(e.b)] || 0);
          const iGate = e.c ? (((sol[ni(e.c)] || 0) - (sol[ni(gInt)] || 0)) / 20.0) : 0.0;
          const iGt = Math.max(1e-6, e.iGateTrig || 5e-4), iH = Math.max(1e-6, e.iHold || 5e-3);
          const rOn = Math.max(0.05, (e.rOn > 0 && e.rOn < 10) ? e.rOn : 0.5);
          if (triacLatched.get(e.id)) {
            const vaNew = (sol[ni(aInt)] || 0) - (sol[ni(e.b)] || 0);
            const dva = vaNew - (triacAnodeV.get(e.id) || 0);
            triacAnodeV.set(e.id, (triacAnodeV.get(e.id) || 0) + Math.max(-0.35, Math.min(0.35, dva)));
            if (Math.abs(dva) > 1e-7) done = false;
            const iMt = ((sol[ni(e.a)] || 0) - (sol[ni(aInt)] || 0)) / rOn;
            const prevPol = (opts.diodeGuess && opts.diodeGuess.get(e.id + '_TRA')) || 0;
            const crossedZero = (prevPol * vmt < -1e-4) && (Math.abs(iGate) < iGt);
            if (crossedZero || (iter >= 6 && Math.abs(dva) < 1e-3 && Math.abs(iMt) < iH && Math.abs(iGate) < iGt)) {
              triacLatched.set(e.id, false); triacAnodeV.set(e.id, 0.0); done = false;
            }
          } else if (Math.abs(vmt) > 0.9 && (Math.abs(iGate) >= iGt || Math.abs(vmt) > 400.0)) {
            triacLatched.set(e.id, true);
            triacAnodeV.set(e.id, vmt >= 0 ? 0.85 : -0.85);
            done = false;
          }
        }
      }
      const hasNonlin = elements.some(e => e.kind === 'diode' || e.kind === 'schottky' || e.kind === 'igbt' || e.kind === 'triac' || e.kind === 'regulator');
      if (!hasNonlin) { iterations = 1; break; }
      if (done && iter >= 1) break;
      if (iter === maxIter - 1) converged = false;
    }
    if (!sol) return { ok: false, reason: 'singular' };

    for (const e of elements) {
      if (e.kind === 'triac') diodeV.set(e.id + '_TRA', triacLatched.get(e.id) ? (triacAnodeV.get(e.id) || 0) : 0);
    }
    const nodeV = {};
    for (const [name, i] of nodes) nodeV[name] = sol[i] || 0;
    const branch = {};
    vsrc.forEach((e, j) => { branch[e.id] = sol[n + j] || 0; });
    return { ok: true, nodeV, branch, converged, iterations, diodeV, triacLatched };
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
        case 'diode': { const Is = e.Is || 2.52e-9, nVt = (e.n || 1.752) * VT; out[e.id] = Is * (Math.exp(Math.max(-100, Math.min(100, (va - vb) / nVt))) - 1); break; }
        case 'schottky': { const Is = e.Is || 2e-5, nVt = (e.n || 1.08) * VT; out[e.id] = Is * (Math.exp(Math.max(-100, Math.min(100, (va - vb) / nVt))) - 1); break; }
        case 'igbt': {
          const vge = V(e.b) - V(e.c), vce = V(e.a) - V(e.c);
          const vth = Math.max(0.5, e.vth != null ? e.vth : 4.0);
          const kp = Math.max(1e-4, e.kp != null ? e.kp : 1.0);
          const vKnee = Math.max(0.3, Math.min(3.0, e.vDrop > 0 ? e.vDrop : 1.2));
          const lam = Math.max(0.0, e.lambda || 0.0);
          if (vge <= vth || vce <= 0) { out[e.id] = 0; break; }
          const z = (vce - 0.75) / 0.05;
          const vEff = z > 30 ? (vce - 0.75) : (z < -30 ? 0.05 * Math.exp(z) : 0.05 * Math.log1p(Math.exp(z)));
          out[e.id] = 0.5 * kp * (vge - vth) * (vge - vth) * Math.tanh(Math.min(25, vEff / vKnee)) * (1 + lam * vce);
          break;
        }
        case 'regulator': {
          const vin = va - vb;
          const vout = V(e.c) - vb;
          const vDrop = Math.max(0.05, e.vDrop != null ? e.vDrop : 1.7);
          const vReg = Math.max(0.5, e.vReg != null ? e.vReg : 5.0);
          const kS = 0.04, z = (vin - vDrop) / kS;
          const avail = z > 30 ? (vin - vDrop) : (z < -30 ? 0 : kS * Math.log1p(Math.exp(z)));
          const m = Math.min(vReg, avail);
          const sm = m - kS * Math.log(Math.exp(Math.max(-60, -(vReg - m) / kS)) + Math.exp(Math.max(-60, -(avail - m) / kS)));
          const vOutRel = Math.max(0, sm);
          const rOut = Math.max(0.01, (e.rout > 0 && e.rout < 5.0) ? e.rout : 0.02);
          const vErr = vOutRel - vout;
          const iPass = vErr > 0 ? ((vErr * vErr) / ((vErr + 0.002) * rOut)) : 0.0;
          out[e.id] = iPass - vout * 2e-4;
          break;
        }
        case 'triac': {
          const on = !!(sol.triacLatched && sol.triacLatched.get(e.id));
          const rOn = Math.max(0.05, (e.rOn > 0 && e.rOn < 10) ? e.rOn : 0.5);
          out[e.id] = on ? ((va - V(e.id + '_TRA')) / rOn) : ((va - vb) * 1e-7);
          break;
        }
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
    let diodeGuess = new Map(), triacState = new Map(), lastSol = null, limitedSet = new Set();
    for (const e of elements) if (e.kind === 'triac') triacState.set(e.id, false);
    for (let s = 0; s <= steps; s++) {
      const t = s * dt;
      const sol = solveWithLimits(elements, t, { dt, capState: capV, indState: indI, diodeGuess, triacState });
      if (!sol.ok) return { ok: false, reason: 'singular en t=' + t };
      lastSol = sol;
      (sol.limited || []).forEach(id => limitedSet.add(id));
      if (sol.diodeV) diodeGuess = sol.diodeV;
      if (sol.triacLatched) triacState = sol.triacLatched;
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
    const fc = (cfg.bwLimitHz > 0) ? cfg.bwLimitHz : (cfg.bwLimit20MHz ? 20e6 : 0);
    if (fc > 0 && dt > 0) {
      const rc = 1 / (2 * Math.PI * fc);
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
