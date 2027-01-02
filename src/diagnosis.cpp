#include "diagnosis.h"

#include "chord.h"
#include "kanachords.h"
#include "gpustate.h"
#include "romaji.h"
#include "settingfields.h"
#include "languagemodel.h"
#include "translation.h"
#include "update.h"
#include "utf8.h"
#include "zenz.h"

#include <algorithm>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string_view>
#include <tuple>
#include <utility>

namespace aster {

namespace {

namespace fs = std::filesystem;
using Kind = Finding::Kind;

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c + 32) : c; });
    return text;
}

std::string sizeOf(std::uintmax_t bytes) {
    return bytes >= 1'000'000 ? std::to_string((bytes + 500'000) / 1'000'000) + " MB"
           : bytes >= 1'000   ? std::to_string((bytes + 500) / 1'000) + " KB"
                              : std::to_string(bytes) + " バイト";
}

std::string fileName(const std::string &path) {
    const std::u8string name = pathFromUtf8(path).filename().u8string();
    return {name.begin(), name.end()};
}

// 0: it is not there, or empty.
std::uintmax_t sizeAt(const std::string &path) {
    std::error_code ec;
    const auto size = path.empty() ? 0 : fs::file_size(pathFromUtf8(path), ec);
    return ec ? 0 : size;
}

bool isOn(const Installed &what, const char *key) {
    const std::string value = lower(what.setting(key));
    const SettingField *field = settingField(key);
    return (value.empty() && field ? std::string(field->fallback) : value) == "true";
}

// Whether the user's file can be read, and written.
Finding ownFile(const std::string &name, const std::string &path) {
    std::error_code ec;
    if (!fs::exists(pathFromUtf8(path), ec)) {
        return {Kind::Good, name, "まだありません（使い始めると作ります）", {}};
    }
    if (!std::ifstream(pathFromUtf8(path), std::ios::binary)) {
        return {Kind::Bad, name, "読み込めません", "ファイルの権限を確かめてください。"};
    }
    if (!std::ofstream(pathFromUtf8(path), std::ios::binary | std::ios::app)) {
        return {Kind::Bad, name, "書き込めません", "ファイルの権限を確かめてください。"};
    }
    return {Kind::Good, name, "読み書きできます", {}};
}

} // namespace

