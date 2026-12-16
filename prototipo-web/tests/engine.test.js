/* Pruebas del motor eléctrico. Ejecutar: node tests/engine.test.js */
const E = require('../src/engine.js');
let pass = 0, fail = 0;
function check(name, cond, detail) {
  if (cond) { pass++; console.log('  ok   ' + name + (detail ? '  [' + detail + ']' : '')); }
  else { fail++; console.log('  FAIL ' + name + (detail ? '  [' + detail + ']' : '')); }
}
function approx(a, b, tol) { return Math.abs(a - b) <= tol; }
const V = (sol, n) => sol.nodeV[n] || 0;

console.log('== Hito obligatorio: divisor 10 V, R1=R2=1 MΩ ==');
{
  const base = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'dc', value: 10 } },
    { id: 'R1', kind: 'resistor', a: 'in', b: 'mid', R: 1e6 },
    { id: 'R2', kind: 'resistor', a: 'mid', b: '0', R: 1e6 },
  ];
  let s = E.solveDC(base);
  check('sin instrumento: Vmid = 5.000000 V', approx(V(s, 'mid'), 5, 1e-5), V(s, 'mid').toFixed(6)); // tol: efecto Gmin 1e-12
  const loaded = base.concat([{ id: 'LOAD', kind: 'resistor', a: 'mid', b: '0', R: 1e6 }]);
  s = E.solveDC(loaded);
  check('con carga 1 MΩ (sonda 1x): Vmid = 3.333333 V', approx(V(s, 'mid'), 10 / 3, 1e-5), V(s, 'mid').toFixed(6));
  check('error por carga = 33.33 %', approx((5 - V(s, 'mid')) / 5 * 100, 33.33333, 1e-3));
  const m10 = base.concat([{ id: 'LOAD', kind: 'resistor', a: 'mid', b: '0', R: 10e6 }]);
  s = E.solveDC(m10);
  check('con carga 10 MΩ (sonda 10x): Vmid = 4.761905 V', approx(V(s, 'mid'), 100 / 21, 1e-5), V(s, 'mid').toFixed(6));
}

console.log('== Kirchhoff / Ohm / potencia ==');
{
  const els = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'dc', value: 12 } },
    { id: 'R1', kind: 'resistor', a: 'in', b: 'a', R: 100 },
    { id: 'R2', kind: 'resistor', a: 'a', b: '0', R: 200 },
    { id: 'R3', kind: 'resistor', a: 'a', b: 'b', R: 300 },
    { id: 'R4', kind: 'resistor', a: 'b', b: '0', R: 300 },
  ];
  const s = E.solveDC(els);
  // R2 (200) en paralelo con rama R3+R4 (600): 150 ohmios -> Va = 12*150/250 = 7.2; Vb = Va/2
  const Va = 7.2, Vb = 3.6;
  check('Va nodal', approx(V(s, 'a'), Va, 1e-6), V(s, 'a').toFixed(4));
  check('Vb nodal', approx(V(s, 'b'), Vb, 1e-6), V(s, 'b').toFixed(4));
  const I = s.currents;
  check('KCL en a (suma ~0)', approx(I.R1 - I.R2 - I.R3, 0, 1e-9), (I.R1 - I.R2 - I.R3).toExponential(2));
  const pSrc = 12 * I.V1, pLoad = 100 * I.R1 ** 2 + 200 * I.R2 ** 2 + 300 * I.R3 ** 2 + 300 * I.R4 ** 2;
  check('balance de potencia', approx(pSrc, pLoad, 1e-7), pSrc.toFixed(5) + ' vs ' + pLoad.toFixed(5));
}

