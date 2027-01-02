// Unit tests: conversion and what it goes by.
#include "tests.h"

#include <cstdio>

// A wrong consonant that is deleted: the one before it takes the keys that
// follow again.
void deletedLetterTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    auto type = [](const std::string &keys, const aster::SessionConfig &config) {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        for (const char c : keys) { // (<: BackSpace, ^: to the left)
            session.processKey(c == '<'   ? Key::special(S::BackSpace)
                               : c == '^' ? Key::special(S::Left)
                                          : Key::character(static_cast<unsigned char>(c)));
        }
        return host.view.preeditText();
    };
    aster::SessionConfig config;
    config.enablePrediction = false;
    for (const auto &[keys, want] :
         {std::pair("kz<a", "か"), std::pair("gt<akkou", "がっこう"), std::pair("kyb<ou", "きょう"),
          std::pair("shs<a", "しゃ"), std::pair("kanb<", "かん"), std::pair("kanb<a", "かんあ"),
          std::pair("tt<a", "っあ"), std::pair("kitt<<e", "きえ"), std::pair("akz<^i", "あいk"),
          std::pair("gitb<hub", "ぎてゅb"),
          // English words stay as they are.
          std::pair("HTML<l", "HTMl"), std::pair("Gitx<hub", "Github")}) {
        expect(std::string("deleted-") + keys, type(keys, config), want);
    }
    config.romajiTable = aster::RomajiTable::parse("kq\tかい\n");
    expect("deleted-table", type("kz<q", config), "かい");
}

void evaluationTests() {
    std::istringstream in("# comment\n"
                          "expect\t前。\tさんびゃくえん\t３００円\t三百円\n"
                          "expect:2\t\tはし\t橋\r\n"
                          "match\t\tでびあん\tデビアン.*\n"
                          "not-match\t\tなか\t.*田中.*\n");
    std::vector<aster::EvalItem> items;
    expect("eval-read", aster::readEvalItems(in, items) ? std::to_string(items.size()) : "ng", "4");
    if (items.size() != 4) {
        return;
    }
    expect("eval-context", items[0].leftContext, "前。");
    auto show = [](const aster::EvalOutcome &o) {
        return std::string(o.correct ? "exact " : "") + (o.correctFolded ? "folded " : "") +
               (o.found ? "found " : "") + std::to_string(o.errors) + "/" + std::to_string(o.length);
    };
    expect("eval-exact", show(aster::evaluate(items[0], {"三百円"})), "exact folded found 0/3");
    expect("eval-width", show(aster::evaluate(items[0], {"300円"})), "folded found 0/4");
    expect("eval-low", show(aster::evaluate(items[0], {"三百園", "三百円"})), "found 1/3");
    expect("eval-none", show(aster::evaluate(items[0], {})), "3/3");
    expect("eval-within", show(aster::evaluate(items[1], {"箸", "橋"})), "exact folded found 1/1");
    expect("eval-not-within", show(aster::evaluate(items[1], {"箸", "端", "橋"})), "found 1/1");
    expect("eval-match", show(aster::evaluate(items[2], {"デビアンを"})), "exact folded 0/0");
    expect("eval-match-no", show(aster::evaluate(items[2], {"でびあん"})), "0/0");
    expect("eval-not-match", show(aster::evaluate(items[3], {"中"})), "exact folded 0/0");
    expect("eval-not-match-no", show(aster::evaluate(items[3], {"田中"})), "0/0");
    size_t line = 0;
    std::istringstream bad("expect\t\tはし\t橋\nexpect:x\t\tはし\t橋\n");
    expect("eval-bad-line", aster::readEvalItems(bad, items, &line) ? "ok" : std::to_string(line), "2");
}

// With the model of $ASTER_MODEL (as in CI), if there is one.
void gpuStateTests() {
    using aster::GpuState;
    const std::string path =
        (std::filesystem::temp_directory_path() / "aster-gpu-state-test.txt").string();
    std::filesystem::remove(path);
    auto show = [&] {
        const GpuState s = aster::readGpuState(path);
        return std::to_string(static_cast<int>(s.kind)) + s.detail + (s.unsafe() ? "!" : "");
    };
    expect("gpu-state-none", show(), "0");
    for (const auto &[state, want] : std::vector<std::pair<GpuState, std::string>>{
             {{GpuState::Kind::Trying, {}}, "1!"},
             {{GpuState::Kind::Gpu, "AMD Radeon (TM) 8060S"}, "2AMD Radeon (TM) 8060S"},
             {{GpuState::Kind::Cpu, aster::kGpuCrashed}, "3crashed!"},
             {{GpuState::Kind::Cpu, aster::kGpuNotFound}, "3no-device"},
             {{}, "0"}}) {
        expect("gpu-state-write", aster::writeGpuState(path, state) ? "y" : "n", "y");
        expect("gpu-state", show(), want);
    }
    expect("gpu-state-text", aster::gpuStateText({GpuState::Kind::Cpu, aster::kGpuNotFound}),
           "CPU で動いています。Vulkan で使える GPU が見つかりません。");
    std::ofstream(path, std::ios::binary) << "something else\n";
    expect("gpu-state-other", show(), "0");
    std::filesystem::remove(path);
    expect("gpu-state-unwritable",
           aster::writeGpuState(path + ".none/x", {GpuState::Kind::Trying, {}}) ? "y" : "n", "n");
}

void modelTests() {
    const char *path = std::getenv("ASTER_MODEL");
    if (!path || !*path) {
        std::cout << "no ASTER_MODEL: the model is not tested\n";
        return;
    }
    aster::ZenzOptions options;
    options.modelPath = path;
    aster::Zenz zenz;
    std::string error;
    expect("model-load", zenz.load(options, &error) ? "ok" : error, "ok");
    // A BOS token on the prompt, which zenz was not trained with, makes this
    // 宿代を忘れた or worse.
    const auto found = zenz.convert("しゅくだいをわすれた", {}, 3);
    expect("model-convert", found.empty() ? "" : found.front().text, "宿題を忘れた");
    const auto scores = zenz.score("しゅくだいをわすれた", {}, {"宿題を忘れた", "宿代を忘れた"});
    {
        // Where a kana was left out, the next one is odd, and the model knows the one meant.
        const std::string typed = "ありがとうござます";
        const auto places = zenz.typedPlaces({}, typed, 4);
        expect("model-places", std::to_string(places.size()), "10");
        size_t oddest = 0;
        for (size_t i = 1; i + 1 < places.size(); ++i) {
            oddest = places[i].logProb < places[oddest].logProb || oddest == 0 ? i : oddest;
        }
        expect("model-places-odd", std::to_string(oddest), "7");
        expect("model-places-meant",
               places.size() > 7 && places[7].others.size() == 4
                   ? aster::toU8(std::u32string(1, places[7].others[0].first))
                   : "",
               "い");
    }
    {
        // The first choice alone, typed kana by kana: what was written for the kana before changes
        // nothing, wherever it goes on or is another sentence.
        aster::Zenz typed;
        typed.load(options);
        const std::u32string all = U"きょうはいいてんきなのでさんぽにいきます";
        auto one = [](const std::vector<aster::ZenzCandidate> &found) {
            return std::to_string(found.size()) + (found.empty() ? "" : found.front().text);
        };
        std::string last;
        for (size_t n = 2; n <= all.size(); ++n) {
            last = one(typed.convertQuickly(aster::toU8(all.substr(0, n)), {}));
            expect("model-quick-one " + std::to_string(n), last.substr(0, 1), "1");
        }
        expect("model-quick", last, "1今日はいい天気なので散歩に行きます");
        expect("model-quick-again", one(typed.convertQuickly(aster::toU8(all), {})), last);
        expect("model-quick-shorter", one(typed.convertQuickly("きょうはいいてんき", {})), "1今日はいい天気");
        expect("model-quick-other", one(typed.convertQuickly("しゅくだいをわすれた", {})), "1宿題を忘れた");
        expect("model-quick-stopped", one(typed.convertQuickly("しゅくだいをわすれたの", {}, [] { return true; })), "0");
        expect("model-quick-after", one(typed.convertQuickly("しゅくだいをわすれた", {})), "1宿題を忘れた");
        const auto six = typed.convert("しゅくだいをわすれた", {}, 6); // (all of them still, for Space)
        expect("model-quick-not-kept", std::to_string(six.size()), "6");
        expect("model-quick-nothing", one(typed.convertQuickly("", {})), "0");
        // It also tells how likely other texts are at most, wherever they go another way, with a
        // draft or without one: no less than they are. (But for how numbers are rounded, which is
        // a few tenths where llama.cpp takes four tokens together.)
        constexpr float kRounded = 1.0f;
        const std::vector<std::string> others = {"宿題を忘れた", "宿題をわすれた", "宿代を忘れた", "しゅくだいをわすれた",
                                                 "宿題を忘れたの", "宿題"};
        for (const char *before : {"しゅくだいをわすれ", "ねこ"}) {
            typed.convertQuickly(before, {});
            std::vector<float> atMost;
            typed.convertQuickly("しゅくだいをわすれた", {}, {}, others, &atMost);
            const auto are = typed.score("しゅくだいをわすれた", {}, others);
            bool less = atMost.size() == others.size();
            for (size_t i = 0; less && i < others.size(); ++i) {
                less = atMost[i] <= 0.0f && are[i] <= atMost[i] + kRounded;
            }
            expect(std::string("model-quick-at-most ") + before, less ? "y" : "n", "y");
            expect(std::string("model-quick-its-own ") + before,
                   less && std::abs(are[0] - atMost[0]) < kRounded && atMost[2] < -1.0f ? "y" : "n", "y");
        }
    }
    {
        // What is kept of the questions before (the prompt as far as it is the same, and the
        // answers) changes no answer, not by a bit; nor does a question that was given up.
        aster::Zenz kept;
        expect("model-again-load", kept.load(options, &error) ? "ok" : error, "ok");
        auto bits = [](float value) {
            char text[32];
            std::snprintf(text, sizeof(text), "%a", static_cast<double>(value));
            return std::string(text);
        };
        // (Fewer are the first of those that were found before. The model may have rounded the
        // last bits of them otherwise.)
        auto show = [&](const std::vector<aster::ZenzCandidate> &found, int most) {
            std::string out;
            for (const auto &c : found) out += c.text + " " + (most < 6 ? "" : bits(c.logProb)) + " ";
            return out;
        };
        // (With the second text, there are more than 64 tokens.)
        const std::string near = "あしたの会議で使うので、", far = "昨日の打ち合わせで決まったとおり、"
                                                                "来週の月曜日までに見積もりをまとめます。";
        // (So it is while something is typed after much other text.)
        {
            const std::u32string all = U"きょうはいいてんきなのでさんぽにいきます";
            aster::ZenzCondition after;
            after.leftContext = far;
            for (size_t n = 9; n <= all.size(); n += 3) {
                const std::string reading = aster::toU8(all.substr(0, n));
                aster::Zenz fresh;
                fresh.load(options);
                expect("model-again-typed " + std::to_string(n),
                       show(kept.convertQuickly(reading, after), 1), show(fresh.convertQuickly(reading, after), 1));
                expect("model-again-typed-six " + std::to_string(n), show(kept.convert(reading, after, 6), 1),
                       show(fresh.convert(reading, after, 6), 1));
            }
        }
        aster::ZenzCondition both;
        both.leftContext = far;
        both.rightContext = "よろしくお願いいたします。ご不明な点がありましたら、ご連絡ください。";
        const std::vector<std::string> texts = {"資料を", "飼料を", "史料を"};
        const std::vector<aster::ZenzCondition> conditions = {{}, {.leftContext = near}, both};
        int asked = 0;
        for (const auto &condition : conditions) {
            for (const auto &[reading, most] :
                 {std::pair("しり", 6), {"しりょう", 6}, {"しりょうを", 6}, {"しりょうをお", 3},
                  {"しりょうをお", 6}, {"しりょうを", 3}, {"しり", 6}, {"しりょう おく", 6}}) {
                const std::string name = "model-again " + std::to_string(++asked) + reading;
                int left = asked % 5;
                kept.convert(std::string(reading) + "く", condition, 6, [&left] { return left-- <= 0; });
                aster::Zenz fresh;
                fresh.load(options);
                expect(name, show(kept.convert(reading, condition, most), most),
                       show(fresh.convert(reading, condition, most), most));
                aster::Zenz other;
                other.load(options);
                expect(name + " predict", kept.predictReading(reading, condition, 12, 0.1f),
                       other.predictReading(reading, condition, 12, 0.1f));
            }
            aster::Zenz fresh;
            fresh.load(options);
            std::vector<std::vector<float>> characters, first;
            for (int time = 0; time < 2; ++time) {
                const auto now = kept.score("しりょうを", condition, texts, {}, &characters);
                const auto then = fresh.score("しりょうを", condition, texts, {}, &first);
                std::string got, want;
                for (size_t i = 0; i < texts.size(); ++i) {
                    got += bits(now[i]) + " " + std::to_string(characters[i].size()) + " ";
                    want += bits(then[i]) + " " + std::to_string(first[i].size()) + " ";
                }
                expect("model-again-score", got, want);
                expect("model-again-characters", characters == first ? "y" : "n", "y");
            }
        }
        {
            // What was found in a wide search is not what a narrow one finds, whichever was first.
            aster::Zenz fresh;
            fresh.load(options);
            const std::string narrow = show(fresh.convert("だいいちじせかいたいせん", {}, 4, {}, 2), 1);
            kept.convert("だいいちじせかいたいせん", {}, 6);
            expect("model-again-narrow", show(kept.convert("だいいちじせかいたいせん", {}, 4, {}, 2), 1), narrow);
            expect("model-again-wide", show(kept.convert("だいいちじせかいたいせん", {}, 6), 1),
                   show(fresh.convert("だいいちじせかいたいせん", {}, 6), 1));
        }
        // It is kept: there is no time to find it again. Not once the model is another.
        auto atOnce = [&](int most) {
            return kept.convert("しり", {}, most, [] { return true; }).size();
        };
        expect("model-kept-none", std::to_string(atOnce(6)), "0"); // (too long ago)
        kept.convert("しり", {}, 6);
        expect("model-kept", std::to_string(atOnce(6)) + std::to_string(atOnce(2)), "62");
        kept.load(options);
        expect("model-not-kept", std::to_string(atOnce(6)), "0");
    }
    {
        // On the GPU, if there is one. If it went down there before, not.
        const std::string state =
            (std::filesystem::temp_directory_path() / "aster-model-gpu.txt").string();
        std::filesystem::remove(state);
        options.gpu = true;
        options.gpuState = state;
        aster::Zenz gpu;
        expect("model-gpu-load", gpu.load(options, &error) ? "ok" : error, "ok");
        const auto became = aster::readGpuState(state);
        expect("model-gpu-state", became.kind == aster::GpuState::Kind::Gpu ? became.detail : "",
               gpu.gpuName());
        const auto there = gpu.convert("しゅくだいをわすれた", {}, 3);
        expect("model-gpu-convert", there.empty() ? "" : there.front().text, "宿題を忘れた");
        // Its driver fails: nothing comes from there any more, but from the CPU.
        gpu.lose();
        expect("model-gpu-lost", std::to_string(gpu.convert("しゅくだいを", {}, 3).size()) +
                                     std::to_string(gpu.score("しゅくだいを", {}, {"宿題を"})[0] < -1000.0f),
               "01");
        expect("model-gpu-go-on", gpu.goOnWithoutGpu(&error) ? "ok" : error, "ok");
        const auto after = gpu.convert("しゅくだいをわすれた", {}, 3);
        expect("model-gpu-go-on-convert", (after.empty() ? "" : after.front().text) + gpu.gpuName() +
                                              "/" + aster::readGpuState(state).detail,
               std::string("宿題を忘れた/") + aster::kGpuFailed);
        aster::writeGpuState(state, {aster::GpuState::Kind::Trying, {}});
        expect("model-gpu-unsafe-load", gpu.load(options, &error) ? "ok" : error, "ok");
        expect("model-gpu-unsafe", gpu.gpuName() + "/" + aster::readGpuState(state).detail,
               "/crashed");
        std::filesystem::remove(state);
    }
    aster::ConversionRequest next;
    next.condition.leftContext = "いつもお世話になって";
    next.numCandidates = 3;
    const auto words = aster::ConversionWorker::next(zenz, next, {}, {});
    expect("model-next", words.empty() ? "" : words[0].first + "/" + words[0].second,
           "おります/おります");
    next.condition.leftContext = "三角形の";
    expect("model-next-unsure",
           std::to_string(aster::ConversionWorker::next(zenz, next, {}, {}).size()), "0");
    expect("model-score", scores[0] > -0.5f && scores[0] > scores[1] + 2.0f ? "ok" : "ng", "ok");
}

// What says which of the best candidates is meant; with the model of $ASTER_LANGUAGE_MODEL, if there
// is one.
void languageModelTests() {
    {
        // The best way to cut a text; what is in no piece is cut into bytes.
        aster::Unigram pieces;
        pieces.add("今日", 1, -5.0f);
        pieces.add("今", 2, -4.0f);
        pieces.add("日", 3, -4.0f);
        pieces.add("日は", 4, -2.0f);
        pieces.add("は", 5, -2.0f);
        pieces.add("▁", 6, -1.0f);
        expect("unigram-not-whole", pieces.isWhole() ? "y" : "n", "n");
        for (int byte = 0; byte < 256; ++byte) {
            pieces.addByte(static_cast<unsigned char>(byte), 1000 + byte);
        }
        auto cut = [&](const char *text) {
            std::string all;
            for (const int id : pieces.cut(text)) all += std::to_string(id) + " ";
            return all;
        };
        expect("unigram-whole", pieces.isWhole() ? "y" : "n", "y");
        expect("unigram-best", cut("今日は"), "2 4 "); // (-6, and not -7)
        expect("unigram-space", cut(" 今日"), "6 1 ");
        expect("unigram-bytes", cut("今é日"), "2 1195 1169 3 ");
        expect("unigram-none", cut(""), "");
        expect("unigram-byte", std::to_string(pieces.byteOf(1169)) + " " + std::to_string(pieces.byteOf(3)), "169 -1");
    }
    {
        // What several texts have in common is read once, and what was read before not at all.
        auto show = [](const std::vector<std::vector<int>> &texts, const std::vector<int> &read) {
            const auto plan = aster::planReading(texts, read);
            std::string all = std::to_string(plan.same) + ":";
            for (const auto &token : plan.tokens) {
                all += " " + std::to_string(token.id) + "@" + std::to_string(token.position) + "(";
                for (const int text : token.texts) all += std::to_string(text);
                all += std::string(")") + (token.asked ? "?" : "");
            }
            for (const auto &steps : plan.steps) {
                all += " |";
                for (const auto &step : steps) all += " " + std::to_string(step.id) + "<" + std::to_string(step.after);
            }
            return all;
        };
        const std::vector<std::vector<int>> texts = {{1, 2, 3}, {1, 2, 4, 5, 7}, {1, 2, 4, 6, 7}};
        expect("plan-all", show(texts, {}),
               "2: 1@0(012) 2@1(012)? 4@2(12)? 5@3(1)? 6@3(2)? | 3<1 | 4<1 5<2 7<3 | 4<1 6<2 7<4");
        expect("plan-read", show(texts, {1, 2, 4, 5}), "2: 2@1(012)? 4@2(12)? 5@3(1)? 6@3(2)? | 3<0 | 4<0 5<1 7<2 | 4<0 6<1 7<3");
        expect("plan-other", show(texts, {9, 2}).substr(0, 8), "2: 1@0(0");
        // (The same piece after different ones is not the same.)
        expect("plan-apart", show({{1, 3, 5, 6}, {1, 4, 5, 6}}, {}),
               "1: 1@0(01)? 3@1(0)? 4@1(1)? 5@2(0)? 5@2(1)? | 3<0 5<1 6<3 | 4<0 5<2 6<4");
        expect("plan-begins", show({{1, 2}, {1, 2, 3}}, {}), "2: 1@0(01) 2@1(01)? | | 3<1");
        expect("plan-same", show({{1, 2}, {1, 2}}, {1, 2}), "2: 2@1(01) | |");
        expect("plan-none", show({}, {1}), "0:");
    }
    {
        // The sum of many, several at a time.
        for (const size_t count : {1, 15, 16, 17, 1000, 56805}) {
            std::vector<float> numbers(count);
            double sum = 0.0;
            for (size_t i = 0; i < count; ++i) {
                numbers[i] = static_cast<float>((i * 7919) % 1000) * 0.03f - 25.0f;
                sum += std::exp(static_cast<double>(numbers[i]));
            }
            const double off = std::abs(static_cast<double>(aster::logSumExp(numbers.data(), count)) - std::log(sum));
            expect("log-sum " + std::to_string(count), off < 2e-4 ? "y" : std::to_string(off), "y");
        }
    }
    {
        // It is asked about those that are nearly as likely, and only these change places.
        std::string asked;
        aster::ConversionData data;
        std::map<std::string, float> says;
        data.languageModel = [&](const std::string &left, const std::vector<std::string> &texts,
                                 const std::string &right, const std::function<bool()> &) {
            asked = left + "|";
            std::vector<float> out;
            for (const auto &text : texts) {
                asked += text + " ";
                out.push_back(says[text]);
            }
            asked += "|" + right;
            return says.empty() ? std::vector<float>() : out;
        };
        data.ranking.modelWeight = 0.5f;
        aster::ZenzCondition condition;
        condition.leftContext = "前";
        condition.rightContext = "後";
        auto rank = [&](std::vector<aster::ZenzCandidate> ranked) {
            aster::ConversionWorker::askLanguageModel(ranked, condition, data, 3.0f);
            std::string all;
            for (const auto &c : ranked) {
                char text[32];
                std::snprintf(text, sizeof(text), "%.1f ", static_cast<double>(c.logProb));
                all += c.text + text;
            }
            return all;
        };
        const std::vector<aster::ZenzCandidate> ranked = {{"機械", -2.0f}, {"機会", -1.0f}, {"奇怪", -9.0f}, {"器械", -3.5f}};
        says = {{"機械", -10.0f}, {"機会", -14.0f}, {"器械", -20.0f}};
        expect("meant", rank(ranked), "機械-1.0 機会-2.0 奇怪-9.0 器械-3.5 ");
        expect("meant-asked", asked, "前|機会 機械 器械 |後");
        says["機会"] = -11.0f; // (not enough)
        expect("meant-not", rank(ranked), "機械-2.0 機会-1.0 奇怪-9.0 器械-3.5 ");
        says.clear(); // (it does not know)
        expect("meant-unknown", rank(ranked), "機械-2.0 機会-1.0 奇怪-9.0 器械-3.5 ");
        asked.clear();
        expect("meant-sure", rank({{"機械", -1.0f}, {"機会", -5.0f}}) + asked, "機械-1.0 機会-5.0 ");
        data.languageModel = {};
        expect("meant-none", rank(ranked), "機械-2.0 機会-1.0 奇怪-9.0 器械-3.5 ");
    }
    const char *path = std::getenv("ASTER_LANGUAGE_MODEL");
    if (!path || !*path) {
        std::cout << "no ASTER_LANGUAGE_MODEL: the language model is not tested\n";
        return;
    }
    aster::LanguageModel model;
    std::string error;
    expect("language-model-not-there", model.load("/nowhere.gguf", 2, &error) ? "y" : "n", "n");
    expect("language-model-load", model.load(path, 2, &error) ? "ok" : error, "ok");
    auto best = [&](const std::string &left, const std::vector<std::string> &texts, const std::string &right = {}) {
        const auto scores = model.score(left, texts, right);
        return scores.empty() ? std::string("none")
                              : texts[static_cast<size_t>(std::max_element(scores.begin(), scores.end()) - scores.begin())];
    };
    expect("language-model-best", best("", {"機会が止まる", "機械が止まる", "奇怪が止まる"}), "機械が止まる");
    expect("language-model-left", best("川にかかる", {"箸を渡る", "橋を渡る", "端を渡る"}), "橋を渡る");
    expect("language-model-right", best("", {"箸", "橋", "端"}, "でご飯を食べる"), "箸");
    // (The end of a line is that, however an application writes it.)
    std::string lines;
    for (const char *left : {"古くなった。\n", "古くなった。\r\n", "古くなった。\r"}) {
        const auto scores = model.score(left, {"機会が止まる", "機械が止まる"}, "");
        lines += scores.size() == 2 ? std::to_string(std::lround((scores[1] - scores[0]) * 10.0f)) + " " : "- ";
    }
    expect("language-model-lines", lines.substr(0, lines.size() / 3) == lines.substr(lines.size() / 3, lines.size() / 3) &&
                                           lines.substr(0, lines.size() / 3) == lines.substr(lines.size() / 3 * 2)
                                       ? "y" : lines, "y");
    // What it has read before changes nothing. (On ARM llama.cpp takes four tokens together, and
    // those at the end alone: there the last digits are rounded in another way.)
#if defined(__x86_64__) || defined(_M_X64)
    constexpr float kRounded = 0.001f;
#else
    constexpr float kRounded = 1.0f;
#endif
    const std::vector<std::string> texts = {"今日は医者に行く", "今日は石屋に行く", "今日は医者にいく"};
    const auto after = model.score("川にかかる", texts, "");
    aster::LanguageModel fresh;
    fresh.load(path, 2);
    const auto first = fresh.score("川にかかる", texts, "");
    bool near = after.size() == 3 && first.size() == 3;
    for (size_t i = 0; near && i < 3; ++i) {
        near = std::abs((after[i] - after[0]) - (first[i] - first[0])) < kRounded;
    }
    expect("language-model-again", near ? "y" : "n", "y");
    // (Full width is not another text.)
    const auto wide = fresh.score("", {"３時ＡＢ", "3時AB"}, "");
    expect("language-model-width", wide.size() == 2 && wide[0] == wide[1] ? "y" : "n", "y");
    std::string half;
    for (int i = 0; i < 400; ++i) half += "長い文";
    expect("language-model-long", best("", {half + "。", half + "！"}), "none");
    expect("language-model-stopped", std::to_string(model.score("", texts, "", [] { return true; }).size()), "0");
    expect("language-model-goes-on", best("", {"機会が止まる", "機械が止まる"}), "機械が止まる");
    expect("language-model-one", std::to_string(model.score("", {"一つ"}, "").size()), "0");
}

