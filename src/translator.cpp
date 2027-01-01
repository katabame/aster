#include "translator.h"

#include "assistant.h"
#include "cpushare.h"
#include "letters.h"
#include "llamacpu.h"
#include "translation.h"
#include "utf8.h"

#include <llama.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <limits>

namespace aster {

namespace {

constexpr const char *kToEnglishAsked = "Translate the following Japanese text into English.\n\n";
constexpr const char *kToJapaneseAsked = "Translate the following English text into Japanese.\n\n";
constexpr const char *kSpace = "\xE2\x96\x81"; // ▁, as the model has a space
constexpr int kContext = 1024;     // tokens: the text and what is made of it
constexpr size_t kLongPart = 200;  // characters
constexpr size_t kLongEnglish = 500;

size_t lengthAt(std::string_view text, size_t at) {
    const auto lead = static_cast<unsigned char>(text[at]);
    const size_t length = lead < 0x80 ? 1 : lead < 0xE0 ? 2 : lead < 0xF0 ? 3 : 4;
    return std::min(length, text.size() - at);
}

bool endsSentence(char32_t c) {
    return c == U'。' || c == U'！' || c == U'？' || c == U'．' || c == U'!' || c == U'?';
}

// Whether a sentence of English ends with text[i], before a space (3.5 and e.g. have none).
bool endsEnglish(std::u32string_view text, size_t i) {
    return (text[i] == U'.' || text[i] == U'!' || text[i] == U'?') && i + 1 < text.size() &&
           text[i + 1] == U' ' && i + 2 < text.size() && text[i + 2] >= U'A' && text[i + 2] <= U'Z';
}

bool isSpace(char32_t c) { return c == U' ' || c == U'　' || c == U'\t'; }

} // namespace

std::vector<TextPart> partsToTranslate(const std::string &text, std::string_view language) {
    std::vector<TextPart> parts;
    auto add = [&parts](std::u32string_view piece, bool translated) {
        if (piece.empty()) {
            return;
        }
        if (!translated && !parts.empty() && !parts.back().translated) {
            parts.back().text += toU8(piece);
        } else {
            parts.push_back({toU8(piece), translated});
        }
    };
    const std::u32string chars = toU32(text);
    const std::u32string_view all = chars;
    const bool english = std::none_of(chars.begin(), chars.end(), isJapaneseLetter); // (or the like)
    const size_t longest = english ? kLongEnglish : kLongPart;
    // (From Japanese into English, a line that is in Latin letters stays; into any other language
    // it may be a line to translate as well.)
    const bool letters = english || (!language.empty() && language != "en");
    // What sentences have between them there.
    const bool spaces = language.empty() ? !english : !language.starts_with("zh") && language != "ja" && language != "th";
    for (size_t begin = 0; begin < all.size();) {
        const size_t end = std::min(all.find_first_of(U"\r\n", begin), all.size());
        std::u32string_view line = all.substr(begin, end - begin);
        begin = std::min(all.find_first_not_of(U"\r\n", end), all.size());
        const std::u32string_view ending = all.substr(end, begin - end);
        if (!std::any_of(line.begin(), line.end(), letters ? isAnyLetter : isJapaneseLetter)) {
            add(line, false);
            add(ending, false);
            continue;
        }
        // (Spaces before it and marks of a list stay as they are.)
        size_t first = 0;
        while (first < line.size() && (isSpace(line[first]) || line[first] == U'・' || line[first] == U'-' ||
                                       line[first] == U'*' || line[first] == U'>' || line[first] == U'#')) {
            ++first;
        }
        add(line.substr(0, first), false);
        line.remove_prefix(first);
        size_t last = line.size();
        while (last > 0 && isSpace(line[last - 1])) {
            --last;
        }
        const std::u32string_view after = line.substr(last);
        line = line.substr(0, last);
        bool again = false;
        while (!line.empty()) {
            size_t cut = line.size();
            if (cut > longest) {
                // After the last sentence that ends early enough, or else the first one.
                size_t good = 0;
                for (size_t i = 0; i + 1 < line.size() && (i < longest || good == 0); ++i) {
                    if (english ? endsEnglish(line, i) : endsSentence(line[i]) && !endsSentence(line[i + 1]) && line[i + 1] != U'」' &&
                        line[i + 1] != U'）' && line[i + 1] != U'』') {
                        good = i + 1;
                    }
                }
                cut = good == 0 ? line.size() : good;
            }
            while (again && cut > 1 && line.starts_with(U' ')) {
                line.remove_prefix(1);
                --cut;
            }
            if (again && spaces) { // (Japanese has none)
                add(U" ", false);
            }
            add(line.substr(0, cut), true);
            line.remove_prefix(cut);
            again = true;
        }
        add(after, false);
        add(ending, false);
    }
    return parts;
}

std::string typedEnglish(std::string_view answer, std::string_view original) {
    std::u32string text;
    for (const char32_t c : toU32(tidyAnswer(answer, original))) {
        text += c == U'‘' || c == U'’'                     ? U'\''
                : c == U'“' || c == U'”'                   ? U'"'
                : c == U'\u2010' || c == U'\u2011'         ? U'-'
                : c == U'\u00A0' || c == U'\u202F'         ? U' '
                                                           : c;
    }
    // Between sentences, one space.
    std::u32string line;
    for (size_t i = 0; i < text.size();) {
        const size_t end = std::min(text.find_first_not_of(U" \r\n", i), text.size());
        const std::u32string_view spaces = std::u32string_view(text).substr(i, end - i);
        line += spaces.find_first_of(U"\r\n") != std::u32string_view::npos ? std::u32string(U" ")
                                                                          : std::u32string(spaces);
        i = std::min(text.find_first_of(U" \r\n", end), text.size());
        line += text.substr(end, i - end);
    }
    // It likes to quote what is said in a chat.
    const bool quotes = toU32(original).find_first_of(U"\"「『“”") != std::u32string::npos;
    if (!quotes && line.starts_with(U'"')) {
        std::erase(line, U'"');
    }
    return toU8(line);
}

std::string typedJapanese(std::string_view answer, std::string_view original) {
    std::u32string text = toU32(tidyAnswer(answer, original));
    std::u32string line;
    const bool code = original.find('`') != std::string_view::npos;
    for (const char32_t c : text) {
        // (Its sentences go together, and it marks code where nobody did.)
        const bool after = !line.empty() && (endsSentence(line.back()) || line.back() == U'、');
        if (c != U'\n' && c != U'\r' && !(c == U' ' && after) && (code || c != U'`')) {
            line += c;
        }
    }
    text = std::move(line);
    // (It ends as the original does: a heading has no 。)
    const std::u32string before = toU32(original);
    const auto last = before.find_last_not_of(U" ");
    if (text.ends_with(U'。') && last != std::u32string::npos &&
        std::u32string_view(U".!?").find(before[last]) == std::u32string_view::npos) {
        text.pop_back();
    }
    return toU8(text);
}

Translator::~Translator() {
    if (context_) {
        llama_free(context_);
    }
    if (model_) {
        llama_model_free(model_);
    }
}

bool Translator::load(const std::string &path, int threads, std::string *error) {
    auto fails = [error](const std::string &why) {
        if (error) {
            *error = why;
        }
        return false;
    };
    if (const char *needed = missingInProcessor()) {
        return fails(std::string("this processor is too old for the model (it needs ") + needed + ")");
    }
    readyLlama(false);
    auto options = llama_model_default_params();
    options.n_gpu_layers = 0;
    // (PLaMo 3 came after this llama.cpp: its pieces are found as those of PLaMo 2, but for what
    // tokenizePlamo does before.)
    llama_model_kv_override known[2] = {};
    if (aster::knowsLanguages(path)) {
        known[0].tag = LLAMA_KV_OVERRIDE_TYPE_STR;
        std::snprintf(known[0].key, sizeof(known[0].key), "tokenizer.ggml.model");
        std::snprintf(known[0].val_str, sizeof(known[0].val_str), "plamo2");
        options.kv_overrides = known;
    }
    model_ = llama_model_load_from_file(path.c_str(), options);
    if (!model_) {
        return fails("failed to load model: " + path);
    }
    vocab_ = llama_model_get_vocab(model_);
    const int count = llama_vocab_n_tokens(vocab_);
    bytes_.assign(256, -1);
    pieces_.reserve(static_cast<size_t>(count));
    float least = 0.0f;
    for (int id = 0; id < count; ++id) {
        const std::string_view piece = llama_vocab_get_text(vocab_, id);
        const auto kind = llama_vocab_get_attr(vocab_, id);
        if (unsigned byte = 0; piece.size() == 6 && std::sscanf(piece.data(), "<0x%2X>", &byte) == 1) {
            bytes_[byte & 0xFF] = id;
        } else if ((kind & (LLAMA_TOKEN_ATTR_CONTROL | LLAMA_TOKEN_ATTR_UNKNOWN |
                            LLAMA_TOKEN_ATTR_USER_DEFINED)) != 0) {
            for (const auto &[name, at] :
                 {std::pair{"<|user|>", &user_}, {"<|assistant|>", &assistant_}, {"</s>", &end_},
                  {"<|plamo:bos|>", &begin_}, {"<|plamo:tag|>", &tag_}, {"<|plamo:key|>", &key_},
                  {"<|plamo:val|>", &value_}, {"<|plamo:msg|>", &message_}}) {
                *at = piece == name ? id : *at;
            }
        } else if (!piece.empty()) {
            const float score = llama_vocab_get_score(vocab_, id);
            least = std::min(least, score);
            longest_ = std::max(longest_, piece.size());
            pieces_.try_emplace(std::string(piece), Piece{id, score});
        }
    }
    unknown_ = least - 10.0f; // (as SentencePiece has it)
    kind_ = tag_ >= 0 ? Kind::Plamo : Kind::Cat;
    if ((kind_ == Kind::Cat ? user_ < 0 || assistant_ < 0 || end_ < 0
                            : begin_ < 0 || key_ < 0 || value_ < 0 || message_ < 0) ||
        std::find(bytes_.begin(), bytes_.end(), -1) != bytes_.end()) {
        return fails("not a model for this: " + path);
    }
    cpus_ = cpuCount();
    fixedThreads_ = threads > 0;
    threads_ = fixedThreads_ ? threads : std::clamp(cpus_ / 2, 1, 16);
    auto context = llama_context_default_params();
    context.n_ctx = context.n_batch = context.n_ubatch = kContext;
    context.n_seq_max = 1;
    context.n_threads = context.n_threads_batch = threads_;
    context.no_perf = true;
    context_ = llama_init_from_model(model_, context);
    return context_ ? true : fails("failed to create llama context");
}

// (Four times the same character, and two spaces, are in no piece with what is beside them.)
std::vector<int> Translator::tokenizePlamo(std::string_view text) const {
    std::vector<int> tokens;
    auto add = [&](std::string_view piece) {
        if (piece.empty()) {
            return;
        }
        std::vector<llama_token> found(piece.size() + 1);
        const int count = llama_tokenize(vocab_, piece.data(), static_cast<int32_t>(piece.size()), found.data(),
                                         static_cast<int32_t>(found.size()), false, false);
        tokens.insert(tokens.end(), found.begin(), found.begin() + std::max(count, 0));
    };
    size_t begin = 0;
    for (size_t i = 0; i < text.size();) {
        const std::string_view one = text.substr(i, lengthAt(text, i));
        size_t end = i + one.size(), times = 1;
        for (; text.substr(end, one.size()) == one; end += one.size()) {
            ++times;
        }
        if ((times >= 4 && one != "\n") || (times >= 2 && one == " ")) {
            add(text.substr(begin, i - begin));
            add(text.substr(i, end - i));
            begin = end;
        }
        i = end;
    }
    add(text.substr(begin));
    return tokens;
}

std::vector<int> Translator::tokenize(std::string_view given) const {
    if (kind_ == Kind::Plamo) {
        return tokenizePlamo(given);
    }
    std::string text;
    for (const char c : given) {
        text += c == ' ' ? std::string(kSpace) : std::string(1, c);
    }
    // The way with the best sum of scores (Unigram).
    struct Best {
        float score = -std::numeric_limits<float>::infinity();
        size_t from = 0;
        int id = -1; // (-1: in no piece)
    };
    std::vector<Best> best(text.size() + 1);
    best[0].score = 0.0f;
    for (size_t i = 0; i < text.size(); i += lengthAt(text, i)) {
        const size_t one = lengthAt(text, i);
        bool known = false;
        for (size_t end = i + one; end <= std::min(text.size(), i + longest_);
             end += end < text.size() ? lengthAt(text, end) : 1) {
            const auto piece = pieces_.find(std::string_view(text).substr(i, end - i));
            if (piece == pieces_.end()) {
                continue;
            }
            known = known || end == i + one;
            if (const float score = best[i].score + piece->second.score; score > best[end].score) {
                best[end] = {score, i, piece->second.id};
            }
        }
        if (const float score = best[i].score + unknown_; !known && score > best[i + one].score) {
            best[i + one] = {score, i, -1};
        }
    }
    std::vector<int> tokens;
    for (size_t end = text.size(); end > 0; end = best[end].from) {
        if (best[end].id >= 0) {
            tokens.push_back(best[end].id);
            continue;
        }
        for (size_t i = end; i > best[end].from; --i) {
            tokens.push_back(bytes_[static_cast<unsigned char>(text[i - 1])]);
        }
    }
    std::reverse(tokens.begin(), tokens.end());
    return tokens;
}

std::optional<std::string> Translator::translate(const std::string &text,
                                                 const std::function<bool()> &cancelled,
                                                 const std::string &asked) {
    std::string out;
    const std::u32string chars = toU32(text);
    const bool japanese = std::any_of(chars.begin(), chars.end(), isJapaneseLetter);
    const std::string language = kind_ == Kind::Plamo && !asked.empty() ? asked : japanese ? "en" : "ja";
    for (const TextPart &part : partsToTranslate(text, language)) {
        if (!part.translated) {
            out += part.text;
            continue;
        }
        const auto written = translatePart(part.text, language, cancelled);
        if (!written || written->empty()) {
            return std::nullopt;
        }
        out += *written;
    }
    return out;
}

int runTranslator(const std::string &path, int threads) {
    Translator translator;
    std::string error;
    const bool loaded = translator.load(path, threads, &error);
    if (!loaded) {
        std::fprintf(stderr, "%s\n", error.c_str());
    }
    while (const auto text = nextToTranslate()) {
        if (!loaded) {
            answerTranslation(false, missingInProcessor()
                                         ? "このパソコンの CPU では、翻訳のモデルを使えません"
                                         : "翻訳のモデルを読み込めません。取得し直してください");
            return 1;
        }
        const auto written = translator.translate(text->text, {}, text->language);
        if (!answerTranslation(written.has_value(), written.value_or("うまく訳せませんでした"))) {
            break;
        }
    }
    return 0;
}

// What the model is given, as it was taught to be asked.
std::vector<int> Translator::prompt(const std::string &text, const std::string &language) const {
    std::vector<int> tokens;
    auto add = [&](std::string_view piece) {
        const std::vector<int> more = tokenize(piece);
        tokens.insert(tokens.end(), more.begin(), more.end());
    };
    if (kind_ == Kind::Cat) {
        tokens.push_back(user_);
        add((language == "ja" ? kToJapaneseAsked : kToEnglishAsked) + text);
        tokens.push_back(end_);
        tokens.push_back(assistant_);
        return tokens;
    }
    tokens = {begin_, tag_};
    add("dataset");
    tokens.push_back(message_);
    add("translation");
    tokens.push_back(tag_);
    add("input");
    tokens.push_back(message_);
    add(text);
    tokens.push_back(tag_);
    add("output");
    tokens.push_back(key_);
    add("lang");
    tokens.push_back(value_);
    add(language);
    tokens.push_back(message_);
    return tokens;
}

std::optional<std::string> Translator::translatePart(const std::string &text, const std::string &language,
                                                     const std::function<bool()> &cancelled) {
    std::vector<int> tokens = prompt(text, language);
    const size_t asked = tokens.size();
    // (One that goes round in circles is to end some time.)
    const size_t most = std::min<size_t>(3 * asked + 32, kContext);
    if (2 * asked > kContext) {
        return std::nullopt;
    }
    llama_memory_clear(llama_get_memory(context_), false);
    std::string out;
    size_t read = 0;
    for (size_t written = 0; written < most && read + tokens.size() <= kContext; ++written) {
        if (cancelled && cancelled()) {
            return std::nullopt;
        }
        if (!fixedThreads_) {
            const int threads = threadsBeside(othersRunning(), cpus_, threads_);
            llama_set_n_threads(context_, threads, threads);
        }
        if (llama_decode(context_, llama_batch_get_one(tokens.data(), static_cast<int32_t>(tokens.size()))) != 0) {
            return std::nullopt;
        }
        read += tokens.size();
        const float *scores = llama_get_logits_ith(context_, -1);
        const int next = static_cast<int>(
            std::max_element(scores, scores + llama_vocab_n_tokens(vocab_)) - scores);
        if (next == end_ || next == tag_ || next == begin_ || llama_vocab_is_eog(vocab_, next)) {
            return language == "ja"   ? typedJapanese(out, text)
                   : language == "en" ? typedEnglish(out, text)
                                      : tidyAnswer(out, text);
        }
        if (const auto byte = std::find(bytes_.begin(), bytes_.end(), next); byte != bytes_.end()) {
            out += static_cast<char>(byte - bytes_.begin());
        } else if ((llama_vocab_get_attr(vocab_, next) & LLAMA_TOKEN_ATTR_CONTROL) == 0) {
            out += llama_vocab_get_text(vocab_, next);
            for (size_t at = 0; (at = out.find(kSpace, at)) != std::string::npos;) {
                out.replace(at, 3, " ");
            }
        }
        tokens = {next};
    }
    return std::nullopt;
}

} // namespace aster