console.log('== Puente de Wheatstone equilibrado ==');
{
  const els = [
    { id: 'V1', kind: 'vsource', a: 'top', b: 'bot', source: { type: 'dc', value: 10 } },
    { id: 'R1', kind: 'resistor', a: 'top', b: 'L', R: 1000 },
    { id: 'R2', kind: 'resistor', a: 'L', b: 'bot', R: 2000 },
    { id: 'R3', kind: 'resistor', a: 'top', b: 'R', R: 500 },
    { id: 'R4', kind: 'resistor', a: 'R', b: 'bot', R: 1000 },
    { id: 'RG', kind: 'resistor', a: 'L', b: 'R', R: 10000 },
  ];
  const s = E.solveDC(els);
  check('VL == VR (puente equilibrado)', approx(V(s, 'L'), V(s, 'R'), 1e-6), V(s, 'L').toFixed(6) + ' vs ' + V(s, 'R').toFixed(6));
  check('I galvanómetro ~0', approx(Math.abs(s.currents.RG), 0, 1e-9), s.currents.RG.toExponential(2));
}

console.log('== Fuente CV/CC: límite de corriente y cortocircuito ==');
{
  const mk = (Rload, ilim) => [
    { id: 'V1', kind: 'vsource', a: 'pi', b: '0', source: { type: 'dc', value: 10 }, ilimit: ilim },
    { id: 'Rs', kind: 'resistor', a: 'pi', b: 'out', R: 0.05 },
    { id: 'RL', kind: 'resistor', a: 'out', b: '0', R: Rload },
  ];
  let s = E.solveDC(mk(1000, 0.1)); // pide 10 mA < 100 mA -> CV
  check('CV: Vout ~10 V', approx(V(s, 'out'), 10 * 1000 / 1000.05, 1e-6), V(s, 'out').toFixed(4));
  check('CV: sin limitar', (s.limited || []).length === 0);
  s = E.solveDC(mk(10, 0.1)); // pide ~1 A > 0.1 A -> CC
  check('CC: limitada', (s.limited || []).includes('V1'));
  check('CC: Vout = Ilim*RL ~1 V', approx(V(s, 'out'), 1, 1e-3), V(s, 'out').toFixed(4));
  s = E.solveDC(mk(0.06, 0.5)); // cortocircuito casi franco
  check('Corto: Vout = Ilim*RL = 0.03 V', approx(V(s, 'out'), 0.03, 1e-3), V(s, 'out').toFixed(4));
  check('Corto: en CC', (s.limited || []).includes('V1'));
}

console.log('== Diodo 1N4148 (Shockley, NR) ==');
{
  const Is = 2.52e-9, n = 1.752;
  const els = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'dc', value: 5 } },
    { id: 'R1', kind: 'resistor', a: 'in', b: 'a', R: 1000 },
    { id: 'D1', kind: 'diode', a: 'a', b: '0', Is, n },
  ];
  const s = E.solveDC(els);
  const Id = s.currents.D1, Vd = V(s, 'a');
  const IdCheck = Is * (Math.exp(Vd / (n * E.VT)) - 1);
  check('NR converge y satisface Shockley', approx(Id, IdCheck, 1e-9), 'Vd=' + Vd.toFixed(4) + ' Id=' + Id.toExponential(3));
  check('Vd típico 0.55-0.75 V a ~4 mA', Vd > 0.5 && Vd < 0.8, Vd.toFixed(3));
  check('KVL: 5 = I*R + Vd', approx(1000 * Id + Vd, 5, 1e-6));
}

console.log('== RC transitorio: tau = RC ==');
{
  const els = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'step', v0: 0, v1: 5, t0: 0 } },
    { id: 'R1', kind: 'resistor', a: 'in', b: 'c', R: 10000 },
    { id: 'C1', kind: 'capacitor', a: 'c', b: '0', C: 100e-6 },
  ];
  const tr = E.solveTransient(els, { tEnd: 5, steps: 500, watchNodes: ['c'] });
  check('transitorio ok', tr.ok === true);
  const at = (t) => tr.traces.c[Math.round(t / tr.dt)];
  check('Vc(tau=1s) ~ 5*(1-e^-1)=3.1606', approx(at(1), 5 * (1 - Math.exp(-1)), 0.05), at(1).toFixed(4));
  check('Vc(5s) ~ 4.966', approx(at(5), 5 * (1 - Math.exp(-5)), 0.02), at(5).toFixed(4));
}