// The same with the model of $ASTER_MODEL: what depends on both.
void meantTests() {
    const char *model = std::getenv("ASTER_MODEL"), *words = std::getenv("ASTER_DICTIONARY");
    if (!model || !*model || !words || !*words) {
        return;
    }
    aster::ZenzOptions options;
    options.modelPath = model;
    aster::Zenz zenz;
    aster::Dictionary dictionary;
    aster::Connection connection;
    const auto dir = aster::pathFromUtf8(words).parent_path();
    if (!zenz.load(options) || !dictionary.load(words) ||
        !connection.load(aster::toU8Path(dir / "mozc-connection.txt"), aster::toU8Path(dir / "mozc-pos.txt"))) {
        return;
    }
    const aster::LatticeConverter lattice(dictionary, connection);
    aster::ConversionData data{&dictionary, nullptr, &lattice, nullptr, &connection};
    aster::ConversionRequest request;
    request.numCandidates = 6;
    // Another homophone that is as likely: not where the language model has said which is meant.
    std::string behind;
    for (const float says : {0.0f, 20.0f}) {
        data.languageModel = [says](const std::string &, const std::vector<std::string> &texts,
                                    const std::string &, const std::function<bool()> &) {
            std::vector<float> out(texts.size(), -says);
            for (size_t i = 0; i < texts.size(); ++i) {
                out[i] = texts[i] == "機械が止まる" ? 0.0f : -says;
            }
            return out;
        };
        const auto other = aster::ConversionWorker::rival(zenz, request, U"きかいがとまる", U"機械が止まる", {}, data);
        behind += !other ? "none " : other->behind < 5.0f ? "near " : "far ";
    }
    expect("meant-rival", behind, "near far ");
    data.languageModel = {};
    // As many predictions as are wanted.
    request.kind = aster::RequestKind::Prediction;
    request.kana = U"どのようなこうぞ";
    request.length = request.kana.size();
    std::vector<size_t> sizes;
    for (const int wanted : {4, 9}) {
        request.numCandidates = wanted;
        sizes.push_back(aster::ConversionWorker::predict(zenz, request, {}, data).size());
    }
    expect("predictions-more", sizes[0] <= 4 && sizes[1] >= 6 ? "y" : std::to_string(sizes[1]), "y");
}

void segmentTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    namespace fs = std::filesystem;
    {
        // Taking a conversion apart.
        const fs::path dir = fs::temp_directory_path() / "aster-test-segments";
        fs::remove_all(dir);
        fs::create_directories(dir);
        // 0 BOS, 1 noun, 2 symbol, 3 particle, 4 verb, 5 auxiliary, 6 sahen, 7 する, 8 prefix,
        // 9 verb that depends
        std::string costs = "10\n";
        for (int i = 0; i < 100; ++i) costs += "100\n";
        const std::string pos =
            "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n2 記号,一般,*,*,*,*,*\n"
            "3 助詞,格助詞,一般,*,*,*,に\n4 動詞,自立,*,*,五段・カ行イ音便,基本形,*\n"
            "5 助動詞,*,*,*,特殊・マス,基本形,ます\n6 名詞,サ変接続,*,*,*,*,*\n"
            "7 動詞,自立,*,*,サ変・スル,連用形,する\n8 接頭詞,名詞接続,*,*,*,*,*\n"
            "9 動詞,非自立,*,*,五段・カ行促音便,基本形,いく\n";
        {
            std::ofstream out(dir / "dictionary.tsv", std::ios::binary);
            out << "いく\t行く\t1000\t9\t9\nお\t御\t1000\t8\t8\nがっこう\t学校\t1000\t1\t1\n"
                   "し\tし\t500\t7\t7\nちゃ\t茶\t1000\t1\t1\nに\tに\t100\t3\t3\n"
                   "べんきょう\t勉強\t1000\t6\t6\nます\tます\t100\t5\t5\n"
                   "よむ\t読む\t1000\t4\t4\nを\tを\t100\t3\t3\n";
        }
        {
            // Counted by the backend, beside the other requests.
            std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
            std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
            std::mutex mutex;
            std::condition_variable arrived;
            std::map<uint64_t, aster::ConversionResult> results;
            aster::LocalBackend backend(
                [&](aster::ConversionResult r) {
                    std::lock_guard lock(mutex);
                    const uint64_t id = r.id;
                    results[id] = std::move(r);
                    arrived.notify_all();
                },
                [](const std::string &) {});
            aster::ZenzOptions options;
            options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
            backend.setOptions(options);
            backend.setHistoryPath(aster::toU8Path(dir / "history.tsv"));
            auto request = [](uint64_t id, aster::RequestKind kind, const std::u32string &kana) {
                aster::ConversionRequest r;
                r.id = id;
                r.kind = kind;
                r.kana = kana;
                r.length = kana.size();
                return r;
            };
            auto result = [&](uint64_t id) {
                std::unique_lock lock(mutex);
                if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                      [&] { return results.count(id) > 0; })) {
                    return std::string("<timeout>");
                }
                const auto &r = results[id];
                return r.candidates.empty() ? std::string("-") : r.candidates[0];
            };
            const std::u32string kana = U"がっこう\uEE01学校\uEE01べんきょうに\uEE01勉強に";
            std::string told;
            uint64_t id = 1;
            for (int i = 0; i < 2; ++i) {
                backend.submit(request(id, aster::RequestKind::Suggest, kana));
                told += result(id++);
            }
            // More was typed at once: counted, but not offered yet.
            backend.submit(request(id, aster::RequestKind::Suggest, kana));
            backend.submit(request(id + 1, aster::RequestKind::Conversion, U"がっこう"));
            expect("suggest-not-superseding", result(id + 1), "学校");
            const bool seen = result(id) != "-"; // (which came first is not known)
            id += 2;
            for (int i = 0; i < 2; ++i) {
                backend.submit(request(id, aster::RequestKind::Suggest, kana));
                told += result(id++);
            }
            expect("suggest-backend", told, seen ? "----" : "--学校勉強-");
            // What is looked at by itself after a commit (CheckBeforeSend) is nothing that was typed.
            const std::u32string other = U"がっこう\uEE01学校\uEE01よむ\uEE01読む";
            const std::u32string noun = U"べんきょう\uEE01勉強\uEE01がっこうに\uEE01学校に";
            told.clear();
            for (int i = 0; i < 3; ++i) {
                backend.submit(request(id, aster::RequestKind::Suggest, noun));
                backend.submit(request(id + 1, aster::RequestKind::Proofread, other));
                told += result(id);
                id += 2;
            }
            expect("suggest-looked-at", told, "--勉強学校");
            std::ofstream(dir / "forms.tsv") << "date\ty-m-d\n";
            backend.clearHistory();
            expect("suggest-backend-cleared",
                   fs::exists(dir / "word-counts.tsv") || fs::exists(dir / "forms.tsv") ? "there"
                                                                                        : "",
                   "");
        }
        // Cleared by hand, as docs/dictionary.md tells: the file is emptied or deleted.
        for (const std::string how : {"kept", "emptied", "deleted"}) {
            const fs::path place = dir / ("cleared-" + how);
            fs::create_directories(place);
            std::ofstream(place / "word-counts.tsv") << "がっこうべんきょう\t学校勉強\t2\t1\n";
            std::ofstream(place / "forms.tsv") << "date\ty-m-d\n";
            if (how != "deleted") {
                std::ofstream(place / "history.tsv")
                    << (how == "kept" ? "がっこう\t学校\t1\t1\t\n" : "");
            }
            aster::LocalBackend backend([](aster::ConversionResult) {}, {});
            backend.setHistoryPath(aster::toU8Path(place / "history.tsv"));
            expect("suggest-" + how, fs::exists(place / "word-counts.tsv") ? "there" : "",
                   how == "kept" ? "there" : "");
            expect("forms-" + how, fs::exists(place / "forms.tsv") ? "there" : "",
                   how == "kept" ? "there" : "");
        }
        { // (the files are in use until it ends)
        aster::Dictionary dictionary;
        aster::Connection connection;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        connection.assign(costs, pos);
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::UserDictionary user;
        user.assign("かたばめ\t片喰\t人名\n");
        auto cut = [&](const std::string &text, const std::string &reading, bool data = true) {
            std::string out;
            for (const auto &segment : aster::findSegments(
                     aster::toU32(text), aster::toU32(reading),
                     data ? aster::SegmentData{&dictionary, &connection, &lattice, &user}
                          : aster::SegmentData{})) {
                out += aster::toU8(segment.text) + "/" + aster::toU8(segment.reading) + " ";
            }
            return out;
        };
        {
            const aster::SegmentData data{&dictionary, &connection, &lattice, &user};
            auto compound = [&](const char32_t *a, const char32_t *ar, const char32_t *b,
                                const char32_t *br) {
                const auto word = aster::compoundOf(a, ar, b, br, data);
                return word ? aster::toU8(word->text) + "/" + aster::toU8(word->reading) : "none";
            };
            expect("compound", compound(U"学校", U"がっこう", U"勉強に", U"べんきょうに"),
                   "学校勉強/がっこうべんきょう");
            expect("compound-no-particle", compound(U"勉強", U"べんきょう", U"学校", U"がっこう"),
                   "勉強学校/べんきょうがっこう");
            expect("compound-particle-between",
                   compound(U"学校に", U"がっこうに", U"勉強", U"べんきょう"), "none");
            expect("compound-verb", compound(U"勉強", U"べんきょう", U"読む", U"よむ"), "none");
            expect("compound-suru", compound(U"学校", U"がっこう", U"勉強し", U"べんきょうし"),
                   "none");
            expect("compound-one-character", compound(U"学校", U"がっこう", U"茶", U"ちゃ"), "none");
            aster::UserDictionary known;
            known.assign("がっこうべんきょう\t学校勉強\n");
            expect("compound-known",
                   aster::compoundOf(U"学校", U"がっこう", U"勉強", U"べんきょう",
                                     {&dictionary, &connection, &lattice, &known}) ? "y" : "n", "n");
        }
        {
            // Words in other kanji, the least common of them too rare to compare.
            std::ofstream(dir / "homophones.tsv", std::ios::binary)
                << "いがい\t以外\t1000\t1\t1\nいがい\t意外\t1200\t1\t1\n"
                   "いがい\t遺骸\t8000\t1\t1\nと\tと\t100\t3\t3\n"
                   "よむ\t読む\t1000\t4\t4\nよむ\t詠む\t3000\t4\t4\n";
            aster::Dictionary words;
            words.load(aster::toU8Path(dir / "homophones.tsv"));
            const aster::LatticeConverter converter(words, connection);
            auto found = [&](const char32_t *text, const char32_t *other, const char32_t *reading) {
                std::string out;
                for (const auto &word : aster::homophonesOf(
                         text, other, reading, {&words, &connection, &converter, nullptr})) {
                    out += std::to_string(word.begin) + "+" + std::to_string(word.length) + "=" +
                           aster::toU8(word.instead) + " ";
                }
                return out;
            };
            expect("homophones", found(U"以外と読む", U"意外と詠む", U"いがいとよむ"),
                   "0+2=意外 3+2=詠む ");
            expect("homophones-same", found(U"以外と読む", U"以外と読む", U"いがいとよむ"), "");
            expect("homophones-rare", found(U"以外と", U"遺骸と", U"いがいと"), "");
            expect("homophones-kana", found(U"いがいと", U"意外と", U"いがいと"), "");
        }
        expect("segments-particle", cut("学校に行く", "がっこうにいく"), "学校に/がっこうに 行く/いく ");
        expect("segments-verb", cut("学校を読む行く", "がっこうをよむいく"),
               "学校を/がっこうを 読む行く/よむいく ");
        expect("segments-suru", cut("学校に勉強します", "がっこうにべんきょうします"),
               "学校に/がっこうに 勉強します/べんきょうします ");
        expect("segments-prefix", cut("御茶を読む", "おちゃをよむ"), "御茶を/おちゃを 読む/よむ ");
        expect("segments-symbols", cut("「学校」、読む。", "「がっこう」、よむ。"),
               "「学校」、/「がっこう」、 読む。/よむ。 ");
        expect("segments-user", cut("片喰に行く", "かたばめにいく"), "片喰に/かたばめに 行く/いく ");
        // No dictionary has it; letters and their widths.
        expect("segments-guess", cut("嵯峨野に行く", "さがのにいく"), "嵯峨野に/さがのに 行く/いく ");
        expect("segments-letters", cut("ＡＢＣを読む", "ABCをよむ"), "ＡＢＣを/ABCを 読む/よむ ");
        expect("segments-kana", cut("ガッコウに行く", "がっこうにいく"), "ガッコウに/がっこうに 行く/いく ");
        {
            // Spellings. (Words the dictionary does not have so are left.)
            {
                std::ofstream out(dir / "spelling.tsv", std::ios::binary);
                out << "がっこう\t学校\t1000\t1\t1\nがっこう\tがっこう\t2000\t1\t1\n"
                       "がっこうがい\tがっこう外\t2000\t1\t1\nがっこうがい\t学校外\t1000\t1\t1\n"
                       "がっこうぐも\tがっこう雲\t1000\t1\t1\n"
                       "に\tに\t100\t3\t3\nよま\t読ま\t1000\t4\t4\nよむ\tよむ\t1500\t4\t4\n"
                       "よむ\t読む\t1000\t4\t4\nよむ\t詠む\t1000\t1\t1\n";
            }
            aster::Dictionary words;
            words.load(aster::toU8Path(dir / "spelling.tsv"));
            const aster::LatticeConverter wordLattice(words, connection);
            const aster::SegmentData data{&words, &connection, &wordLattice, &user};
            aster::Notation notation;
            notation.assign("# x\nがっこう\t名詞\tstem\tがっこう=がっこう\t学校=学校\n"
                            "よ\t動詞\tstem\tよむ=よ\t読む=読\n一つ\t\twhole\ta=a\n");
            auto written = [&](const std::string &text, const std::string &reading) {
                return notation.apply(text, aster::toU32(reading), data);
            };
            expect("notation-none", written("学校に", "がっこうに"), "学校に");
            notation.prefer("読む、がっこう, 知らない");
            expect("notation-apply", written("学校によむ", "がっこうによむ"), "がっこうに読む");
            expect("notation-compound", written("学校外に", "がっこうがいに"), "がっこう外に");
            notation.prefer("よむ 学校");
            expect("notation-form", written("読む", "よむ") + written("読ま", "よま"), "よむ読ま");
            expect("notation-unknown-word", written("がっこう雲", "がっこうぐも"), "がっこう雲");
            std::vector<std::string> list{"読む", "詠む", "よむ"};
            notation.applyTo(list, U"よむ", data);
            expect("notation-list", list[0] + list[1] + list[2] + std::to_string(list.size()),
                   "よむ読む詠む3");
            expect("notation-misfit", written("見る", "よむに"), "見る");
        }
        {
            // Abbreviations and names, in Latin letters.
            std::ofstream(dir / "latin.tsv", std::ios::binary)
                << "あいびー\tアイビー\t3772\t1\t1\nえーぴーあい\tAPI\t5000\t1\t1\n"
                   "おーじー\tオージー\t4310\t1\t1\nおーじー\tOG\t5359\t1\t1\n"
                   "きー\tキー\t3000\t1\t1\nけいえい\t経営\t2000\t1\t1\n"
                   "けいえい\tKA\t6000\t1\t1\nに\tに\t100\t3\t3\n";
            aster::Dictionary words;
            words.load(aster::toU8Path(dir / "latin.tsv"));
            const aster::LatticeConverter wordLattice(words, connection);
            aster::UserDictionary own;
            own.assign("すてぃーむ\tスティーム\t名詞\n");
            const aster::SegmentData data{&words, &connection, &wordLattice, &own};
            aster::LatinNames latin;
            latin.assign("# x\nでぃすこーど\tDiscord\r\nくろーど\tClaude\nすてぃーむ\tSteam\n"
                         "だめ\t\n\tだめ\n");
            auto written = [&](const std::string &text, const std::string &reading,
                               const std::vector<std::string> &others = {}) {
                return latin.apply(text, aster::toU32(reading), data, nullptr, others);
            };
            expect("latin-keep", written("エーピーアイに", "えーぴーあいに"), "エーピーアイに");
            latin.setStyle(aster::parseLatinStyle("abbreviations"));
            expect("latin-letters", written("エーピーアイキーに", "えーぴーあいきーに"), "APIキーに");
            expect("latin-kana", written("えーぴーあいに", "えーぴーあいに"), "APIに");
            expect("latin-words",
                   written("オージーに", "おーじーに") + written("アイビーに", "あいびーに") +
                       written("経営に", "けいえいに"),
                   "オージーにアイビーに経営に");
            // (What the model writes among the candidates.)
            expect("latin-candidates",
                   written("エルエルエムに", "えるえるえむに", {"LLMに"}) +
                       written("エルエルエムに", "えるえるえむに", {"LLMSに"}) +
                       written("えいえいおー", "えいえいおー", {"AAO"}),
                   "LLMにエルエルエムにえいえいおー");
            // (The dictionary has no HTTP, and while typing there are no other candidates.)
            expect("latin-not-wise",
                   written("叡智ティーティーピーに", "えいちてぃーてぃーぴーに") +
                       written("英知ティーティーPSに", "えいちてぃーてぃーぴーえすに") +
                       written("叡智の人に", "えいちのひとに"),
                   "HTTPにHTTPSに叡智の人に");
            expect("latin-no-names", written("ディスコードに", "でぃすこーどに"), "ディスコードに");
            latin.setStyle(aster::parseLatinStyle("all"));
            expect("latin-names", written("ディスコードに", "でぃすこーどに"), "Discordに");
            expect("latin-somebody", written("クロード・キーに", "くろーど・きーに"), "クロード・キーに");
            expect("latin-user", written("スティームに", "すてぃーむに"), "スティームに");
            std::vector<std::string> list = {"エーピーアイ", "えーぴーあい", "API"};
            latin.applyTo(list, U"えーぴーあい", data);
            expect("latin-list", list[0] + " " + list[1] + " " + std::to_string(list.size()),
                   "API エーピーアイ 3");
            aster::LearnedWords learned;
            learned.assign(std::make_shared<const aster::LearnedWords::Choices>(
                               aster::LearnedWords::Choices{{"おーじー", "オージー"},
                                                            {"えーぴーあい", "エーピーアイ"}}),
                           data, nullptr);
            expect("latin-chosen",
                   latin.apply("エーピーアイに", U"えーぴーあいに", data, &learned), "エーピーアイに");
        }
        {
            // A long reading that is typed: what its beginning became stays.
            const aster::SegmentData data{&dictionary, &connection, &lattice, &user};
            std::u32string reading;
            std::string text;
            for (int i = 0; i < 8; ++i) {
                reading += U"がっこうによむ";
                text += "学校に読む";
            }
            auto request = [](const std::u32string &kana) {
                aster::ConversionRequest asked;
                asked.kana = kana;
                asked.length = kana.size();
                asked.numCandidates = 1;
                asked.condition.leftContext = "前の文。";
                return asked;
            };
            auto shown = [](const aster::LongReadings::Front &front) {
                return std::to_string(front.kana) + front.text;
            };
            aster::LongReadings known;
            const std::u32string typed = reading.substr(0, 42);
            expect("long-none", shown(known.frontOf(request(typed), data)), "0");
            known.note(request(typed), {}, text.substr(0, text.size() / 8 * 6));
            const auto front = known.frontOf(request(typed + U"が"), data);
            const size_t words = front.kana / 7;
            expect("long-front", std::to_string(front.kana > 0 && front.kana + 18 <= 42 ? 1 : 0) +
                                     (aster::toU32(front.text) == aster::toU32(text).substr(0, words * 5 + (front.kana % 7 ? 3 : 0)) ? "y" : "n"),
                   "1y");
            const auto rest = aster::LongReadings::after(request(typed + U"が"), front);
            expect("long-rest", aster::toU8(rest.kana) + "|" + rest.condition.leftContext,
                   aster::toU8((typed + U"が").substr(front.kana)) + "|前の文。" + front.text);
            // It stays the same with more keys, until there is much more.
            known.note(request(typed + U"が"), front, front.text + "x");
            expect("long-stays", shown(known.frontOf(request(reading.substr(0, 45)), data)), shown(front));
            // Short ones, other ones and those that were changed at the beginning are converted as a whole.
            expect("long-short", shown(known.frontOf(request(reading.substr(0, 40)), data)), "0");
            auto other = request(typed + U"が");
            other.condition.leftContext = "別の文。";
            expect("long-other", shown(known.frontOf(other, data)), "0");
            expect("long-changed", shown(known.frontOf(request(U"あ" + typed), data)), "0");
        }
        expect("segments-misfit", cut("学校に", "がっこうにいく") + cut("", "あ") + cut("学校に行く", "がっこうにいく", false),
               "");
        }
        fs::remove_all(dir);
    }

    aster::SessionConfig config;
    config.enablePrediction = false;
    config.enableEmoji = false;
    config.useContext = false; // (only the segments around each other)
    FakeBackend backend;
    FakeHost host;
    host.tells = true;
    aster::Session session(backend, host, config);
    auto press = [&](S sym, bool shift = false, bool ctrl = false) {
        Key key = Key::special(sym);
        key.shift = shift;
        key.ctrl = ctrl;
        session.processKey(key);
    };
    auto answer = [&](std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    auto preedit = [&] {
        std::string out;
        for (const auto &s : host.view.preedit) {
            out += s.highlighted ? "[" + s.text + "]" : s.text + "|";
        }
        return out;
    };
    auto last = [&] {
        const auto &r = backend.submitted.back();
        return aster::toU8(r.kana) + "/" + r.condition.leftContext + "/" + r.condition.rightContext;
    };
    auto recorded = [&] {
        std::string out;
        for (const auto &[reading, text] : backend.recorded) out += reading + "=" + text + ";";
        backend.recorded.clear();
        return out;
    };
    auto begin = [&](bool last = false) { // はしをわたるひと
        for (char ch : std::string("hashiwowataruhito")) session.processKey(Key::character(ch));
        press(S::Space);
        answer({"箸を渡る人"});
        press(last ? S::Left : S::Right);
        answer({"箸を", "渡る", "人"}, {"はしを", "わたる", "ひと"});
    };
    for (char ch : std::string("hashiwowataruhito")) session.processKey(Key::character(ch));
    press(S::Space);
    answer({"箸を渡る人"});
    press(S::Right);
    expect("segment-request", last() + (backend.submitted.back().kind == aster::RequestKind::Segments
                                            ? " segments" : ""),
           "はしをわたるひと\xEE\xB8\x81箸を渡る人// segments");
    answer({"箸を", "渡る", "人"}, {"はしを", "わたる", "ひと"});
    expect("segment-first", last() + " " + preedit(), "はしを//渡る人 [箸を]渡る|人|");
    answer({"橋を", "箸を", "端を"});
    // What it was goes on being chosen.
    expect("segment-selected", std::to_string(host.view.selected) + preedit(), "1[箸を]渡る|人|");
    expect("segment-aux", host.view.aux.find("文節 1/3") != std::string::npos ? "y" : "n", "y");
    press(S::Up);
    expect("segment-chosen", preedit(), "[橋を]渡る|人|");
    press(S::Right);
    expect("segment-next", last() + " " + preedit(), "わたる/橋を/人 橋を|[渡る]人|");
    answer({"渡る", "亘る"});
    press(S::Left);
    press(S::Left); // around to the last, without waiting for the candidates
    expect("segment-around", last(), "ひと/橋を渡る/");
    answer({"人", "ヒト"});
    // A digit chooses, and the last one stays.
    session.processKey(Key::character('2'));
    expect("segment-digit", preedit() + host.committed, "橋を|渡る|[ヒト]");
    press(S::Return);
    expect("segment-commit", host.committed + " " + recorded(),
           "橋を渡るヒト はしを=橋を;ひと=ヒト;はしをわたるひと=橋を渡るヒト;");
    // Taken back with its segments.
    press(S::BackSpace, false, true);
    expect("segment-undo", host.committed + preedit() + std::to_string(backend.forgotten.size()),
           "橋を|渡る|[ヒト]3");
    press(S::Escape);
    expect("segment-escape", preedit(), "[箸を渡る人]");
    press(S::Escape);
    press(S::Escape);

    // Nothing chosen: only the whole is learned. A digit goes on.
    recorded();
    host.committed.clear();
    begin();
    answer({"箸を", "橋を"});
    session.processKey(Key::character('1'));
    expect("segment-digit-next", preedit(), "箸を|[渡る]人|");
    answer({"渡る"});
    press(S::Return);
    expect("segment-unchanged", host.committed + " " + recorded(),
           "箸を渡る人 はしをわたるひと=箸を渡る人;");

    // Moving a boundary: both sides are converted again, one after the other,
    // and the keys pressed meanwhile wait.
    host.committed.clear();
    begin();
    answer({"箸を"});
    press(S::Left, true);
    expect("segment-shrink", last() + " " + preedit(), "はし//をわたる人 [はし]をわたる|人|");
    press(S::Return);
    answer({"橋"});
    expect("segment-shrink-next", last() + " " + host.committed, "をわたる/橋/人 ");
    answer({"を渡る"});
    expect("segment-shrink-commit", host.committed + " " + recorded(),
           "橋を渡る人 はし=橋;はしをわたるひと=橋を渡る人;");
    // Twice: the neighbour is converted once. The last can give a kana, too.
    host.committed.clear();
    begin(true);
    expect("segment-last", last(), "ひと/箸を渡る/");
    answer({"人"});
    const size_t before = backend.submitted.size();
    press(S::Left, true);
    press(S::Right, true);
    press(S::Right, true); // (nothing more to take)
    answer({"日"});
    expect("segment-again", last(), "ひと/箸を渡る/");
    answer({"人", "一"});
    expect("segment-again-count", std::to_string(backend.submitted.size() - before) + preedit(),
           "2箸を|渡る|[人]");
    press(S::Left, true);
    answer({"日"});
    answer({"戸"});
    expect("segment-new", preedit(), "箸を|渡る|[日]戸|");
    press(S::Right);
    answer({"と", "戸"});
    press(S::Escape);
    expect("segment-whole", preedit(), "[箸を渡る人]");
    press(S::Escape);
    press(S::Escape);

    // Focus goes while converting: what is shown is committed.
    host.committed.clear();
    recorded();
    begin();
    session.reset();
    expect("segment-reset", host.committed + " " + recorded(), "箸を渡る人 ");
    // So is it when typing goes on.
    host.committed.clear();
    begin();
    answer({"橋を", "箸を"});
    press(S::Up);
    session.processKey(Key::character('a'));
    expect("segment-type", host.committed + preedit(), "橋を渡る人あ|");
    press(S::Escape);
    recorded();

    // Escape while one is being converted.
    begin();
    press(S::Escape);
    expect("segment-cancel", preedit(), "[箸を渡る人]");
    press(S::Right);
    press(S::Escape);
    expect("segment-cancel-request", preedit() + std::to_string(host.view.candidates.size() > 1),
           "[箸を渡る人]1");
    press(S::Escape);
    press(S::Escape);

    // One segment, or a server that does not know the request: back to typing,
    // as before.
    for (const bool old : {false, true}) {
        for (char ch : std::string("hashi")) session.processKey(Key::character(ch));
        press(S::Space);
        answer({"橋"});
        press(S::Left);
        session.processKey(Key::character('a')); // (waits)
        auto result = resultFor(backend.submitted.back(), {"橋"}, {"はし"});
        if (old) {
            result.kind = aster::RequestKind::Conversion;
        }
        session.onResult(result);
        expect("segment-none", preedit(), "はあし|");
        press(S::Escape);
    }
    // The start converted on its own, then the rest.
    for (char ch : std::string("hashiwowataru")) session.processKey(Key::character(ch));
    press(S::Space);
    answer({"箸を渡る"});
    for (int i = 0; i < 3; ++i) {
        press(S::Left, true);
        answer({"橋を"});
    }
    press(S::Right);
    expect("segment-partial", last() + " " + preedit(), "わたる/橋を/ 橋を|[わたる]");
    answer({"渡る", "亘る"});
    expect("segment-partial-first", preedit(), "橋を|[渡る]");
    // The keys of a segment.
    press(S::F10);
    expect("segment-keys", preedit(), "橋を|[wataru]");
    press(S::Escape);
    expect("segment-partial-back", preedit(), "[橋を]わたる|");
    press(S::Escape);
    press(S::Escape);

    // After what was committed before.
    config.useContext = true;
    begin();
    expect("segment-context", last().substr(last().size() - 40), "箸を渡る人橋を渡る人/渡る人");
    press(S::Escape);
    press(S::Escape);
    press(S::Escape);

    // Keys of the user's choice.
    aster::SessionConfig plain = config;
    plain.keymap.set(aster::KeyAction::PrevSegment, {});
    plain.keymap.set(aster::KeyAction::NextSegment, {});
    aster::Session other(backend, host, plain);
    for (char ch : std::string("hashi")) other.processKey(Key::character(ch));
    other.processKey(Key::special(S::Space));
    answer({"橋"}); // (not for this session)
    {
        auto result = resultFor(backend.submitted.back(), {"橋"});
        other.onResult(result);
    }
    other.processKey(Key::special(S::Right));
    expect("segment-off", preedit(), "はし|");

    {
        // The arrow keys may choose candidates instead.
        using A = aster::KeyAction;
        auto found = [](const aster::Keymap &keymap, const char *key) {
            const auto binding = *aster::parseKeyBinding(key);
            Key pressed = Key::special(binding.sym);
            pressed.shift = binding.shift;
            const auto action = keymap.lookup(pressed, aster::KeyState::Conversion);
            return action ? std::to_string(static_cast<int>(*action)) : std::string("none");
        };
        auto is = [](A action) { return std::to_string(static_cast<int>(action)); };
        aster::Keymap keymap;
        expect("segment-arrow", found(keymap, "Left"), is(A::PrevSegment));
        keymap.set(A::PrevCandidate, aster::parseKeyBindings("Left Up"));
        expect("segment-arrow-taken", found(keymap, "Left") + found(keymap, "Right"),
               is(A::PrevCandidate) + is(A::NextSegment));
        keymap.set(A::PrevSegment, aster::parseKeyBindings("Shift+Left"));
        expect("segment-own-key", found(keymap, "Shift+Left"), is(A::PrevSegment));
    }
    {
        // Each is learned after what was before it.
        aster::RecentRequests recent;
        auto request = [&](const std::string &reading, const std::string &left,
                           aster::RequestKind kind = aster::RequestKind::Conversion) {
            aster::ConversionRequest r;
            r.kind = kind;
            r.kana = aster::toU32(reading);
            r.condition.leftContext = left;
            recent.add(r);
        };
        request("はしをわたる", "川の");
        request("はしを", "川の");
        request("わたる", "川の橋を");
        request("わたる", "x", aster::RequestKind::Reading);
        expect("recent-contexts",
               recent.contextOf("はしをわたる") + "," + recent.contextOf("わたる") + "," +
                   recent.contextOf("わた") + "," + recent.contextOf("はし"),
               "川の,川の橋を,川の橋を,");
    }
}

