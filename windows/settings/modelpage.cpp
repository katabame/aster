#include "modelpage.h"

#include "common.h"
#include "ids.h"
#include "languagemodel.h"
#include "sha256.h"
#include "translation.h"
#include "update.h"

#include <commctrl.h>

#include <cstdlib>
#include <filesystem>
#include <span>
#include <string_view>
#include <system_error>
#include <utility>

namespace aster::win {

struct ModelPage::Model {
    const wchar_t *name;
    const char *file;
    const char *url;
    uint64_t size;
    const char *sha256;
    bool terms; // to be agreed to
};

// What is different for the two purposes.
struct ModelPage::About {
    std::span<const Model> models;
    int list, button, status, progress; // controls (list: 0: there is none)
    UINT_PTR timer;
    const wchar_t *source;  // the environment variable of the tests
    const wchar_t *key;     // of the button
    const wchar_t *name;    // before what is told
    const wchar_t *removed; // asked before it is taken away
    const wchar_t *inUse;
};

namespace {

using Model = ModelPage::Model;

// (The same as in scripts/download-model.sh.)
constexpr Model kTranslators[] = {
    {L"CAT-Translate 0.8B（MIT ライセンス）", "cat-translate-0.8b.gguf",
     "https://huggingface.co/mmnga-o/CAT-Translate-0.8b-gguf/resolve/"
     "c770a1944b55223ccbe766c770882c30c9866445/CAT-Translate-0.8b-Q4_K_M.gguf",
     528'204'736, "4218077dd3189e2037b8535c1135d9365c4231861ae7d88a56dc5538468a1bc2", false},
    {L"PLaMo 3 Translate 0.8B（利用条件あり）", "plamo-3-translate-0.8b.gguf",
     "https://huggingface.co/pfnet/plamo-3-translate-0.8b-GGUF/resolve/"
     "437115d67f543bcf630eac1cdc0735f8cdee4b2e/plamo-3-translate-0.8b-Q4_K_M.gguf",
     573'126'848, "70891ec70dc7ab4205745a38307867c2881b99239f20327927633abfe4bc9ec6", true},
    {L"PLaMo 3 Translate 2B（利用条件あり）", "plamo-3-translate-2b.gguf",
     "https://huggingface.co/pfnet/plamo-3-translate-2b-GGUF/resolve/"
     "784723518cc5a92bdca184a79b4b9934c9543b2d/plamo-3-translate-2b-Q4_K_M.gguf",
     1'807'203'040, "1ffd9073afcc70e35ccc942428aa2b73d7aa2b9ea779bf504b775369e0276c13", true},
};

constexpr Model kRankers[] = {
    {L"llm-jp-3-150m", kLanguageModelFile,
     "https://github.com/katabame/aster/releases/download/language-model-1/llm-jp-3-150m.gguf",
     102'181'952, "512d4ee9145d89a55162f1d0b7df89964e8b629803c5c8f7289196f28ad341cd", false},
};

constexpr ModelPage::About kAbouts[] = {
    {kTranslators, kIdTranslatorModel, kIdTranslator, kIdTranslatorStatus, kIdTranslatorProgress,
     kTranslatorTimer, L"ASTER_TRANSLATOR_SOURCE", L"(&T)", L"",
     L"翻訳のモデルを削除します。使うときは、もう一度取得します。",
     L"翻訳に使っているので、削除できません。10 分ほど使わずにいてから、もう一度試してください。"},
    {kRankers, 0, kIdLanguageModel, kIdLanguageModelStatus, kIdLanguageModelProgress,
     kLanguageModelTimer, L"ASTER_LANGUAGE_MODEL_SOURCE", L"(&L)", L"言語モデル: ",
     L"候補を並べ直す言語モデルを削除します。使うときは、もう一度取得します。",
     L"変換に使っているので、削除できません。「言語モデルで候補を並べ直す」を無効にして保存してから、もう一度試してください。"},
};

constexpr UINT kTickMs = 100;
constexpr int kSteps = 1000; // of the progress bar

std::wstring megabytes(uint64_t bytes) { return std::to_wstring((bytes + 500'000) / 1'000'000); }

uint64_t sizeAt(const std::wstring &path) {
    std::error_code ec;
    const auto size = std::filesystem::file_size(path, ec);
    return ec ? 0 : size;
}

} // namespace

// Another one for the tests, on this computer: "http://127.0.0.1:… size sha256".
ModelPage::Source ModelPage::sourceOf(size_t model) const {
    wchar_t other[400] = {};
    const DWORD n = GetEnvironmentVariableW(about_.source, other, 400);
    const std::string told = n > 0 && n < 400 ? narrow(other) : std::string();
    const size_t size = told.find(' '), hash = told.rfind(' ');
    if (told.starts_with("http://127.0.0.1:") && size != std::string::npos && hash > size) {
        return {told.substr(0, size), std::strtoull(told.c_str() + size, nullptr, 10), told.substr(hash + 1)};
    }
    const Model &one = about_.models[model];
    return {one.url, one.size, one.sha256};
}

std::wstring ModelPage::pathOf(size_t model) const {
    return &about_ == &kAbouts[static_cast<size_t>(Purpose::Rank)]
               ? languageModelPath()
               : translatorPath(about_.models[model].file);
}

ModelPage::ModelPage(HWND window, Purpose purpose)
    : window_(window), about_(kAbouts[static_cast<size_t>(purpose)]) {
    // (First the one that is used, if there is any.)
    for (const TranslatorModel &best : kTranslatorModels) {
        for (size_t i = 0; model_ == 0 && i < about_.models.size(); ++i) {
            if (std::string_view(best.file) == about_.models[i].file && sizeAt(pathOf(i)) > 0) {
                model_ = i;
            }
        }
    }
    source_ = sourceOf(model_);
    path_ = pathOf(model_);
}

void ModelPage::fill() {
    if (about_.list == 0) {
        return;
    }
    for (const Model &model : about_.models) {
        SendMessageW(item(about_.list), CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(model.name));
    }
    SendMessageW(item(about_.list), CB_SETCURSEL, model_, 0);
}

void ModelPage::choose() {
    const auto chosen = static_cast<size_t>(SendMessageW(item(about_.list), CB_GETCURSEL, 0, 0));
    if (busy() || chosen >= about_.models.size()) {
        SendMessageW(item(about_.list), CB_SETCURSEL, model_, 0); // (that one is fetched)
        return;
    }
    model_ = chosen;
    source_ = sourceOf(model_);
    path_ = pathOf(model_);
    end(Stage::Idle);
    show();
}

bool ModelPage::agrees() const {
    return !about_.models[model_].terms ||
           MessageBoxW(window_,
                       L"PLaMo 3 Translate は、株式会社 Preferred Networks が「PLaMo コミュニティライセンス」で公開しています。\n\n"
                       L"・個人の私的な利用と、学術などの非商用の利用は無料で、登録も要りません。\n"
                       L"・仕事で使うとき（社内だけでも）は、先に登録が必要です（無料）。前の事業年度の売上が、関係会社も含めて "
                       L"10 億円を超えるなら、別の契約が要ります。\n"
                       L"・18 歳未満の人は、保護者の同意が必要です。\n"
                       L"・訳した文を、本や論文のような長い文章の大部分として公表するときは、PLaMo で訳したことを書きます。\n\n"
                       L"全文: https://plamo.preferredai.jp/info/plamo-community-license-ja\n"
                       L"登録: https://forms.gle/mTL8tBLrMYXKNZD56\n\n"
                       L"この条件に同意して、取得しますか？",
                       L"PLaMo 3 Translate の利用条件", MB_OKCANCEL | MB_ICONINFORMATION) == IDOK;
}

ModelPage::~ModelPage() {
    stop();
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool ModelPage::busy() const {
    std::lock_guard lock(mutex_);
    return stage_ == Stage::Fetching || stage_ == Stage::Checking;
}

void ModelPage::end(Stage stage, unsigned long code) {
    std::lock_guard lock(mutex_);
    stage_ = stage;
    code_ = code;
}

void ModelPage::stop() {
    std::lock_guard lock(mutex_);
    stopped_ = true;
    if (http_) {
        http_->cancel();
    }
}

void ModelPage::press() {
    if (busy()) {
        stop();
        return;
    }
    if (sizeAt(path_) > 0) {
        if (MessageBoxW(window_, about_.removed, L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
            // (A program that uses it has it open.)
            end(DeleteFileW(path_.c_str()) ? Stage::Idle : Stage::InUse);
        }
        show();
        return;
    }
    if (!agrees()) {
        return;
    }
    if (thread_.joinable()) {
        thread_.join();
    }
    {
        std::lock_guard lock(mutex_);
        http_ = std::make_unique<Http>();
        stage_ = Stage::Fetching;
        fetched_ = 0;
        stopped_ = false;
    }
    thread_ = std::thread([this] { fetch(); });
    SetTimer(window_, about_.timer, kTickMs, nullptr);
    show();
}

void ModelPage::fetch() {
    const std::wstring part = path_ + L".part";
    std::error_code ec;
    std::filesystem::create_directories(std::filesystem::path(path_).parent_path(), ec);
    const HANDLE file = CreateFileW(part.c_str(), GENERIC_READ | GENERIC_WRITE, FILE_SHARE_READ, nullptr,
                                    CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        end(Stage::NotSaved, GetLastError());
        return;
    }
    DWORD error = 0;
    uint64_t fetched = 0;
    HttpRequest request;
    request.url = source_.url;
    request.agent = std::string("Aster/") + update::currentVersion();
    request.seconds = 60;
    request.take = [&](std::string_view piece) {
        DWORD written = 0;
        if (!WriteFile(file, piece.data(), static_cast<DWORD>(piece.size()), &written, nullptr)) {
            error = GetLastError();
            return false;
        }
        fetched += piece.size();
        std::lock_guard lock(mutex_);
        fetched_ = fetched;
        return fetched <= source_.size && !stopped_;
    };
    const auto answer = http_->send(request);
    Stage ended = Stage::Checking;
    {
        std::lock_guard lock(mutex_);
        ended = stopped_                                  ? Stage::Stopped
                : error != 0                              ? Stage::NotSaved
                : fetched > source_.size                  ? Stage::Wrong
                : !answer || answer->status != 200 ||
                          fetched < source_.size          ? Stage::NotFetched
                                                          : Stage::Checking;
        stage_ = ended;
        code_ = error;
    }
    if (ended == Stage::Checking) {
        SetFilePointer(file, 0, nullptr, FILE_BEGIN);
        ended = sha256Of(file) == source_.sha256 ? Stage::Done : Stage::Wrong;
    }
    CloseHandle(file);
    if (ended == Stage::Done && !MoveFileExW(part.c_str(), path_.c_str(), MOVEFILE_REPLACE_EXISTING)) {
        ended = Stage::NotSaved;
        error = GetLastError();
    }
    if (ended != Stage::Done) {
        DeleteFileW(part.c_str());
    }
    log(L"settings", "fetched " + source_.url + ": " + std::to_string(static_cast<int>(ended)) + ", " +
                         std::to_string(fetched) + " bytes, code " + std::to_string(error));
    end(ended, error);
}

void ModelPage::tick() {
    if (!busy()) {
        KillTimer(window_, about_.timer);
        std::unique_lock lock(mutex_);
        const bool done = stage_ == Stage::Done;
        lock.unlock();
        if (done && onFetched) {
            onFetched();
        }
    }
    show();
}

void ModelPage::show() {
    Stage stage = Stage::Idle;
    uint64_t fetched = 0;
    unsigned long code = 0;
    {
        std::lock_guard lock(mutex_);
        stage = stage_;
        fetched = fetched_;
        code = code_;
    }
    const uint64_t there = sizeAt(path_);
    const std::wstring key = about_.key;
    std::wstring text, button = there > 0 ? L"削除" + key + L"..." : L"取得する" + key;
    switch (stage) {
    case Stage::Fetching:
        text = L"取得しています… " + megabytes(fetched) + L" / " + megabytes(source_.size) + L" MB";
        button = L"中止" + key;
        break;
    case Stage::Checking:
        text = L"確かめています…";
        button = L"中止" + key;
        break;
    case Stage::Stopped: text = L"中止しました。"; break;
    case Stage::NotFetched:
        text = L"取得できませんでした。ネットワークの接続を確かめて、もう一度試してください。";
        break;
    case Stage::NotSaved:
        text = L"保存できません（エラー " + std::to_wstring(code) + L"）。ディスクの空きを確かめてください。";
        break;
    case Stage::Wrong: text = L"取得したファイルが正しくないので、使わずに消しました。もう一度試してください。"; break;
    case Stage::InUse:
        text = about_.inUse;
        break;
    default:
        text = there > 0 ? L"取得済みです（" + megabytes(there) + L" MB）。"
                         : L"まだ取得していません（" + megabytes(source_.size) + L" MB）。";
        break;
    }
    text.insert(0, about_.name);
    if (std::exchange(told_, text) != text) {
        SetWindowTextW(item(about_.status), text.c_str());
        InvalidateRect(item(about_.status), nullptr, TRUE);
    }
    wchar_t now[40] = {};
    GetWindowTextW(item(about_.button), now, 40);
    if (button != now) {
        SetWindowTextW(item(about_.button), button.c_str());
    }
    HWND bar = item(about_.progress);
    if (stage == Stage::Fetching) {
        SendMessageW(bar, PBM_SETRANGE32, 0, kSteps);
        SendMessageW(bar, PBM_SETPOS, static_cast<WPARAM>(fetched * kSteps / source_.size), 0);
    }
    // (Only while the page is shown: its label tells.)
    ShowWindow(bar, stage == Stage::Fetching && IsWindowVisible(item(about_.status)) ? SW_SHOW
                                                                                           : SW_HIDE);
}

} // namespace aster::win