console.log('== RL transitorio ==');
{
  const els = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'step', v0: 0, v1: 10, t0: 0 } },
    { id: 'R1', kind: 'resistor', a: 'in', b: 'l', R: 100 },
    { id: 'L1', kind: 'inductor', a: 'l', b: '0', L: 0.1 },
  ];
  const tr = E.solveTransient(els, { tEnd: 0.005, steps: 250, watchNodes: ['l'], watchElements: ['L1'] });
  check('transitorio ok', tr.ok === true);
  // I(t)=0.1*(1-e^-t/tau), tau=L/R=1ms -> Vo en R: 10*(1-e^-1)
  const vl = tr.traces.l[tr.steps];
  check('V_L(5tau) ~ 0', Math.abs(vl) < 0.1, vl.toFixed(4));
  const iAtTau = tr.elemTraces.L1[Math.round(0.001 / tr.dt)];
  check('I_L(tau) ~ 0.0632 A', approx(iAtTau, 0.1 * (1 - Math.exp(-1)), 0.005), iAtTau.toFixed(4));
}

console.log('== Generador con impedancia de salida 50 Ω (carga) ==');
{
  const mk = (RL) => [
    { id: 'G1', kind: 'vsource', a: 'gi', b: '0', source: { type: 'dc', value: 10 } },
    { id: 'Rg', kind: 'resistor', a: 'gi', b: 'out', R: 50 },
    ...(RL ? [{ id: 'RL', kind: 'resistor', a: 'out', b: '0', R: RL }] : []),
  ];
  check('en vacío: 10 V', approx(V(E.solveDC(mk(null)), 'out'), 10, 1e-9));
  check('con RL=50 Ω: 5 V (divisor)', approx(V(E.solveDC(mk(50)), 'out'), 5, 1e-9), V(E.solveDC(mk(50)), 'out').toFixed(4));
  check('con RL=1 MΩ: ~10 V', approx(V(E.solveDC(mk(1e6)), 'out'), 10, 1e-3));
}

console.log('== Multímetro: carga resistiva y burden en corriente ==');
{
  // Voltio: 10 MΩ en paralelo con R2 de 1 MΩ junto a R1 de 1 MΩ
  const els = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'dc', value: 10 } },
    { id: 'R1', kind: 'resistor', a: 'in', b: 'mid', R: 1e6 },
    { id: 'R2', kind: 'resistor', a: 'mid', b: '0', R: 1e6 },
    { id: 'DMM', kind: 'resistor', a: 'mid', b: '0', R: 10e6 },
  ];
  const s = E.solveDC(els);
  check('DMM 10 MΩ: Vmid = 4.761905', approx(V(s, 'mid'), 100 / 21, 1e-5), V(s, 'mid').toFixed(6));
  // Corriente: burden 1 Ω en serie con carga de 99 Ω a 10 V -> 0.1 A
  const els2 = [
    { id: 'V1', kind: 'vsource', a: 'in', b: '0', source: { type: 'dc', value: 10 } },
    { id: 'RL', kind: 'resistor', a: 'in', b: 'x', R: 99 },
    { id: 'BURDEN', kind: 'resistor', a: 'x', b: '0', R: 1 },
  ];
  const s2 = E.solveDC(els2);
  check('burden 1 Ω: I = 0.1 A', approx(s2.currents.BURDEN, 0.1, 1e-9), s2.currents.BURDEN.toFixed(4));
}

console.log('== Rectificador de media onda (transitorio + diodo) ==');
{
  const els = [
    { id: 'G1', kind: 'vsource', a: 'in', b: '0', source: { type: 'sine', vpp: 10, freq: 1000, offset: 0 } },
    { id: 'D1', kind: 'diode', a: 'in', b: 'out', Is: 2.52e-9, n: 1.752 },
    { id: 'RL', kind: 'resistor', a: 'out', b: '0', R: 1000 },
  ];
  const tr = E.solveTransient(els, { tEnd: 0.002, steps: 400, watchNodes: ['out'] });
  const y = tr.traces.out;
  const mx = Math.max(...y), mn = Math.min(...y);
  check('semionda: máx ~4.3 V', mx > 4.0 && mx < 4.7, mx.toFixed(3));
  check('semionda: mín ~0 V (sin semiciclo negativo)', mn > -0.05 && mn < 0.05, mn.toFixed(4));
}

