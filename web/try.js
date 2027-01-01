// The page to try Aster in: the keys go to the input method (aster-input), here, and what is to
// be converted to the model (convert.js), in a worker. Nothing of it leaves the browser.
const MODEL = { url: 'zenz-v3.2-small.gguf', size: @MODEL_SIZE@, sha256: '@MODEL_SHA256@' };
const $ = id => document.getElementById(id);
const field = $('field'), keys = $('keys'), list = $('list'), told = $('told');
let input, worker, asked = 0, waiting = 0; // requests: how many, and the one that has no answer yet

function say(text) { $('state').textContent = text; }

async function fetchModel() {
  const name = MODEL.url + '?' + MODEL.sha256.slice(0, 16);
  let store;
  try { // (not there in a private window of some browsers)
    store = await caches.open('aster-model');
    const kept = await store.match(name);
    if (kept) return await kept.arrayBuffer();
  } catch { store = undefined; }
  const answer = await fetch(name);
  if (!answer.ok) throw new Error('HTTP ' + answer.status);
  const bytes = new Uint8Array(MODEL.size), reader = answer.body.getReader();
  let size = 0;
  for (;;) {
    const { done, value } = await reader.read();
    if (done) break;
    if (size + value.length > MODEL.size) throw new Error('モデルの大きさが違います');
    bytes.set(value, size);
    size += value.length;
    $('progress').value = size / MODEL.size;
    say(`モデルを読み込んでいます（${Math.round(size / 1e6)} / ${Math.round(MODEL.size / 1e6)} MB）`);
  }
  const hash = new Uint8Array(await crypto.subtle.digest('SHA-256', bytes));
  if (Array.from(hash, one => one.toString(16).padStart(2, '0')).join('') !== MODEL.sha256) {
    throw new Error('モデルが壊れています');
  }
  if (store) {
    try {
      for (const old of await store.keys()) await store.delete(old);
      await store.put(name, new Response(bytes, { headers: { 'Content-Type': 'application/octet-stream' } }));
    } catch { /* (no room: it is fetched again the next time) */ }
  }
  return bytes.buffer;
}

async function start() {
  $('start').disabled = true;
  $('progress').hidden = false;
  try {
    say('読み込んでいます');
    const file = async name => new Uint8Array(await (await fetch(name)).arrayBuffer());
    const [module, extras, shortcodes, model] = await Promise.all([
      inputModule({ submit }), file('mozc-extras.tsv'), file('emoji-shortcodes.tsv'), fetchModel()]);
    module.FS.writeFile('/mozc-extras.tsv', extras);
    module.FS.writeFile('/emoji-shortcodes.tsv', shortcodes);
    module._aster_start();
    module._aster_settings(0, 1);
    say('準備しています');
    worker = new Worker('convert.js');
    await new Promise((resolve, reject) => {
      worker.onmessage = ({ data }) => data.ready ? resolve() : reject(new Error(data.failed));
      worker.onerror = event => reject(new Error(event.message || '変換を始められません'));
      worker.postMessage({ model }, [model]);
    });
    worker.onmessage = ({ data }) => { result(data); };
    input = module;
    $('begin').hidden = true;
    $('trial').hidden = false;
    keys.focus();
    show();
  } catch (error) {
    worker?.terminate();
    $('start').disabled = false;
    $('progress').hidden = true;
    say(`始められませんでした（${error.message}）。新しい Chrome、Edge、Firefox、Safari で試してください。`);
  }
}

// From the input method: a frame with a request, or (Cancel) without one. src/protocol.h
function submit(frame) {
  const cancels = frame[4] === 2;
  waiting = cancels ? 0 : ++asked;
  worker.postMessage(cancels ? {} : { frame, typing: !pressedToConvert, number: asked });
}
let pressedToConvert = false;

function result({ result: frame, number }) {
  if (number === waiting) waiting = 0; // (the answer may make it ask for more)
  const at = input._malloc(frame.length);
  input.HEAPU8.set(frame, at);
  input._aster_result(at, frame.length);
  input._free(at);
  show();
}

