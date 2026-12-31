#pragma once

// What there is to do before llama.cpp runs a model (zenz.cpp).

namespace aster {

// What the llama.cpp in here is compiled for and the processor does not have. (Used without it,
// that would take the application or Fcitx down.) Null: it has all.
const char *missingInProcessor();

// Has llama.cpp look for what it can run on, the first time. `gpu`: it may be a GPU.
void readyLlama(bool gpu);

} // namespace aster
