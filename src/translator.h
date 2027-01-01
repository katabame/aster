#pragma once

// From Japanese to English, or back, with a small model that is made for that (CAT-Translate by
// CyberAgent), or between more languages (PLaMo 3 Translate by Preferred Networks), on this
// computer. It takes several hundred MB of memory, so it is in a program of
// its own for as long as it is used (translation.h).

#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

struct llama_model;
struct llama_context;
struct llama_vocab;

namespace aster {

class Translator {
public:
    Translator() = default;
    ~Translator();
    Translator(const Translator &) = delete;
    Translator &operator=(const Translator &) = delete;

    // threads: 0: half of the CPUs (up to 16), fewer while others use them.
    bool load(const std::string &path, int threads, std::string *error = nullptr);

    // Into English, or a text without any Japanese into Japanese, or into the language of this
    // code (kLanguages), if the model knows others. Line by line, those that are nothing to
    // translate as they are. nullopt: it did not come to an end, or was stopped (`cancelled` is
    // looked at after every word).
    std::optional<std::string> translate(const std::string &text,
                                         const std::function<bool()> &cancelled = {},
                                         const std::string &language = {});

    // The text in the pieces that the model knows, as the tokenizer it was trained with has them.
    // (llama.cpp takes the file of CAT-Translate for one of another kind, and cuts three of four
    // texts wrongly.)
    std::vector<int> tokenize(std::string_view text) const;

private:
    enum class Kind { Cat, Plamo };
    std::optional<std::string> translatePart(const std::string &text, const std::string &language,
                                             const std::function<bool()> &cancelled);
    std::vector<int> prompt(const std::string &text, const std::string &language) const;
    std::vector<int> tokenizePlamo(std::string_view text) const;

    struct Hash {
        using is_transparent = void;
        size_t operator()(std::string_view text) const { return std::hash<std::string_view>()(text); }
    };
    struct Piece {
        int id = -1;
        float score = 0.0f;
    };
    std::unordered_map<std::string, Piece, Hash, std::equal_to<>> pieces_;
    std::vector<int> bytes_;  // of what is in no piece
    size_t longest_ = 0;      // piece, in bytes
    float unknown_ = 0.0f;    // the score of what is in none
    Kind kind_ = Kind::Cat;
    int user_ = -1, assistant_ = -1, end_ = -1; // what marks the turns
    int begin_ = -1, tag_ = -1, key_ = -1, value_ = -1, message_ = -1; // the same of PLaMo

    llama_model *model_ = nullptr;
    llama_context *context_ = nullptr;
    const llama_vocab *vocab_ = nullptr;
    int cpus_ = 1, threads_ = 1;
    bool fixedThreads_ = false;
};

// What the program does that translates (translation.h): with this model it answers texts until
// there are no more.
int runTranslator(const std::string &path, int threads);

// A text in parts that are translated one after the other: its lines, and of a long one so many
// sentences as the model can keep in mind. Those that are to stay as they are, too.
struct TextPart {
    std::string text;
    bool translated = false; // (to be)
    bool operator==(const TextPart &) const = default;
};
// (`language`: what it is to be put into, as for translate.)
std::vector<TextPart> partsToTranslate(const std::string &text, std::string_view language = {});

// What the model wrote for a part, as one types it: ' and " for the ones that lean, no quotation
// marks around all of it that were not there.
std::string typedJapanese(std::string_view answer, std::string_view original);
std::string typedEnglish(std::string_view answer, std::string_view original);

} // namespace aster
