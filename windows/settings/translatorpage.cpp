#include "translatorpage.h"

#include "common.h"
#include "ids.h"
#include "sha256.h"
#include "update.h"

#include <commctrl.h>

#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <utility>

namespace aster::win {

namespace {

// (The same as in scripts/download-model.sh.)
constexpr const char *kUrl = "https://huggingface.co/mmnga-o/CAT-Translate-0.8b-gguf/resolve/"
                             "c770a1944b55223ccbe766c770882c30c9866445/CAT-Translate-0.8b-Q4_K_M.gguf";
constexpr uint64_t kSize = 528'204'736;
constexpr const char *kSha256 = "4218077dd3189e2037b8535c1135d9365c4231861ae7d88a56dc5538468a1bc2";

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
TranslatorPage::Source TranslatorPage::source() {
    wchar_t other[400] = {};
    const DWORD n = GetEnvironmentVariableW(L"ASTER_TRANSLATOR_SOURCE", other, 400);
    const std::string told = n > 0 && n < 400 ? narrow(other) : std::string();
    const size_t size = told.find(' '), hash = told.rfind(' ');
    if (told.starts_with("http://127.0.0.1:") && size != std::string::npos && hash > size) {
        return {told.substr(0, size), std::strtoull(told.c_str() + size, nullptr, 10), told.substr(hash + 1)};
    }
    return {kUrl, kSize, kSha256};
}

TranslatorPage::TranslatorPage(HWND window)
    : window_(window), source_(source()), path_(translatorPath()) {}

TranslatorPage::~TranslatorPage() {
    stop();
    if (thread_.joinable()) {
        thread_.join();
    }
}

bool TranslatorPage::busy() const {
    std::lock_guard lock(mutex_);
    return stage_ == Stage::Fetching || stage_ == Stage::Checking;
}

void TranslatorPage::end(Stage stage, unsigned long code) {
    std::lock_guard lock(mutex_);
    stage_ = stage;
    code_ = code;
}

void TranslatorPage::stop() {
    std::lock_guard lock(mutex_);
    stopped_ = true;
    if (http_) {
        http_->cancel();
    }
}

void TranslatorPage::press() {
    if (busy()) {
        stop();
        return;
    }
    if (sizeAt(path_) > 0) {
        if (MessageBoxW(window_, L"英訳のモデルを削除します。使うときは、もう一度取得します。", L"Aster の設定",
                        MB_OKCANCEL | MB_ICONQUESTION) == IDOK) {
            // (A program that translates has it open.)
            end(DeleteFileW(path_.c_str()) ? Stage::Idle : Stage::InUse);
        }
        show();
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
    SetTimer(window_, kTranslatorTimer, kTickMs, nullptr);
    show();
}

void TranslatorPage::fetch() {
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

void TranslatorPage::tick() {
    if (!busy()) {
        KillTimer(window_, kTranslatorTimer);
    }
    show();
}

void TranslatorPage::show() {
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
    std::wstring text, button = there > 0 ? L"削除(&T)..." : L"取得する(&T)";
    switch (stage) {
    case Stage::Fetching:
        text = L"取得しています… " + megabytes(fetched) + L" / " + megabytes(source_.size) + L" MB";
        button = L"中止(&T)";
        break;
    case Stage::Checking:
        text = L"確かめています…";
        button = L"中止(&T)";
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
        text = L"英訳に使っているので、削除できません。10 分ほど使わずにいてから、もう一度試してください。";
        break;
    default:
        text = there > 0 ? L"取得済みです（" + megabytes(there) + L" MB）。"
                         : L"まだ取得していません（" + megabytes(source_.size) + L" MB）。";
        break;
    }
    if (std::exchange(told_, text) != text) {
        SetWindowTextW(item(kIdTranslatorStatus), text.c_str());
        InvalidateRect(item(kIdTranslatorStatus), nullptr, TRUE);
    }
    wchar_t now[40] = {};
    GetWindowTextW(item(kIdTranslator), now, 40);
    if (button != now) {
        SetWindowTextW(item(kIdTranslator), button.c_str());
    }
    HWND bar = item(kIdTranslatorProgress);
    if (stage == Stage::Fetching) {
        SendMessageW(bar, PBM_SETRANGE32, 0, kSteps);
        SendMessageW(bar, PBM_SETPOS, static_cast<WPARAM>(fetched * kSteps / source_.size), 0);
    }
    // (Only while the page is shown: its label tells.)
    ShowWindow(bar, stage == Stage::Fetching && IsWindowVisible(item(kIdTranslatorStatus)) ? SW_SHOW
                                                                                           : SW_HIDE);
}

} // namespace aster::win