void inflectionTests() {
    auto forms = [](const char *reading, const char *text, const char *pos) {
        std::string out;
        for (const auto &w : aster::inflect({reading, text, pos, ""})) {
            out += w.reading + "/" + w.text + " ";
        }
        return out;
    };
    expect("inflect-godan", forms("ぐぐる", "ググる", "動詞ラ行五段"),
           "ぐぐら/ググら ぐぐり/ググり ぐぐる/ググる ぐぐれ/ググれ ぐぐれ/ググれ ぐぐろ/ググろ "
           "ぐぐっ/ググっ ぐぐりゃ/ググりゃ ぐぐん/ググん ぐぐん/ググん ");
    expect("inflect-kuru", forms("もってくる", "持って来る", "動詞カ変"),
           "もってこ/持って来 もってき/持って来 もってくる/持って来る もってくれ/持って来れ "
           "もってこい/持って来い もってこよ/持って来よ もってくりゃ/持って来りゃ "
           "もってくん/持って来ん ");
    expect("inflect-katakana", forms("ばずる", "バズル", "動詞ラ行五段").substr(0, 19),
           "ばずら/バズラ");
    expect("inflect-adjective", forms("えもい", "エモい", "形容詞").substr(0, 39),
           "えもい/エモい えもく/エモく");
    expect("inflect-noun", forms("ぐぐる", "ググる", "名詞"), "");
    expect("inflect-other-form", forms("ぐぐり", "ググり", "動詞ラ行五段"), "");
    expect("inflect-mismatch", forms("はしる", "走", "動詞ラ行五段"), "");
    expect("inflect-pos", aster::inflect({"みる", "診る", "動詞一段", ""})[0].pos,
           "動詞,自立,*,*,一段,未然形,*");

    aster::UserDictionary user;
    user.assign("ぐぐる\tググる\t動詞ラ行五段\n");
    expect("inflect-size", std::to_string(user.size()) + " " + std::to_string(user.words().size()),
           "1 1");
    auto inside = [&user](const std::string &reading) {
        std::string out;
        for (const auto *w : user.inSentence(reading)) out += w->text + ",";
        return out;
    };
    expect("inflect-in-sentence", inside("ぐぐっ") + inside("ぐぐる"), "ググっ,ググる,");
    expect("inflect-lookup", std::to_string(user.lookup("ぐぐっ").size()), "0");
    expect("inflect-longest", std::to_string(user.longestReading()), "4");
}

void alphaTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto shown = [](const FakeHost &host) { return host.view.preeditText(); };
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        std::string seen;
        for (int i = 0; i < 4; ++i) {
            session.processKey(Key::special(S::F10));
            seen += shown(host) + " ";
        }
        session.processKey(Key::special(S::F9));
        seen += shown(host);
        expect("half-alpha", seen, "kyou KYOU Kyou kyou ｋｙｏｕ");
        session.processKey(Key::special(S::F6));
        expect("half-alpha-back", shown(host), "きょう");
        session.processKey(Key::special(S::F10));
        session.processKey(Key::special(S::Return));
        expect("half-alpha-commit", host.committed, "kyou");
        expect("half-alpha-not-learned", std::to_string(backend.recorded.size()), "0");
    }
    {
        // The keys of what is left, and of what is typed after that.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyou");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F10));
        expect("half-alpha-edited", shown(host), "kyo");
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "uo");
        session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F10));
        expect("half-alpha-retyped", shown(host), "kyou");
        session.processKey(Key::special(S::Escape));
        // A part of a key's kana: the keys that make it.
        for (int i = 0; i < 2; ++i) session.processKey(Key::special(S::BackSpace));
        session.processKey(Key::special(S::F10));
        expect("half-alpha-part", shown(host), "ki");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::BackSpace));
        typeKeys(session, "ka");
        session.processKey(Key::special(S::F10));
        expect("half-alpha-again", shown(host), "ka");
    }
    {
        aster::SessionConfig azik = config;
        azik.romajiTable = std::make_shared<const aster::RomajiTable>(
            *aster::RomajiTable::load(std::string(ASTER_SOURCE_DIR) + "/data/romaji-azik.tsv"));
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, azik);
        typeKeys(session, "kzji");
        const std::string kana = shown(host);
        session.processKey(Key::special(S::F10));
        expect("half-alpha-azik", kana + " " + shown(host), "かんじ kzji");
    }
    {
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "Beautiful");
        session.processKey(Key::special(S::F10));
        std::string seen = shown(host);
        session.processKey(Key::special(S::F10));
        seen += " " + shown(host);
        session.processKey(Key::special(S::F9));
        seen += " " + shown(host);
        expect("half-alpha-english", seen, "Beautiful BEAUTIFUL Ｂｅａｕｔｉｆｕｌ");
    }
    {
        // What looks the same is there once: ． for 。 and the key in full width.
        aster::SessionConfig comma = config;
        aster::parsePunctuation("，．", comma);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, comma);
        typeKeys(session, ".");
        session.processKey(Key::special(S::F9));
        size_t same = 0;
        for (const auto &c : host.view.candidates) same += c.text == "．";
        expect("full-alpha-once", shown(host) + std::to_string(same), "．1");
        session.processKey(Key::special(S::F10));
        expect("half-alpha-period", shown(host), ".");
    }
    {
        // The width asked for stays, whatever the setting for symbols.
        aster::SessionConfig half = config;
        aster::setSymbols("", true, false, half);
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, half);
        typeKeys(session, "ka!");
        session.processKey(Key::special(S::F9));
        expect("full-alpha-symbol", shown(host), "ｋａ！");
    }
    for (const bool half : {false, true}) {
        // ～ of the dictionary as 〜; the emoticons and F9 as they are.
        aster::SessionConfig wave = config;
        aster::setSymbols("", half, true, wave);
        FakeBackend backend;
        FakeHost host;
        host.extras["にこにこ"] = {{aster::Extra::Kind::Emoticon, "(^～^)", "顔文字"}};
        aster::Session session(backend, host, wave);
        typeKeys(session, "a-");
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"あ～", "あー"});
        session.onResult(result);
        std::string seen = shown(host);
        session.processKey(Key::special(S::Return));
        seen += " " + host.committed;
        for (const auto &[reading, text] : backend.recorded) seen += " " + reading + "=" + text;
        host.committed.clear();
        typeKeys(session, "nikoniko");
        session.processKey(Key::special(S::Space));
        auto faces = resultFor(backend.submitted.back(), {"ニコニコ"});
        session.onResult(faces);
        for (const auto &c : host.view.candidates) {
            if (c.comment == "顔文字") seen += " " + c.text;
        }
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "ka~");
        session.processKey(Key::special(S::F9));
        seen += " " + shown(host);
        expect(half ? "wave-dash-half" : "wave-dash", seen,
               half ? "あ~ あ~ あー=あ～ (^～^) ｋａ～" : "あ〜 あ〜 あー=あ～ (^～^) ｋａ～");
    }
    expect("key-f10", aster::parseKeyBinding("F10") ? "y" : "n", "y");
}

// Slips of the fingers.
void typoTests() {
    auto fixes = [](const char *typed, const char32_t *meant) {
        for (const auto &fix : aster::typoFixes(typed)) {
            if (fix.reading == meant) return std::to_string(static_cast<int>(fix.kind));
        }
        return std::string("-");
    };
    expect("typo-swap", fixes("arigatuo", U"ありがとう"), "0");
    expect("typo-neighbor", fixes("arigstou", U"ありがとう"), "1");
    expect("typo-extra", fixes("arigaatou", U"ありがとう"), "2");
    expect("typo-missing", fixes("arigtou", U"ありがとう"), "3");
    expect("typo-two", fixes("argiatuo", U"ありがとう"), "-");
    expect("typo-itself", fixes("arigatou", U"ありがとう"), "-");
    expect("typo-short", std::to_string(aster::typoFixes("aki").size()), "0");
    expect("typo-symbols", std::to_string(aster::typoFixes("12*3=abc").size()), "0");

    using S = aster::Key::Sym;
    using K = aster::RequestKind;
    using aster::Key;
    FakeBackend backend;
    FakeHost host;
    aster::SessionConfig config;
    config.enablePrediction = false;
    aster::Session session(backend, host, config);
    auto convert = [&](const char *keys, std::vector<std::string> learned = {}) {
        for (const char *c = keys; *c; ++c) session.processKey(Key::character(*c));
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), {"有賀津尾", "蟻が津尾"}, std::move(learned));
        session.onResult(result);
    };
    auto answer = [&](K kind) {
        auto result = resultFor(backend.submitted.back(), {"ありがとう"});
        result.kind = kind;
        result.kana = U"ありがとう";
        session.onResult(result);
    };
    auto escape = [&] {
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    };
    convert("arigatuo");
    expect("typo-request", backend.submitted.back().kind == K::Correction
                               ? aster::toU8(backend.submitted.back().kana) : "-", "arigatuo");
    answer(K::Correction);
    expect("typo-second", host.view.candidates[1].text + " " + host.view.candidates[1].comment,
           "ありがとう もしかして: ありがとう");
    expect("typo-first", host.view.preeditText(), "有賀津尾");
    session.processKey(Key::special(S::Space));
    session.processKey(Key::special(S::Return));
    expect("typo-commit", host.committed, "ありがとう");
    expect("typo-learned", backend.recorded.back().first, "ありがとう");
    {
        // Added right after the commit, and chosen again after taking the
        // commit back: by what was meant, not by the slip.
        convert("arigatuo");
        auto result = resultFor(backend.submitted.back(), {"有難う"});
        result.kind = K::Correction;
        result.kana = U"ありがとう";
        session.onResult(result);
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        Key add = Key::character('d', true);
        add.ctrl = true;
        session.processKey(add);
        expect("typo-add-word", backend.added.empty() ? "-"
                                                      : backend.added.back().first + "=" +
                                                            backend.added.back().second,
               "ありがとう=有難う");
        backend.recorded.clear();
        host.tells = true;
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        session.processKey(Key::special(S::Return));
        expect("typo-undo-learned", backend.recorded.empty() ? "-" : backend.recorded.back().first,
               "ありがとう");
        host.tells = false;
    }
    {
        // The correction is of that conversion only: what is chosen after
        // going back to typing is learned by what was typed.
        aster::SessionConfig typing;
        FakeBackend other;
        FakeHost app;
        aster::Session again(other, app, typing);
        typeKeys(again, "arigatuo");
        again.processKey(Key::special(S::Space));
        auto result = resultFor(other.submitted.back(), {"有賀津尾"});
        again.onResult(result);
        result = resultFor(other.submitted.back(), {"有難う"});
        result.kind = K::Correction;
        result.kana = U"ありがとう";
        again.onResult(result);
        again.processKey(Key::special(S::Escape));
        result = resultFor(other.submitted.back(), {"有難う"});
        again.onResult(result);
        again.selectCandidate(0);
        expect("typo-forgotten", app.committed + " " +
                                     (other.recorded.empty() ? "-" : other.recorded.back().first),
               "有難う ありがつお");
    }
    {
        // Blocked: for what is typed (chosen from the list), or for the reading
        // that may be meant.
        for (const char *reading : {"ありがつお", "ありがとう", "ほか"}) {
            FakeBackend other;
            FakeHost app;
            const auto path = std::filesystem::temp_directory_path() / "aster-test-blocked-typo.tsv";
            std::filesystem::remove(path);
            app.blocked.setPath(path.string());
            aster::Session again(other, app, config);
            auto correct = [&] {
                typeKeys(again, "arigatuo");
                again.processKey(Key::special(S::Space));
                auto result = resultFor(other.submitted.back(), {"有賀津尾", "蟻が津尾"});
                again.onResult(result);
                result = resultFor(other.submitted.back(), {"有難う"});
                result.kind = K::Correction;
                result.kana = U"ありがとう";
                again.onResult(result);
                const std::string shown = app.view.candidates[1].text;
                return shown;
            };
            expect("typo-block-before", correct(), "有難う");
            if (reading == std::string("ありがつお")) {
                again.processKey(Key::special(S::Space));
                Key block = Key::special(S::Delete, true);
                block.ctrl = true;
                again.processKey(block);
            } else {
                app.blocked.add(reading, "有難う");
            }
            again.processKey(Key::special(S::Escape));
            again.processKey(Key::special(S::Escape));
            expect(std::string("typo-blocked-") + reading, correct(),
                   reading == std::string("ほか") ? "有難う" : "蟻が津尾");
            std::filesystem::remove(path);
        }
    }
    // Too late to go second: the user is choosing already.
    convert("arigatuo");
    session.processKey(Key::special(S::Space));
    answer(K::Correction);
    expect("typo-late", host.view.candidates[1].text + "," + host.view.candidates.back().text,
           "蟻が津尾,ありがとう");
    escape();
    // A server before 0.12.0 converts the letters.
    convert("arigatuo");
    const size_t before = host.view.candidates.size();
    answer(K::Conversion);
    expect("typo-old-server", std::to_string(host.view.candidates.size() - before), "0");
    escape();
    convert("arigatuo", {"有賀津尾"});
    expect("typo-not-learned", backend.submitted.back().kind == K::Conversion ? "y" : "n", "y");
    escape();
    config.correctTypos = false;
    convert("arigatuo");
    expect("typo-off", backend.submitted.back().kind == K::Conversion ? "y" : "n", "y");
}

