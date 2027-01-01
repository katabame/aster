#include "textlooker.h"

#include "grammar.h"
#include "utf8.h"

#include <filesystem>

namespace aster {

void TextLookerData::load(const ZenzOptions &options, const std::string &userDictionary,
                          const std::string &notation, const std::string &preferred) {
    const auto dir = pathFromUtf8(options.dictionaryPath).parent_path();
    if (options.dictionaryPath.empty() || !dictionary_.load(options.dictionaryPath) ||
        !connection_.load(toU8Path(dir / "mozc-connection.txt"), toU8Path(dir / "mozc-pos.txt"))) {
        error_ = "辞書のデータがありません";
        return;
    }
    lattice_.emplace(dictionary_, connection_);
    if (!lattice_->available()) {
        error_ = "辞書のデータが古い版です";
        return;
    }
    if (options.modelPath.empty() || !zenz_.load(options, &error_)) {
        error_ = error_.empty() ? "変換モデルがありません" : error_;
        return;
    }
    readings_.load(options.extrasPath);
    user_.load(userDictionary); // (there may be none)
    notation_.load(notation);
    notation_.prefer(preferred);
    data_ = ConversionData{&dictionary_, &readings_, &*lattice_, &user_, &connection_, &notation_};
}

TextLooker TextLookerData::looker() {
    TextLooker looker;
    looker.error = error_;
    if (!data_.dictionary) {
        return looker;
    }
    looker.look = [this](const std::u32string &sentence, const std::u32string &left) {
        ConversionRequest request;
        request.kind = RequestKind::Proofread;
        request.kana = sentence;
        for (char32_t &c : request.kana) { // (places are counted: nothing is taken out)
            c = c == U'，' ? U'、' : c == U'．' ? U'。' : c;
        }
        request.length = request.kana.size();
        request.condition.leftContext = toU8(left);
        request.useHistory = false;
        return ConversionWorker::proofread(zenz_, request, {}, data_);
    };
    looker.mixed = [this](const std::u32string &text) {
        return mixedOf(text, data_.notation,
                       {data_.dictionary, data_.connection, data_.readings, data_.user});
    };
    return looker;
}

} // namespace aster
