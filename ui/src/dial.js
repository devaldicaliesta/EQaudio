import { logSpace } from './dsp.js';
import { GAINLESS, LIMITS, TONES, clamp, responses, round } from './model.js';
import { formatFrequency, formatGain, formatNumber, t } from './i18n.js';

const INSET = 34;
const TOP = 34;
const BOTTOM = 26;
const LOW = 20;
const HIGH = 20000;
const SPAN = Math.log(HIGH / LOW);
const MAJOR = [20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000];
const MINOR = [30, 40, 60, 70, 80, 90, 300, 400, 600, 700, 800, 900, 3000, 4000, 6000, 7000, 8000, 9000];
const FREQUENCIES = logSpace(360);

const toneAt = (f) => TONES.find((tone) => f < tone.to) ?? TONES[TONES.length - 1];

export class Dial {
  constructor({ plot, canvas, needle, handles, onMove, onSelect, onAdd, onRemove, onWidth }) {
    Object.assign(this, { plot, canvas, needle, handles, onMove, onSelect, onAdd, onRemove, onWidth });
    this.context = canvas.getContext('2d');
    this.range = 12;
    this.spectrum = null;
    this.levels = null;
    this.region = null;
    this.still = matchMedia('(prefers-reduced-motion: reduce)');
    new ResizeObserver(() => this.resize()).observe(plot);
    plot.addEventListener('pointermove', (event) => this.point(event));
    plot.addEventListener('pointerleave', () => (needle.hidden = true));
    plot.addEventListener('dblclick', (event) => {
      if (event.target.closest('.handle')) return;
      const { x, y } = this.position(event);
      onAdd(this.frequencyAt(x), this.gainAt(y));
    });
    plot.addEventListener(
      'wheel',
      (event) => {
        if (this.selected === null || this.selected === undefined) return;
        event.preventDefault();
        onWidth(this.selected, event.deltaY < 0 ? 1.12 : 1 / 1.12);
      },
      { passive: false },
    );
  }

  resize() {
    const { width, height } = this.plot.getBoundingClientRect();
    if (!width || !height) return;
    const scale = window.devicePixelRatio || 1;
    this.width = width;
    this.height = height;
    this.canvas.width = Math.round(width * scale);
    this.canvas.height = Math.round(height * scale);
    this.context.setTransform(scale, 0, 0, scale, 0, 0);
    this.placeHandles();
    this.draw();
  }

  position(event) {
    const box = this.plot.getBoundingClientRect();
    return { x: event.clientX - box.left, y: event.clientY - box.top };
  }

  xOf(frequency) {
    return INSET + (Math.log(frequency / LOW) / SPAN) * (this.width - INSET * 2);
  }

  yOf(gain) {
    const middle = TOP + (this.height - TOP - BOTTOM) / 2;
    return middle - (gain / this.range) * ((this.height - TOP - BOTTOM) / 2);
  }

  frequencyAt(x) {
    return clamp(LOW * Math.exp(((x - INSET) / (this.width - INSET * 2)) * SPAN), LOW, HIGH);
  }

  gainAt(y) {
    const half = (this.height - TOP - BOTTOM) / 2;
    return clamp(((TOP + half - y) / half) * this.range, -LIMITS.gain, LIMITS.gain);
  }

  point(event) {
    const { x } = this.position(event);
    const f = this.frequencyAt(x);
    this.needle.hidden = event.pointerType === 'touch';
    this.needle.style.left = `${clamp(x, INSET, this.width - INSET)}px`;
    this.needle.classList.toggle('flip', x > this.width - 170);
    const index = Math.round((Math.log(f / LOW) / SPAN) * (FREQUENCIES.length - 1));
    const gain = this.left ? this.left[index] : 0;
    this.needle.firstElementChild.textContent = `${formatFrequency(f)}   ${t(toneAt(f).id)}   ${formatGain(gain)}`;
  }