function press(name, event = {}) {
  const held = (event.shiftKey ? 1 : 0) | (event.ctrlKey ? 2 : 0) | (event.altKey ? 4 : 0) | (event.metaKey ? 8 : 0);
  pressedToConvert = !/^[a-z0-9.,-]$|^Backspace$/i.test(name);
  input.ccall('aster_press', null, ['string', 'number', 'number', 'number'],
              [name, 0, held, performance.now()]);
  show();
}

function show() {
  const view = JSON.parse(input.ccall('aster_view', 'string'));
  field.replaceChildren(view.left);
  let at = 0, caret = false;
  const put = (text, on) => {
    if (!text) return;
    const part = document.createElement('u');
    part.textContent = text;
    if (on) part.className = 'on';
    field.append(part);
  };
  const line = document.createElement('i');
  for (const [text, on] of view.preedit) {
    const letters = Array.from(text), here = view.cursor - at;
    if (!caret && here >= 0 && here < letters.length) {
      put(letters.slice(0, here).join(''), on);
      field.append(line);
      put(letters.slice(here).join(''), on);
      caret = true;
    } else {
      put(text, on);
    }
    at += letters.length;
  }
  if (!caret) field.append(line);
  field.append(view.right);

  const page = Math.floor(Math.max(view.selected, 0) / view.pageSize) * view.pageSize;
  list.replaceChildren(...view.candidates.slice(page, page + view.pageSize).map(([text, comment], index) => {
    const item = document.createElement('li');
    if (view.conversion) {
      const number = document.createElement('span');
      number.textContent = index + 1;
      item.append(number);
      item.onclick = () => { press(String(index + 1)); keys.focus(); };
    }
    item.append(text);
    if (comment) {
      const small = document.createElement('small');
      small.textContent = comment;
      item.append(small);
    }
    if (page + index === view.selected) item.className = 'on';
    return item;
  }));
  list.hidden = !view.candidates.length;
  // (Under what is composed, within the field.)
  const from = field.querySelector('u') ?? line;
  list.style.left = Math.max(0, Math.min(from.offsetLeft - 8, field.clientWidth - list.offsetWidth)) + 'px';
  list.style.top = line.offsetTop + line.offsetHeight + 8 + 'px';
  told.textContent = view.told || (waiting && pressedToConvert ? '変換中…' : view.aux);
  // For screen readers.
  keys.setAttribute('aria-description', view.left + view.preedit.map(part => part[0]).join('') + view.right);
}

keys.addEventListener('keydown', event => {
  $('other').hidden = event.key !== 'Process';
  // (Those of the browser stay with it, and Tab, when there is nothing for it to do here.)
  const mine = /^( |Enter|Backspace|Delete|Arrow(Left|Right|Up|Down)|Home|End|PageUp|PageDown|Escape|F([6-9]|10)|[!-~])$/;
  const composing = field.querySelector('u') !== null;
  if (event.metaKey || (event.ctrlKey && event.key !== 'Backspace') || event.altKey ||
      !(mine.test(event.key) || (event.key === 'Tab' && !list.hidden))) return;
  if (/^F\d+$/.test(event.key) && !composing) return;
  event.preventDefault();
  press(event.key, event);
});
// The keyboard of a phone tells what was typed only so.
keys.addEventListener('beforeinput', event => {
  if (event.isComposing || event.inputType === 'insertCompositionText') return;
  event.preventDefault();
  if (event.inputType === 'deleteContentBackward') press('Backspace');
  else if (event.inputType === 'insertLineBreak') press('Enter');
  else for (const letter of event.data ?? '') if (/^[ -~]$/.test(letter)) press(letter);
});
keys.addEventListener('compositionstart', () => { $('other').hidden = false; });
keys.addEventListener('compositionend', () => { keys.value = ''; });
for (const [id, name] of [['convert', ' '], ['commit', 'Enter']]) {
  $(id).onclick = () => { press(name); keys.focus(); };
}
$('clear').onclick = () => { input._aster_clear(); show(); keys.focus(); };
field.onclick = () => keys.focus();
$('start').onclick = start;
