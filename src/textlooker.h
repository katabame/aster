#pragma once

#include "filecheck.h"
#include "worker.h"

#include <string>

namespace aster {

// All that looking over texts needs, for programs that do nothing else: the one for files
// (aster-cli --proofread) and the server for editors (lsp.h).
class TextLookerData {
public:
    // What is in `options` (the model, the dictionaries), the user's words, and the words that
    // are written in two ways, with those `preferred` (notation.h).
    void load(const ZenzOptions &options, const std::string &userDictionary,
              const std::string &notation, const std::string &preferred);
    // It uses what is in here, which has to stay.
    TextLooker looker();

private:
    std::string error_;
    Zenz zenz_;
    Dictionary dictionary_;
    Connection connection_;
    std::optional<LatticeConverter> lattice_;
    KanjiReadings readings_;
    UserDictionary user_;
    Notation notation_;
    ConversionData data_;
};

} // namespace aster