console.log('== Análisis de traza (RMS/frecuencia del osciloscopio) ==');
{
  const dt = 1e-5, y = [];
  for (let i = 0; i < 2000; i++) y.push(3 + 2 * Math.sin(2 * Math.PI * 1000 * i * dt));
  const a = E.analyzeTrace(y, dt);
  check('DC mean = offset 3', approx(a.mean, 3, 1e-6), a.mean.toFixed(4));
  check('Vpp = 4', approx(a.vpp, 4, 0.01), a.vpp.toFixed(3));
  check('RMS total ~ sqrt(9+2)=3.606', approx(a.rms, Math.sqrt(11), 0.01), a.rms.toFixed(3));
  check('frecuencia ~1000 Hz', approx(a.freq, 1000, 5), a.freq.toFixed(1));
}

console.log('== Cadena instrumental GDS-1202B y GDM-8341 ==');
{
  const dt = 2e-6, raw = [];
  for (let i = 0; i < 512; i++) raw.push(2.5 + Math.sin(2 * Math.PI * 1000 * i * dt));
  const dcAcq = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1.0, coupling: 'dc' });
  check('DC coupling conserva offset ~2.5 V', approx(dcAcq.stats.mean, 2.5, 0.05), dcAcq.stats.mean.toFixed(3));
  const acAcq = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1.0, coupling: 'ac' });
  check('AC coupling remueve DC (~0 V)', approx(acAcq.stats.mean, 0.0, 0.05), acAcq.stats.mean.toFixed(4));
  check('AC coupling conserva Vpp ~2.0 V', approx(acAcq.stats.vpp, 2.0, 0.08), acAcq.stats.vpp.toFixed(3));
  const gndAcq = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1.0, coupling: 'gnd' });
  check('GND coupling = 0 V', approx(gndAcq.stats.vpp, 0.0, 1e-9));
  const fft = E.computeFFT(raw, dt);
  check('FFT pico ~976-1000 Hz', approx(fft.peakFreq, 1000, 100), fft.peakFreq.toFixed(1));
  const d1 = E.measureDmm(10 / 3, 'DCV');
  check('DCV 5V formatea 3.3333', d1.formatted === '3.3333' && d1.unit === 'V', d1.formatted + ' ' + d1.unit);
  const d2 = E.measureDmm(0.0047440, 'DCI');
  check('DCI 5mA shunt = 100 Ohm', approx(d2.shuntOhms, 100.0, 1e-6) && d2.formatted === '4.7440', d2.formatted);
  const d3 = E.measureDmm(0.012492, 'DCI');
  check('DCI 50mA shunt = 1 Ohm', approx(d3.shuntOhms, 1.0, 1e-6), String(d3.shuntOhms));
  const dOv = E.measureDmm(1500.0, 'DCV');
  check('DCV >1000V -> OL', dOv.overload && dOv.formatted === 'OL');
}

