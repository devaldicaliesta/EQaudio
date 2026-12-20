const BASE = 'https://raw.githubusercontent.com/jaakkopasanen/AutoEq/master/results/';
const PREFERRED = ['oratory1990', 'crinacle', 'Rtings', 'Super Review'];
let index = null;

export function parseIndex(text) {
  const items = [];
  for (const line of text.split('\n')) {
    const match = line.match(/^- \[(.+)\]\(\.\/(.+)\) by (.+?)(?: on (.+))?$/);
    if (match) items.push({ name: match[1], path: match[2], source: match[3].trim(), key: match[1].toLowerCase() });
  }
  return items;
}

export async function loadIndex() {
  if (index) return index;
  const response = await fetch(`${BASE}INDEX.md`);
  if (!response.ok) throw new Error(String(response.status));
  index = parseIndex(await response.text());
  return index;
}

const rank = (source) => {
  const position = PREFERRED.indexOf(source);
  return position < 0 ? PREFERRED.length : position;
};

export function search(items, query) {
  const words = query.toLowerCase().split(/\s+/).filter(Boolean);
  if (!words.length) return [];
  const phrase = words.join(' ');
  const score = (item) => (item.key === phrase ? 0 : item.key.startsWith(phrase) ? 1 : item.key.includes(phrase) ? 2 : 3);
  return items
    .filter((item) => words.every((word) => item.key.includes(word)))
    .sort((a, b) => score(a) - score(b) || a.name.length - b.name.length || a.key.localeCompare(b.key) || rank(a.source) - rank(b.source));
}

export async function loadCorrection(item) {
  const name = item.path.split('/').pop();
  const response = await fetch(`${BASE}${item.path}/${name}%20ParametricEQ.txt`);
  if (!response.ok) throw new Error(String(response.status));
  return response.text();
}