// Names that the dictionary does not have.
void nameTests() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-names";
    fs::remove_all(dir);
    fs::create_directories(dir);
    const std::string pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                            "2 助詞,格助詞,一般,*,*,*,*\n3 名詞,固有名詞,一般,*,*,*,*\n"
                            "4 名詞,固有名詞,人名,姓,*,*,*\n5 名詞,固有名詞,人名,名,*,*,*\n"
                            "6 動詞,自立,*,*,一段,連用形,*\n7 記号,一般,*,*,*,*,*\n";
    std::string costs = "8\n";
    for (int right = 0; right < 8; ++right) {
        for (int left = 0; left < 8; ++left) {
            costs += std::to_string(100 + (right * 5 + left * 3) % 8 * 60) + "\n";
        }
    }
    std::vector<std::string> rows = {
        "あいす\tアイス\t4000\t1\t1", "あいす\t愛す\t5500\t6\t6", "いながき\t稲垣\t4500\t4\t4",
        "いな\t稲\t6500\t1\t1", "がき\t柿\t6000\t1\t1", "くるみ\tくるみ\t5500\t5\t5",
        "くるみ\t胡桃\t5600\t1\t1", "と\tと\t300\t2\t2", "を\tを\t300\t2\t2",
        "が\tが\t300\t2\t2", "たべ\t食べ\t3000\t6\t6", "きた\t来た\t3500\t6\t6",
        "こうえん\t公園\t3500\t1\t1", "で\tで\t300\t2\t2", "みた\t見た\t3500\t6\t6",
        "はんき\t半期\t5500\t1\t1", "れお\tレオ\t6000\t5\t5", "かんしゅう\t監修\t4500\t1\t1",
        "じ\t寺\t4500\t1\t1", "かんしゅうじ\t勧修寺\t7000\t3\t3", "びゅー\tビュー\t5000\t1\t1"};
    std::sort(rows.begin(), rows.end(), [](const std::string &a, const std::string &b) {
        const auto reading = [](const std::string &row) { return row.substr(0, row.find('\t')); };
        const auto cost = [](const std::string &row) {
            return std::stoi(row.substr(row.find('\t', row.find('\t') + 1) + 1));
        };
        return std::pair(reading(a), cost(a)) < std::pair(reading(b), cost(b));
    });
    std::string dictionaryText;
    for (const auto &row : rows) dictionaryText += row + "\n";
    std::ofstream(dir / "dictionary.tsv", std::ios::binary) << dictionaryText;
    std::ofstream(dir / "mozc-connection.txt", std::ios::binary) << costs;
    std::ofstream(dir / "mozc-pos.txt", std::ios::binary) << pos;
    std::ofstream(dir / "none.tsv", std::ios::binary) << "んんん\tン・ンン\n";
    // (くる: too short. いながきくるみ is written as the dictionary has it, too.)
    std::ofstream(dir / "names.tsv", std::ios::binary)
        << "あいす\tアイス\nあいす\t愛洲\nいながきくるみ\t稲垣来泉\nかんしゅうじれお\t勧修寺玲旺\n"
           "かんしゅうてら\t監修寺\nくいべ\t食べ\nくる\t来\nくるみ\t来泉\nこうえんで\t公演出\nびゅー\tVIEW\n";
    {
        aster::Dictionary dictionary, names, none;
        aster::Connection connection;
        dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
        names.load(aster::toU8Path(dir / "names.tsv"));
        none.load(aster::toU8Path(dir / "none.tsv"));
        connection.assign(costs, pos);
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::UserDictionary user;
        user.assign("いながきくるみ\t稲垣くるみ\t人名\n");

        // What a conversion costs with one word more in it: as when the dictionary
        // has the word.
        {
            std::string wrong;
            const std::u32string reading = U"いながきくるみとあいすをたべ";
            const auto best = lattice.convert(reading, 1);
            int tried = 0;
            for (const auto &[begin, end, id, cost] :
                 {std::tuple(0, 7, 3, 9000), std::tuple(0, 7, 3, 12000), std::tuple(4, 7, 5, 5000),
                  std::tuple(2, 9, 1, 300), std::tuple(8, 11, 3, 4100), std::tuple(8, 14, 6, 7000),
                  std::tuple(0, 14, 3, 20000), std::tuple(7, 8, 2, 250)}) {
                const std::string kana = aster::toU8(reading.substr(begin, end - begin));
                std::vector<std::string> with = rows;
                with.push_back(kana + "\t■\t" + std::to_string(cost) + "\t" + std::to_string(id) +
                               "\t" + std::to_string(id));
                std::sort(with.begin(), with.end(), [](const auto &a, const auto &b) {
                    return a.substr(0, a.find('\t')) < b.substr(0, b.find('\t'));
                });
                {
                    std::ofstream out(dir / "with.tsv", std::ios::binary);
                    for (const auto &row : with) out << row << "\n";
                }
                aster::Dictionary more;
                more.load(aster::toU8Path(dir / "with.tsv"));
                int through = -1;
                for (const auto &path : aster::LatticeConverter(more, connection).convert(reading, 400)) {
                    if (path.text().find("■") != std::string::npos) {
                        through = path.cost;
                        break;
                    }
                }
                const auto behind = lattice.behindWith(
                    reading, {{"", static_cast<size_t>(begin), static_cast<size_t>(end), id, id, cost}});
                ++tried;
                if (through < 0 || behind.size() != 1 || behind[0] != through - best[0].cost) {
                    wrong += kana + " " + std::to_string(behind.empty() ? 0 : behind[0]) + " not " +
                             std::to_string(through - best[0].cost) + " ";
                }
            }
            expect("lattice-behind", wrong + std::to_string(tried), "8");
            expect("lattice-behind-none",
                   std::to_string(lattice.behindWith(reading, {}).size()) + " " +
                       (lattice.behindWith(U"", {{"", 0, 0, 1, 1, 1}}).front() > 1000000 ? "y" : "n"),
                   "0 y");
        }

        const aster::NameData where{&names, &dictionary, &connection, &lattice, nullptr};
        auto places = [&](std::u32string_view reading, float least = -100.0f, int cost = 7650,
                          const aster::UserDictionary *own = nullptr) {
            std::string out;
            aster::NameData data = where;
            data.user = own;
            for (const auto &place : aster::findNames(reading, data, cost, least)) {
                out += std::to_string(place.begin) + "-" + std::to_string(place.end);
                for (const auto &name : place.names) out += " " + name;
                out += place.lead > 0 ? "+ " : "- ";
            }
            return out;
        };
        expect("names-places", places(U"きのういながきくるみと"), "3-10 稲垣来泉+ 7-10 来泉- ");
        expect("names-known", places(U"あいすを"), "0-3 愛洲- "); // (アイス is in the dictionary)
        expect("names-katakana", places(U"イナガキクルミ"), "0-7 稲垣来泉+ 4-7 来泉- ");
        expect("names-none", places(U"こうえん") + places(U"くると") + places(U""), "");
        expect("names-least", places(U"いながきくるみ", -1.0f) + places(U"あいすを", -1.0f) +
                                  places(U"あいす", -1.0f),
               "0-7 稲垣来泉+ 0-3 愛洲- "); // (of the whole reading always)
        expect("names-cost", places(U"いながきくるみ", -100.0f, 20000), "0-7 稲垣来泉- 4-7 来泉- ");
        expect("names-user", places(U"いながきくるみ", -100.0f, 7650, &user),
               "0-7 稲垣来泉- 4-7 来泉- "); // (the user's word is likelier)
        // And how they are read: as names rather than as two words, but not than as
        // one in common use.
        std::string readings;
        for (const auto *use : {static_cast<const aster::Dictionary *>(nullptr),
                                static_cast<const aster::Dictionary *>(&names)}) {
            for (const auto text : {U"稲垣来泉が来た", U"アイスを食べ", U"来と", U"監修寺"}) {
                const auto found =
                    aster::findReading(text, {&dictionary, &connection, nullptr, nullptr, use});
                readings += (found ? aster::toU8(*found) : "-") + " ";
            }
        }
        expect("names-reading", readings, "- あいすをたべ - かんしゅうじ "
                                          "いながきくるみがきた あいすをたべ - かんしゅうてら ");
        aster::NameData without = where;
        without.lattice = nullptr;
        expect("names-no-lattice", std::to_string(aster::findNames(U"あいす", without, 1, 0).size()),
               "0");

        // Without the model.
        aster::ConversionData data{&dictionary, nullptr, &lattice, nullptr, &connection};
        auto convert = [&](aster::Zenz *zenz, const std::u32string &reading, size_t length = 0) {
            aster::ConversionRequest request;
            request.kana = reading;
            request.length = length ? length : reading.size();
            request.numCandidates = 6;
            return aster::ConversionWorker::convert(zenz, data, request);
        };
        auto at = [](const std::vector<std::string> &list, const std::string &text) {
            const auto found = std::find(list.begin(), list.end(), text);
            return found == list.end() ? std::string("- ")
                                       : std::to_string(found - list.begin() + 1) + " ";
        };
        const std::u32string both = U"いながきくるみとかんしゅうじれおがきた";
        std::string alone;
        for (const auto *use : {static_cast<const aster::Dictionary *>(nullptr),
                                static_cast<const aster::Dictionary *>(&names)}) {
            data.names = use;
            alone += at(convert(nullptr, U"いながきくるみがきた"), "稲垣来泉が来た");
            alone += at(convert(nullptr, U"いながきくるみがきた", 8), "稲垣来泉が");
            alone += at(convert(nullptr, U"あいすをたべ"), "アイスを食べ");
            const auto ice = convert(nullptr, U"あいす");
            alone += at(ice, "アイス") + (at(ice, "愛洲") != "- " ? "y / " : "n / ");
        }
        expect("names-lattice", alone, "- - 1 1 n / 1 1 1 1 y / ");

        if (const char *path = std::getenv("ASTER_MODEL"); path && *path) {
            aster::ZenzOptions options;
            options.modelPath = path;
            aster::Zenz zenz;
            std::string error;
            expect("names-model", zenz.load(options, &error) ? "ok" : error, "ok");
            const std::vector<std::u32string> readings = {U"いながきくるみ", U"いながきくるみがきた",
                                                          U"あいす", U"あいすをたべ", U"びゅー", both};
            std::vector<std::vector<std::string>> plain;
            data.names = nullptr;
            for (const auto &reading : readings) plain.push_back(convert(&zenz, reading));
            data.names = &none;
            bool same = true;
            for (size_t i = 0; i < readings.size(); ++i) {
                same = same && convert(&zenz, readings[i]) == plain[i];
            }
            expect("names-model-none", same ? "y" : "n", "y");
            data.names = &names;
            std::vector<std::vector<std::string>> named;
            for (const auto &reading : readings) named.push_back(convert(&zenz, reading));
            expect("names-model-first", named[0][0] + " " + named[1][0], "稲垣来泉 稲垣来泉が来た");
            // Words in common use stay where they were; the names are among the others.
            expect("names-model-words",
                   std::string(named[2][0] == plain[2][0] && named[3][0] == plain[3][0] &&
                                       named[4][0] == plain[4][0]
                                   ? "y "
                                   : "n ") +
                       (at(named[2], "愛洲") != "- " && at(named[4], "VIEW") != "- " ? "y" : "n"),
                   "y y");
            expect("names-model-both", named[5][0], "稲垣来泉と勧修寺玲旺が来た");
            expect("names-model-segment", convert(&zenz, both, 7)[0], "稲垣来泉");
            // (Names that go on after the segment, or begin there, are not in it.)
            const auto segment = convert(&zenz, readings[1], 4);
            data.names = &none;
            expect("names-model-beyond", segment == convert(&zenz, readings[1], 4) ? "y" : "n", "y");
            data.names = &names;
            // One that the costs speak against counts as the texts of the lattice do.
            aster::ConversionData far = data;
            far.ranking.nameCost = 30000.0f;
            far.ranking.latticeFall = far.ranking.latticeLeast = 0.0f;
            std::vector<float> ranks;
            for (const float weight : {0.0f, 0.5f}) {
                far.ranking.latticeWeight = weight;
                const auto with = aster::ConversionWorker::withNames(
                    zenz, far, U"あいす", {}, {"アイス", -1.0f}, -1.0f, std::u32string::npos);
                ranks.push_back(with.empty() ? 0.0f : with.front().logProb);
            }
            expect("names-model-far",
                   std::to_string(std::lround((ranks[0] - ranks[1]) * 100.0f)),
                   std::to_string(std::lround(50.0f * far.ranking.latticeCap)));
            // One that zenz thinks of itself, but not first, goes up as others do.
            const auto isKanji = [](char32_t c) { return c >= U'一' && c <= U'鿿'; };
            const auto last = std::find_if(plain[0].rbegin(), plain[0].rend(), [&](const auto &text) {
                const std::u32string all = aster::toU32(text);
                return std::any_of(all.begin(), all.end(), isKanji);
            });
            std::ofstream(dir / "known.tsv", std::ios::binary) << "いながきくるみ\t" << *last << "\n";
            aster::Dictionary known;
            known.load(aster::toU8Path(dir / "known.tsv"));
            data.names = &known;
            expect("names-model-known",
                   *last == plain[0][0] ? "(it is the first)" : convert(&zenz, readings[0])[0], *last);
            data.names = &names;
            data.user = &user;
            expect("names-model-user", convert(&zenz, readings[0])[0], "稲垣くるみ");
            data.user = nullptr;
            aster::ConversionRequest request;
            request.kind = aster::RequestKind::Prediction;
            request.kana = U"いながきくるみ";
            request.length = request.kana.size();
            request.numCandidates = 4;
            std::string predicted;
            for (const auto *use : {&none, &names}) {
                data.names = use;
                predicted += at(aster::ConversionWorker::predict(zenz, request, {}, data), "稲垣来泉");
            }
            expect("names-model-predict", predicted, "- 1 ");
        }
    }
    {
        // The file is one of the options.
        std::mutex mutex;
        std::condition_variable arrived;
        std::map<uint64_t, aster::ConversionResult> results;
        std::string errors;
        aster::LocalBackend backend(
            [&](aster::ConversionResult r) {
                std::lock_guard lock(mutex);
                const uint64_t id = r.id;
                results[id] = std::move(r);
                arrived.notify_all();
            },
            [&](const std::string &error) {
                std::lock_guard lock(mutex);
                errors += error.find("no-such.tsv") != std::string::npos ? "!" : "";
            });
        aster::ZenzOptions options;
        options.dictionaryPath = aster::toU8Path(dir / "dictionary.tsv");
        std::string told;
        uint64_t id = 0;
        for (const char *file : {"", "names.tsv", "no-such.tsv", ""}) {
            options.namesPath = *file ? aster::toU8Path(dir / file) : std::string();
            backend.setOptions(options);
            aster::ConversionRequest r;
            r.id = ++id;
            r.kana = U"いながきくるみ";
            r.length = r.kana.size();
            backend.submit(r);
            std::unique_lock lock(mutex);
            if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return results.count(id) > 0; })) {
                told += "<timeout> ";
                continue;
            }
            const auto &list = results[id].candidates;
            told += (list.empty() ? "-" : list[0]) + " ";
            r.id = ++id;
            r.kind = aster::RequestKind::Reading;
            r.kana = U"稲垣来泉";
            r.length = r.kana.size();
            backend.submit(r);
            if (!arrived.wait_for(lock, std::chrono::seconds(10),
                                  [&] { return results.count(id) > 0; })) {
                told += "<timeout> ";
                continue;
            }
            told += results[id].candidates.empty() ? "- " : results[id].candidates[0] + " ";
        }
        expect("names-option", told + errors,
               "稲垣くるみ - 稲垣来泉 いながきくるみ 稲垣くるみ - 稲垣くるみ - !");
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// The user's own ways to write words.
void writingStyleTests() {
    using aster::NumberStyle;
    using LongVowel = aster::OwnNotation::LongVowel;
    aster::Notation notation;
    expect("styles-notation", notation.load(ASTER_SOURCE_DIR "/data/notation.tsv") ? "y" : "n", "y");
    std::map<std::string, std::string> settings{{"AlnumWidth", "Half"}};
    const aster::SettingValue setting = [&](const std::string &key) { return settings[key]; };
    auto show = [](const std::vector<aster::StyleChange> &changes) {
        std::string out;
        for (const auto &one : changes) {
            out += (out.empty() ? "" : ",") + one.now + ">" + one.then + (one.why.empty() ? "" : "(" + one.why + ")");
        }
        return out;
    };
    // Each name that a style has is in the list of words.
    for (size_t style = 0; style < aster::writingStyles().size(); ++style) {
        const auto changes = aster::changesForStyle(style, setting, notation, {});
        const auto result = aster::withStyleChanges(changes, notation, {});
        aster::Notation after = notation;
        after.prefer(result.settings.count("Notation") ? result.settings.at("Notation") : "");
        for (const auto &[key, value] : result.settings) {
            settings[key] = value;
        }
        expect(std::string("styles-once ") + aster::writingStyles()[style].name,
               show(aster::changesForStyle(style, setting, after, result.own.value_or(aster::OwnNotation()))), "");
        settings = {{"AlnumWidth", "Half"}};
    }
    const auto official = aster::changesForStyle(0, setting, notation, {});
    const auto made = aster::withStyleChanges(official, notation, {});
    expect("styles-official",
           made.settings.at("NumberStyle") + (made.settings.count("AlnumWidth") ? " width" : "") +
               (made.own && made.own->longVowel() == LongVowel::Written ? " ー " : " ") +
               std::to_string(std::count(made.settings.at("Notation").begin(), made.settings.at("Notation").end(), ',') + 1),
           "arabic ー 29");
    {
        // By what was learned.
        namespace fs = std::filesystem;
        const fs::path dir = fs::temp_directory_path() / "aster-test-styles";
        fs::create_directories(dir);
        std::ofstream(dir / "dictionary.tsv", std::ios::binary)
            << "きて\t来て\t100\t2\t2\nください\tください\t100\t1\t1\nください\t下さい\t100\t1\t1\n"
               "こと\tこと\t100\t3\t3\nこと\t事\t100\t3\t3\nみて\t見て\t100\t2\t2\n";
        {
            aster::Dictionary dictionary;
            dictionary.load(aster::toU8Path(dir / "dictionary.tsv"));
            aster::Connection connection;
            std::string costs = "6\n";
            for (int i = 0; i < 36; ++i) costs += "0\n";
            connection.assign(costs, "1 動詞,非自立,*,*,五段・ラ行特殊,命令ｉ,くださる\n2 動詞,自立,*,*,一段,連用形,*\n"
                                     "3 名詞,非自立,一般,*,*,*,*\n4 名詞,一般,*,*,*,*,*\n5 記号,一般,*,*,*,*,*\n");
            const aster::LatticeConverter lattice(dictionary, connection);
            const aster::SegmentData data{&dictionary, &connection, &lattice, nullptr};
            auto found = [&](std::vector<aster::WrittenText> written) {
                return show(aster::changesByTexts(written, setting, notation, {}, data));
            };
            expect("styles-learned",
                   found({{"きてください", "来て下さい", 2}, {"みてください", "見て下さい", 1}, {"みてください", "見てください", 1},
                          {"きてください", "来てください", 0}, {"ください", "下さい", 9}}),
                   "（決めない）>下さい(10 回のうち 8 回)");
            expect("styles-learned-few", found({{"きてください", "来て下さい", 2}}), "");
            expect("styles-learned-both", found({{"きてください", "来て下さい", 3}, {"みてください", "見てください", 2}}), "");
            expect("styles-learned-numbers",
                   found({{"さんにん", "3人", 2}, {"にじゅっぷん", "20分", 1}, {"ひとり", "一人", 5}}),
                   "変えない>算用数字にそろえる（3人）(3 回のうち 3 回)");
            expect("styles-learned-long", found({{"さーば", "サーバ", 3}, {"ゆーざ", "ユーザ", 1}, {"どらま", "ドラマ", 5}}),
                   "（決めない）>付けない（サーバ）(4 回のうち 4 回)");
        }
        fs::remove_all(dir);
    }
}

void ownNotationTests() {
    using Own = aster::OwnNotation;
    Own own;
    own.assign("\xEF\xBB\xBF# mine\r\nサーバー\tサーバ\r\nお問い合わせ\tお問合せ\tお問い合せ\r\nだけ\nx\tx\n"
               "行う\t行なう\n子ども達\t子供たち\n");
    expect("own-notation-text", own.text(),
           "# mine\nサーバー\tサーバ\nお問い合わせ\tお問合せ\tお問い合せ\n行う\t行なう\n子ども達\t子供たち\n");
    auto apply = [&](const std::u32string &text, const Own::Words &words = {}) {
        return aster::toU8(own.apply(text, words)) + " ";
    };
    expect("own-notation-words",
           apply(U"新しいサーバです", {{0, 3}, {3, 6}, {6, 8}}) + apply(U"サーバーとサーバント", {{0, 4}, {4, 5}, {5, 10}}) +
               apply(U"ファイルサーバに", {{0, 7}, {7, 8}}) + apply(U"お問合せ先", {{0, 1}, {1, 4}, {4, 5}}),
           "新しいサーバーです サーバーとサーバント ファイルサーバーに お問い合わせ先 ");
    // However the verb ends, but not where the word goes on otherwise.
    expect("own-notation-verb",
           apply(U"会議を行なった", {{0, 2}, {2, 3}, {3, 6}, {6, 7}}) + apply(U"行なう", {{0, 3}}) +
               apply(U"行なわない", {{0, 3}, {3, 5}}) + apply(U"行列", {{0, 2}}),
           "会議を行った 行う 行わない 行列 ");
    // More kana than there were: only where it is read so.
    Own more;
    more.assign("行なう\t行う\nお問い合わせ\tお問い\n");
    expect("own-notation-reading",
           aster::toU8(more.apply(U"会議を行った", {{0, 2}, {2, 3}, {3, 5, U"おこなっ"}, {5, 6}})) +
               aster::toU8(more.apply(U"学校に行った", {{0, 2}, {2, 3}, {3, 5, U"いっ"}, {5, 6}})) +
               aster::toU8(more.apply(U"行なった", {{0, 3, U"おこなっ"}, {3, 4}})) +
               aster::toU8(more.apply(U"行った")) + aster::toU8(more.apply(U"行う")) +
               aster::toU8(more.apply(U"お問い合わせ", {{0, 3}, {3, 6}})),
           "会議を行なった学校に行った行なった行った行なうお問い合わせ");
    // Without the words, by the kinds of the characters.
    expect("own-notation-plain", apply(U"サーバを見る") + apply(U"サーバント") + apply(U"Webサーバ"),
           "サーバーを見る サーバント Webサーバー ");
    expect("own-notation-not-within", apply(U"子供たちの", {{0, 4}, {4, 5}}) + apply(U"子供たちの", {{0, 2}, {2, 5}}),
           "子ども達の 子供たちの ");
    size_t changed = 0;
    own.apply(U"サーバとサーバ", {}, &changed);
    expect("own-notation-changed", std::to_string(changed), "2");
    // The long vowel at the end.
    own = Own();
    own.setLongVowel(Own::LongVowel::Omitted);
    expect("own-notation-omitted",
           apply(U"ユーザーのメモリーとコーヒー") + apply(U"ドラマーがカレンダーを見る") + own.text(),
           "ユーザのメモリとコーヒー ドラマーがカレンダーを見る ＊\t＊ー\n");
    expect("own-notation-omitted-within",
           apply(U"ファイルサーバーとサブフォルダー") + apply(U"ゴブリンスレイヤーとスプリンターとプレイヤー") +
               apply(U"自動車メーカーのセンサー", {{0, 7}, {7, 8}, {8, 12}}),
           "ファイルサーバとサブフォルダ ゴブリンスレイヤーとスプリンターとプレイヤー 自動車メーカーのセンサ ");
    own.assign("＊ー\t＊\n");
    expect("own-notation-written", apply(U"ユーザのメモリとドラマ") + apply(U"データベースサーバ", {{0, 9}}),
           "ユーザーのメモリーとドラマ データベースサーバー ");
    expect("own-notation-written-within",
           apply(U"ハマスタとフレイヤ") + apply(U"ラッパとセキュリティ") + apply(U"リアモニタとバスドライバ"),
           "ハマスタとフレイヤ ラッパとセキュリティ リアモニターとバスドライバー ");
    expect("own-notation-empty", std::string(own.empty() ? "y" : "n") + (Own().empty() ? "y" : "n"), "ny");

    std::string problems;
    own = Own();
    auto set = [&](std::optional<size_t> index, const char *preferred, const char *others) {
        problems += std::to_string(static_cast<int>(own.set(index, preferred, others)));
    };
    set(std::nullopt, "サーバー", " サーバ / サバ、");
    set(std::nullopt, "", "あ");
    set(std::nullopt, "あ", " 、 ");
    set(std::nullopt, "あ", "い、あ");
    set(std::nullopt, "サーバ", "あ");
    set(std::nullopt, "い", "サーバー");
    set(std::nullopt, "#あ", "い");
    set(0, "サーバー", "サーバ");
    expect("own-notation-problems", problems + own.text(), "01123340サーバー\tサーバ\n");
    own.remove(0);
    own.remove(5);
    expect("own-notation-removed", own.text(), "");

    // In conversions: the other form comes next.
    aster::Notation notation;
    notation.assign("がっこう\t名詞\tstem\tがっこう=がっこう\t学校=学校\n");
    own.assign("サーバー\tサーバ\n");
    notation.setOwn(own);
    expect("own-notation-active", notation.active() ? "y" : "n", "y");
    std::vector<std::string> list = {"サーバを", "鯖を"};
    notation.applyTo(list, U"さーばを", {});
    std::string all;
    for (const auto &text : list) all += text + ",";
    expect("own-notation-list", all, "サーバーを,サーバを,鯖を,");
    const auto respelled = aster::respellWords(U"サーバを見る", notation, {});
    expect("own-notation-respelled", aster::toU8(respelled.text) + std::to_string(respelled.changed), "サーバーを見る1");
}