  set({ profile, rate, selected, animate = false }) {
    const { left, right } = responses(profile, FREQUENCIES, rate);
    this.profile = profile;
    this.selected = selected;
    const highest = Math.max(...left.map(Math.abs), ...right.map(Math.abs), ...profile.points.map((p) => Math.abs(p.g)));
    this.range = highest > 17 ? 24 : highest > 11.5 ? 18 : 12;
    this.right = left === right ? null : right;
    cancelAnimationFrame(this.frame);
    if (animate && this.left && !this.still.matches) {
      const from = Float64Array.from(this.left);
      const start = performance.now();
      const step = (now) => {
        const progress = clamp((now - start) / 220, 0, 1);
        const eased = 1 - (1 - progress) ** 3;
        this.left = left.map((value, i) => from[i] + (value - from[i]) * eased);
        this.draw();
        if (progress < 1) this.frame = requestAnimationFrame(step);
      };
      this.frame = requestAnimationFrame(step);
    } else {
      this.left = left;
      this.draw();
    }
    this.placeHandles();
  }

  highlight(id) {
    this.region = TONES.find((tone) => tone.id === id) ?? null;
    this.draw();
  }

  hear(bins) {
    if (!this.spectrum || this.spectrum.length !== bins.length) this.spectrum = Float64Array.from(bins, () => -90);
    for (let i = 0; i < bins.length; i++) {
      this.spectrum[i] = bins[i] > this.spectrum[i] ? this.spectrum[i] + (bins[i] - this.spectrum[i]) * 0.6 : Math.max(bins[i], this.spectrum[i] - 2.2);
    }
    this.draw();
  }

  placeHandles() {
    if (!this.profile || !this.width) return;
    const { points } = this.profile;
    while (this.handles.children.length > points.length) this.handles.lastElementChild.remove();
    while (this.handles.children.length < points.length) this.handles.append(this.createHandle());
    points.forEach((point, index) => {
      const handle = this.handles.children[index];
      handle.dataset.index = index;
      handle.style.left = `${this.xOf(clamp(point.f, LOW, HIGH))}px`;
      handle.style.top = `${this.yOf(GAINLESS.has(point.type) ? 0 : point.g)}px`;
      handle.setAttribute('aria-pressed', String(index === this.selected));
      const gain = GAINLESS.has(point.type) ? `Q ${formatNumber(point.q, 2)}` : formatGain(point.g);
      handle.setAttribute('aria-label', t('pointLabel', { type: t(point.type), frequency: formatFrequency(point.f), gain }));
    });
  }

  createHandle() {
    const handle = document.createElement('button');
    handle.type = 'button';
    handle.className = 'handle';
    const index = () => Number(handle.dataset.index);
    handle.addEventListener('pointerdown', (event) => {
      if (event.button !== 0) return;
      handle.setPointerCapture(event.pointerId);
      const start = this.position(event);
      const origin = { x: this.xOf(this.profile.points[index()].f), y: this.yOf(this.profile.points[index()].g) };
      this.onSelect(index());
      const move = (next) => {
        const { x, y } = this.position(next);
        const point = this.profile.points[index()];
        const gain = GAINLESS.has(point.type) ? 0 : round(this.gainAt(origin.y + y - start.y), 1);
        this.onMove(index(), { f: this.frequencyAt(origin.x + x - start.x), g: Math.abs(gain) < 0.25 ? 0 : gain });
      };
      const end = () => {
        handle.removeEventListener('pointermove', move);
        handle.removeEventListener('pointerup', end);
        handle.removeEventListener('pointercancel', end);
      };
      handle.addEventListener('pointermove', move);
      handle.addEventListener('pointerup', end);
      handle.addEventListener('pointercancel', end);
    });
    handle.addEventListener('focus', () => this.onSelect(index()));
    handle.addEventListener('keydown', (event) => {
      const point = this.profile.points[index()];
      const coarse = event.shiftKey ? 4 : 1;
      const moves = {
        ArrowLeft: { f: point.f / 1.02 ** coarse },
        ArrowRight: { f: point.f * 1.02 ** coarse },
        ArrowUp: { g: point.g + 0.25 * coarse },
        ArrowDown: { g: point.g - 0.25 * coarse },
      };
      if (moves[event.key]) {
        event.preventDefault();
        this.onMove(index(), moves[event.key]);
      } else if (event.key === 'Delete' || event.key === 'Backspace') {
        event.preventDefault();
        this.onRemove(index());
      }
    });
    return handle;
  }

  draw() {
    if (this.pending) return;
    this.pending = true;
    requestAnimationFrame(() => {
      this.pending = false;
      this.paint();
    });
  }