console.log('== GPE-2323 dual canal / serie / paralelo / CC (H05) ==');
{
  const mkV = (id, a, b, val, ilim) => ({ id, kind: 'vsource', a, b, source: { type: 'dc', value: val }, ilimit: ilim });
  const mkR = (id, a, b, R) => ({ id, kind: 'resistor', a, b, R });
  const sInd = E.solveDC([mkV('CH1', 'p1', '0', 10, 0.5), mkR('R1', 'p1', '0', 100), mkV('CH2', 'p2', '0', 5, 0.5), mkR('R2', 'p2', '0', 100)]);
  check('GPE indep: CH1=10V y CH2=5V', approx(V(sInd, 'p1'), 10, 1e-6) && approx(V(sInd, 'p2'), 5, 1e-6));
  const sSer = E.solveDC([mkV('CH1', 'c1p', 'c1n', 10, 0.5), mkV('CH2', 'c2p', '0', 10, 0.5), mkR('REL', 'c1n', 'c2p', 1e-3), mkR('RL', 'c1p', '0', 1000)]);
  check('GPE serie: 10V+10V = 20 V', approx(V(sSer, 'c1p'), 20, 1e-3), V(sSer, 'c1p').toFixed(4));
  const sParCV = E.solveDC([mkV('CH1', 'pi1', '0', 10, 0.5), mkR('Rs1', 'pi1', 'out', 0.05), mkV('CH2', 'pi2', '0', 10, 0.5), mkR('Rs2', 'pi2', 'out', 0.05), mkR('RL', 'out', '0', 12)]);
  check('GPE paralelo CV (0.83A < 1A): sin limitar y ~10 V', (sParCV.limited || []).length === 0 && V(sParCV, 'out') > 9.9);
  const sParCC = E.solveDC([mkV('CH1', 'pi1', '0', 10, 0.5), mkR('Rs1', 'pi1', 'out', 0.05), mkV('CH2', 'pi2', '0', 10, 0.5), mkR('Rs2', 'pi2', 'out', 0.05), mkR('RL', 'out', '0', 5)]);
  check('GPE paralelo CC (RL=5 Ohm): ambos limitan ~5 V', (sParCC.limited || []).length === 2 && approx(V(sParCC, 'out'), 5, 0.05));
}

console.log('== GDS-1202B disparo, Nyquist, invert (H07) ==');
{
  const dt = 2e-6, raw = [];
  for (let i = 0; i < 512; i++) raw.push(2 * Math.sin(2 * Math.PI * 1000 * i * dt));
  const rOk = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1, trigLevel: 1.0, trigSlope: 'rising', expectedSignalMaxFreqHz: 1000 });
  check('Trigger real detecta cruce +1V', rOk.triggered && rOk.trigIndex > 0 && approx(rOk.sampleRateHz, 5e5, 1));
  check('Sin aliasing a 1kHz vs 250kHz Nyquist', !rOk.aliased);
  const rNo = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1, trigLevel: 5.0 });
  check('Trigger > pico no dispara', !rNo.triggered);
  const rAli = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1, expectedSignalMaxFreqHz: 300e3 });
  check('Detecta aliasing >= Nyquist', rAli.aliased);
  const rInv = E.acquireScopeChannel(raw, dt, { voltsPerDiv: 1, invert: true });
  check('Invert invierte muestras', approx(rInv.samples[125], -rOk.samples[125], 0.05));
}

{
  const tone = Array.from({ length: 1000 }, (_, i) => Math.sin(2 * Math.PI * i / 100));
  const low = E.acquireScopeChannel(tone.map(v => 3.33 + 0.025 * v), 1e-5, { voltsPerDiv: 2, noiseSigmaDiv: .012 });
  check('CC con dither subumbral: conserva Vpp, sin periodo ni frecuencia',
    low.stats.vpp > 0 && low.stats.freq === 0 && low.stats.period === 0);
  const signal = E.acquireScopeChannel(tone.map(v => 2 * v), 1e-5, { voltsPerDiv: 1, noiseSigmaDiv: .012 });
  check('Seno de 1 kHz sobre el umbral conserva frecuencia', approx(signal.stats.freq, 1000, 10));
}

console.log('== Protoboard split-rail MNA (bloque /21 aislado) ==');
{
  // Bloque 0 del riel conectado a V1=10V con carga RL0; bloque 1 aislado salvo unión física (wire)
  const mkV = (id, a, b, val) => ({ id, kind: 'vsource', a, b, source: { type: 'dc', value: val } });
  const mkR = (id, a, b, R) => ({ id, kind: 'resistor', a, b, R });
  const sSplit = E.solveDC([
    mkV('V1', 'rail0_blk0', '0', 10),
    mkR('RL0', 'rail0_blk0', '0', 1000),
    mkR('RL1', 'rail0_blk1', '0', 1000),
  ]);
  check('Bloque riel 1 sin puente permanece en 0 V mientras bloque 0 está en 10 V',
    approx(V(sSplit, 'rail0_blk0'), 10, 1e-5) && approx(V(sSplit, 'rail0_blk1'), 0, 1e-5),
    `blk0=${V(sSplit, 'rail0_blk0').toFixed(4)} blk1=${V(sSplit, 'rail0_blk1').toFixed(4)}`);

  const sBridged = E.solveDC([
    mkV('V1', 'rail0_blk0', '0', 10),
    mkR('JUMPER', 'rail0_blk0', 'rail0_blk1', 0.02),
    mkR('RL0', 'rail0_blk0', '0', 1000),
    mkR('RL1', 'rail0_blk1', '0', 1000),
  ]);
  check('Con puente jumper entre bloques de riel, bloque 1 recibe ~10 V',
    approx(V(sBridged, 'rail0_blk1'), 10, 1e-3),
    `blk1=${V(sBridged, 'rail0_blk1').toFixed(4)}`);
}