// The towns of addresses.
void townTests() {
    namespace fs = std::filesystem;
    const fs::path dir = fs::temp_directory_path() / "aster-test-towns";
    fs::create_directories(dir);
    { // (the files are in use until it ends)
    {
        std::ofstream out(dir / "towns.tsv", std::ios::binary);
        out << "中央区\t中央区\t0\tちゅうおうく\n中央区ぎんざ\t銀座\t0\t1040061\n中央区ぎんざにし\t銀座西\t0\t1040000\n"
               "中央区しば\t芝\t0\t1050014\n京都市中央区\t京都市中央区\t0\tきょうとしちゅうおうく\n"
               "京都市中央区ぎんざ\t吟座\t0\t6040000\n坂井市\t坂井市\t0\tさかいし\n"
               "坂井市みくに\t三国\t0\t9130045\n堺市\t堺市\t0\tさかいし\n";
        std::ofstream words(dir / "dictionary.tsv", std::ios::binary);
        words << "かわ\t川\t3000\t1\t1\nきょうと\t京都\t3000\t1\t1\nぎんざ\t銀坐\t3000\t1\t1\n"
                 "く\t区\t3000\t1\t1\nさかい\t堺\t3000\t1\t1\nさかい\t坂井\t4000\t1\t1\nし\t市\t3000\t1\t1\n"
                 "しばらく\tしばらく\t3000\t1\t1\nちゅうおう\t中央\t3000\t1\t1\nちょうめ\t長め\t3000\t1\t1\n"
                 "に\tに\t1000\t1\t1\n"
                 "の\tの\t1000\t1\t1\nみくに\t御国\t3000\t1\t1\nらく\t楽\t3000\t1\t1\n";
    }
    aster::Towns towns;
    expect("towns-load", towns.load((dir / "towns.tsv").string()) ? "y" : "n", "y");
    expect("towns-city", std::string(towns.isCity("中央区") ? "y" : "n") + (towns.isCity("中央区ぎんざ") ? "y" : "n") +
                             (towns.isCity("北区") ? "y" : "n") + (towns.isCity("") ? "y" : "n"), "ynnn");
    auto find = [&](const char *city, const std::u32string &reading) {
        const auto found = towns.find(city, reading);
        return found.names.empty() ? std::string("-") : found.names[0] + std::to_string(found.length);
    };
    expect("towns-find", find("中央区", U"ぎんざ4ちょうめ") + find("中央区", U"ぎんざにしに") + find("中央区", U"つきじ") +
                             find("北区", U"ぎんざ"), "銀座3銀座西5--");

    aster::Dictionary dictionary;
    dictionary.load((dir / "dictionary.tsv").string());
    aster::Connection connection;
    connection.assign("3\n0\n0\n0\n0\n0\n0\n0\n0\n0\n", "1 名詞,一般,*,*,*,*,*\n2 記号,一般,*,*,*,*,*\n");
    const aster::LatticeConverter lattice(dictionary, connection);
    const aster::SegmentData data{&dictionary, &connection, &lattice, nullptr};
    auto convert = [&](std::vector<std::string> candidates, const std::u32string &reading,
                       const std::string &before = {}) {
        const auto found = towns.inConversion(candidates, reading, before, data);
        return (found.empty() ? "-" : found[0]) + " ";
    };
    expect("towns-converted",
           convert({"中央区銀坐"}, U"ちゅうおうくぎんざ") + convert({"中央区銀坐に"}, U"ちゅうおうくぎんざに") +
               convert({"京都市中央区銀坐"}, U"きょうとしちゅうおうくぎんざ") + convert({"中央区の銀坐"}, U"ちゅうおうくのぎんざ") +
               convert({"堺市御国", "坂井市御国"}, U"さかいしみくに") + convert({"中央区銀坐4長め"}, U"ちゅうおうくぎんざ4ちょうめ"),
           "中央区銀座 中央区銀座に 京都市中央区吟座 中央区の銀座 坂井市三国 中央区銀座4長め ");
    expect("towns-none",
           convert({"中央区しばらく"}, U"ちゅうおうくしばらく") + convert({"中央区銀座"}, U"ちゅうおうくぎんざ") +
               convert({"堺市御国"}, U"さかいしみくに") + convert({"京都"}, U"きょうと") + convert({}, U"ぎんざ"),
           "- - - - - ");
    // After an address that is there already.
    expect("towns-after", convert({"銀坐に"}, U"ぎんざに", "東京都中央区") + convert({"銀坐"}, U"ぎんざ", "中央区の") +
                              convert({"銀坐"}, U"ぎんざ", "京都市中央区"), "銀座に - 吟座 ");

    auto address = [&](const std::u32string &text) {
        const auto found = towns.addressIn(text);
        return found ? found->code + std::to_string(found->begin) + "-" + std::to_string(found->end) + " " : "- ";
    };
    expect("towns-code", address(U"中央区銀座") + address(U"東京都中央区銀座西1-2") + address(U"私は京都市中央区吟座に住む") +
                             address(U"中央区") + address(U"中央区築地") + address(U"銀座") + address(U"神奈川県中央区銀座"),
           "10400610-5 10400000-9 60400002-10 - - - 10400610-9 ");
    {
        // In the session: the code of a candidate, and the whole address after it.
        using aster::Key;
        using S = aster::Key::Sym;
        FakeBackend backend;
        FakeHost host;
        host.towns.load((dir / "towns.tsv").string());
        host.postalCodes["1040061"] = {"東京都中央区銀座"};
        aster::SessionConfig config;
        config.enablePrediction = false;
        aster::Session session(backend, host, config);
        auto candidates = [&](const std::string &keys, std::vector<std::string> answer) {
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
            typeKeys(session, keys);
            session.processKey(Key::special(S::Space));
            auto result = resultFor(backend.submitted.back(), std::move(answer));
            session.onResult(result);
            std::string out;
            for (size_t i = 0; i < 2 && i < host.view.candidates.size(); ++i) {
                out += host.view.candidates[i].text + "[" + host.view.candidates[i].comment + "] ";
            }
            return out;
        };
        expect("towns-session", candidates("chuuoukuginza4-1", {"中央区銀座4-1"}),
               "中央区銀座4-1[〒104-0061] 〒104-0061 東京都中央区銀座4-1[郵便番号と住所] ");
        expect("towns-session-sentence", candidates("chuuoukuginzanisumu", {"中央区銀座に住む"}),
               "中央区銀座に住む[〒104-0061] ちゅうおうくぎんざにすむ[] ");
        config.enablePostalCode = false;
        expect("towns-session-off", candidates("chuuoukuginza", {"中央区銀座"}), "中央区銀座[] ちゅうおうくぎんざ[] ");
    }
    {
        // The data.
        aster::Towns all;
        all.load(std::string(ASTER_SOURCE_DIR) + "/data/towns.tsv");
        const auto found = all.addressIn(U"長崎県諫早市金谷町");
        const auto town = all.find("中土佐町", U"おおのみところの");
        expect("towns-data", (found ? found->code : "-") + (town.names.empty() ? "" : town.names[0]), "8540004大野見野老野");
    }
    }
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// English words with a mistake in them.
void misspelledTests() {
    aster::WordList words;
    words.assign("the\nother\nwith\nreceive\nwhich\naddress\ntheir\ntomorrow\nseparate\ndress\nembarrass\ncat\n"
                 "database\n");
    std::string got;
    for (const char *word : {"adress", "thier", "recieve", "tommorow", "Embarass", "databse", "seperate", "address",
                             "cta", "xyzzy", "adre-s", "ohter", "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", ""}) {
        got += words.meant(word).value_or("-") + " ";
    }
    expect("misspelled-meant", got,
           "address their receive tomorrow embarrass database separate - - - - other - - ");
    expect("misspelled-again", words.meant("adress").value_or("-"), "address");
    words.assign("adress\n");
    expect("misspelled-other-list", words.meant("addres").value_or("-"), "adress");
    aster::WordList none;
    expect("misspelled-empty", none.meant("adress").value_or("-"), "-");

    aster::EnglishNames names;
    names.assign("github\tGitHub\nios\tiOS\nvscode\tVS Code\n");
    got.clear();
    for (const char *word : {"gihtub", "gthub", "githubb", "vsocde", "ois", "hitgub", "github", "gitrub"}) {
        got += names.meant(word).value_or("-") + " ";
    }
    expect("misspelled-names", got, "github - github vscode - - - github ");
    got.clear();
    for (const auto &[typed, written] : std::vector<std::pair<std::string, std::string>>{
             {"adress", "address"}, {"github", "GitHub"}, {"gihtub", "GitHub"}, {"vscode", "VS Code"},
             {"pullreqest", "pull request"}, {"nodejs", "Node.js"}, {"csharp", "C#"}, {"asterime", "Aster IME"}}) {
        got += aster::isMisspelled(typed, written) ? "y" : "n";
    }
    expect("misspelled-told", got, "ynynynnn");

    // In the session: after what was typed, and it says so.
    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    FakeBackend backend;
    FakeHost host;
    aster::Session session(backend, host, config);
    typeKeys(session, "adress");
    session.processKey(Key::special(S::Space));
    auto english = resultFor(backend.submitted.back(), {"adress"}, {"address"});
    english.kana = U"adress";
    english.length = 6;
    session.onResult(english);
    if (host.view.candidates.empty()) {
        auto converted = resultFor(backend.submitted.back(), {"アドレス"});
        session.onResult(converted);
    }
    expect("misspelled-offered", host.view.candidates.size() > 1 ? host.view.candidates[0].text + " " +
                                                                       host.view.candidates[1].text + " " +
                                                                       host.view.candidates[1].comment : "-",
           "adress address もしかして: address");
    session.processKey(Key::special(S::Escape));
    session.processKey(Key::special(S::Escape));
    typeKeys(session, "kyouhaadresswo");
    session.processKey(Key::special(S::Space));
    english = resultFor(backend.submitted.back(), {"adress"}, {"address"});
    english.kana = U"きょうはadressを";
    english.length = 14;
    session.onResult(english);
    auto converted = resultFor(backend.submitted.back(), {"今日はadressを"});
    session.onResult(converted);
    expect("misspelled-within", host.view.candidates[1].text + " " + host.view.candidates[1].comment,
           "今日はaddressを もしかして: address");
}

// A day with a time, the time elsewhere, ages and prices.
void momentTests() {
    auto join = [](const std::vector<aster::Computed> &list) {
        std::string out;
        for (const auto &c : list) out += c.text + ",";
        return out;
    };
    auto first = [](const std::vector<aster::Computed> &list) { return list.empty() ? "-" : list[0].text; };
    auto told = [](const std::vector<aster::Computed> &list) {
        return list.empty() ? "-" : list[0].text + " " + list[0].comment;
    };
    std::tm now{}; // Wednesday
    now.tm_year = 126, now.tm_mon = 11, now.tm_mday = 16, now.tm_hour = 14, now.tm_min = 5;
    auto seconds = [](int month, int day, int hour, int minute = 0, int year = 2026) {
        std::tm t{};
        t.tm_year = year - 1900, t.tm_mon = month - 1, t.tm_mday = day, t.tm_hour = hour, t.tm_min = minute;
        t.tm_isdst = -1;
        return std::mktime(&t);
    };
    auto moment = [&](const std::u32string &reading) { return aster::momentCandidates(reading, now); };
    expect("moment", join(moment(U"あしたの21じ")),
           "2026/12/17 21:00,12月17日（木）21時,12月17日（木）21:00,2026年12月17日 21:00,2026-12-17T21:00,");
    expect("moment-half", moment(U"きょうの9じはん")[1].text, "12月16日（水）9時30分");
    std::string firsts;
    for (const char32_t *reading :
         {U"あさってごご3じ", U"らいしゅうのげつようびの10じ15ふん", U"きんようびのよる8じ", U"すいようの18:30",
          U"3にちごのごぜん7じ", U"2しゅうかんごの12じ", U"12/25の18:00", U"12がつ25にち19じ", U"2027/1/5のしょうご",
          U"きのうのくじ", U"あすのれいじ", U"どようのじゅうにじさんじゅっぷん", U"あしたの25じ"}) {
        firsts += first(moment(reading)) + "|";
    }
    expect("moment-days", firsts,
           "2026/12/18 15:00|2026/12/21 10:15|2026/12/18 20:00|2026/12/16 18:30|2026/12/19 07:00|"
           "2026/12/30 12:00|2026/12/25 18:00|2026/12/25 19:00|2027/01/05 12:00|2026/12/15 09:00|"
           "2026/12/17 00:00|2026/12/19 12:30|2026/12/18 01:00|");
    std::string none;
    for (const char32_t *reading : {U"あした", U"21じ", U"あしたの", U"あしたの21じから", U"あしたの3じかん", U"きょうごご12じ",
                                    U"あしたの31じ", U"あしたのじ", U"きょうとの9じ", U"きょうかいの9じ"}) {
        none += join(moment(reading));
    }
    expect("moment-none", none, "");
    expect("moment-told", told(moment(U"あしたの9じ")), "2026/12/17 09:00 明日");
    // In Discord also as what everyone sees in their own time.
    const std::string at = std::to_string(static_cast<long long>(seconds(12, 17, 21)));
    expect("moment-discord", join(aster::momentCandidates(U"あしたの21じ", now, true)).substr(0, 60),
           ("2026/12/17 21:00,<t:" + at + ":F>,<t:" + at + ":R>,12月17日（木）21時").substr(0, 60));
    expect("moment-discord-programs",
           std::string(aster::isDiscord("C:\\x\\Discord.exe") ? "y" : "n") +
               (aster::isDiscord("com.discordapp.Discord") ? "y" : "n") + (aster::isDiscord("vesktop") ? "y" : "n") +
               (aster::isDiscord("discordant") ? "y" : "n") + (aster::isDiscord("") ? "y" : "n"),
           "yyynn");

    // Elsewhere: whatever the time zone of this computer is.
    auto elsewhere = [&](int hours, std::time_t from) {
        const std::time_t there = from + hours * 3600;
        std::tm t = *std::gmtime(&there);
        char text[8];
        std::snprintf(text, sizeof text, "%02d:%02d", t.tm_hour, t.tm_min);
        return std::string(text);
    };
    auto world = [&](const std::u32string &reading, const std::tm &when) {
        return first(aster::worldTimeCandidates(reading, when));
    };
    std::tm summer = now;
    summer.tm_mon = 6;
    const std::time_t winterAt = seconds(12, 16, 14, 5), summerAt = seconds(7, 16, 14, 5);
    expect("world-now", world(U"にゅーよーくのいま", now) + world(U"ニューヨークのじこく", summer) +
                            world(U"ろんどんじかん", now) + world(U"ろんどんのじこく", summer) +
                            world(U"しどにーのいま", now) + world(U"しどにーのいま", summer),
           elsewhere(-5, winterAt) + elsewhere(-4, summerAt) + elsewhere(0, winterAt) + elsewhere(1, summerAt) +
               elsewhere(11, winterAt) + elsewhere(10, summerAt));
    // 9:00 in India is 3:30 UTC, on whatever day that is there now.
    {
        const std::time_t there = winterAt + 5 * 3600 + 1800;
        std::tm day = *std::gmtime(&there);
        const std::time_t meant = there - (day.tm_hour * 3600 + day.tm_min * 60 + day.tm_sec) + 9 * 3600 -
                                  (5 * 3600 + 1800);
        std::tm here = *std::localtime(&meant);
        char text[8];
        std::snprintf(text, sizeof text, "%02d:%02d", here.tm_hour, here.tm_min);
        const std::string got = world(U"いんどの9じ", now);
        expect("world-there", got == "-" && here.tm_hour == 9 ? text : got, text);
    }
    expect("world-none", world(U"にゅーよーく", now) + world(U"にゅーよーくの", now) + world(U"どいつのいぬ", now) +
                             world(U"ぱりじぇんぬ", now) + world(U"どこかのいま", now),
           "-----");
    {
        std::string_view text = "おーくらんどの";
        const auto place = aster::takeWorldPlace(text);
        namespace chrono = std::chrono;
        const chrono::sys_seconds shown = chrono::sys_days(chrono::year(2026) / 1 / 15) + chrono::hours(9);
        expect("world-moment", place ? std::to_string((shown - aster::worldMoment(*place, shown)).count() / 3600) +
                                           std::string(text) : "-", "13の");
    }

    auto age = [&](const std::u32string &reading) { return join(aster::ageCandidates(reading, now)); };
    expect("age", age(U"1985ねんうまれ") + age(U"しょうわ60ねんうまれ") + age(U"へいせいがんねんうまれ"),
           "41歳,40歳,41歳,40歳,37歳,36歳,");
    expect("age-birthday", age(U"1985/12/16うまれ") + age(U"1985/12/17うまれ") + age(U"1985ねん6がつ1にちうまれ"),
           "41歳,40歳,41歳,");
    expect("age-none", age(U"2027ねんうまれ") + age(U"1985ねん") + age(U"85ねんうまれ") + age(U"うまれ"), "");
    expect("age-animal", age(U"2027ねんのえと") + age(U"ことしのえと") + age(U"しょうわ60ねんのえと"),
           "未,未年,ひつじ年,丁未,午,午年,うま年,丙午,丑,丑年,うし年,乙丑,");

    auto price = [&](const std::u32string &reading) { return join(aster::priceCandidates(reading)); };
    expect("price-off", price(U"1000えんの3わりびき") + price(U"1000えん3わりびき") + price(U"12800の25%びき") +
                            price(U"1,000えんの3わり5ぶびき"),
           "700円,700円,9,600,9600,650円,");
    expect("price-part", price(U"12000えんの3わり") + price(U"12000えんの５%"), "3,600円,3600円,600円,");
    expect("price-floor", told(aster::priceCandidates(U"999えんの3わりびき")), "699円 999円の3割引き（1 円未満は切り捨て）");
    expect("price-tax", price(U"1000えんぜいこみ") + price(U"1100えんのぜいぬき") + price(U"980えんぜいこみ"),
           "1,100円,1,080円,1100円,1080円,1,000円,1,019円,1000円,1019円,1,078円,1,058円,1078円,1058円,");
    expect("price-none", price(U"1000えん") + price(U"3わりびき") + price(U"1000えんの") + price(U"1000えんの0わりびき") +
                             price(U"1000えんのひと") + price(U"1000ばい") + price(U"1234567890123えんぜいこみ"),
           "");
}

void computedTests() {
    auto join = [](const std::vector<aster::Computed> &list) {
        std::string out;
        for (const auto &c : list) out += c.text + ",";
        return out;
    };
    auto at = [](int y, int m, int d, int hour = 0, int minute = 0) {
        std::tm t{};
        t.tm_year = y - 1900, t.tm_mon = m - 1, t.tm_mday = d;
        t.tm_hour = hour, t.tm_min = minute;
        return t;
    };
    auto date = [&](const std::u32string &reading, const std::tm &now) {
        return join(aster::dateCandidates(reading, now));
    };
    const std::tm now = at(2026, 12, 16, 14, 5);
    expect("date-today", date(U"きょう", now),
           "2026/12/16,2026-12-16,12月16日（水）,2026年12月16日,令和8年12月16日,12月16日,");
    expect("date-katakana", date(U"キョウ", now).substr(0, 10), "2026/12/16");
    expect("date-other", date(U"きょうと", now), "");
    expect("date-month-end", date(U"あした", at(2026, 4, 30)).substr(0, 10), "2026/05/01");
    expect("date-year-end", date(U"あさって", at(2026, 12, 31)).substr(0, 10), "2027/01/02");
    expect("date-leap", date(U"あした", at(2028, 2, 28)).substr(0, 10), "2028/02/29");
    expect("date-no-leap", date(U"きのう", at(2027, 3, 1)).substr(0, 10), "2027/02/28");
    expect("date-century", date(U"あした", at(2100, 2, 28)).substr(0, 10), "2100/03/01");
    expect("date-era-first", date(U"きょう", at(2019, 5, 1)),
           "2019/05/01,2019-05-01,5月1日（水）,2019年5月1日,令和元年5月1日,5月1日,");
    expect("date-era-before", date(U"きのう", at(2019, 5, 1)),
           "2019/04/30,2019-04-30,4月30日（火）,2019年4月30日,平成31年4月30日,4月30日,");
    expect("date-weekday-today", date(U"すいようび", now).substr(0, 10), "2026/12/16");
    expect("date-weekday-next", date(U"かようび", now).substr(0, 10), "2026/12/22");
    auto told = [&](const std::u32string &reading, const std::tm &day) {
        const auto list = aster::dateCandidates(reading, day);
        return list.empty() ? "-" : list[0].text + " " + list[0].comment;
    };
    expect("date-holiday", told(U"あした", at(2026, 9, 20)), "2026/09/21 明日（敬老の日）");
    expect("date-holiday-weekday", told(U"もくようび", at(2026, 4, 25)), "2026/04/30 5日後");
    expect("date-holiday-name", told(U"けいろうのひ", now), "2027/09/20 次の敬老の日");
    expect("date-holiday-today", told(U"スポーツのひ", at(2026, 10, 12)), "2026/10/12 今日（スポーツの日）");
    expect("date-holiday-equinox", told(U"しゅんぶんのひ", at(2026, 3, 21)), "2027/03/21 次の春分の日");
    expect("date-holiday-far", told(U"がんじつ", at(2099, 1, 2)), "-");
    {
        // All of them, as the Cabinet Office lists them (syukujitsu.csv).
        namespace chrono = std::chrono;
        std::string all;
        int year = 0;
        for (auto day = chrono::sys_days(chrono::year(2021) / 1 / 1);
             day < chrono::sys_days(chrono::year(2028) / 1 / 1); day += chrono::days(1)) {
            if (aster::holidayOn(day).empty()) {
                continue;
            }
            const chrono::year_month_day date(day);
            if (year != static_cast<int>(date.year())) {
                year = static_cast<int>(date.year());
                all += (all.empty() ? "" : "\n") + std::to_string(year);
            }
            all += " " + std::to_string(static_cast<unsigned>(date.month())) + "/" +
                   std::to_string(static_cast<unsigned>(date.day()));
        }
        expect("holidays", all,
               "2022 1/1 1/10 2/11 2/23 3/21 4/29 5/3 5/4 5/5 7/18 8/11 9/19 9/23 10/10 11/3 11/23\n"
               "2023 1/1 1/2 1/9 2/11 2/23 3/21 4/29 5/3 5/4 5/5 7/17 8/11 9/18 9/23 10/9 11/3 11/23\n"
               "2024 1/1 1/8 2/11 2/12 2/23 3/20 4/29 5/3 5/4 5/5 5/6 7/15 8/11 8/12 9/16 9/22 9/23 "
               "10/14 11/3 11/4 11/23\n"
               "2025 1/1 1/13 2/11 2/23 2/24 3/20 4/29 5/3 5/4 5/5 5/6 7/21 8/11 9/15 9/23 10/13 11/3 "
               "11/23 11/24\n"
               "2026 1/1 1/12 2/11 2/23 3/20 4/29 5/3 5/4 5/5 5/6 7/20 8/11 9/21 9/22 9/23 10/12 11/3 "
               "11/23\n"
               "2027 1/1 1/11 2/11 2/23 3/21 3/22 4/29 5/3 5/4 5/5 7/19 8/11 9/20 9/23 10/11 11/3 "
               "11/23");
        auto name = [](int y, unsigned m, unsigned d) {
            return std::string(aster::holidayOn(chrono::year(y) / static_cast<int>(m) / static_cast<int>(d)));
        };
        expect("holidays-named", name(2026, 5, 6) + name(2026, 9, 22) + name(2026, 9, 23),
               "振替休日国民の休日秋分の日");
    }
    expect("date-month", date(U"らいげつ", now), "2027年1月,2027/01,1月,令和9年1月,");
    expect("date-month-before", date(U"せんせんげつ", at(2027, 1, 31)),
           "2026年11月,2026/11,11月,令和8年11月,");
    expect("date-year", date(U"おととし", now), "2024年,令和6年,");
    expect("date-time", date(U"いま", now), "14:05,14時5分,午後2時5分,");
    expect("date-midnight", date(U"いま", at(2026, 1, 1, 0, 0)), "00:00,0時0分,午前0時0分,");
    expect("date-noon", date(U"いま", at(2026, 1, 1, 12, 30)), "12:30,12時30分,午後0時30分,");

    // Days, times and the like that are typed in digits.
    auto texts = [](const std::vector<aster::Computed> &list, size_t most = 99) {
        std::string out;
        for (size_t i = 0; i < std::min(most, list.size()); ++i) out += list[i].text + ",";
        return list.empty() ? "-" : out + list[0].comment;
    };
    auto day = [&](const std::u32string &reading, const std::tm &today, size_t most = 99) {
        return texts(aster::typedDateCandidates(reading, today), most);
    };
    expect("typed-date", day(U"12/25", now),
           "12月25日,12月25日（金）,2026/12/25,2026-12-25,2026年12月25日,令和8年12月25日,9日後");
    expect("typed-date-kana", day(U"12・16", now, 1) + " " + day(U"１２／１５", now, 1),
           "12月16日,今日 12月15日,1日前");
    expect("typed-date-year", day(U"2027/1/5", now, 3), "1月5日,1月5日（火）,2027/01/05,20日後");
    expect("typed-date-dashes", day(U"2027ー01ー05", now, 3), "1月5日,1月5日（火）,2027/01/05,20日後");
    expect("typed-date-same", day(U"2027/01/05", now, 3), "1月5日,1月5日（火）,2027-01-05,20日後");
    // (In the year in which it is nearest.)
    expect("typed-date-nearest",
           day(U"12/9", now, 3) + " " + day(U"12/28", at(2027, 1, 4), 3) + " " + day(U"1/3", now, 3),
           "12月9日,12月9日（水）,2026/12/09,7日前 12月28日,12月28日（月）,2026/12/28,7日前 "
           "1月3日,1月3日（日）,2027/01/03,18日後");
    expect("typed-date-leap", day(U"2/29", now, 3), "2月29日,2月29日（火）,2028/02/29,440日後");
    expect("typed-date-holiday", day(U"1/1", now, 1), "1月1日,16日後（元日）");
    for (const auto *none : {U"13/1", U"2/30", U"3-4", U"12/", U"/25", U"12/25/", U"1/2/3", U"12/32", U"0/5",
                             U"5/0", U"2026/2/29", U"12がつ25にち", U"12:25", U"12/25=", U"2026/12",
                             U"20261/2/3", U"12がつまで", U"25まで", U""}) {
        expect("typed-date-none " + aster::toU8(none), day(none, now), "-");
    }
    const std::tm christmas = at(2026, 12, 23, 20, 30);
    expect("until", day(U"12/31まで", christmas),
           "あと8日,残り8日,あと3営業日,12月31日（木）まで");
    expect("until-words", day(U"12がつ31にちまで", christmas), day(U"12/31まで", christmas));
    expect("until-new-year", aster::typedDateCandidates(U"12・31まで", christmas).back().comment,
           "12月31日（木）まで（12/29〜1/3 も除く）");
    expect("until-weekend", day(U"12/27まで", at(2026, 12, 25)), "あと2日,残り2日,12月27日（日）まで");
    expect("until-next", day(U"12/22まで", christmas, 1), "あと364日,12月22日（水）まで");
    expect("until-year", day(U"2027/3/31まで", christmas) + " " + day(U"2027ねん3がつ31にちまで", christmas, 1),
           "あと98日,残り98日,あと62営業日,3月31日（水）まで あと98日,3月31日（水）まで");
    expect("until-today", day(U"12/23まで", christmas), "今日まで,本日まで,12月23日（水）まで");
    expect("until-past", day(U"2026/12/22まで", christmas), "-");

    auto time = [&](const std::u32string &reading, size_t most = 99, int hour = 14, int minute = 35) {
        return texts(aster::timeCandidates(reading, at(2026, 12, 16, hour, minute)), most);
    };
    expect("time-after", time(U"30ぷんご"), "15:05,15時5分,午後3時5分,30分後");
    expect("time-kana", time(U"さんじゅっぷんまえ", 1) + " " + time(U"じゅうごふんご", 1) + " " +
                            time(U"いちじかんごふんご", 1) + " " + time(U"くじかんはんまえ", 1),
           "14:05,30分前 14:50,15分後 15:40,1時間5分後 05:05,9時間半前");
    expect("time-both", time(U"1じかん20ぷんまえ", 1) + " " + time(U"90ぷんご", 1),
           "13:15,1時間20分前 16:05,90分後");
    expect("time-tomorrow", time(U"10じかんご", 1) + " " + time(U"15じかんまえ", 1) + " " +
                                time(U"48じかんご", 1),
           "00:35,10時間後（明日） 23:35,15時間前（昨日） 14:35,48時間後（12/18）");
    expect("between", time(U"14:35-15:10") + " " + time(U"14:35ー15:10", 1),
           "35分,0:35,14:35〜15:10 35分,14:35〜15:10");
    expect("between-hours", time(U"9:00〜17:45"), "8時間45分,525分,8:45,8.75時間,9:00〜17:45");
    expect("between-night", time(U"22:00から6:00まで"), "8時間,480分,8:00,8時間,22:00〜翌6:00");
    expect("between-late", time(U"23:10-25:15"), "2時間5分,125分,2:05,23:10〜25:15");
    for (const auto *none : {U"30ぷん", U"ふんご", U"0ふんご", U"1じかんはん5ふんご", U"1じかん60ぷんご", U"ごご",
                             U"14:35", U"14:35-", U"14:35-14:35", U"14:3-15:10", U"14:60-15:10", U"30:00-31:00",
                             U"14:35-15:10-", U"114:35-15:10", U"3-4", U""}) {
        expect("time-none " + aster::toU8(none), time(none), "-");
    }

    {
        const auto list = aster::unixTimeCandidates("UnixTime", now);
        std::tm local = now;
        local.tm_isdst = -1;
        const std::string seconds = std::to_string(static_cast<long long>(std::mktime(&local)));
        expect("unixtime", texts(list), seconds + "," + seconds + "000,現在の UNIX 時間（秒）");
        expect("unixtime-not", texts(aster::unixTimeCandidates("unixtimes", now)) +
                                   texts(aster::unixTimeCandidates("", now)), "--");
        std::string ids;
        const auto one = aster::uuidCandidates("uuid"), other = aster::uuidCandidates("UUID");
        for (const auto &id : one) {
            std::string shape;
            for (size_t i = 0; i < id.text.size(); ++i) {
                const char c = id.text[i];
                shape += i == 14                                       ? c // the version
                         : i == 19 && std::string("89abAB").find(c) != std::string::npos ? 'v'
                         : c == '-'                                    ? '-'
                         : (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') ? 'x'
                         : c >= 'A' && c <= 'F'                         ? 'X'
                                                                        : '?';
            }
            ids += (ids.empty() ? "" : " ") + shape.substr(9);
        }
        expect("uuid", ids.substr(0, 55), "xxxx-4xxx-vxxx-xxxxxxxxxxxx xxxx-7xxx-vxxx-xxxxxxxxxxxx");
        expect("uuid-new", one[0].text != other[0].text && one[1].text != other[1].text ? "y" : "n", "y");
        std::string lower = one[2].text;
        for (char &c : lower) c = c >= 'A' && c <= 'F' ? static_cast<char>(c - 'A' + 'a') : c;
        expect("uuid-upper", lower, one[0].text);
        expect("uuid-not", texts(aster::uuidCandidates("uui")) + texts(aster::uuidCandidates("")), "--");
    }

    auto calc = [&](const std::u32string &reading) {
        return join(aster::calculatorCandidates(reading));
    };
    expect("calc", calc(U"12*3="), "36,12*3=36,");
    expect("calc-typed", calc(U"10ー4・2="), "8,10-4/2=8,"); // - and / in romaji
    expect("calc-wide", calc(U"（１＋２）×３＝"), "9,(1+2)*3=9,");
    expect("calc-negative", calc(U"3ー5="), "-2,3-5=-2,");
    expect("calc-sign", calc(U"ー3*ー2="), "6,-3*-2=6,");
    expect("calc-fraction", calc(U"0。1+0。2="), "0.3,0.1+0.2=0.3,");
    expect("calc-third", calc(U"10・3=").substr(0, 14), "3.33333333333,");
    expect("calc-group", calc(U"1、200*1000="), "1200000,1,200,000,1,200*1000=1200000,");
    expect("calc-group-negative", calc(U"0ー1234。5="), "-1234.5,-1,234.5,0-1234.5=-1234.5,");
    for (const auto *bad : {U"1・0=", U"1・(2ー2)=", U"12=", U"=", U"1+=", U"(1+2=", U"1+2)=",
                            U"1+2", U"1++2*=", U"1。2。3+1=", U"あ+1=", U"1。+2=",
                            U"999999999*999999999=", U"1・99999999999999="}) {
        expect("calc-bad " + aster::toU8(bad), calc(bad), "");
    }
    // Powers and percents, as a pocket calculator has them.
    expect("calc-power", calc(U"2^10="), "1024,1,024,2^10=1024,");
    expect("calc-powers", calc(U"2^3^2=") + calc(U"ー2^2=") + calc(U"2^ー1="),
           "512,2^3^2=512,-4,-2^2=-4,0.5,2^-1=0.5,");
    expect("calc-percent", calc(U"1200*10％=") + calc(U"50%="), "120,1200*10%=120,0.5,50%=0.5,");
    expect("calc-percent-of", calc(U"1200+10%=") + calc(U"1200ー10%=") + calc(U"100+5*10%="),
           "1320,1,320,1200+10%=1320,1080,1,080,1200-10%=1080,100.5,100+5*10%=100.5,");
    expect("calc-percents", calc(U"10%+5%=") + calc(U"(100+10%)*2="), "0.15,10%+5%=0.15,220,(100+10%)*2=220,");
    expect("calc-power-bad", calc(U"2^=") + calc(U"%=") + calc(U"10%5=") + calc(U"10^99=") + calc(U"(0ー1)^0。5="), "");
    auto clock = [&](const std::u32string &reading) { return join(aster::clockCandidates(reading)); };
    expect("clock", clock(U"9:00+1:30="), "10:30,10時間30分,9:00+1:30=10:30,");
    expect("clock-between", clock(U"18：15ー9：00="), "9:15,9時間15分,18:15-9:00=9:15,");
    expect("clock-times", clock(U"1:30*3=") + clock(U"2:00・4="), "4:30,4時間30分,1:30*3=4:30,0:30,30分,2:00/4=0:30,");
    expect("clock-seconds", clock(U"0:03:15*4=") + clock(U"1:00・7="),
           "0:13:00,13分,0:03:15*4=0:13:00,0:08:34,8分34秒,1:00/7=0:08:34,");
    expect("clock-long", clock(U"20:00+20:00="), "40:00,40時間,20:00+20:00=40:00,");
    expect("clock-bad", clock(U"9:00=") + clock(U"9:00+1=") + clock(U"9:60+1:00=") + clock(U"9:0+1:00=") +
                            clock(U"1:00ー2:00=") + clock(U"9:00+1:30") + clock(U"12:30:+1:00=") + clock(U"1:00*0="),
           "");
    {
        FakeHost host; // (on 2026/12/16)
        auto days = [&](const std::u32string &reading) {
            std::string all;
            for (const auto &one : aster::dayFormulaCandidates(reading, host.now())) {
                all += one.text + " " + one.comment + ",";
            }
            return all;
        };
        expect("days-between", days(U"2026・12・31ー2026・12・16="),
               "15日 2026/12/16 から 2026/12/31 まで,2週間と1日 2026/12/16 から 2026/12/31 まで,");
        expect("days-backwards", days(U"2026/12/16ー2026/12/20="), "4日 2026/12/16 から 2026/12/20 まで,");
        expect("days-short", days(U"1・10ー12・20="),
               "21日 2026/12/20 から 2027/01/10 まで,3週間 2026/12/20 から 2027/01/10 まで,");
        expect("days-after", days(U"2026/12/16+100=") + days(U"2026/3/1ー1="), "2027/03/26 （金）,2026/02/28 （土）,");
        expect("days-bad", days(U"12/16+10=") + days(U"2026/2/30ー2026/2/1=") + days(U"2026/12/31ー12/16=") +
                               days(U"2026/12/31=") + days(U"10ー4/2="),
               "");
    }
    expect("bases", join(aster::baseCandidates("0xff=")) + join(aster::baseCandidates("0b101+1=")),
           "255,0b11111111,6,0x6,0b110,");
    expect("bases-sum", join(aster::baseCandidates("0xFF+0x10=")), "271,0x10f,0b100001111,");
    expect("bases-bad", join(aster::baseCandidates("0x=")) + join(aster::baseCandidates("0xfg=")) +
                            join(aster::baseCandidates("0b12=")) + join(aster::baseCandidates("255=")) +
                            join(aster::baseCandidates("0xff")),
           "");

    auto missing = [](const std::u32string &reading) {
        return std::to_string(aster::missingBrackets(reading));
    };
    expect("calc-missing", missing(U"1+2)・4="), "1");
    expect("calc-missing-two", missing(U"1+2)*3)・2="), "2");
    expect("calc-missing-none", missing(U"(1+2)・4="), "0");
    expect("calc-missing-unfinished", missing(U"1+2)・4"), "0");
    expect("calc-missing-text", missing(U"あ)="), "0");
    expect("calc-missing-many", missing(U"1+2" + std::u32string(60, U')') + U"="), "0");
    expect("calc-long", calc(std::u32string(100, U'(') + U"1+1="), "");

    auto number = [&](const std::u32string &reading) {
        return join(aster::numberCandidates(reading));
    };
    expect("number", number(U"1234"), "1,234,千二百三十四,一二三四,１２３４,");
    expect("number-short", number(U"110"), "百十,一一〇,１１０,");
    expect("number-zero", number(U"0"), "〇,〇,０,");
    expect("number-leading-zero", number(U"0120"), "〇一二〇,０１２０,");
    expect("number-large", number(U"10000000"), "10,000,000,一千万,一〇〇〇〇〇〇〇,１０００００００,");
    expect("number-gap", number(U"100000001").substr(0, 22), "100,000,001,一億一,");
    expect("number-max", number(std::u32string(21, U'1')).find("京") == std::string::npos ? "y" : "n",
           "y");
    expect("number-decimal", number(U"3。14"), "3.14,３．１４,");
    expect("number-bad", number(U"3。") + number(U"。5") + number(U"12ー3") + number(U""), "");

    expect("postal-code", aster::postalCode(U"1000001") + aster::postalCode(U"100ー0001") +
                              aster::postalCode(U"１００－０００１"),
           "100000110000011000001");
    expect("postal-code-bad", aster::postalCode(U"100000") + aster::postalCode(U"10ー00001") +
                                  aster::postalCode(U"10000012") + aster::postalCode(U"100ー000"),
           "");

    using aster::Key;
    using S = aster::Key::Sym;
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto convert = [](aster::Session &session, FakeBackend &backend, const std::string &keys,
                      std::vector<std::string> candidates) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.postalCodes["1000001"] = {"東京都千代田区千代田"};
        aster::Session session(backend, host, config);
        convert(session, backend, "kyou", {"今日", "強", "京", "教"});
        expect("computed-date", candidateTexts(host.view).substr(0, 37),
               "今日,強,京,2026/12/16,2026-12-16,");
        expect("computed-comment", host.view.candidates[3].comment, "今日");
        for (int i = 0; i < 3; ++i) session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("computed-commit", host.committed, "2026/12/16");
        expect("computed-not-learned", std::to_string(backend.recorded.size()), "0");
        convert(session, backend, "kyou", {"今日"});
        session.processKey(Key::special(S::Return));
        expect("computed-model-learned", std::to_string(backend.recorded.size()), "1");
        convert(session, backend, "3eigyoubigo", {"3営業日後", "三営業日後"});
        expect("computed-working-day", candidateTexts(host.view).substr(0, 24), "3営業日後,2026/12/21");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));

        // As the keys arrive: - is ー and / is ・ by then.
        host.committed.clear();
        convert(session, backend, "10-4/2=", {"10ー4・2="});
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("computed-calc", host.committed, "8");
        // (What is read is what the keys gave: 0xっf, and 9:00 as it is.)
        for (const auto &[keys, wanted] :
             {std::pair{"2^10=", "1024"}, {"1200+10%=", "1320"}, {"9:00+1:30=", "10:30"}, {"0xff=", "255"},
              {"0b1010=", "10"}, {"2026/12/31-2026/12/16=", "15日"}, {"12/31-12/16=", "15日"}}) {
            typeKeys(session, keys);
            session.processKey(Key::special(S::Space));
            if (backend.submitted.back().kind == aster::RequestKind::English) {
                auto none = resultFor(backend.submitted.back(), {});
                session.onResult(none);
            }
            auto result = resultFor(backend.submitted.back(), {aster::toU8(backend.submitted.back().kana)});
            session.onResult(result);
            const std::string all = candidateTexts(host.view);
            expect("computed-" + std::string(keys),
                   all.find("," + std::string(wanted) + ",") != std::string::npos ? wanted : all, wanted);
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
        }
        host.committed.clear();
        convert(session, backend, "100-0001", {"100ー0001"});
        expect("computed-postal", host.view.candidates[1].text + host.view.candidates[1].comment,
               "東京都千代田区千代田〒100-0001");
        session.processKey(Key::special(S::Escape));
    }
    {
        // The start of a longer reading is not today.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        convert(session, backend, "kyouto", {"京都"});
        Key shorter = Key::special(S::Left);
        shorter.shift = true;
        session.processKey(shorter);
        const auto &request = backend.submitted.back();
        expect("computed-partial-length", std::to_string(request.length), "3");
        auto result = resultFor(request, {"今日"});
        session.onResult(result);
        expect("computed-partial",
               candidateTexts(host.view).find("2026") == std::string::npos ? "y" : "n", "y");
    }
    {
        aster::SessionConfig off = config;
        off.enableDateTime = off.enableCalculator = off.enablePostalCode = false;
        FakeBackend backend;
        FakeHost host;
        host.postalCodes["1000001"] = {"東京都千代田区千代田"};
        aster::Session session(backend, host, off);
        for (const auto &[keys, text] : {std::pair<std::string, std::string>{"kyou", "今日"},
                                         {"1+2=", "1+2="},
                                         {"1000001", "1000001"}}) {
            convert(session, backend, keys, {text});
            const std::string all = candidateTexts(host.view);
            expect("computed-off " + keys,
                   all.find("2026") == std::string::npos && all.find("=3") == std::string::npos &&
                           all.find("東京都") == std::string::npos &&
                           all.find("百万") == std::string::npos
                       ? "y"
                       : "n",
                   "y");
            session.processKey(Key::special(S::Return));
        }
    }
    {
        // The data in the repository.
        aster::Dictionary postal;
        auto first = [&](const std::string &code) {
            const auto found = postal.lookup(code, 100);
            return found.empty() ? std::string() : found[0].word;
        };
        expect("postal-data", postal.load(std::string(ASTER_SOURCE_DIR) + "/data/postal-codes.tsv")
                                  ? first("1000001") + "," + first("7660001") + "," + first("9998531")
                                  : "-",
               "東京都千代田区千代田,香川県仲多度郡琴平町,山形県飽海郡遊佐町菅里");
    }
}

