import { mkdirSync, writeFileSync } from 'node:fs';
import { fileURLToPath } from 'node:url';
import { dictionaries } from '../ui/src/i18n.js';
import { toExportText } from '../ui/src/model.js';
import { PRESETS } from '../ui/src/presets.js';

export const presetFiles = () =>
  Object.fromEntries(
    PRESETS.filter(({ id }) => id !== 'flat').map(({ id, profile }) => [`${dictionaries.id[id].toLowerCase().replace(/[^a-z0-9]+/g, '-')}.txt`, toExportText(profile)]),
  );

if (process.argv[1] === fileURLToPath(import.meta.url)) {
  const folder = new URL('../presets/', import.meta.url);
  mkdirSync(folder, { recursive: true });
  for (const [name, text] of Object.entries(presetFiles())) writeFileSync(new URL(name, folder), text);
}
