const dbToPower = (db) => 10 ** (db / 10);

export function analogPower(point, ratio) {
  const a = 10 ** (point.g / 40);
  const x = ratio * ratio;
  const q2 = point.q * point.q;
  const base = (1 - x) ** 2 + x / q2;
  switch (point.type) {
    case 'LP':
      return 1 / base;
    case 'HP':
      return (x * x) / base;
    case 'BP':
      return x / q2 / base;
    case 'NO':
      return (1 - x) ** 2 / base;
    case 'PK':
      return ((1 - x) ** 2 + (x * a * a) / q2) / ((1 - x) ** 2 + x / (a * a * q2));
    case 'LS':
      return (a * a * ((a - x) ** 2 + (x * a) / q2)) / ((1 - a * x) ** 2 + (x * a) / q2);
    case 'HS':
      return (a * a * ((1 - a * x) ** 2 + (x * a) / q2)) / ((a - x) ** 2 + (x * a) / q2);
    default:
      return 1;
  }
}

const isStable = ([, , , a1, a2]) => Math.abs(a2) < 1 && Math.abs(a1) < 1 + a2;
const isFinite5 = (c) => c.every(Number.isFinite);

function designClassic(point, rate) {
  const a = 10 ** (point.g / 40);
  const w = (2 * Math.PI * point.f) / rate;
  const c = Math.cos(w);
  const alpha = Math.sin(w) / (2 * point.q);
  const beta = 2 * Math.sqrt(a) * alpha;
  let b = [1, 0, 0];
  let d = [1, 0, 0];
  switch (point.type) {
    case 'PK':
      b = [1 + alpha * a, -2 * c, 1 - alpha * a];
      d = [1 + alpha / a, -2 * c, 1 - alpha / a];
      break;
    case 'LS':
      b = [a * (a + 1 - (a - 1) * c + beta), 2 * a * (a - 1 - (a + 1) * c), a * (a + 1 - (a - 1) * c - beta)];
      d = [a + 1 + (a - 1) * c + beta, -2 * (a - 1 + (a + 1) * c), a + 1 + (a - 1) * c - beta];
      break;
    case 'HS':
      b = [a * (a + 1 + (a - 1) * c + beta), -2 * a * (a - 1 + (a + 1) * c), a * (a + 1 + (a - 1) * c - beta)];
      d = [a + 1 - (a - 1) * c + beta, 2 * (a - 1 - (a + 1) * c), a + 1 - (a - 1) * c - beta];
      break;
    case 'LP':
      b = [(1 - c) / 2, 1 - c, (1 - c) / 2];
      d = [1 + alpha, -2 * c, 1 - alpha];
      break;
    case 'HP':
      b = [(1 + c) / 2, -(1 + c), (1 + c) / 2];
      d = [1 + alpha, -2 * c, 1 - alpha];
      break;
    case 'BP':
      b = [alpha, 0, -alpha];
      d = [1 + alpha, -2 * c, 1 - alpha];
      break;
    case 'NO':
      b = [1, -2 * c, 1];
      d = [1 + alpha, -2 * c, 1 - alpha];
      break;
    case 'AP':
      b = [1 - alpha, -2 * c, 1 + alpha];
      d = [1 + alpha, -2 * c, 1 - alpha];
      break;
  }
  return [b[0] / d[0], b[1] / d[0], b[2] / d[0], d[1] / d[0], d[2] / d[0]];
}