// English typed by mistake with kana on (hello: へっぉ): the letters first.
void englishTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        aster::WordList words;
        words.assign("the\nHello\nmade\n");
        expect("english-rank",
               std::to_string(words.rank("hello").value_or(9)) +
                   std::to_string(words.rank("Made").value_or(9)) +
                   std::to_string(words.rank("hell").value_or(9)),
               "129");
        std::string natural;
        for (const char *typed : {"hello", "the", "made", "kyouha", "dhi", "att", "tottemo"}) {
            natural += aster::isNaturalReading(aster::readingOf(typed)) ? "y" : "n";
        }
        expect("english-natural", natural, "nnyyyny");
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto convert = [](aster::Session &session, FakeBackend &backend, FakeHost &host,
                      const std::string &keys, std::vector<std::string> candidates) {
        typeKeys(session, keys);
        session.processKey(Key::special(S::Space));
        const std::string before = host.view.preeditText();
        if (backend.submitted.back().kind == aster::RequestKind::English) {
            auto none = resultFor(backend.submitted.back(), {});
            session.onResult(none);
        }
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
        return before;
    };
    {
        // A word that is kana as well: it is asked for, and where it is rather kana, it comes after the
        // likeliest of these.
        aster::SessionConfig config;
        config.enablePrediction = config.correctTypos = false;
        FakeBackend backend;
        FakeHost host;
        host.words.assign("the\nrain\n");
        aster::Session session(backend, host, config);
        typeKeys(session, "rain");
        session.processKey(Key::special(S::Space));
        expect("hidden-asked", backend.submitted.back().kind == aster::RequestKind::English ? "y" : "n", "y");
        auto none = resultFor(backend.submitted.back(), {});
        session.onResult(none);
        auto result = resultFor(backend.submitted.back(), {"ライン", "来院", "雷韻", "らいん"});
        session.onResult(result);
        expect("hidden-fourth", host.view.candidates.at(0).text + host.view.candidates.at(3).text +
                                    host.view.candidates.at(3).comment, "ラインrain英単語");
        session.processKey(Key::special(S::Return));
        expect("hidden-commit", host.committed, "ライン");
        // Where it is a word of Japanese as well, which may be written in many ways, it is the last.
        host.words.assign("the\nkai\n");
        typeKeys(session, "kai");
        session.processKey(Key::special(S::Space));
        none = resultFor(backend.submitted.back(), {});
        session.onResult(none);
        result = resultFor(backend.submitted.back(), {"回", "会", "階", "貝", "かい"});
        session.onResult(result);
        expect("hidden-last", candidateTexts(host.view).substr(0, std::string("回,会,階,貝,かい,kai,").size()), "回,会,階,貝,かい,kai,");
        session.processKey(Key::special(S::Return));
        typeKeys(session, "karada"); // (no word in it: nothing is asked)
        session.processKey(Key::special(S::Space));
        expect("hidden-not-asked", backend.submitted.back().kind == aster::RequestKind::Conversion ? "y" : "n", "y");
    }
    {
        FakeBackend backend;
        FakeHost host;
        host.words.assign("the\nhello\nmade\n");
        aster::Session session(backend, host, config);
        expect("english-before", convert(session, backend, host, "hello", {"へっぉ"}), "hello");
        expect("english-first", candidateTexts(host.view).substr(0, 6), "hello,");
        expect("english-comment", host.view.candidates.empty() ? "" : host.view.candidates[0].comment,
               "英単語");
        session.processKey(Key::special(S::Return));
        expect("english-committed", host.committed, "hello");
        expect("english-not-learned", std::to_string(backend.recorded.size()), "0");
        // Japanese that is also English stays Japanese.
        host.committed.clear();
        convert(session, backend, host, "made", {"まで", "迄"});
        session.processKey(Key::special(S::Return));
        expect("english-japanese", host.committed, "まで");
        // Not in the list: as before.
        host.committed.clear();
        convert(session, backend, host, "hellp", {"へっp"});
        expect("english-unknown", candidateTexts(host.view).find("hellp") == 0 ? "y" : "n", "n");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    {
        aster::SessionConfig off = config;
        off.correctEnglish = false;
        FakeBackend backend;
        FakeHost host;
        host.words.assign("hello\n");
        aster::Session session(backend, host, off);
        expect("english-off", convert(session, backend, host, "hello", {"へっぉ"}), "へっぉ");
    }
    {
        // Taken back and committed again: still not learned.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        host.words.assign("hello\njava\n");
        aster::Session session(backend, host, config);
        convert(session, backend, host, "hello", {"へっぉ"});
        session.processKey(Key::special(S::Return));
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        expect("english-undone", host.committed + host.view.preeditText(), "hello");
        session.processKey(Key::special(S::Return));
        expect("english-undo-not-learned", host.committed + std::to_string(backend.recorded.size()),
               "hello0");
        // What was chosen before comes first, but not the kana as they are.
        for (const std::string learned : {"ジャヴァ", "じゃゔぁ"}) {
            typeKeys(session, "java");
            session.processKey(Key::special(S::Space));
            auto none = resultFor(backend.submitted.back(), {});
            session.onResult(none);
            auto result = resultFor(backend.submitted.back(), {learned});
            result.learned = {learned};
            session.onResult(result);
            expect("english-learned", candidateTexts(host.view).substr(0, learned.size() + 5),
                   learned == "ジャヴァ" ? "ジャヴァ,java" : "java,じゃゔぁ");
            session.processKey(Key::special(S::Escape));
            session.processKey(Key::special(S::Escape));
        }
    }
}

// English words among romaji (kyouhagithubnipushsuru): the backend finds them.
// English that goes on from word to word, with the words really looked for (in a tiny
// dictionary) and kana converted to nothing else.
void englishRunTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    const char *pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                      "2 助詞,格助詞,一般,*,*,*,*\n3 記号,一般,*,*,*,*,*\n"
                      "4 名詞,サ変接続,*,*,*,*,*\n5 動詞,自立,*,*,サ変・スル,基本形,*\n";
    const int costs[6][6] = {{0, 0, 4000, 0, 0, 2000},   {0, 3000, 0, 0, 3000, 5000},
                             {3000, 0, 2000, 0, 0, 0},   {0, 0, 0, 0, 0, 0},
                             {0, 3000, 0, 0, 3000, 0},   {0, 3000, 3000, 0, 3000, 3000}};
    std::string connectionText = "6\n";
    for (const auto &row : costs) {
        for (const int c : row) connectionText += std::to_string(c) + "\n";
    }
    aster::Connection connection;
    connection.assign(connectionText, pos);
    const auto path = std::filesystem::temp_directory_path() / "aster-test-english-run.tsv";
    std::vector<std::string> rows = {"きょう\t今日\t3000\t1\t1", "は\tは\t100\t2\t2", "に\tに\t100\t2\t2",
                                     "を\tを\t100\t2\t2", "の\tの\t100\t2\t2", "と\tと\t3000\t2\t2",
                                     "して\tして\t500\t5\t5", "する\tする\t1000\t5\t5",
                                     "それ\tそれ\t1000\t1\t1", "まいん\tマイン\t9000\t1\t1",
                                     "よう\t用\t1500\t1\t1", "まで\tまで\t1500\t2\t2"};
    std::sort(rows.begin(), rows.end());
    {
        std::ofstream out(path, std::ios::binary);
        for (const auto &row : rows) out << row << '\n';
    }
    {
        aster::Dictionary dictionary;
        dictionary.load(path.string());
        const aster::LatticeConverter lattice(dictionary, connection);
        aster::WordList words;
        words.assign("the\nyes\npush\nplease\nthank\nyou\nthink\norigin\nmain\nhub\nnow\nsite\n"
                     "made\nhello\n");
        aster::EnglishNames names;
        names.assign("github\tGitHub\ngit\tgit\n");
        const aster::MixedData data{&dictionary, &connection, &lattice, nullptr, &words, &names, true, true};
        // (The words before those that are asked about begin with a capital letter.)
        for (const auto &[typed, want] : {
                 std::pair("Push main", "Push main"),   std::pair("Push it", "Push it"),
                 std::pair("Push site", "Push して"),   std::pair("En Push site ", "En Push して "),
                 std::pair("En The site", "En The site"), std::pair("Push made ", "Push まで "),
                 std::pair("Push you", "Push よう"),    std::pair("Thank you", "Thank you"),
                 std::pair("Push to ", "Push to "),
                 std::pair("Push no ", "Push の "),     std::pair("Let's main", "Let's main"),
                 std::pair("Push wo", "Push を"),       std::pair("Push -u", "Push -u"),
                 std::pair("En README.md ", "En README.md "),
                 std::pair("En --prefix=/usr", "En --prefix=/usr"),
                 std::pair("hello,", "hello、"),        std::pair("it", "it"),
                 std::pair("is", "is"),                 std::pair("ok", "-")}) {
            const auto found = aster::findEnglish(typed, data);
            expect(std::string("run-words-") + typed, found ? aster::toU8(found->reading) : "-", want);
        }
        struct App {
            bool live = true, chords = false, tells = true, english = true;
            std::string before; // in the application already
            const char *symbols = "";
            bool wide = false;
        };
        // What was committed and what is composed. ("^" takes back the commit, "\b" and "\e" are
        // BackSpace and Escape, "<" is ←, "_" is the second candidate.) The answers come at once, or only
        // when the next key would be typed after all others: the same has to come out.
        auto type = [&](const App &app, const std::string &keys) {
            std::string both;
            for (const bool late : {false, true}) {
                FakeBackend backend;
                FakeHost host;
                host.tells = app.tells;
                host.isTerminal = !app.tells;
                host.committed = app.before;
                aster::SessionConfig config;
                config.enablePrediction = false;
                config.liveConversion = app.live;
                config.chordInput = app.chords;
                config.correctEnglish = app.english;
                if (app.wide) {
                    config.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
                }
                aster::setSymbols(app.symbols, false, false, config);
                aster::Session session(backend, host, config);
                size_t answered = 0;
                auto answer = [&] {
                    while (answered < backend.submitted.size()) {
                        const auto request = backend.submitted[answered++];
                        if (answered < backend.submitted.size()) {
                            continue; // (superseded)
                        }
                        auto result = resultFor(request, {});
                        if (request.kind == aster::RequestKind::English) {
                            const auto keysAsked = aster::TypedKeys::ofRequest(request.kana);
                            if (const auto found = aster::findEnglish(keysAsked, data)) {
                                result.kana = found->reading;
                                result.length = found->length;
                                for (const auto &word : found->words) {
                                    result.candidates.push_back(word.typed);
                                    result.learned.push_back(word.written);
                                }
                            }
                        } else if (request.kind != aster::RequestKind::Words) { // (they are not known)
                            result.candidates = {aster::toU8(request.kana.substr(0, request.length))};
                        }
                        session.onResult(result);
                    }
                };
                for (const char c : keys) {
                    if (c == '\x1b') { // (it cancels what has not arrived)
                        for (int i = 0; i < 20; ++i) {
                            answer();
                        }
                    }
                    Key key = c == '\n'   ? Key::special(S::Return)
                              : c == '\b' ? Key::special(S::BackSpace)
                              : c == '\x1b' ? Key::special(S::Escape)
                              : c == '<'  ? Key::special(S::Left)
                              : c == '{'  ? Key::special(S::Left, true)
                              : c == '_'  ? Key::character('2')
                              : c == '^'  ? Key::special(S::BackSpace)
                              : c == ' '  ? Key::special(S::Space)
                                          : Key::character(c);
                    key.ctrl = c == '^';
                    const bool taken = session.processKey(key);
                    if (app.chords && key.sym == S::Char) {
                        session.releaseKey(key);
                    }
                    if (!taken) {
                        if (c == '\b' && !host.committed.empty()) {
                            host.committed.pop_back();
                        } else {
                            host.committed += c;
                        }
                    }
                    if (!late) {
                        answer();
                    }
                }
                for (int i = 0; i < 20; ++i) {
                    answer();
                }
                const std::string now = host.committed.substr(app.before.size()) + "|" + host.view.preeditText();
                both = both.empty() || both == now ? now : both + " / " + now;
            }
            return both;
        };
        for (const bool live : {true, false}) {
            for (const bool chords : {false, true}) {
                App app;
                app.live = live;
                app.chords = chords;
                const std::string name = std::string("run-") + (live ? "live" : "plain") + (chords ? "-chords" : "");
                expect(name + "-two", type(app, "push it"), "|push it");
                expect(name + "-commit", type(app, "push it\n"), "push it|");
                expect(name + "-kana", type(app, "push site"), "|pushして");
                expect(name + "-kana-commit", type(app, "push wo\n"), "pushを|");
                expect(name + "-third", type(app, "git push origin main\n"), "git push origin main|");
                expect(name + "-to", type(app, "git push to main\n"), "git push to main|");
                expect(name + "-signs", type(app, "push -u | main && it\n"), "push -u | main && it|");
                expect(name + "-number", type(app, "git push 3 now\n"), "git push 3 now|");
                expect(name + "-file", type(app, "push the README.md now\n"), "push the README.md now|");
                expect(name + "-address", type(app, "https://a.b/c is main\n"), "https://a.b/c is main|");
                expect(name + "-address-kana", type(app, "https://a.b/c wo\n"), "https://a.b/cを|");
                expect(name + "-kana-later", type(app, "git push site\n"), "git pushして|");
                expect(name + "-comma", type(app, "yes, please\n"), "yes, please|");
                expect(name + "-comma-kana", type(app, "yes, sore\n"), "yes、それ|");
                expect(name + "-period", type(app, "push it.\n"), "push it.|");
                expect(name + "-one-period", type(app, "push.\n"), live ? "push。|" : "ぷsh。|");
                expect(name + "-capital", type(app, "Thank you\n"), "Thank you|");
                expect(name + "-capital-kana", type(app, "Linux wosuru\n"), "Linuxをする|");
                expect(name + "-capital-later", type(app, "yes, I think\n"), "yes, I think|");
                expect(name + "-not", type(app, "push don't\n"), "push don't|");
                expect(name + "-written", type(app, "github  it\n").substr(0, 6), "GitHub");
                expect(name + "-back", type(app, "push i\b\bit"), "|ぷしt");
                expect(name + "-back-word", type(app, "push it now\b\b\b"), "push |it ");
                // (A part of what the last keys made is left.)
                expect(name + "-back-part", type(app, "push kyo\b"), "|pushき");
                expect(name + "-back-part-on", type(app, "push kyo\bwo\n"), "pushきを|");
                expect(name + "-escape", type(app, "push it now \x1b"), "push it |");
                // Ctrl+BackSpace deletes by the word, into the one that the space ended, too.
                expect(name + "-back-words", type(app, "Don't it^"), "|Don't ");
                expect(name + "-back-words-on", type(app, "Don't it^^"), "|Don'");
                // The caret goes into it: only what is left of that goes.
                expect(name + "-left-back", type(app, "push it<\b"), "|push t");
                expect(name + "-left-back-kana", type(app, "push kyou<\b\n"), "pushきう|");
                expect(name + "-left-typed-back", type(app, "push it<a\b\n"), "push it|");
                expect(name + "-back-words-typed-back", type(app, "push kyou^ka\b\n"), "push|");
                // What is typed after a conversion was taken back has no word of English before it,
                // once that is committed.
                expect(name + "-part", type(app, "m7 sa \b4 {\n\x1b "), "m7さ|4");
                expect(name + "-part-on", type(app, "m7 sa \b4 {\n\x1b ka\n"), "m7さ4か|");
                expect(name + "-left-back-all", type(app, "push it<\b\b\b\b\b\b\n"), "t|");
            }
        }
        App app;
        expect("run-taken-back", type(app, "push it\n^"), "|push it");
        expect("run-twice", type(app, "push it  "), "push it |");
        app.symbols = "：！（）";
        expect("run-symbols", type(app, "yes, it: main! (now)\n"), "yes, it: main! (now)|");
        app.symbols = "";
        // What a space ended stays as it was typed, whatever follows.
        app.wide = true;
        expect("run-wide", type(app, "5.c kyo"), "|5.cきょ");
        expect("run-wide-back", type(app, "5.c kyo\b"), "|5.cき");
        expect("run-wide-commit", type(app, "5.c kyo\bwo\n"), "5.cきを|");
        app.wide = false;
        expect("run-taken-back-later", type(app, "push it now\n^"), "push |it now");
        app.english = false;
        expect("run-off", type(app, "push site").find("push ") == std::string::npos ? "y" : "n", "y");
        app.before = "Thank ";
        expect("run-off-file", type(app, "nomain.cpp\n"), "のmain.cpp|");
        expect("run-off-space", type(app, " "), "　|");
        app.before = "";
        app.english = true;
        // What the application has already, and a space with nothing composed.
        app.before = "git push ";
        expect("run-before", type(app, "main\n"), "main|");
        app.before = "push ";
        expect("run-before-kana", type(app, "site\n"), "して|");
        app.before = "これはpush ";
        expect("run-before-mixed", type(app, "main\n"), "まいん|");
        app.before = "git push";
        expect("run-space", type(app, " main\n"), " main|");
        app.before = "これはpush";
        expect("run-space-mixed", type(app, " "), "　|");
        app.before = "第3";
        expect("run-space-digit", type(app, " "), "　|");
        app.before = "";
        expect("run-space-first", type(app, " "), "　|");
        app.tells = false; // a terminal
        expect("run-terminal", type(app, "push it\n main\n"), "push it main|");
        expect("run-terminal-kana", type(app, "sore\n "), "それ　|");
    }
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

void mixedTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        std::string may;
        for (const char *reading : {"きょうは", "ぎてゅb", "へっぉ", "10ー4・2=", "12がつ", "5km",
                                    "ゔぁいおりん", "あ、ぃ"}) {
            may += aster::mayHaveEnglish(aster::toU32(reading)) ? "y" : "n";
        }
        expect("mixed-may", may, "nyynnyyy");
        aster::EnglishNames names;
        names.assign("# a comment\ngithub\tGitHub\r\nnpm\tnpm\nbroken\n\tno\nempty\t\n");
        expect("mixed-names", (names.find("github") ? *names.find("github") : "-") + "," +
                                  (names.find("npm") ? *names.find("npm") : "-") + "," +
                                  (names.find("broken") || names.find("empty") || names.find("")
                                       ? "?" : "-"),
               "GitHub,npm,-");
    }
    {
        // With a tiny dictionary.
        const char *pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                          "2 助詞,格助詞,一般,*,*,*,*\n3 記号,一般,*,*,*,*,*\n"
                          "4 名詞,サ変接続,*,*,*,*,*\n5 動詞,自立,*,*,サ変・スル,基本形,*\n";
        const int costs[6][6] = {{0, 0, 4000, 0, 0, 2000},   {0, 3000, 0, 0, 3000, 5000},
                                 {3000, 0, 2000, 0, 0, 0},   {0, 0, 0, 0, 0, 0},
                                 {0, 3000, 0, 0, 3000, 0},   {0, 3000, 3000, 0, 3000, 3000}};
        std::string connectionText = "6\n";
        for (const auto &row : costs) {
            for (const int c : row) connectionText += std::to_string(c) + "\n";
        }
        aster::Connection connection;
        connection.assign(connectionText, pos);
        const auto path = std::filesystem::temp_directory_path() / "aster-test-mixed.tsv";
        std::vector<std::string> rows = {"きょう\t今日\t3000\t1\t1", "は\tは\t100\t2\t2",
                                         "に\tに\t100\t2\t2",       "を\tを\t100\t2\t2",
                                         "する\tする\t1000\t5\t5",   "ほん\t本\t3000\t1\t1",
                                         "ばいおりん\tバイオリン\t4000\t1\t1",
                                         "ゔぁいおりん\tヴァイオリン\t4000\t1\t1",
                                         "ありがとう\t有難う\t2000\t1\t1"};
        std::sort(rows.begin(), rows.end());
        {
            std::ofstream out(path, std::ios::binary);
            for (const auto &row : rows) out << row << '\n';
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            const aster::LatticeConverter lattice(dictionary, connection);
            aster::WordList words;
            words.assign("the\npush\npull\nrequest\nhub\napple\ntou\n");
            aster::EnglishNames names;
            names.assign("github\tGitHub\nkm\tkm\n");
            aster::UserDictionary user;
            user.assign("fcitx\tFcitx 5\t固有名詞\n");
            const aster::MixedData data{&dictionary, &connection, &lattice, &user, &words, &names};
            for (const auto &[typed, want] : {
                     std::pair("kyouhagithubnipushsuru", "きょうはgithubにpushする/GitHub,push"),
                     std::pair("pullrequestwosuru", "pullrequestをする/pull request"),
                     std::pair("honnapple", "ほんapple/apple"),
                     std::pair("honapplewo", "ほんappleを/apple"), // (n before a vowel)
                     std::pair("fcitxha", "fcitxは/Fcitx 5"),        // the user's
                     std::pair("5kmha", "5kmは/km"),
                     std::pair("github", "github/GitHub"),
                     std::pair("vaiorinwo", "-"),  // a word of Japanese
                     std::pair("arigtou", "-"),    // a slip: an a is missing
                     std::pair("kyouhawwww", "-"), // laughing
                     std::pair("kyouha", "-"), std::pair("ok", "-")}) {
                const auto found = aster::findEnglish(typed, data);
                std::string got = found ? aster::toU8(found->reading) + "/" : "-";
                for (size_t i = 0; found && i < found->words.size(); ++i) {
                    got += (i ? "," : "") + found->words[i].written;
                }
                expect(std::string("mixed-") + typed, got, want);
            }
            // In chords: by the letters as they were pressed.
            for (const auto &[keys, want] : {
                     std::pair("kyo u ha g i t h ub ni p us h su ru", "きょうはgithubにpushする"),
                     std::pair("ho n ap p l e ow", "ほんappleを"),
                     std::pair("ow su ru", "-"), std::pair("a ri ga to u", "-")}) {
                aster::TypedKeys typed;
                typed.chorded = true;
                std::istringstream chords(keys);
                for (std::string letters; chords >> letters;) {
                    for (const auto &chord : aster::readChord(letters)) {
                        typed.chords.push_back({typed.keys.size(), chord.romaji, chord.pressed, chord.gap});
                        typed.keys += chord.romaji;
                    }
                }
                const auto found = aster::findEnglish(typed, data);
                expect(std::string("mixed-chords-") + keys, found ? aster::toU8(found->reading) : "-", want);
            }
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    // The answer of the backend: the reading, and the words.
    auto answer = [](aster::Session &session, FakeBackend &backend, const std::string &reading,
                     std::vector<std::string> words, std::vector<std::string> written) {
        auto result = resultFor(backend.submitted.back(), std::move(words), std::move(written));
        result.kana = aster::toU32(reading);
        result.length = result.kana.size();
        session.onResult(result);
    };
    auto converted = [](aster::Session &session, FakeBackend &backend,
                        std::vector<std::string> candidates, std::vector<std::string> learned = {}) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates), std::move(learned));
        session.onResult(result);
    };
    auto asked = [](const FakeBackend &backend) {
        const auto &request = backend.submitted.back();
        return std::string(request.kind == aster::RequestKind::English ? "English " : "") +
               aster::toU8(request.kana);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouhagithubnipushsuru");
        session.processKey(Key::special(S::Space));
        expect("mixed-ask", asked(backend), "English kyouhagithubnipushsuru");
        expect("mixed-wait", host.view.aux, "変換中…");
        session.processKey(Key::special(S::Return)); // waits for both answers
        answer(session, backend, "きょうはgithubにpushする", {"github", "push"}, {"GitHub", "push"});
        expect("mixed-convert", asked(backend), "きょうはgithubにpushする");
        expect("mixed-queued", host.committed, "");
        converted(session, backend, {"今日はgithubにpushする", "京はgithubにpushする"});
        expect("mixed-committed", host.committed, "今日はgithubにpushする");
        expect("mixed-learned", backend.recorded.empty() ? "" : backend.recorded[0].first,
               "きょうはgithubにpushする");
        // Taken back: the candidates are there again, with the usual spelling
        // second and the keys as they were typed.
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        expect("mixed-candidates", candidateTexts(host.view),
               "今日はgithubにpushする,今日はGitHubにpushする,京はgithubにpushする,"
               "きょうはgithubにpushする,キョウハgithubニpushスル,ｷｮｳﾊgithubﾆpushｽﾙ,"
               "きょうはｇｉｔｈｕｂにｐｕｓｈする,kyouhagithubnipushsuru,");
        expect("mixed-aux", host.view.aux, "きょうはgithubにpushする  [1/8]");
        session.processKey(Key::special(S::F10));
        expect("mixed-f10", host.view.preeditText(), "kyouhagithubnipushsuru");
        // Back to typing: the words are there, and are not asked for again.
        session.processKey(Key::special(S::Escape));
        expect("mixed-back", host.view.preeditText(), "きょうはgithubにpushする");
        session.processKey(Key::special(S::Space));
        expect("mixed-again", asked(backend), "きょうはgithubにpushする");
        converted(session, backend, {"今日はgithubにpushする"});
        expect("mixed-again-written", candidateTexts(host.view).substr(0, 57),
               "今日はgithubにpushする,今日はGitHubにpushする");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        expect("mixed-escape", host.view.preeditText(), "");
    }
    {
        // A word by itself: the kana may be meant, too.
        FakeBackend backend;
        FakeHost host;
        host.words.assign("google\n");
        aster::Session session(backend, host, config);
        typeKeys(session, "google");
        session.processKey(Key::special(S::Space));
        expect("mixed-alone-wait", asked(backend) + " " + host.view.preeditText(),
               "English google google");
        answer(session, backend, "google", {"google"}, {"Google"});
        expect("mixed-alone-convert", asked(backend), "ごおgぇ");
        converted(session, backend, {"語をgぇ"});
        expect("mixed-alone", candidateTexts(host.view).substr(0, 24), "google,Google,語をgぇ");
        session.processKey(Key::special(S::Space));
        session.processKey(Key::special(S::Return));
        expect("mixed-alone-written", host.committed + std::to_string(backend.recorded.size()),
               "Google1");
        // It comes first the next time, until google is chosen again.
        for (const bool again : {false, true}) {
            backend.recorded.clear();
            typeKeys(session, "google");
            session.processKey(Key::special(S::Space));
            answer(session, backend, "google", {"google"}, {"Google"});
            converted(session, backend, {"語をgぇ"}, {"Google"});
            expect("mixed-alone-learned", candidateTexts(host.view).substr(0, 14), "Google,google,");
            if (again) session.processKey(Key::special(S::Space));
            session.processKey(Key::special(S::Return));
            expect("mixed-alone-again", backend.recorded.empty() ? "" : backend.recorded[0].second,
                   again ? "google" : "Google");
        }
    }
    {
        // Not known (or the server is of another version): converted as it is.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouhagithubni");
        session.processKey(Key::special(S::Space));
        auto old = resultFor(backend.submitted.back(), {"kyouhagithubni"}, {"kyouhagithubni"});
        old.kind = aster::RequestKind::Conversion;
        session.onResult(old);
        expect("mixed-old-server", asked(backend), "きょうはぎてゅbに");
        converted(session, backend, {"今日はぎてゅbに"});
        session.processKey(Key::special(S::Return));
        expect("mixed-old-committed", host.committed, "今日はぎてゅbに");
        // Escape while it is asked for.
        host.committed.clear();
        typeKeys(session, "kyouhagithubni");
        session.processKey(Key::special(S::Space));
        const auto late = backend.submitted.back();
        session.processKey(Key::special(S::Escape));
        expect("mixed-cancelled", host.view.preeditText() + host.view.aux, "きょうはぎてゅbに");
        auto result = resultFor(late, {"github"}, {"GitHub"});
        result.kana = U"きょうはgithubに";
        session.onResult(result);
        expect("mixed-late", host.view.preeditText() + host.view.aux, "きょうはぎてゅbに");
        session.processKey(Key::special(S::Escape));
        // Japanese is not asked about; a word that was corrected is.
        typeKeys(session, "kyouha");
        session.processKey(Key::special(S::Space));
        expect("mixed-japanese", asked(backend), "きょうは");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "kyouhagitb");
        session.processKey(Key::special(S::BackSpace));
        typeKeys(session, "hub");
        session.processKey(Key::special(S::Space));
        expect("mixed-edited", asked(backend), "English kyouhagithub");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    // Live conversion.
    config.liveConversion = true;
    config.enablePrediction = true;
    // The answer for the first `length` keys.
    auto answerLive = [](aster::Session &session, FakeBackend &backend, const std::string &reading,
                         size_t length, std::vector<std::string> words,
                         std::vector<std::string> written) {
        auto result = resultFor(backend.submitted.back(), std::move(words), std::move(written));
        result.kana = aster::toU32(reading);
        result.length = length;
        session.onResult(result);
    };
    {
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "kyouha");
        converted(session, backend, {"今日は"});
        typeKeys(session, "gi");
        converted(session, backend, {"今日は義"});
        // Not asked about before the kana are odd; then with the letters that
        // are no kana yet.
        const size_t before = backend.submitted.size();
        typeKeys(session, "th");
        expect("live-mixed-natural", std::to_string(backend.submitted.size() - before) + " " +
                                         host.view.preeditText(), "0 今日は義th");
        typeKeys(session, "u");
        expect("live-mixed-ask", asked(backend), "English kyouhagithu\uee01");
        answerLive(session, backend, "きょうはgithu", 11, {"githu"}, {"githu"});
        converted(session, backend, {"今日はgithu"});
        expect("live-mixed-beginning", host.view.preeditText(), "今日はgithu");
        typeKeys(session, "b");
        expect("live-mixed-ask-rest", asked(backend), "English kyouhagithu\uee01b");
        expect("live-mixed-meanwhile", host.view.preeditText(), "今日はgithub");
        answerLive(session, backend, "きょうはgithub", 12, {"github"}, {"GitHub"});
        expect("live-mixed-convert", asked(backend), "きょうはgithub");
        converted(session, backend, {"今日はgithub", "京はgithub"});
        expect("live-mixed-shown", host.view.preeditText(), "今日はgithub");
        expect("live-mixed-no-predictions", asked(backend), "きょうはgithub");
        // A consonant after it: nothing else to convert.
        typeKeys(session, "n");
        expect("live-mixed-consonant", asked(backend), "English kyouhagithub\uee01n");
        const size_t requests = backend.submitted.size();
        answerLive(session, backend, "きょうはgithub", 12, {"github"}, {"GitHub"});
        expect("live-mixed-same", std::to_string(backend.submitted.size() - requests) + " " +
                                      host.view.preeditText(), "0 今日はgithubn");
        // The letters at the end become a kana: what was there before that is
        // shown until the answer is there.
        typeKeys(session, "i");
        expect("live-mixed-kana", asked(backend), "English kyouhagithubni\uee01");
        expect("live-mixed-kana-meanwhile", host.view.preeditText(), "今日はgithubに");
        // Enter waits for both answers, and commits what the last one gives.
        session.processKey(Key::special(S::Return));
        expect("live-mixed-waits", host.committed + host.view.aux, "変換中…");
        answerLive(session, backend, "きょうはgithubに", 14, {"github"}, {"GitHub"});
        expect("live-mixed-waits-still", host.committed + host.view.aux, "変換中…");
        converted(session, backend, {"今日はgithubに"});
        expect("live-mixed-committed", host.committed, "今日はgithubに");
        expect("live-mixed-learned",
               backend.recorded.empty() ? "" : backend.recorded.back().first + "=" +
                                                   backend.recorded.back().second,
               "きょうはgithubに=今日はgithubに");
        // Taken back: the word is in what is composed, and is not asked for.
        Key undo = Key::special(S::BackSpace);
        undo.ctrl = true;
        session.processKey(undo);
        expect("live-mixed-undo", asked(backend) + " " + host.committed, "きょうはgithubに ");
        expect("live-mixed-forgotten", backend.forgotten.empty() ? "" : backend.forgotten.back().first,
               "きょうはgithubに");
        converted(session, backend, {"今日はgithubに"});
        session.processKey(Key::special(S::Space));
        converted(session, backend, {"今日はgithubに"});
        expect("live-mixed-undo-written", candidateTexts(host.view).substr(0, 37),
               "今日はgithubに,今日はGitHubに");
        session.processKey(Key::special(S::Escape));
        session.processKey(Key::special(S::Escape));
    }
    {
        // A word by itself, with other text learned for its kana or not.
        for (const bool learned : {false, true}) {
            FakeBackend backend;
            FakeHost host;
            host.tells = true;
            aster::Session session(backend, host, config);
            typeKeys(session, "googl");
            answerLive(session, backend, "", 0, {}, {}); // none yet
            expect("live-alone-none", asked(backend), "ごおg");
            converted(session, backend, {"語をg"});
            expect("live-alone-letters", host.view.preeditText(), "語をgl");
            typeKeys(session, "e");
            expect("live-alone-meanwhile", host.view.preeditText(), "語をgぇ");
            answerLive(session, backend, "google", 6, {"google"}, {"Google"});
            expect("live-alone-convert", asked(backend), "ごおgぇ");
            converted(session, backend, {"語をgぇ"},
                      learned ? std::vector<std::string>{"Google"} : std::vector<std::string>{});
            expect("live-alone-shown", host.view.preeditText(), learned ? "Google" : "google");
            session.processKey(Key::special(S::Return));
            expect("live-alone-committed",
                   host.committed + std::to_string(backend.recorded.size()),
                   learned ? "Google1" : "google0");
            Key undo = Key::special(S::BackSpace);
            undo.ctrl = true;
            session.processKey(undo);
            expect("live-alone-undo", asked(backend), "English google\uee01");
            session.processKey(Key::special(S::Escape));
        }
    }
    {
        // Committed for the focus went elsewhere, with letters after the word;
        // and a server that does not know the request.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "githubwos");
        answerLive(session, backend, "githubを", 8, {"github"}, {"GitHub"});
        converted(session, backend, {"githubを"});
        expect("live-mixed-rest", host.view.preeditText(), "githubをs");
        session.reset();
        expect("live-mixed-reset", host.committed, "githubをs");
        host.committed.clear();
        typeKeys(session, "githu");
        auto old = resultFor(backend.submitted.back(), {"githu"}, {"githu"});
        old.kind = aster::RequestKind::Conversion;
        session.onResult(old);
        expect("live-mixed-old-server", asked(backend), "ぎてゅ");
        converted(session, backend, {"儀てゅ"});
        expect("live-mixed-old-shown", host.view.preeditText(), "儀てゅ");
        expect("live-mixed-old-predictions",
               std::to_string(static_cast<int>(backend.submitted.back().kind)), "1");
        // っ before the consonant that makes it is as good as any kana.
        session.processKey(Key::special(S::Escape));
        typeKeys(session, "kitt");
        expect("live-mixed-doubled", asked(backend), "きっ");
        session.processKey(Key::special(S::Escape));
    }
}

