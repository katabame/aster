// The worker that converts. Only the newest request matters: those before it are not begun.
importScripts('aster-convert.js');

let module, waiting, timer;

function convert() {
  timer = undefined;
  const { frame, number } = waiting;
  waiting = undefined;
  if (!module) return;
  const at = module._malloc(frame.length);
  module.HEAPU8.set(frame, at);
  const size = module._aster_convert(at, frame.length);
  module._free(at);
  if (size) {
    const answer = module._aster_answer();
    postMessage({ result: module.HEAPU8.slice(answer, answer + size), number });
  }
}

onmessage = async ({ data }) => {
  if (data.model) {
    try {
      const loaded = await convertModule();
      loaded.FS.writeFile('/model.gguf', new Uint8Array(data.model), { canOwn: true });
      const wrong = loaded.ccall('aster_load', 'string', ['string'], ['/model.gguf']);
      loaded.FS.unlink('/model.gguf');
      if (wrong) throw new Error(wrong);
      module = loaded;
      postMessage({ ready: true });
    } catch (error) {
      postMessage({ failed: String(error) });
    }
    return;
  }
  // (All that has arrived meanwhile comes before the timer. While one types, nothing is begun.)
  waiting = data.frame && data;
  clearTimeout(timer);
  timer = waiting && setTimeout(convert, data.typing ? 250 : 0);
};
