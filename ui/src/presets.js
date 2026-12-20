import { cleanProfile } from './model.js';

const make = (id, tone, extra = {}) => ({ id, builtIn: true, profile: cleanProfile({ tone, ...extra }) });

export const PRESETS = [
  make('flat', {}),
  make('luxury', { deep: 3.5, warm: 0.5, voice: 0.5, detail: -1, air: 2.5 }),
  make('warmth', { deep: 1.5, warm: 2.5, voice: 0.5, detail: -1.5, air: -0.5 }),
  make('vocal', { deep: -1, warm: -1.5, voice: 3, detail: 1, air: 0.5 }),
  make('bass', { deep: 6, warm: -0.5, voice: 0, detail: 0, air: 0.5 }),
  make('wide', { deep: 2, warm: -1, voice: -0.5, detail: 1, air: 3.5 }, { crossfeed: 25 }),
  make('film', { deep: 3, warm: -1, voice: 2.5, detail: 1, air: 0.5 }),
  make('night', { deep: -4, warm: -1, voice: 2, detail: -0.5, air: -1 }),
];