// Addresses, names of files and numbers are typed as they are (3.14, main.cpp).
void tokenTests() {
    using aster::Key;
    using S = aster::Key::Sym;
    {
        std::string kept;
        for (const char *keys : {"3.14", "2,3", "1,000", "1,234,567", "1,0000", "-5", "12/25", "3-4", "5-",
                                 "03-1234-5678", "3.", "3..5", "1.234,567", "100,00", "1/2/3"}) {
            for (const bool symbol : aster::symbolsOfNumber(keys)) kept += symbol ? "x" : ".";
            kept += " ";
        }
        expect("number-symbols", kept,
               ".x.. ... .x... .x...x... ...... x. ..x.. .x. .. ..x....x.... .. .... .x....... ...... .x.x. ");
    }
    // What the keys make; <: BackSpace, { and }: the caret left and right.
    auto typed = [](const std::string &keys, bool keep = true) {
        aster::Composer composer;
        composer.setKeepTyped(keep);
        for (const char c : keys) {
            c == '<'   ? composer.backspace()
            : c == '{' ? composer.moveLeft()
            : c == '}' ? composer.moveRight()
                       : composer.insert(c);
        }
        return aster::toU8(composer.displayText());
    };
    for (const auto &[keys, want] : {
             std::pair("3.14", "3.14"), std::pair("2,3niti", "2、3にち"), std::pair("1,000", "1,000"),
             std::pair("1,00", "1、00"), std::pair("-5do", "-5ど"), std::pair("a-", "あー"),
             std::pair("5-", "5ー"), std::pair("12/25ni", "12/25に"), std::pair("12/", "12・"),
             std::pair("z/", "・"), std::pair("12:30-13:00", "12:30-13:00"), std::pair("12:-5", "12:ー5"),
             std::pair(".21.1v0", "。21.1v0"), std::pair("1.5n3.2", "1.5ん3.2"),
              std::pair("3.a", "3。あ"), std::pair("a.5", "あ。5"),
             // A key less, and what is there already.
             std::pair("3.1<", "3。"), std::pair("3.1<<", "3"), std::pair("3.1<4", "3.4"),
             std::pair("1,000<", "1、00"), std::pair("12/25{{}", "12/25"), std::pair("12/25{{1", "12/125"),
             std::pair("12.{}5", "12。5"), // (the 。 is one by then)
             // From https:// and ~/ on there is no romaji, up to an end that is none either.
             std::pair("https:/", "hっtps:・"), std::pair("https://", "https://"),
             std::pair("https://github.com/", "https://github.com/"),
             std::pair("konohttps://a.jp", "このhttps://a.jp"), std::pair("~/.config/", "~/.config/"),
             std::pair("./a", "./a"), std::pair("../ka", "../ka"), std::pair("--no", "--no"),
             std::pair("a--no", "あーーの"), std::pair("a./a", "あ。・あ"), std::pair("c:\\ka", "c:\\ka"),
             std::pair("https://<", "hっtps:・"), std::pair("https://a<<", "hっtps:・"),
             std::pair("https://ab{<c", "https://cb"), std::pair("ky<a", "か"), std::pair("nn<", "")}) {
        expect(std::string("token-typed-") + keys, typed(keys), want);
    }
    expect("token-typed-off", typed("3.14", false) + typed("https://a", false), "3。14hっtps:・・あ");
    {
        std::string of;
        auto rank = [](const std::string &word) {
            return word == "main" || word == "x" ? std::optional<size_t>(9) : std::nullopt;
        };
        for (const char *keys : {"kyouha", "main.cpp", "3.14", "v0.21", "x86_64", "kyou.kaeru", "origin/main",
                                 "npmjs.com", "karada.kara", "sugo--i", "git--no-verify", "sha-256"}) {
            of += aster::mayHaveToken(keys) ? "m" : "-";
            of += aster::showsToken(keys) ? "s" : "-";
            of += aster::isWholeToken(keys, rank) ? "w" : "-";
            of += " ";
        }
        expect("token-may", of, "--- m-w --- m-w m-w m-- msw msw m-- m-- ms- msw ");
        expect("token-is", std::string(aster::isToken("main.cpp") ? "y" : "n") + (aster::isToken("v3") ? "y" : "n") +
                               (aster::isToken("push") ? "y" : "n"),
               "yyn");
    }
    {
        // With a tiny dictionary.
        const char *pos = "0 BOS/EOS,*,*,*,*,*,*\n1 名詞,一般,*,*,*,*,*\n"
                          "2 助詞,格助詞,一般,*,*,*,*\n3 記号,一般,*,*,*,*,*\n"
                          "4 名詞,サ変接続,*,*,*,*,*\n5 動詞,自立,*,*,サ変・スル,基本形,*\n";
        const int costs[6][6] = {{0, 0, 4000, 0, 0, 2000},   {0, 3000, 0, 0, 3000, 5000},
                                 {3000, 0, 2000, 0, 0, 0},   {0, 0, 0, 0, 0, 0},
                                 {0, 3000, 0, 0, 3000, 0},   {0, 3000, 3000, 0, 3000, 3000}};
        std::string connectionText = "6\n";
        for (const auto &row : costs) {
            for (const int c : row) connectionText += std::to_string(c) + "\n";
        }
        aster::Connection connection;
        connection.assign(connectionText, pos);
        const auto path = std::filesystem::temp_directory_path() / "aster-test-tokens.tsv";
        std::vector<std::string> rows = {"きょう\t今日\t3000\t1\t1", "は\tは\t100\t2\t2",
                                         "に\tに\t100\t2\t2",       "を\tを\t100\t2\t2",
                                         "の\tの\t100\t2\t2",       "で\tで\t100\t2\t2",
                                         "する\tする\t1000\t5\t5",   "からだ\t体\t3000\t1\t1",
                                         "しお\t塩\t3000\t1\t1",     "まいん\tマイン\t6000\t1\t1",
                                         "こむ\t込む\t3000\t1\t1",   "すごい\t凄い\t3000\t1\t1",
                                         "あれ\tあれ\t6000\t1\t1"};
        std::sort(rows.begin(), rows.end());
        {
            std::ofstream out(path, std::ios::binary);
            for (const auto &row : rows) out << row << '\n';
        }
        {
            aster::Dictionary dictionary;
            dictionary.load(path.string());
            const aster::LatticeConverter lattice(dictionary, connection);
            aster::WordList words;
            words.assign("the\nmain\nuser\nname\ntext\ndecoder\nserver\ntest\nopen\n");
            aster::EnglishNames names;
            names.assign("github\tGitHub\n");
            aster::MixedData data{&dictionary, &connection, &lattice, nullptr, &words, &names, true, true};
            {
                // Words that are kana as well, which are no words of Japanese (なめ).
                aster::WordList hidden;
                hidden.assign("the\nname\nmenu\nhonda\n");
                aster::MixedData all = data;
                all.words = &hidden;
                auto found = [&](const std::string &keys, std::optional<size_t> complete = {}) {
                    aster::TypedKeys typed(keys);
                    typed.complete = complete;
                    const auto read = aster::findEnglish(typed, all);
                    return read ? aster::toU8(read->reading) : std::string("-");
                };
                expect("hidden-word", found("kyounomenuha"), "きょうのmenuは");
                expect("hidden-typing", found("kyounomenu", 10), "-"); // (めぬm… may follow)
                expect("hidden-typing-on", found("kyounomenuha", 12), "きょうのmenuは");
                expect("hidden-japanese", found("kyouhakaradawo"), "-");
                expect("hidden-alone", found("menu"), "menu"); // (めぬ is no word; からだ is one)
                expect("hidden-alone-japanese", found("karada"), "-");
                hidden.assign("the\nare\nnas\nape\n");
                expect("hidden-are", found("kyounoare") + found("kyounoape"), "-きょうのape"); // (あれ)
                hidden.assign("the\nname\nmenu\nhonda\n");
                all.hidden = false;
                expect("hidden-off", found("kyouhakaradawo"), "-");
                auto rank = [&](const std::string &word) { return hidden.rank(word); };
                std::string may;
                for (const char *keys : {"kyounomenuha", "kyounomenu", "kyouha", "openaino", "xmenu", "name"}) {
                    may += aster::mayHideWord(keys, false, rank) ? "y" : "n";
                    may += aster::mayHideWord(keys, true, rank) ? "y" : "n";
                }
                expect("hidden-may", may, "yyynnnyynnyn");
            }
            auto read = [&](const char *keys) {
                const auto found = aster::findEnglish(keys, data);
                std::string got = found ? aster::toU8(found->reading) + "/" : "-";
                for (size_t i = 0; found && i < found->words.size(); ++i) {
                    got += (i ? "," : "") + found->words[i].written;
                }
                return got;
            };
            for (const auto &[keys, want] : {
                     std::pair("main.cppwosuru", "main.cppをする/main.cpp"),
                     std::pair("kyouhamain.cppwo", "きょうはmain.cppを/main.cpp"),
                     std::pair("githubnomain.cppwo", "githubのmain.cppを/GitHub,main.cpp"),
                     std::pair("textdecoder.js", "textdecoder.js/textdecoder.js"),
                     std::pair("v0.21.1wosuru", "v0.21.1をする/v0.21.1"),
                     std::pair("openai.comni", "openai.comに/openai.com"),
                     std::pair("user@example.comni", "user@example.comに/user@example.com"),
                     std::pair("https://github.com/wosuru", "https://github.com/をする/https://github.com/"),
                     std::pair("user_namewosuru", "user_nameをする/user_name"),
                     std::pair("/usr/binni", "/usr/binに//usr/bin"),
                     std::pair("192.168.0.1ni", "-"), // (a number, as the composer has it)
                     std::pair("utf-8desuru", "utf-8でする/utf-8"),
                     // Japanese with the symbols that these have.
                     std::pair("karada.komu", "-"), std::pair("sio/karada", "-"),
                     std::pair("sugo--i", "-"), std::pair("kyouha.main", "-")}) {
                expect(std::string("token-") + keys, read(keys), want);
            }
            data.tokens = false;
            expect("token-off", read("main.cppwosuru"), "-");
            data.tokens = true;
            // A period that may be in one that goes on, or end a sentence.
            auto before = [&](const char *keys) {
                return aster::nameBeforePeriod(std::string(keys), data).value_or("-");
            };
            for (const auto &[keys, want] : {
                     std::pair("main.", "main"), std::pair("githubnomain.", "main"),
                     std::pair("test.", "test"), // (as one with letters, though these are asked for otherwise)
                     std::pair("karada.", "-"), std::pair("sugoi.", "-"),
                     std::pair("kyouhasugoi.", "-"), std::pair("githubwosuru.", "-"),
                     std::pair("main", "-"), std::pair("main?", "-"), std::pair("", "-"),
                     std::pair(".", "-")}) {
                expect(std::string("period-") + keys, before(keys), want);
            }
            data.tokens = false;
            expect("period-off", before("main."), "-");
            data.tokens = true;
            data.english = false; // the one without the other
            expect("token-without-english", read("main.cppwosuru") + " " + read("githubnisuru"),
                   "main.cppをする/main.cpp -");
        }
        std::error_code ec;
        std::filesystem::remove(path, ec);
    }
    aster::SessionConfig config;
    config.enablePrediction = false;
    auto asked = [](const FakeBackend &backend) {
        if (backend.submitted.empty()) return std::string("nothing");
        const auto &request = backend.submitted.back();
        return std::string(request.kind == aster::RequestKind::English ? "English " : "") +
               aster::toU8(request.kana);
    };
    // The words found in the first `length` keys of the last request.
    auto answer = [](aster::Session &session, FakeBackend &backend, const std::string &reading, size_t length,
                     std::vector<std::string> words) {
        auto result = resultFor(backend.submitted.back(), words, words);
        result.kana = aster::toU32(reading);
        result.length = length;
        session.onResult(result);
    };
    auto converted = [](aster::Session &session, FakeBackend &backend, std::vector<std::string> candidates) {
        auto result = resultFor(backend.submitted.back(), std::move(candidates));
        session.onResult(result);
    };
    {
        // Shown as typed while typing, without live conversion too.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, config);
        typeKeys(session, "main.c");
        expect("token-none-yet", std::to_string(backend.submitted.size()) + host.view.preeditText(), "0まいん。c");
        typeKeys(session, "p");
        expect("token-asked", asked(backend), "English main.c\uee01p");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-shown", host.view.preeditText(), "main.cp");
        typeKeys(session, "p");
        expect("token-asked-again", asked(backend) + " " + host.view.preeditText(),
               "English main.cp\uee01p main.cpp");
        answer(session, backend, "main.cpp", 8, {"main.cpp"});
        expect("token-shown-all", host.view.preeditText(), "main.cpp");
        session.processKey(Key::special(S::BackSpace));
        expect("token-one-key-less", asked(backend), "English main.c\uee01p");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-one-key-less-shown", host.view.preeditText(), "main.cp");
        typeKeys(session, "p");
        // Enter waits for the answer, and commits what is shown. Nothing is learned.
        session.processKey(Key::special(S::Return));
        expect("token-waits", host.committed, "");
        answer(session, backend, "main.cpp", 8, {"main.cpp"});
        expect("token-committed", host.committed + std::to_string(backend.recorded.size()), "main.cpp0");
        // Converted: as it is typed, whatever the kana would be.
        host.committed.clear();
        typeKeys(session, "main.cppwo");
        session.processKey(Key::special(S::Space));
        answer(session, backend, "main.cppを", 10, {"main.cpp"});
        expect("token-converted", asked(backend), "main.cppを");
        converted(session, backend, {"main.cppを"});
        session.processKey(Key::special(S::Return));
        expect("token-converted-committed", host.committed, "main.cppを");
    }
    {
        // The caret moves into it: it is text from then on.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "main.cp");
        session.processKey(Key::special(S::Left)); // before the answer
        expect("token-left-waits", host.view.preeditText(), "まいん。cp");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-left", host.view.preeditText() + std::to_string(host.view.cursor), "main.cp6");
        typeKeys(session, "a");
        expect("token-left-typed", host.view.preeditText(), "main.cap");
        // Or a capital letter comes after it: helloWorld, docs/README.
        session.reset();
        typeKeys(session, "main.cp");
        answer(session, backend, "main.cp", 7, {"main.cp"});
        typeKeys(session, "Pa");
        expect("token-capital", host.view.preeditText(), "main.cpPa");
        session.reset();
        typeKeys(session, "main.cpP"); // before the answer
        answer(session, backend, "main.cp", 7, {"main.cp"});
        expect("token-capital-waits", host.view.preeditText(), "main.cpP");
        session.reset();
        typeKeys(session, "konodocs/README.md");
        expect("token-directory", host.view.preeditText(), "このdocs/README.md");
        session.reset();
        typeKeys(session, "a/README");
        expect("token-no-directory", host.view.preeditText(), "あ・README");
        // Or a shortcode: it stays as well.
        session.reset();
        typeKeys(session, "main.cpp");
        answer(session, backend, "main.cpp", 8, {"main.cpp"});
        typeKeys(session, "wo:");
        answer(session, backend, "main.cppを", 10, {"main.cpp"});
        expect("token-shortcode", host.view.preeditText(), "main.cppを:");
        typeKeys(session, "bu");
        expect("token-shortcode-typed", host.view.preeditText(), "main.cppを:bu");
        // A BackSpace that leaves a part of a kana (きゃ) loses no word before it.
        session.reset();
        typeKeys(session, "main.cppwokya");
        answer(session, backend, "main.cppをきゃ", 13, {"main.cpp"});
        session.processKey(Key::special(S::BackSpace));
        expect("token-part", asked(backend), "English main.cppwoki\uEE01");
    }
    {
        // An address needs no answer and no conversion.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::SessionConfig live = config;
        live.enablePrediction = true;
        for (const bool on : {false, true}) {
            live.liveConversion = on;
            backend.submitted.clear();
            host.committed.clear();
            aster::Session session(backend, host, live);
            typeKeys(session, "https://github.com/");
            const auto predictions = std::count_if(
                backend.submitted.begin(), backend.submitted.end(), [](const auto &request) {
                    return request.kind == aster::RequestKind::Prediction &&
                           request.kana.find(U'/') != std::u32string::npos;
                });
            typeKeys(session, "kata/");
            expect("address-typed", host.view.preeditText(), "https://github.com/kata/");
            expect("address-predictions", std::to_string(predictions), "0");
            session.processKey(Key::special(S::Space));
            if (backend.submitted.back().kind == aster::RequestKind::English) {
                answer(session, backend, "https://github.com/kata/", 24, {"https://github.com/kata/"});
            }
            expect("address-converted", candidateTexts(host.view).substr(0, 25) + host.view.aux.substr(0, 3),
                   "https://github.com/kata/,htt");
            session.processKey(Key::special(S::Return));
            expect("address-committed", host.committed, "https://github.com/kata/");
        }
    }
    {
        // Live conversion: the word at the end goes on, though its kana become
        // others (cp: っ), until the new conversion is there.
        aster::SessionConfig live = config;
        live.liveConversion = true;
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::Session session(backend, host, live);
        typeKeys(session, "kyouhamain.cp");
        answer(session, backend, "きょうはmain.cp", 13, {"main.cp"});
        converted(session, backend, {"今日はmain.cp"});
        expect("token-live", host.view.preeditText(), "今日はmain.cp");
        typeKeys(session, "p");
        expect("token-live-goes-on", host.view.preeditText() + " " + asked(backend),
               "今日はmain.cpp English kyouhamain.cp\uee01p");
        answer(session, backend, "きょうはmain.cpp", 14, {"main.cpp"});
        expect("token-live-convert", asked(backend) + " " + host.view.preeditText(),
               "きょうはmain.cpp 今日はmain.cpp");
        typeKeys(session, "wo"); // before that is there
        expect("token-live-kana", host.view.preeditText(), "今日はmain.cppを");
        answer(session, backend, "きょうはmain.cppを", 16, {"main.cpp"});
        session.processKey(Key::special(S::Return));
        converted(session, backend, {"今日はmain.cppを"});
        expect("token-live-committed", host.committed, "今日はmain.cppを");
        // It goes on as something else.
        host.committed.clear();
        typeKeys(session, "kyouhamain.cp");
        answer(session, backend, "きょうはmain.cp", 13, {"main.cp"});
        converted(session, backend, {"今日はmain.cp"});
        typeKeys(session, "p");
        answer(session, backend, "", 0, {});
        expect("token-live-otherwise", host.view.preeditText(), "きょうはまいん。cっp");
        session.reset();
        expect("token-live-reset", host.committed, "きょうはまいん。cっp");
        // The focus goes elsewhere before the answer: what is shown is committed.
        host.committed.clear();
        typeKeys(session, "kyouhamain.cp");
        answer(session, backend, "きょうはmain.cp", 13, {"main.cp"});
        converted(session, backend, {"今日はmain.cp"});
        typeKeys(session, "p");
        session.reset();
        expect("token-live-reset-guess", host.committed, "今日はmain.cpp");
    }
    {
        // Numbers: 3・11 can be chosen for 3/11.
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, config);
        typeKeys(session, "3/11");
        expect("number-typed", host.view.preeditText(), "3/11");
        session.processKey(Key::special(S::Space));
        converted(session, backend, {"3/11"});
        const std::string candidates = candidateTexts(host.view);
        expect("number-candidates", candidates.substr(0, 5) + (candidates.find("3・11,") != std::string::npos ? "y" : "n"),
               "3/11,y");
    }
    {
        // The settings of widths and symbols are not for tokens.
        FakeBackend backend;
        FakeHost host;
        host.tells = true;
        aster::SessionConfig wide = config;
        wide.alnumWidth = aster::SessionConfig::AlnumWidth::Full;
        aster::parsePunctuation("，．", wide);
        aster::Session session(backend, host, wide);
        typeKeys(session, "3.14to");
        session.processKey(Key::special(S::Return));
        typeKeys(session, "main.cppto5.");
        if (backend.submitted.back().kind == aster::RequestKind::English) {
            answer(session, backend, "main.cppと5。", 12, {"main.cpp"});
        }
        session.processKey(Key::special(S::Return));
        expect("token-widths", host.committed, "３．１４とmain.cppと５．");
    }
    {
        // Off: as before.
        aster::SessionConfig off = config;
        off.keepTyped = false;
        FakeBackend backend;
        FakeHost host;
        aster::Session session(backend, host, off);
        typeKeys(session, "3.14main.c");
        expect("token-setting-off", host.view.preeditText() + std::to_string(backend.submitted.size()),
               "3。14まいん。c0");
    }
}

// Which models take the right context, by the name of the file (the path is
// UTF-8, and may not be one in the code page of Windows).
// Fewer threads run the model while other programs use the CPUs.
void cpuShareTests() {
    auto threads = [](std::vector<int> others, int cpus, int most) {
        std::string all;
        for (const int count : others) {
            all += std::to_string(aster::threadsBeside(count, cpus, most)) + " ";
        }
        return all;
    };
    expect("threads-beside-32", threads({-1, 0, 16, 20, 24, 32, 99}, 32, 16), "16 16 16 12 8 8 8 ");
    expect("threads-beside-8", threads({-1, 0, 4, 5, 6, 8, 99}, 8, 4), "4 4 4 3 2 2 2 ");
    // (Two are worth it even where they have to share their CPUs.)
    expect("threads-beside-4", threads({-1, 0, 3, 99}, 4, 2), "2 2 2 2 ");
    expect("threads-beside-1", threads({-1, 0, 1, 99}, 1, 1), "1 1 1 1 ");
    std::string running;
    for (const char *told : {"0.42 0.36 0.30 2/2722 1295308\n", "9.0 7.5 3.1 33/2722 5", "0 0 0 1/9 9",
                             "", "0.42 0.36"}) {
        running += std::to_string(aster::othersIn(told)) + " ";
    }
    expect("others-running", running, "1 32 0 -1 -1 ");
#ifdef __linux__
    // The threads that one starts have its slices, where the system knows them.
    utsname system{};
    int major = 0, minor = 0;
    uname(&system);
    std::sscanf(system.release, "%d.%d", &major, &minor);
    std::string slices;
    bool asked = false; // (a sandbox may not let it)
    std::thread([&slices, &asked] {
        auto slice = [] {
            std::ifstream in("/proc/thread-self/sched");
            for (std::string line; std::getline(in, line);) {
                if (line.starts_with("se.slice")) {
                    return line.substr(line.rfind(' ') + 1);
                }
            }
            return std::string("unknown");
        };
        asked = aster::askForShortSlices();
        slices = slice();
        std::thread([&] { slices += " " + slice(); }).join();
    }).join();
    const bool known = asked && std::pair(major, minor) >= std::pair(6, 12) && slices[0] != 'u';
    expect("short-slices", slices, known ? "100000 100000" : slices);
#endif
}

void modelNameTests() {
    std::string got;
    for (const char *path : {"/m/zenz-v3.2-small.gguf", "C:\\v1\\モデル\\zenz-v3.2-small.gguf",
                             "C:\\モデル\\zenz-v3.1-small.gguf", "zenz-v2.gguf", "モデル.gguf"}) {
        got += aster::Zenz::takesRightContext(path) ? "y" : "n";
    }
    expect("model-right-context", got, "yynny");
}

void protocolTests() {
    namespace pr = aster::protocol;
    pr::Message submit;
    submit.type = pr::Type::Submit;
    submit.request.id = 0x123456789abcULL;
    submit.request.kind = aster::RequestKind::Prediction;
    submit.request.kana = U"にほんご";
    submit.request.length = 3;
    submit.request.condition.profile = "プロフィール";
    submit.request.condition.leftContext = "前の文\t";
    submit.request.numCandidates = 7;
    submit.request.useHistory = false;

    pr::Message result;
    result.type = pr::Type::Result;
    result.result.id = 42;
    result.result.kana = U"きしゃ";
    result.result.length = 3;
    result.result.modelAvailable = true;
    result.result.candidates = {"記者", "汽車", ""};
    result.result.learned = {"貴社"};

    pr::Message record;
    record.type = pr::Type::Record;
    record.reading = "えもじ";
    record.text = "絵文字";

    pr::Message cancel;
    cancel.type = pr::Type::Cancel;

    // Several frames in one stream, delivered a byte at a time.
    const std::string stream = pr::encode(submit) + pr::encode(result) + pr::encode(record) +
                               pr::encode(cancel);
    pr::FrameReader reader;
    std::vector<pr::Message> got;
    for (char ch : stream) {
        reader.append(&ch, 1);
        std::string payload;
        bool error = false;
        while (reader.next(payload, error)) {
            pr::Message m;
            expect("protocol-decode", pr::decode(payload, m) ? "ok" : "ng", "ok");
            got.push_back(m);
        }
        expect("protocol-stream", error ? "error" : "ok", "ok");
    }
    for (const auto kind : {aster::RequestKind::Correction, aster::RequestKind::Segments,
                            aster::RequestKind::Assist}) {
        pr::Message sent, back;
        sent.type = pr::Type::Submit;
        sent.request.kind = kind;
        sent.request.kana = U"がっこうに\uEE01学校に";
        expect("protocol-kind", pr::decode(pr::encode(sent).substr(4), back) &&
                                        back.request == sent.request ? "y" : "n", "y");
    }
    expect("protocol-count", std::to_string(got.size()), "4");
    if (got.size() == 4) {
        expect("protocol-submit", got[0].request == submit.request ? "same" : "differs", "same");
        expect("protocol-result", got[1].result == result.result ? "same" : "differs", "same");
        expect("protocol-record", got[2].reading + "/" + got[2].text, "えもじ/絵文字");
        expect("protocol-cancel", got[3].type == pr::Type::Cancel ? "y" : "n", "y");
    }

    {
        // Applications keep an older DLL after an update: what they know must
        // not change.
        auto hex = [](const std::string &bytes) {
            std::string out;
            for (const unsigned char c : bytes) {
                char buf[3];
                std::snprintf(buf, sizeof buf, "%02x", c);
                out += buf;
            }
            return out;
        };
        pr::Message fixed;
        fixed.type = pr::Type::Result;
        fixed.result.id = 1;
        fixed.result.kana = U"a";
        fixed.result.length = 1;
        fixed.result.candidates = {"b"};
        fixed.result.learned = {"c"};
        expect("protocol-result-bytes", hex(pr::encode(fixed)),
               "26000000" "05" "0100000000000000" "00" "0100000061" "01000000" "00"
               "010000000100000062" "010000000100000063");
        pr::Message forget;
        forget.type = pr::Type::Forget;
        forget.reading = "a";
        forget.text = "b";
        expect("protocol-forget-bytes", hex(pr::encode(forget)), "0b000000" "07" "0100000061"
                                                                  "0100000062");
        pr::Message got;
        forget.type = pr::Type::AddWord;
        expect("protocol-addword", pr::decode(pr::encode(forget).substr(4), got) &&
                                           got.type == pr::Type::AddWord && got.reading == "a"
                                       ? "y"
                                       : "n",
               "y");
        // The right context goes after the other fields of a Submit, and only
        // when there is one: the frame is then as before 0.14.0.
        pr::Message submit;
        submit.type = pr::Type::Submit;
        submit.request.kana = U"あ";
        submit.request.length = 1;
        const std::string plain = pr::encode(submit);
        submit.request.condition.rightContext = "が";
        const std::string withRight = pr::encode(submit);
        expect("protocol-submit-right",
               withRight.substr(4, plain.size() - 4) == plain.substr(4) &&
                       pr::decode(withRight.substr(4), got) &&
                       got.request.condition.rightContext == "が"
                   ? "y"
                   : "n",
               "y");
        expect("protocol-submit-old",
               pr::decode(plain.substr(4), got) && got.request.condition.rightContext.empty() &&
                       got.request.kana == U"あ"
                   ? "y"
                   : "n",
               "y");
        pr::Message hello;
        hello.type = pr::Type::Hello;
        expect("protocol-hello", hex(pr::encode(hello)) + (pr::decode(pr::encode(hello).substr(4), got) &&
                                                                   got.type == pr::Type::Hello
                                                               ? "y"
                                                               : "n"),
               "010000000ay");
        forget.type = pr::Type::Forget;
        expect("protocol-forget", pr::decode(pr::encode(forget).substr(4), got) &&
                                          got.type == pr::Type::Forget && got.text == "b"
                                      ? "y"
                                      : "n",
               "y");
    }

    pr::Message usage;
    usage.type = pr::Type::Usage;
    usage.characters = 1234;
    usage.conversions = 5;
    {
        pr::FrameReader r;
        const std::string frame = pr::encode(usage);
        r.append(frame.data(), frame.size());
        std::string payload;
        bool error = false;
        pr::Message u;
        const bool ok = r.next(payload, error) && pr::decode(payload, u);
        expect("protocol-usage", ok && u.type == pr::Type::Usage
                                     ? std::to_string(u.characters) + "/" +
                                           std::to_string(u.conversions)
                                     : "ng",
               "1234/5");
    }

    // Malformed input is rejected, not trusted.
    pr::Message m;
    const std::string frame = pr::encode(result);
    const std::string payload = frame.substr(4);
    {
        pr::Message clear, got;
        clear.type = pr::Type::ClearHistory;
        expect("protocol-clear", pr::decode(pr::encode(clear).substr(4), got) &&
                                         got.type == pr::Type::ClearHistory ? "y" : "n", "y");
    }
    expect("protocol-truncated", pr::decode(payload.substr(0, payload.size() - 1), m) ? "ok" : "ng",
           "ng");
    expect("protocol-trailing", pr::decode(payload + "x", m) ? "ok" : "ng", "ng");
    expect("protocol-type", pr::decode(std::string("\x63", 1), m) ? "ok" : "ng", "ng");
    std::string huge = "\x05" + std::string(8, '\0') + std::string(1, '\0') +
                       std::string("\xff\xff\xff\x7f", 4);
    expect("protocol-huge", pr::decode(huge, m) ? "ok" : "ng", "ng");
    pr::FrameReader big;
    big.append("\xff\xff\xff\xff", 4);
    std::string out;
    bool error = false;
    big.next(out, error);
    expect("protocol-frame-limit", error ? "error" : "ok", "error");
}
