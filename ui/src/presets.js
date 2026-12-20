import { cleanProfile } from './model.js';

const make = (group, id, tone, extra = {}) => ({ id, group, builtIn: true, profile: cleanProfile({ tone, ...extra }) });

export const GROUPS = ['taste', 'music', 'use'];

export const PRESETS = [
  make('taste', 'flat', {}),
  make('taste', 'luxury', { deep: 3.5, warm: 0.5, voice: 0.5, detail: -1, air: 2.5 }),
  make('taste', 'velvet', { deep: 4, warm: 1, voice: 0, detail: -3, air: 1.5 }),
  make('taste', 'warmth', { deep: 1.5, warm: 2.5, voice: 0.5, detail: -1.5, air: -0.5 }),
  make('taste', 'vocal', { deep: -1, warm: -1.5, voice: 3, detail: 1, air: 0.5 }),
  make('taste', 'bass', { deep: 6, warm: -0.5, voice: 0, detail: 0, air: 0.5 }),
  make('taste', 'wide', { deep: 2, warm: -1, voice: -0.5, detail: 1, air: 3.5 }, { crossfeed: 25 }),
  make('music', 'pop', { deep: 4, warm: -1, voice: 0.5, detail: 0, air: 2 }, { points: [{ type: 'PK', f: 3500, g: 2.5, q: 1 }] }),
  make('music', 'rock', { deep: 2.5, warm: 1.5, voice: -1.5, detail: 1, air: 0 }, { points: [{ type: 'PK', f: 2800, g: 3, q: 1 }] }),
  make('music', 'electronic', { deep: 5, warm: -2, voice: -0.5, detail: 1, air: 3 }, { points: [{ type: 'PK', f: 95, g: 1.5, q: 1.4 }] }),
  make('music', 'acoustic', { deep: -1, warm: 2, voice: 0, detail: 1.5, air: 3 }),
  make('use', 'film', { deep: 3, warm: -1, voice: 2.5, detail: 1, air: 0.5 }),
  make('use', 'game', { deep: -2.5, warm: -2, voice: 0, detail: 2.5, air: 1 }, { points: [{ type: 'PK', f: 3000, g: 2, q: 1 }] }),
  make('use', 'speech', { warm: -2, voice: 2.5, air: -3 }, { points: [{ type: 'HP', f: 80, q: 0.7 }] }),
  make('use', 'night', { deep: -4, warm: -1, voice: 2, detail: -0.5, air: -1 }),
  make('use', 'laptop', {}, {
    points: [
      { type: 'HP', f: 60, q: 0.7 },
      { type: 'PK', f: 140, g: 3, q: 1 },
      { type: 'PK', f: 500, g: -1, q: 1.4 },
      { type: 'PK', f: 3000, g: 1.5, q: 1 },
      { type: 'HS', f: 8000, g: 3, q: 0.7 },
    ],
  }),
];