function designMatched(point, rate) {
  const { type, g, q, f } = point;
  if (type === 'NO' || type === 'AP') return null;
  if ((type === 'PK' || type === 'LS' || type === 'HS') && g < 0) {
    const c = designMatched({ ...point, g: -g }, rate);
    if (!c || c[0] === 0) return null;
    const inverse = [1 / c[0], c[3] / c[0], c[4] / c[0], c[1] / c[0], c[2] / c[0]];
    return isFinite5(inverse) && isStable(inverse) ? inverse : null;
  }
  const a = 10 ** (g / 40);
  const w0 = (2 * Math.PI * f) / rate;
  const natural = type === 'LS' ? 1 / Math.sqrt(a) : type === 'HS' ? Math.sqrt(a) : 1;
  const damping = type === 'PK' ? 1 / (2 * q * a) : 1 / (2 * q);
  const wn = Math.min(w0 * natural, Math.PI * 0.98);
  const decay = Math.exp(-damping * wn);
  const a1 =
    damping <= 1
      ? -2 * decay * Math.cos(Math.sqrt(1 - damping * damping) * wn)
      : -2 * decay * Math.cosh(Math.sqrt(damping * damping - 1) * wn);
  const a2 = decay * decay;
  const phi1 = Math.sin(w0 / 2) ** 2;
  const phi0 = 1 - phi1;
  const phi2 = 4 * phi0 * phi1;
  const A0 = (1 + a1 + a2) ** 2;
  const A1 = (1 - a1 + a2) ** 2;
  const denominator = A0 * phi0 + A1 * phi1 - 4 * a2 * phi2;
  if (type === 'HP') {
    const b0 = (q * Math.sqrt(Math.max(denominator, 0))) / (4 * phi1);
    const result = [b0, -2 * b0, b0, a1, a2];
    return isFinite5(result) && isStable(result) ? result : null;
  }
  const B0 = analogPower(point, 0) * A0;
  const B1 = analogPower(point, rate / 2 / f) * A1;
  const B2 = (analogPower(point, 1) * denominator - B0 * phi0 - B1 * phi1) / phi2;
  const r0 = Math.sqrt(Math.max(B0, 0));
  const r1 = Math.sqrt(Math.max(B1, 0));
  const W = 0.5 * (r0 + r1);
  const discriminant = W * W + B2;
  if (discriminant < 0) return null;
  const b0 = 0.5 * (W + Math.sqrt(discriminant));
  if (b0 === 0) return null;
  const result = [b0, 0.5 * (r0 - r1), -B2 / (4 * b0), a1, a2];
  return isFinite5(result) && isStable(result) ? result : null;
}

export function responseDb([b0, b1, b2, a1, a2], frequency, rate) {
  const w = (2 * Math.PI * frequency) / rate;
  const c1 = Math.cos(w);
  const s1 = Math.sin(w);
  const c2 = Math.cos(2 * w);
  const s2 = Math.sin(2 * w);
  const nr = b0 + b1 * c1 + b2 * c2;
  const ni = b1 * s1 + b2 * s2;
  const dr = 1 + a1 * c1 + a2 * c2;
  const di = a1 * s1 + a2 * s2;
  return 10 * Math.log10(Math.max((nr * nr + ni * ni) / (dr * dr + di * di), 1e-30));
}

function worstError(c, point, rate) {
  const top = Math.min(20000, rate * 0.46);
  let worst = 0;
  for (let i = 0; i <= 60; i++) {
    const f = 20 * (top / 20) ** (i / 60);
    const target = Math.max(10 * Math.log10(Math.max(analogPower(point, f / point.f), 1e-30)), -60);
    worst = Math.max(worst, Math.abs(target - Math.max(responseDb(c, f, rate), -60)));
  }
  return worst;
}

export function designFilter(input, rate, precise) {
  const point = { ...input, f: Math.min(Math.max(input.f, 1), rate * 0.49) };
  const classic = designClassic(point, rate);
  const classicOk = isFinite5(classic) && isStable(classic);
  if (precise) {
    const matched = designMatched(point, rate);
    if (matched && (!classicOk || worstError(matched, point, rate) < worstError(classic, point, rate))) return matched;
  }
  return classicOk ? classic : [1, 0, 0, 0, 0];
}

export function graphicGain(points, frequency) {
  if (!points?.length) return 0;
  if (frequency <= points[0][0]) return points[0][1];
  const last = points[points.length - 1];
  if (frequency >= last[0]) return last[1];
  const index = points.findIndex(([f]) => f >= frequency);
  const [f0, g0] = points[index - 1];
  const [f1, g1] = points[index];
  if (f1 <= f0) return g1;
  return g0 + ((g1 - g0) * Math.log(frequency / f0)) / Math.log(f1 / f0);
}

export function logSpace(count, from = 20, to = 20000) {
  return Float64Array.from({ length: count }, (_, i) => from * (to / from) ** (i / (count - 1)));
}

export function curve(filters, graphic, frequencies, rate, precise) {
  const total = new Float64Array(frequencies.length);
  for (const filter of filters) {
    const c = designFilter(filter, rate, precise);
    for (let i = 0; i < total.length; i++) total[i] += responseDb(c, frequencies[i], rate);
  }
  if (graphic?.length) {
    for (let i = 0; i < total.length; i++) total[i] += graphicGain(graphic, frequencies[i]);
  }
  return total;
}

function loudnessWeight(f) {
  const x = f * f;
  const highPass = (x * x) / ((x + 38 ** 2) ** 2);
  const shelf = 1 + (dbToPower(4) - 1) * (x / (x + 1680 ** 2));
  return highPass * shelf;
}

export function loudnessChange(gains, frequencies) {
  let before = 0;
  let after = 0;
  for (let i = 0; i < gains.length; i++) {
    const weight = loudnessWeight(frequencies[i]);
    before += weight;
    after += weight * dbToPower(gains[i]);
  }
  return 10 * Math.log10(after / before);
}