std::vector<Finding> diagnose(const Installed &what) {
    std::vector<Finding> out;
#if defined(__x86_64__) && !defined(_WIN32) // (the window for Windows asks Windows)
    if (!__builtin_cpu_supports("avx2")) {
        out.push_back({Kind::Notice, "CPU", "AVX2 の命令がありません",
                       "変換モデルは使えないので、単語辞書だけで変換します。"});
    }
#endif
    // What converts.
    const std::string named = what.setting("ModelPath");
    std::string model = named;
    for (const char *name : kModelFileNames) {
        model = model.empty() ? what.data(name) : model;
    }
    constexpr std::uintmax_t kSmallest = 1'000'000; // (the page of an error, say)
    if (const auto size = sizeAt(model); size >= kSmallest) {
        out.push_back({Kind::Good, "変換モデル", (named.empty() ? fileName(model) : "設定で選んだファイル") + "（" + sizeOf(size) + "）", {}});
    } else {
        out.push_back({Kind::Bad, "変換モデル", size > 0 ? "ファイルが壊れています" : "ありません",
                       named.empty() ? what.fetch
                                     : "設定の「" + settingLabel("ModelPath") + "」を確かめてください。"});
    }
    const std::string dictionary = what.setting("DictionaryPath");
    for (const auto &[file, name, needed] :
         {std::tuple("dictionary.tsv", "単語辞書", true),
          std::tuple("mozc-connection.txt", "単語のつながり", true),
          std::tuple("mozc-pos.txt", "品詞の名前", true), std::tuple("english.txt", "英単語", true),
          std::tuple("meanings.tsv", "意味", true), std::tuple("mozc-extras.tsv", "記号と絵文字", true),
          std::tuple("names.tsv", "固有名詞", false)}) {
        const bool own = std::string_view(file) == "dictionary.tsv" && !dictionary.empty();
        const auto size = sizeAt(own ? dictionary : what.data(file));
        if (size > 0) {
            out.push_back({Kind::Good, name, sizeOf(size), {}});
        } else if (needed) {
            out.push_back({Kind::Bad, name, "ありません",
                           std::string_view(file) == "mozc-extras.tsv" ? "Aster を入れ直してください。"
                                                                       : what.fetch});
        } else if (isOn(what, "EnableNames")) {
            out.push_back({Kind::Notice, name, "ありません（なくても変換できます）", what.fetch});
        }
    }
    for (const TranslatorModel &model : kTranslatorModels) {
        if (const auto size = sizeAt(what.data(model.file)); size > 0) {
            const bool whole = size >= kSmallest;
            out.push_back({whole ? Kind::Good : Kind::Bad, std::string("翻訳のモデル（") + model.name + "）",
                           whole ? sizeOf(size) : "ファイルが壊れています",
                           whole ? "" : "取得し直してください。"});
        }
    }
    if (const auto size = sizeAt(what.data(kLanguageModelFile)); size > 0 || isOn(what, "UseLanguageModel")) {
        const bool whole = size >= kSmallest;
        out.push_back({whole ? Kind::Good : Kind::Bad, "言語モデル",
                       whole      ? sizeOf(size)
                       : size > 0 ? "ファイルが壊れています"
                                  : "使う設定ですが、まだ取得していません",
                       whole ? "" : "設定画面で取得してください。"});
    }
    if (isOn(what, "UseGpu")) {
        const GpuState state = readGpuState(what.gpuState);
        out.push_back({state.kind == GpuState::Kind::Cpu ? Kind::Notice : Kind::Good, "GPU",
                       gpuStateText(state), {}});
    }
    // The user's own.
    for (const char *key : {"RomajiTable", "ChordTable", "KanaLayout"}) {
        const std::string table = what.setting(key);
        if (table.empty()) {
            continue;
        }
        const std::string path = what.table(key, table);
        const std::string_view name = key;
        const bool loads = name == "RomajiTable"  ? RomajiTable::load(path) != nullptr
                           : name == "ChordTable" ? ChordTable::load(path) != nullptr
                                                  : KanaLayout::load(path) != nullptr;
        out.push_back({loads ? Kind::Good : Kind::Bad, settingLabel(key),
                       loads ? "読み込めます" : "読み込めません",
                       loads ? "" : "「入力」のページで選び直してください。"});
    }
    out.push_back(ownFile("ユーザー辞書", what.userDictionary));
    out.push_back(ownFile("学習した候補", what.history));
    if (const std::string folder = what.setting("SyncFolder"); !folder.empty()) {
        std::error_code ec;
        const std::string path =
            folder.starts_with("~/") ? what.home + folder.substr(1) : folder;
        const bool there = fs::is_directory(pathFromUtf8(path), ec);
        out.push_back({there ? Kind::Good : Kind::Notice, "共有するフォルダー",
                       there ? "あります" : "見つかりません",
                       there ? "" : "同期するソフトが動いているか、設定のフォルダーを確かめてください。"});
    }
    for (const SettingField &field : settingFields()) {
        const std::string value = what.setting(field.key);
        if (const std::string problem = value.empty() ? "" : settingProblem(field, value);
            !problem.empty()) {
            out.push_back({Kind::Notice, "設定 " + std::string(field.key), "値に誤りがあります",
                           "「" + std::string(aster::nameOf(field.page)) + "」のページで直してください。"});
        }
    }
    return out;
}

std::string summaryOf(const std::vector<Finding> &findings) {
    const auto count = std::count_if(findings.begin(), findings.end(),
                                     [](const Finding &f) { return f.kind != Kind::Good; });
    return count == 0 ? "問題は見つかりませんでした。"
                      : "直したほうがよいことが " + std::to_string(count) + " 件あります。";
}

std::string reportOf(const std::vector<Finding> &findings, const Installed &what) {
    std::string out = std::string("Aster ") + update::currentVersion() + "\n" + what.system + "\n\n";
    // (What is wrong comes first.)
    for (const bool good : {false, true}) {
        for (const Finding &f : findings) {
            if ((f.kind == Kind::Good) != good) {
                continue;
            }
            out += std::string(f.kind == Kind::Good     ? "[ OK ] "
                               : f.kind == Kind::Notice ? "[注意] "
                                                        : "[問題] ") +
                   f.name + ": " + f.state + "\n";
            if (!f.remedy.empty()) {
                out += "       → " + f.remedy + "\n";
            }
        }
    }
    std::string changed;
    for (const SettingField &field : settingFields()) {
        const std::string value = what.setting(field.key);
        if (value.empty() || lower(value) == lower(field.fallback)) {
            continue;
        }
        const bool told = field.kind == SettingKind::Check || field.kind == SettingKind::Number ||
                          field.kind == SettingKind::Choice || field.kind == SettingKind::KanaInput ||
                          field.kind == SettingKind::ColorScheme;
        changed += std::string("  ") + field.key + (told ? " = " + value : "（値は省略）") + "\n";
    }
    out += "\n既定から変えた設定:" + (changed.empty() ? std::string(" なし\n") : "\n" + changed);
    if (!what.home.empty()) {
        for (size_t at = 0; (at = out.find(what.home, at)) != std::string::npos;) {
            out.replace(at++, what.home.size(), "~");
        }
    }
    return out;
}

} // namespace aster
