// Types into the page's two parts without a browser: node test.mjs <directory of the page>
import fs from 'node:fs';
import { createRequire } from 'node:module';

const page = process.argv[2] + '/';
const part = (name, more) => createRequire(import.meta.url)(`${page}aster-${name}.js`)(
  { wasmBinary: fs.readFileSync(`${page}aster-${name}.wasm`), ...more });
let request;
const input = await part('input', { submit: frame => { request = frame; } });
const model = await part('convert');
for (const name of ['mozc-extras.tsv', 'emoji-shortcodes.tsv']) {
  input.FS.writeFile('/' + name, fs.readFileSync(page + name));
}
model.FS.writeFile('/model.gguf', fs.readFileSync(page + 'zenz-v3.2-small.gguf'));
const wrong = model.ccall('aster_load', 'string', ['string'], ['/model.gguf']);
if (wrong) throw new Error(wrong);
input._aster_start();
input._aster_settings(0, 0);

const give = (to, name, frame) => {
  const at = to._malloc(frame.length);
  to.HEAPU8.set(frame, at);
  const got = to[name](at, frame.length);
  to._free(at);
  return got;
};
const press = key => input.ccall('aster_press', null, ['string', 'number', 'number', 'number'], [key, 0, 0, 0]);
function convert(romaji) {
  for (const key of romaji) press(key);
  press(' ');
  const began = performance.now(), size = give(model, '_aster_convert', request);
  const time = Math.round(performance.now() - began), at = model._aster_answer();
  give(input, '_aster_result', model.HEAPU8.slice(at, at + size));
  press('Enter');
  return time;
}
for (const [romaji, text] of [['kyouhaiitennkidesune', '今日はいい天気ですね'],
                              ['hannninnwoou', '犯人を追う'], ['sekininnwoou', '責任を負う']]) {
  const time = convert(romaji), got = JSON.parse(input.ccall('aster_view', 'string')).left;
  console.log(`${romaji}: ${got} (${time} ms)`);
  if (got !== text) throw new Error('not ' + text);
  input._aster_clear();
}