console.log('== Semiconductores de potencia JS Oracle (Schottky, IGBT, TRIAC Q1/Q3) ==');
{
  const mkV = (id, a, b, val) => ({ id, kind: 'vsource', a, b, source: { type: 'dc', value: val } });
  const mkR = (id, a, b, R) => ({ id, kind: 'resistor', a, b, R });
  const sSch = E.solveDC([mkV('V1', 'vcc', '0', 5), mkR('R1', 'vcc', 'a', 1000), { id: 'D1', kind: 'schottky', a: 'a', b: '0' }]);
  check('JS Schottky Vf bajo (0.12-0.35 V) y KCL', sSch.ok && sSch.converged && V(sSch, 'a') > 0.12 && V(sSch, 'a') < 0.35 &&
    Math.abs(sSch.currents.R1 - sSch.currents.D1) < 1e-6, V(sSch, 'a').toFixed(4));

  const igOff = E.solveDC([mkV('VCC', 'vcc', '0', 24), mkV('VG', 'g', '0', 0), mkR('RL', 'vcc', 'col', 10),
    { id: 'Q1', kind: 'igbt', a: 'col', b: 'g', c: '0', vth: 4.0, kp: 1.0, vDrop: 1.2, lambda: 0.01 }]);
  const igOn = E.solveDC([mkV('VCC', 'vcc', '0', 24), mkV('VG', 'g', '0', 12), mkR('RL', 'vcc', 'col', 10),
    { id: 'Q1', kind: 'igbt', a: 'col', b: 'g', c: '0', vth: 4.0, kp: 1.0, vDrop: 1.2, lambda: 0.01 }]);
  check('JS IGBT bloquea con Vge=0 V y conduce en saturacion con Vge=12 V',
    igOff.ok && V(igOff, 'col') > 23.99 && igOn.ok && V(igOn, 'col') > 0.6 && V(igOn, 'col') < 2.2 &&
    Math.abs(igOn.currents.RL - igOn.currents.Q1) < 1e-5, `off=${V(igOff, 'col').toFixed(3)} on=${V(igOn, 'col').toFixed(3)}`);

  // TRIAC Q3 transient hold after gate pulse ends!
  const trEls = [
    mkV('VM', 'src', '0', -12),
    mkR('RL', 'src', 'mt2', 100),
    { id: 'VG1', kind: 'vsource', a: 'gmid', b: '0', source: { type: 'step', v0: 0, v1: -5, t0: 0.0005 } },
    { id: 'VG2', kind: 'vsource', a: 'gsrc', b: 'gmid', source: { type: 'step', v0: 0, v1: 5, t0: 0.0010 } },
    mkR('RG', 'gsrc', 'gate', 100),
    { id: 'T1', kind: 'triac', a: 'mt2', b: '0', c: 'gate', iGateTrig: 0.005, iHold: 0.01 },
  ];
  const trQ3 = E.solveTransient(trEls, { tEnd: 0.003, steps: 300, watchNodes: ['mt2'] });
  check('JS TRIAC Q3(-/-) bloquea antes del disparo y mantiene enclave tras fin del pulso',
    trQ3.ok && trQ3.traces.mt2[20] < -11.9 && trQ3.traces.mt2[250] > -2.2 && trQ3.traces.mt2[250] < -0.5,
    `pre=${trQ3.traces.mt2[20].toFixed(3)} post=${trQ3.traces.mt2[250].toFixed(3)}`);

  // Floating DC convergence: REGULATOR (LM7805) and IGBT without supply/ground
  const regFloat = E.solveDC([{ id: 'U1', kind: 'regulator', a: 'n_in', b: 'n_gnd', c: 'n_out', vReg: 5.0, vDrop: 1.7 }]);
  check('JS REGULATOR (LM7805) flotante converge limpiamente en DC (~0 V)',
    regFloat.ok && regFloat.converged && Math.abs(V(regFloat, 'n_in')) < 1e-6 && Math.abs(V(regFloat, 'n_out')) < 1e-6,
    `conv=${regFloat.converged} iter=${regFloat.iterations}`);

  const igbtFloat = E.solveDC([{ id: 'Q1', kind: 'igbt', a: 'n_c', b: 'n_g', c: 'n_e', vth: 4.0, kp: 1.0, vDrop: 1.2 }]);
  check('JS IGBT flotante converge limpiamente en DC (~0 V)',
    igbtFloat.ok && igbtFloat.converged && Math.abs(V(igbtFloat, 'n_c')) < 1e-6,
    `conv=${igbtFloat.converged} iter=${igbtFloat.iterations}`);

  let weakRegOk = true;
  for (const vSrc of [1.5, 2.0, 3.0, 5.0, 6.0, 9.0]) {
    const s = E.solveDC([
      mkV('V1', 'src', '0', vSrc),
      mkR('RS', 'src', 'vin', 1000),
      { id: 'U1', kind: 'regulator', a: 'vin', b: '0', c: 'vout', vReg: 5.0, vDrop: 1.7 },
      mkR('RL', 'vout', '0', 1000),
    ]);
    if (!s.ok || !s.converged) weakRegOk = false;
  }
  const regNom = E.solveDC([
    mkV('V1', 'vin', '0', 12),
    { id: 'U1', kind: 'regulator', a: 'vin', b: '0', c: 'vout', vReg: 5.0, vDrop: 1.7 },
    mkR('RL', 'vout', '0', 100),
  ]);
  check('JS REGULATOR (LM7805) polarizacion debil (1.5..9V via 1k) y regulacion 12V->5V',
    weakRegOk && regNom.ok && regNom.converged && Math.abs(V(regNom, 'vout') - 5.0) < 0.02,
    `vout12=${V(regNom, 'vout').toFixed(4)}`);

  // Parity with C++ Element default rout=75.0 (ignored in favor of 0.02 Ohm) + passive back-fed regulator
  const regDefRout = E.solveDC([
    mkV('V1', 'vin', '0', 12),
    { id: 'U1', kind: 'regulator', a: 'vin', b: '0', c: 'vout', vReg: 5.0, vDrop: 1.7, rout: 75.0 },
    mkR('RL', 'vout', '0', 10),
  ]);
  check('JS REGULATOR ignora rout por defecto (75 Ohm) igual que C++ y mantiene ~4.99 V en 10 Ohm',
    regDefRout.ok && regDefRout.converged && Math.abs(V(regDefRout, 'vout') - 4.99) < 0.02 &&
    Math.abs(regDefRout.currents.U1 - V(regDefRout, 'vout') / 10) < 1e-3,
    `vout=${V(regDefRout, 'vout').toFixed(4)} I=${regDefRout.currents.U1.toFixed(4)}`);

  const regBackfed = E.solveDC([
    mkV('V1', 'vout', '0', 12),
    { id: 'U1', kind: 'regulator', a: 'vin_flt', b: '0', c: 'vout', vReg: 5.0, vDrop: 1.7 },
  ]);
  check('JS REGULATOR retroalimentado (IN flotante, OUT=12V) es pasivo y converge sin bombear IN',
    regBackfed.ok && regBackfed.converged && Math.abs(V(regBackfed, 'vin_flt')) < 1e-3,
    `vin=${V(regBackfed, 'vin_flt').toFixed(4)} iter=${regBackfed.iterations}`);
}

console.log('\nRESULTADO: ' + pass + ' ok, ' + fail + ' fallos');
process.exit(fail ? 1 : 0);
