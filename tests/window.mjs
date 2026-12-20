import { execFileSync, spawn } from 'node:child_process';
import { existsSync, mkdirSync, readFileSync, writeFileSync } from 'node:fs';
import { join } from 'node:path';
import { setTimeout as wait } from 'node:timers/promises';
import { chromium } from 'playwright-core';

const [program, tools, shots] = process.argv.slice(2);
const render = process.env.RENDER_GUID.toLowerCase();
const capture = process.env.CAPTURE_GUID.toLowerCase();
mkdirSync(shots, { recursive: true });

let failures = 0;
const check = (ok, name, detail = '') => {
  if (!ok) failures++;
  console.log(`${ok ? 'ok    ' : 'FAIL  '}${name}${detail ? `  (${detail})` : ''}`);
};

const app = spawn(join(program, 'EQaudio.exe'), { env: { ...process.env, WEBVIEW2_ADDITIONAL_BROWSER_ARGUMENTS: '--remote-debugging-port=9333' }, stdio: 'ignore' });
let browser;
for (let i = 0; i < 60 && !browser; i++) {
  await wait(500);
  browser = await chromium.connectOverCDP('http://127.0.0.1:9333').catch(() => null);
}
if (!browser) throw new Error('the window did not open');
const pages = () => browser.contexts().flatMap((context) => context.pages());
const screen = (name) =>
  execFileSync('powershell', ['-NoProfile', '-Command', `Add-Type -AssemblyName System.Windows.Forms, System.Drawing; $b = [Windows.Forms.Screen]::PrimaryScreen.Bounds; $i = New-Object Drawing.Bitmap $b.Width, $b.Height; [Drawing.Graphics]::FromImage($i).CopyFromScreen($b.Location, [Drawing.Point]::Empty, $b.Size); $i.Save('${join(shots, name)}')`]);
let page;
for (let i = 0; i < 40 && !page; i++) {
  page = pages().find((item) => item.url().startsWith('https://eqaudio.example/'));
  if (!page) await wait(500);
}
if (!page) {
  screen('failed.png');
  const targets = await fetch('http://127.0.0.1:9333/json').then((response) => response.text());
  app.kill();
  throw new Error(`the interface did not load: ${pages().map((item) => item.url()).join(', ')} ${targets}`);
}
const errors = [];
page.on('pageerror', (error) => errors.push(error.message));
await page.waitForSelector('html[data-ready=true]', { timeout: 20000 });
check(true, 'the window opens');

const measure = () => {
  const output = execFileSync(join(tools, 'eqaudio-probe.exe'), [render, capture, '2'], { encoding: 'utf8', stdio: ['ignore', 'pipe', 'ignore'] });
  return JSON.parse(output.trim().split('\n').at(-1));
};
const profileFile = join(process.env.ProgramData, 'EQaudio', 'engine', `${render}.txt`);
const compare = async (name, reference) => {
  await wait(500);
  const expected = JSON.parse(execFileSync(join(tools, 'engine_tests.exe'), ['--tones', profileFile], { encoding: 'utf8' }));
  const measured = measure();
  const worst = Math.max(...Object.keys(expected).map((tone) => Math.abs(measured[tone] - reference[tone] - expected[tone])));
  check(worst < 0.15, name, `worst error ${worst.toFixed(3)} dB`);
};

await page.locator('#devices .row', { hasText: 'CABLE Input' }).first().click();
check(await page.locator('#notice').isVisible(), 'offers to install the EQ on a new device');
await page.screenshot({ path: join(shots, '1-first-start.png') });
const reference = measure();
await page.locator('#attach').click();
await page.locator('#notice').waitFor({ state: 'hidden', timeout: 60000 });
check(true, 'installs the EQ from the window');

await page.locator('#presets .row').nth(1).click();
await compare('a preset changes the real sound', reference);

const tone = page.locator('#tone-deep');
await tone.focus();
for (let i = 0; i < 4; i++) await page.keyboard.press('ArrowUp');
await compare('a tone slider changes the real sound', reference);

const plot = await page.locator('#plot').boundingBox();
await page.mouse.dblclick(plot.x + plot.width * 0.7, plot.y + plot.height * 0.3);
await page.mouse.move(plot.x + plot.width * 0.7, plot.y + plot.height * 0.3);
await page.mouse.down();
await page.mouse.move(plot.x + plot.width * 0.6, plot.y + plot.height * 0.65, { steps: 12 });
await page.mouse.up();
check(/Filter \d: ON PK/.test(readFileSync(profileFile, 'utf8')), 'a dragged point reaches the engine file');
await compare('a dragged point changes the real sound', reference);

const player = spawn(join(tools, 'eqaudio-probe.exe'), [render, capture, '5'], { stdio: 'ignore' });
await wait(2500);
const status = await page.locator('#status-engine').textContent();
check(/kHz/.test(status), 'shows that the engine is working', status);
await page.screenshot({ path: join(shots, '2-playing.png') });
screen('3-window.png');
await new Promise((resolve) => player.once('exit', resolve));

await page.locator('#compare').click();
await wait(300);
check(/^Preamp: -?[\d.]+ dB\n$/.test(readFileSync(profileFile, 'utf8')), 'comparing removes the EQ at the same loudness');
await page.locator('#compare').click();
await page.locator('#power').click();
await wait(300);
check(readFileSync(profileFile, 'utf8') === '', 'switching off clears the engine file');
await page.locator('#power').click();

await page.locator('#save').click();
await page.locator('#dialog input').fill('Uji');
await page.locator('#dialog button[type=submit]').click();
await wait(600);
const state = JSON.parse(readFileSync(join(process.env.ProgramData, 'EQaudio', 'state.json'), 'utf8'));
check(state.presets.some((preset) => preset.name === 'Uji'), 'a saved preset is written to disk');

await page.locator('#more').click();
await page.locator('#menu button').filter({ hasText: /Lepas|Remove/ }).click();
await page.locator('#notice').waitFor({ state: 'visible', timeout: 60000 });
check(true, 'removes the EQ from the window');
check(errors.length === 0, 'no script errors', errors.join('; '));
writeFileSync(join(shots, 'state.json'), JSON.stringify(state, null, 2));
await browser.close().catch(() => {});
app.kill();
check(existsSync(profileFile), 'settings stay on disk after closing');
console.log(`${failures} failures`);
process.exit(failures ? 1 : 0);