  paint() {
    const { context: c, width, height } = this;
    if (!width || !this.left) return;
    c.clearRect(0, 0, width, height);
    c.font = '500 13px Saira';
    c.fontStretch = 'condensed';
    c.textBaseline = 'middle';

    if (this.region) {
      c.fillStyle = 'rgba(255, 223, 158, 0.09)';
      const x = this.xOf(this.region.from);
      c.fillRect(x, TOP - 6, this.xOf(this.region.to) - x, height - TOP + 6);
    }

    c.lineWidth = 1;
    c.textAlign = 'center';
    for (const f of MAJOR) {
      const x = Math.round(this.xOf(f)) + 0.5;
      c.strokeStyle = 'rgba(195, 237, 247, 0.13)';
      c.beginPath();
      c.moveTo(x, TOP);
      c.lineTo(x, height);
      c.stroke();
      c.strokeStyle = 'rgba(195, 237, 247, 0.8)';
      c.beginPath();
      c.moveTo(x, 23);
      c.lineTo(x, 32);
      c.stroke();
      c.fillStyle = '#d9f5fc';
      c.fillText(f >= 1000 ? `${f / 1000}k` : String(f), x, 14);
    }
    c.strokeStyle = 'rgba(195, 237, 247, 0.42)';
    c.beginPath();
    for (const f of MINOR) {
      const x = Math.round(this.xOf(f)) + 0.5;
      c.moveTo(x, 27);
      c.lineTo(x, 32);
    }
    c.stroke();

    const step = this.range / 2;
    c.textAlign = 'left';
    for (let gain = -this.range; gain <= this.range; gain += step) {
      const y = Math.round(this.yOf(gain)) + 0.5;
      c.strokeStyle = gain === 0 ? 'rgba(195, 237, 247, 0.5)' : 'rgba(195, 237, 247, 0.13)';
      c.beginPath();
      c.moveTo(INSET, y);
      c.lineTo(width - INSET, y);
      c.stroke();
      c.fillStyle = 'rgba(195, 237, 247, 0.72)';
      c.textAlign = 'right';
      c.fillText(gain > 0 ? `+${gain}` : gain < 0 ? `\u2212${-gain}` : '0', INSET - 7, y);
    }

    if (this.spectrum) {
      const count = this.spectrum.length;
      const floor = -84;
      const span = height - TOP - 10;
      const at = (i) => [INSET + (i / (count - 1)) * (width - INSET * 2), height - clamp((this.spectrum[i] - floor) / -floor, 0, 1) * span];
      c.beginPath();
      c.moveTo(INSET, height);
      c.lineTo(...at(0));
      for (let i = 0; i < count - 1; i++) {
        const [x0, y0] = at(i);
        const [x1, y1] = at(i + 1);
        c.quadraticCurveTo(x0, y0, (x0 + x1) / 2, (y0 + y1) / 2);
      }
      c.lineTo(...at(count - 1));
      c.lineTo(width - INSET, height);
      c.closePath();
      c.fillStyle = 'rgba(122, 214, 236, 0.2)';
      c.fill();
    }

    const trace = (values) => {
      c.beginPath();
      for (let i = 0; i < values.length; i++) {
        const x = INSET + (i / (values.length - 1)) * (width - INSET * 2);
        const y = clamp(this.yOf(values[i]), TOP - 4, height - 2);
        if (i === 0) c.moveTo(x, y);
        else c.lineTo(x, y);
      }
    };

    trace(this.left);
    c.lineTo(width - INSET, this.yOf(0));
    c.lineTo(INSET, this.yOf(0));
    c.closePath();
    c.fillStyle = 'rgba(255, 223, 158, 0.13)';
    c.fill();

    if (this.right) {
      trace(this.right);
      c.setLineDash([5, 5]);
      c.lineWidth = 2;
      c.strokeStyle = 'rgba(255, 223, 158, 0.75)';
      c.stroke();
      c.setLineDash([]);
    }

    trace(this.left);
    c.lineJoin = 'round';
    c.lineWidth = 3;
    c.strokeStyle = '#ffdf9e';
    c.shadowColor = 'rgba(255, 196, 92, 0.65)';
    c.shadowBlur = 12;
    c.stroke();
    c.shadowBlur = 0;
  }
}
