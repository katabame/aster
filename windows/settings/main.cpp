// aster-settings: the settings window.
//
// Writes config.ini and the user's dictionary. The text service reads
// config.ini again when it gets the focus; the server when told to.

#include "apps.h"
#include "assistanttext.h"
#include "backup.h"
#include "blocklist.h"
#include "chord.h"
#include "colors.h"
#include "common.h"
#include "gpustate.h"
#include "history.h"
#include "ids.h"
#include "inflection.h"
#include "keymap.h"
#include "notation.h"
#include "pipe.h"
#include "romaji.h"
#include "romajiedit.h"
#include "romajiwindow.h"
#include "search.h"
#include "resource.h"
#include "sharedfile.h"
#include "textwordswindow.h"
#include "update.h"
#include "usagegraph.h"
#include "userdictionary.h"
#include "utf8.h"

#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace aster::win {
namespace {

// (As docs/settings.md has them. The last is what a search found, not in the list.)
enum Page {
    kInput, kConversion, kCandidates, kStyle, kNotation, kView, kKeys, kWords, kBlocked,
    kLearning, kAssistant, kUsage, kOther, kFound, kPageCount
};
constexpr const wchar_t *kPageNames[kFound] = {
    L"入力", L"変換", L"候補", L"文字の書き方", L"表記", L"候補ウィンドウ", L"キー",
    L"ユーザー辞書", L"候補に出さない語", L"学習", L"LLM で書き換え", L"入力の記録", L"その他"};

enum class Kind {
    Check,
    Number,
    Text,
    Short, // a key, on one line
    KanaInput,
    RomajiTable,
    ChordTable,
    ColorScheme,
    Font,
    Color, // "": as the scheme has it
    Punctuation,
    AlnumWidth,
    FuriganaStyle,
};

struct Field {
    Page page;
    Kind kind;
    const char *key;
    const wchar_t *label;
    const char *fallback; // the default, as it is written in config.ini
    int min = 0;
    int max = 0;
};

constexpr Field kFields[] = {
    {kInput, Kind::KanaInput, "KanaInput", L"入力方式", "false"},
    {kInput, Kind::RomajiTable, "RomajiTable", L"ローマ字表", ""},
    {kInput, Kind::Check, "KeepRepeatedLetters", L"同じ子音を 3 つ以上重ねたら「っ」にしない（wwww はそのまま、gakkou は がっこう）", "false"},
    {kInput, Kind::Check, "ChordInput", L"ローマ字のキーを同時に押して入力する（K+O → こ。標準のローマ字表だけ）", "false"},
    {kInput, Kind::ChordTable, "ChordTable", L"同時押しの表", ""},
    {kInput, Kind::Check, "ThumbShift", L"親指シフト（NICOLA）で入力する", "false"},
    {kInput, Kind::Short, "ThumbLeftKey", L"左親指キー", "Muhenkan"},
    {kInput, Kind::Short, "ThumbRightKey", L"右親指キー（US 配列では space など）", "Henkan"},
    {kInput, Kind::Number, "ThumbShiftTime", L"親指シフトで同時とみなす時間（ミリ秒）", "100", 20, 500},
    {kInput, Kind::Check, "CorrectTypos", L"打ち間違いを直した候補を出す（arigatuo → ありがとう）", "true"},
    {kInput, Kind::Check, "CorrectKeyShift", L"手が 1 キー横にずれた入力を補正する（lupijs → きょうは）", "true"},
    {kInput, Kind::Check, "CorrectEnglish", L"かなのまま打った英単語を見分ける（へっぉ → hello、ぎてゅbに → githubに）", "true"},
    {kInput, Kind::Check, "KeepTyped", L"URL・ファイル名・数字の記号を打ったとおりに入れる（https://…、main.cpp、3.14）", "true"},
    {kInput, Kind::Check, "EnableEnglishCompletion", L"英単語を補完する（Shift+英字で始めた語）", "true"},
    {kInput, Kind::Check, "EnableEmojiShortcodes", L"絵文字コードを使う（:+1: や :smile:）", "true"},

    {kConversion, Kind::Check, "UseContext", L"カーソルの前の文章を変換に使う", "true"},
    {kConversion, Kind::Check, "EnableNames", L"固有名詞の辞書を使う（人名、作品名、地名など）", "false"},
    {kConversion, Kind::Check, "LiveConversion", L"ライブ変換（入力しながら変換する）", "false"},
    {kConversion, Kind::Check, "CommitOnPeriod", L"ライブ変換中に 。！？ を打つと確定する", "false"},
    {kConversion, Kind::Check, "EnablePrediction", L"入力中に予測候補を出す", "true"},
    {kConversion, Kind::Number, "NumPredictions", L"予測候補の数", "4", 1, 9},
    {kConversion, Kind::Check, "PredictNext", L"確定した後に、続きの言葉を出す（Tab で選ぶ）", "false"},
    {kConversion, Kind::Check, "PredictPhrases", L"分けて確定した文を 2 回書いたら、文全体を予測に出す", "false"},
    {kConversion, Kind::Check, "CheckHomophones", L"同音の誤変換らしい語を、確定した後に知らせる", "false"},
    {kConversion, Kind::Number, "NumCandidates", L"モデルが出す候補の数", "6", 1, 16},
    {kConversion, Kind::Number, "BeamWidth", L"探索の幅（大きいほど遅い）", "6", 1, 16},
    {kConversion, Kind::Number, "Threads", L"変換に使うスレッド数（0: 自動）", "0", 0, 64},
    {kConversion, Kind::Text, "Profile", L"プロフィール（変換の参考にする。例: 山田/エンジニア）", ""},
    {kConversion, Kind::Text, "AppProfiles", L"アプリごとのプロフィール（例: Code.exe = 山田/エンジニア; OUTLOOK.EXE = 山田/営業）", ""},
    {kConversion, Kind::Check, "UseGpu", L"変換に GPU を使う（Vulkan。使えないときは CPU で動く）", "false"},

    {kCandidates, Kind::Number, "PageSize", L"1 ページの候補の数", "9", 1, 10},
    {kCandidates, Kind::Check, "ShowMeanings", L"選んでいる候補の意味を表示する", "true"},
    {kCandidates, Kind::Check, "ShowMeaningList", L"候補の横に短い意味を並べる（同音異義語の使い分け）", "true"},
    {kCandidates, Kind::Check, "EnableEmoji", L"絵文字を候補に出す", "true"},
    {kCandidates, Kind::Check, "EnableSymbols", L"記号と顔文字を候補に出す", "true"},
    {kCandidates, Kind::Check, "EnableSingleKanji", L"単漢字と旧字体を候補に出す", "true"},
    {kCandidates, Kind::Check, "EnableKanjiParts", L"部品の名前で漢字を探す（さんずいあお → 清）", "true"},
    {kCandidates, Kind::Check, "EnableDateTime", L"日付と時刻を候補に出す（きょう → 2026/12/16）", "true"},
    {kCandidates, Kind::Check, "EnableCalculator", L"計算の結果と数字の書き方を候補に出す（12*3= → 36）", "true"},
    {kCandidates, Kind::Check, "EnablePostalCode", L"郵便番号の住所を候補に出す", "true"},
    {kCandidates, Kind::Check, "EnableTranslations", L"英訳を候補に出す（りんご → apple）", "true"},
    {kCandidates, Kind::Check, "EnableRomaji", L"ローマ字を候補に出す（とうきょう → Tokyo）", "true"},
    {kCandidates, Kind::FuriganaStyle, "FuriganaStyle", L"ふりがなの形", "paren"},

    {kStyle, Kind::Punctuation, "Punctuation", L"句読点", "、。"},
    {kStyle, Kind::Check, "HalfWidthSymbols", L"！？〜 を半角（! ? ~）で入力する", "false"},
    {kStyle, Kind::Text, "Symbols", L"この形で書く記号（全角か半角のどちらかを並べる。例: （）：!?）", ""},
    {kStyle, Kind::Check, "WaveDash", L"全角のチルダ（～）を波ダッシュ（〜）にする", "false"},
    {kStyle, Kind::Check, "FullWidthSpace", L"Space で全角の空白を入れる", "true"},
    {kStyle, Kind::AlnumWidth, "AlnumWidth", L"数字と英字の幅", "keep"},
    {kStyle, Kind::Check, "SpaceAroundAlnum", L"日本語と英数字の間に空白を入れる（日本語と Linux）", "false"},
    {kStyle, Kind::Check, "AutoCloseBrackets", L"かっこを閉じる（「 → 「」。カーソルは間に置く）", "false"},

    {kNotation, Kind::Text, "Notation", L"先に出す表記（例: ください, できる, 子ども）", ""},

    {kView, Kind::Number, "CandidateFontSize", L"文字の大きさ（ポイント）", "12", kMinCandidatePoints,
     kMaxCandidatePoints},
    {kView, Kind::Font, "CandidateFont", L"フォント", "Yu Gothic UI"},
    {kView, Kind::ColorScheme, "ColorScheme", L"配色", "system"},
    {kView, Kind::Color, "ColorBackground", L"背景", ""},
    {kView, Kind::Color, "ColorText", L"文字", ""},
    {kView, Kind::Color, "ColorSelected", L"選んでいる候補の背景", ""},
    {kView, Kind::Color, "ColorSelectedText", L"選んでいる候補の文字", ""},
    {kView, Kind::Color, "ColorComment", L"番号と注釈", ""},
    {kView, Kind::Color, "ColorBorder", L"枠", ""},

    {kWords, Kind::Check, "SuggestWords", L"続けて 3 回打った 2 語を、1 つの語として登録するか尋ねる", "false"},
    {kWords, Kind::Text, "AppDictionaries", L"特定のアプリだけで使う辞書（例: Code.exe = programming; WINWORD.EXE = 医療, 法律）", ""},

    {kLearning, Kind::Check, "EnableLearning", L"選んだ候補を学習する", "true"},
    {kLearning, Kind::Text, "SyncFolder", L"学習とユーザー辞書をほかの端末と共有するフォルダー（Syncthing などで同期しているもの。空なら共有しない）", ""},
    {kLearning, Kind::Text, "NoLearningApps", L"学習しないアプリ（例: KeePassXC.exe）", ""},

    {kAssistant, Kind::Text, "AssistantUrl", L"LLM のサーバー（このパソコンのもの。例: http://localhost:11434。空なら使わない）", ""},
    {kAssistant, Kind::Text, "AssistantModel", L"モデルの名前（例: qwen3.6。空ならサーバーの一覧の最初のもの）", ""},
    {kAssistant, Kind::Text, "AssistantCommands", L"自分の指示（例: 敬語 = 取引先への敬語にする; 要約 = 1 文に要約する）", ""},

    {kUsage, Kind::Check, "KeepUsage", L"入力した文字数と変換の回数を日ごとに記録する（文章は記録しない）", "false"},

    {kOther, Kind::Text, "OffApps", L"オフで始めるアプリ（例: Code.exe, WindowsTerminal.exe）", ""},
    {kOther, Kind::Text, "EscapeOffApps", L"Esc でオフにするアプリ（例: gvim.exe, WindowsTerminal.exe）", ""},
    {kOther, Kind::Text, "AppSettings", L"アプリごとの設定（例: WINWORD.EXE = LiveConversion=false, Punctuation=，．）", ""},
    {kOther, Kind::Check, "ShowMode", L"オン・オフを切り替えたとき、カーソルのそばに あ か A を少しの間だけ表示する", "true"},
    {kOther, Kind::Check, "CheckForUpdates", L"新しいリリースを確認して知らせる（1 時間に 1 回、GitHub に問い合わせる）", "true"},
    {kOther, Kind::Check, "DiscordPresence", L"Discord のプロフィールに Aster を使っていることを表示する", "false"},
    {kOther, Kind::Check, "DiscordAlways", L"入力していないときも Discord に表示する", "false"},
    {kOther, Kind::Text, "DiscordClientId", L"Discord の Application ID（空なら Aster のもの）", ""},
};
constexpr int kFieldCount = static_cast<int>(std::size(kFields));

// In the order of the list (and of ColorScheme).
constexpr const char *kSchemes[] = {"system", "light", "dark"};
constexpr const wchar_t *kSchemeNames[] = {L"Windows に合わせる", L"ライト", L"ダーク"};

// In the order of the list (、。 first: the default).
constexpr const char *kPunctuations[] = {"、。", "，．", "，。", "、．"};

// In the order of the list.
constexpr const char *kAlnumWidths[] = {"keep", "half", "full"};
constexpr const char *kFuriganaStyles[] = {"paren", "html", "aozora"};
constexpr const wchar_t *kFuriganaStyleNames[] = {L"学校（がっこう）", L"<ruby>（HTML）",
                                                  L"｜学校《がっこう》"};
constexpr const wchar_t *kAlnumWidthNames[] = {L"変えない", L"半角にそろえる", L"全角にそろえる"};

constexpr const wchar_t *kRomajiStandard = L"標準";
constexpr const wchar_t *kRomajiAzik = L"AZIK";
constexpr const wchar_t *kRomajiOwn = L"自分の表"; // (kOwnRomajiTable)

constexpr const wchar_t *kNoRomaji = L"ローマ字表のファイルを読み込めません。";

constexpr const wchar_t *kNoChords =
    L"同時押しの表のファイルを読み込めないか、使える組が 1 つもありません。";

struct KeyRow {
    std::string key; // in config.ini
    std::string fallback;
    std::wstring label;
    std::string value; // "" : the default
    bool hotkey = false; // turns the input method on or off
};

std::wstring windowText(HWND hwnd) {
    std::wstring text(static_cast<size_t>(GetWindowTextLengthW(hwnd)) + 1, L'\0');
    text.resize(static_cast<size_t>(
        GetWindowTextW(hwnd, text.data(), static_cast<int>(text.size()))));
    return text;
}

std::string trimmed(const std::wstring &text) {
    const auto begin = text.find_first_not_of(L" \t\r\n　");
    if (begin == std::wstring::npos) {
        return {};
    }
    std::string out = narrow(text.substr(begin, text.find_last_not_of(L" \t\r\n　") - begin + 1));
    std::replace_if(out.begin(), out.end(), [](char c) { return c == '\r' || c == '\n'; }, ' ');
    return out;
}

// Tells the running server (none running: there is nothing to tell).
bool tellServer(protocol::Type type) {
    const HANDLE pipe = connectToServer(1000);
    if (!pipe) {
        return false;
    }
    PipeConnection connection(pipe);
    protocol::Message message;
    message.type = type;
    return connection.send(message);
}

// The window of one word, modal.
class WordWindow {
public:
    // False: cancelled.
    static bool ask(HWND owner, HFONT font, int dpi, UserWord &word, bool add) {
        WordWindow w(font, dpi, word);
        return w.run(owner, add);
    }

private:
    WordWindow(HFONT font, int dpi, UserWord &word) : font_(font), dpi_(dpi), word_(word) {}

    int px(int n) const { return MulDiv(n, dpi_, 96); }

    HWND control(const wchar_t *type, const std::wstring &text, DWORD style, int x, int y, int w,
                 int h, int id) {
        const bool edit = lstrcmpW(type, L"EDIT") == 0;
        HWND hwnd = CreateWindowExW(edit ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                    WS_CHILD | WS_VISIBLE | style, px(x), px(y), px(w), px(h),
                                    hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        return hwnd;
    }

    bool run(HWND owner, bool add) {
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = GetModuleHandleW(nullptr);
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kWordClass;
        RegisterClassExW(&wc);
        RECT rc{0, 0, px(380), px(190)};
        constexpr DWORD style = WS_POPUP | WS_CAPTION | WS_SYSMENU;
        AdjustWindowRectEx(&rc, style, FALSE, WS_EX_DLGMODALFRAME);
        RECT over{};
        if (owner) {
            GetWindowRect(owner, &over);
        } else { // the middle of the screen
            SystemParametersInfoW(SPI_GETWORKAREA, 0, &over, 0);
            over.left += (over.right - over.left - (rc.right - rc.left)) / 2 - px(60);
            over.top += (over.bottom - over.top - (rc.bottom - rc.top)) / 2 - px(90);
        }
        hwnd_ = CreateWindowExW(WS_EX_DLGMODALFRAME, kWordClass,
                                add ? L"単語の追加" : L"単語の編集", style, over.left + px(60),
                                over.top + px(90), rc.right - rc.left, rc.bottom - rc.top, owner,
                                nullptr, wc.hInstance, this);
        if (!hwnd_) {
            return false;
        }
        control(L"STATIC", L"読み(&R)", 0, 12, 16, 70, 20, -1);
        HWND reading = control(L"EDIT", widen(word_.reading), WS_TABSTOP | ES_AUTOHSCROLL, 90, 12,
                               276, 24, kIdReading);
        control(L"STATIC", L"語(&W)", 0, 12, 48, 70, 20, -1);
        control(L"EDIT", widen(word_.text), WS_TABSTOP | ES_AUTOHSCROLL, 90, 44, 276, 24, kIdText);
        control(L"STATIC", L"品詞(&P)", 0, 12, 80, 70, 20, -1);
        HWND pos = control(L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST | WS_VSCROLL, 90, 76,
                           276, 300, kIdPos);
        std::vector<std::wstring> names;
        for (const auto &name : userWordPos()) {
            names.push_back(widen(name));
        }
        const std::wstring current = word_.pos.empty() ? L"名詞" : widen(word_.pos);
        if (std::find(names.begin(), names.end(), current) == names.end()) {
            names.push_back(current);
        }
        for (const auto &name : names) {
            SendMessageW(pos, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name.c_str()));
        }
        SendMessageW(pos, CB_SETCURSEL,
                     static_cast<WPARAM>(std::find(names.begin(), names.end(), current) -
                                         names.begin()),
                     0);
        control(L"STATIC", L"コメント(&C)", 0, 12, 112, 76, 20, -1);
        control(L"EDIT", widen(word_.comment), WS_TABSTOP | ES_AUTOHSCROLL, 90, 108, 276, 24,
                kIdComment);
        control(L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, 182, 150, 88, 28, IDOK);
        control(L"BUTTON", L"キャンセル", WS_TABSTOP, 278, 150, 88, 28, IDCANCEL);

        if (owner) {
            EnableWindow(owner, FALSE);
        }
        ShowWindow(hwnd_, SW_SHOW);
        SetForegroundWindow(hwnd_);
        SetFocus(reading);
        MSG msg;
        while (!done_) {
            const BOOL got = GetMessageW(&msg, nullptr, 0, 0);
            if (got <= 0) {
                PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            if (!IsDialogMessageW(hwnd_, &msg)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
        }
        if (owner) {
            EnableWindow(owner, TRUE);
        }
        DestroyWindow(hwnd_);
        if (owner) {
            SetForegroundWindow(owner);
        }
        return accepted_;
    }

    void accept() {
        const std::string reading =
            normalizeUserReading(trimmed(windowText(GetDlgItem(hwnd_, kIdReading))));
        // (Spaces around the word are a part of it.)
        std::string text = narrow(windowText(GetDlgItem(hwnd_, kIdText)));
        std::replace_if(text.begin(), text.end(),
                        [](char c) { return c == '\t' || c == '\r' || c == '\n'; }, ' ');
        text = isBlankText(text) ? std::string() : text;
        if (reading.empty() || text.empty() || reading[0] == '!' || reading[0] == '#') {
            MessageBoxW(hwnd_, L"読みと語を入力してください。", L"Aster の設定",
                        MB_OK | MB_ICONINFORMATION);
            return;
        }
        word_ = {reading, text, narrow(windowText(GetDlgItem(hwnd_, kIdPos))),
                 trimmed(windowText(GetDlgItem(hwnd_, kIdComment)))};
        accepted_ = done_ = true;
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            SetWindowLongPtrW(hwnd, GWLP_USERDATA,
                              reinterpret_cast<LONG_PTR>(
                                  reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams));
        }
        auto *self = reinterpret_cast<WordWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self && message == WM_COMMAND && LOWORD(wParam) == IDOK) {
            self->accept();
            return 0;
        }
        if (self && (message == WM_CLOSE ||
                     (message == WM_COMMAND && LOWORD(wParam) == IDCANCEL))) {
            self->done_ = true;
            return 0;
        }
        return DefWindowProcW(hwnd, message, wParam, lParam);
    }

    HFONT font_;
    int dpi_;
    UserWord &word_;
    HWND hwnd_ = nullptr;
    bool done_ = false;
    bool accepted_ = false;
};

int screenDpi() {
    HDC screen = GetDC(nullptr);
    const int dpi = GetDeviceCaps(screen, LOGPIXELSY);
    ReleaseDC(nullptr, screen);
    return dpi;
}

// (`large`: for a number that is to be seen first.)
HFONT messageFont(bool large = false) {
    NONCLIENTMETRICSW metrics{};
    metrics.cbSize = sizeof(metrics);
    SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(metrics), &metrics, 0);
    if (large) {
        metrics.lfMessageFont.lfHeight = metrics.lfMessageFont.lfHeight * 8 / 5;
        metrics.lfMessageFont.lfWeight = FW_SEMIBOLD;
    }
    return CreateFontIndirectW(&metrics.lfMessageFont);
}

// Puts `now` in the place of `old` in the user's dictionary (adds it when that
// is not there), and tells what went wrong. False: nothing was changed.
bool changeWord(HWND owner, const UserWord &old, const UserWord &now) {
    const std::string path = narrow(userDictionaryPath());
    UserDictionary dictionary;
    dictionary.load(path);
    if ((now.reading != old.reading || now.text != old.text) &&
        dictionary.contains(now.reading, now.text)) {
        MessageBoxW(owner, L"同じ読みと語がもう登録されています。", L"Aster の設定",
                    MB_OK | MB_ICONINFORMATION);
        return false;
    }
    if (dictionary.contains(old.reading, old.text) ? !replaceUserWord(path, old, now)
                                                   : addUserWords(path, {now}) < 0) {
        MessageBoxW(owner, (L"辞書を保存できません。\n" + userDictionaryPath()).c_str(),
                    L"Aster の設定", MB_OK | MB_ICONERROR);
        return false;
    }
    return true;
}

class SettingsWindow {
public:
    bool create() {
        dpi_ = screenDpi();
        font_ = messageFont();
        largeFont_ = messageFont(true);

        const HINSTANCE instance = GetModuleHandleW(nullptr);
        WNDCLASSEXW wc{sizeof(wc)};
        wc.lpfnWndProc = proc;
        wc.hInstance = instance;
        wc.hIcon = LoadIconW(instance, MAKEINTRESOURCEW(IDI_ASTER));
        wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
        wc.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
        wc.lpszClassName = kSettingsClass;
        RegisterClassExW(&wc);
        RECT rc{0, 0, px(kWidth), px(kHeight)};
        constexpr DWORD style = WS_OVERLAPPED | WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX;
        AdjustWindowRect(&rc, style, FALSE);
        hwnd_ = CreateWindowExW(WS_EX_CONTROLPARENT, kSettingsClass, L"Aster の設定", style,
                                CW_USEDEFAULT, CW_USEDEFAULT, rc.right - rc.left,
                                rc.bottom - rc.top, nullptr, nullptr, instance, this);
        if (!hwnd_) {
            return false;
        }
        createControls();
        load();
        loadWords();
        loadBlocked();
        showHistory();
        showPage(0);
        ShowWindow(hwnd_, SW_SHOWDEFAULT);
        return true;
    }

    ~SettingsWindow() {
        DeleteObject(font_);
        DeleteObject(largeFont_);
    }

    HWND hwnd() const { return hwnd_; }

private:
    static constexpr UINT_PTR kGpuTimer = 1;
    static constexpr UINT kShowPreview = WM_APP + 1, kGoToFound = WM_APP + 2,
                          kShowChords = WM_APP + 3;
    static constexpr int kWidth = 822;
    static constexpr int kHeight = 640;
    static constexpr int kPagesWidth = 170;
    static constexpr int kLeft = 214;
    static constexpr int kTop = 20;
    static constexpr int kInner = 584;

    int px(int n) const { return MulDiv(n, dpi_, 96); }

    HWND add(int page, const wchar_t *type, const std::wstring &text, DWORD style, int x, int y,
             int w, int h, int id) {
        const bool sunken = lstrcmpW(type, L"EDIT") == 0 || lstrcmpW(type, WC_LISTVIEWW) == 0;
        HWND hwnd = CreateWindowExW(sunken ? WS_EX_CLIENTEDGE : 0, type, text.c_str(),
                                    WS_CHILD | style | (page < 0 ? WS_VISIBLE : 0), px(x), px(y),
                                    px(w), px(h), hwnd_,
                                    reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)),
                                    GetModuleHandleW(nullptr), nullptr);
        SendMessageW(hwnd, WM_SETFONT, reinterpret_cast<WPARAM>(font_), TRUE);
        if (page >= 0) {
            pages_[page].push_back(hwnd);
        }
        return hwnd;
    }

    HWND item(int id) const { return GetDlgItem(hwnd_, id); }

    void addColumns(HWND list, const std::vector<std::pair<const wchar_t *, int>> &columns) {
        SendMessageW(list, LVM_SETEXTENDEDLISTVIEWSTYLE, 0, LVS_EX_FULLROWSELECT);
        for (size_t i = 0; i < columns.size(); ++i) {
            LVCOLUMNW column{};
            column.mask = LVCF_TEXT | LVCF_WIDTH | LVCF_SUBITEM;
            column.pszText = const_cast<wchar_t *>(columns[i].first);
            column.cx = px(columns[i].second);
            column.iSubItem = static_cast<int>(i);
            SendMessageW(list, LVM_INSERTCOLUMNW, i, reinterpret_cast<LPARAM>(&column));
        }
    }

    static void setCell(HWND list, int row, int column, const std::wstring &text) {
        LVITEMW cell{};
        cell.iSubItem = column;
        cell.pszText = const_cast<wchar_t *>(text.c_str());
        SendMessageW(list, LVM_SETITEMTEXTW, static_cast<WPARAM>(row),
                     reinterpret_cast<LPARAM>(&cell));
    }

    static void addRow(HWND list, int row, const std::vector<std::wstring> &cells) {
        LVITEMW first{};
        first.mask = LVIF_TEXT;
        first.iItem = row;
        first.pszText = const_cast<wchar_t *>(cells[0].c_str());
        SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&first));
        for (size_t i = 1; i < cells.size(); ++i) {
            setCell(list, row, static_cast<int>(i), cells[i]);
        }
    }

    static std::vector<int> selectedRows(HWND list) {
        std::vector<int> rows;
        for (LRESULT row = -1;
             (row = SendMessageW(list, LVM_GETNEXTITEM, static_cast<WPARAM>(row),
                                 MAKELPARAM(LVNI_SELECTED, 0))) >= 0;) {
            rows.push_back(static_cast<int>(row));
        }
        return rows;
    }

    // (Asked at every change of the selection, which may be of all rows.)
    static LRESULT selectedCount(HWND list) {
        return SendMessageW(list, LVM_GETSELECTEDCOUNT, 0, 0);
    }

    static void selectRow(HWND list, int row) {
        LVITEMW state{};
        state.stateMask = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(-1),
                     reinterpret_cast<LPARAM>(&state));
        state.state = LVIS_SELECTED | LVIS_FOCUSED;
        SendMessageW(list, LVM_SETITEMSTATE, static_cast<WPARAM>(row),
                     reinterpret_cast<LPARAM>(&state));
        SendMessageW(list, LVM_ENSUREVISIBLE, static_cast<WPARAM>(row), FALSE);
    }

    void createControls() {
        // (The tab order is that of creation.)
        HWND search = add(-1, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, 16, kTop, kPagesWidth, 24,
                          kIdSearch);
        SendMessageW(search, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"設定を検索"));
        HWND list = add(-1, L"LISTBOX", L"",
                        WS_TABSTOP | LBS_NOTIFY | LBS_NOINTEGRALHEIGHT | LBS_OWNERDRAWFIXED |
                            LBS_HASSTRINGS,
                        16, kTop + 36, kPagesWidth, kHeight - 52 - (kTop + 36), kIdPages);
        SendMessageW(list, LB_SETITEMHEIGHT, 0, px(30));
        for (const wchar_t *name : kPageNames) {
            SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
        }
        HWND found = add(kFound, WC_LISTVIEWW, L"",
                         WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                             LVS_NOSORTHEADER,
                         kLeft, kTop, kInner, kHeight - 90 - kTop, kIdFound);
        addColumns(found, {{L"設定", 430}, {L"ページ", 130}});
        SendMessageW(found, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT);
        add(kFound, L"STATIC", L"", 0, kLeft, kHeight - 82, kInner, 20, kIdFoundStatus);

        int y[kPageCount];
        std::fill(std::begin(y), std::end(y), kTop);
        y[kWords] = kTop + 312; // (below the words)
        int colors = 0;
        for (int i = 0; i < kFieldCount; ++i) {
            const Field &field = kFields[i];
            int &top = y[field.page];
            const int id = kIdFirstField + i;
            const int label = kIdFirstLabel + i;
            switch (field.kind) {
            case Kind::Check:
                add(field.page, L"BUTTON", field.label, WS_TABSTOP | BS_AUTOCHECKBOX, kLeft, top,
                    kInner, 24, id);
                top += 28;
                break;
            case Kind::Number:
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 270, 24, label);
                add(field.page, L"EDIT", L"", WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL,
                    kLeft + 280, top, 60, 24, id);
                top += 30;
                break;
            case Kind::Short:
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 270, 24, label);
                add(field.page, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft + 280, top, 140,
                    24, id);
                top += 30;
                break;
            case Kind::Text:
                add(field.page, L"STATIC", field.label, 0, kLeft, top + 6, kInner, 20, label);
                add(field.page, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft, top + 28, kInner,
                    24, id);
                top += 62;
                break;
            case Kind::KanaInput: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 90, 24, label);
                HWND combo = add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                 kLeft + 100, top, 240, 120, id);
                for (const wchar_t *name : {L"ローマ字入力", L"かな入力（JIS 配列）"}) {
                    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
                }
                top += 32;
                break;
            }
            case Kind::RomajiTable: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 90, 24, label);
                add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWN | CBS_AUTOHSCROLL,
                    kLeft + 100, top, 256, 120, id);
                add(field.page, L"BUTTON", L"編集...", WS_TABSTOP, kLeft + 366, top - 1, 100, 26,
                    kIdEditRomaji);
                add(field.page, L"BUTTON", L"ファイル...", WS_TABSTOP, kLeft + 474, top - 1, 110,
                    26, kIdBrowseRomaji);
                top += 34;
                break;
            }
            case Kind::ChordTable: { // (goes with the check box above)
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft + 20, top, 110, 24,
                    label);
                add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 130, top,
                    226, 120, id);
                add(field.page, L"BUTTON", L"自分の表を開く...", WS_TABSTOP, kLeft + 366, top - 1,
                    150, 26, kIdEditChords);
                add(field.page, L"STATIC", L"", 0, kLeft + 130, top + 30, kInner - 130, 38,
                    kIdChordStatus);
                top += 70;
                break;
            }
            case Kind::Font: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 190, 24, label);
                HWND combo = add(field.page, L"COMBOBOX", L"",
                                 WS_TABSTOP | WS_VSCROLL | CBS_DROPDOWN | CBS_SORT | CBS_AUTOHSCROLL,
                                 kLeft + 280, top, 280, 300, id);
                listFonts(combo);
                top += 34;
                break;
            }
            case Kind::ColorScheme: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 190, 24, label);
                HWND combo = add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                 kLeft + 200, top, 200, 120, id);
                for (const wchar_t *name : kSchemeNames) {
                    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
                }
                top += 34;
                break;
            }
            case Kind::Punctuation: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 90, 24, label);
                HWND combo = add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                 kLeft + 100, top, 120, 160, id);
                for (const char *name : kPunctuations) {
                    SendMessageW(combo, CB_ADDSTRING, 0,
                                 reinterpret_cast<LPARAM>(widen(name).c_str()));
                }
                top += 32;
                break;
            }
            case Kind::AlnumWidth: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 130, 24, label);
                HWND combo = add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                 kLeft + 140, top, 160, 160, id);
                for (const wchar_t *name : kAlnumWidthNames) {
                    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
                }
                top += 32;
                break;
            }
            case Kind::FuriganaStyle: {
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, kLeft, top, 130, 24, label);
                HWND combo = add(field.page, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST,
                                 kLeft + 140, top, 160, 160, id);
                for (const wchar_t *name : kFuriganaStyleNames) {
                    SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
                }
                top += 32;
                break;
            }
            case Kind::Color:
            { // two in a line
                const int left = kLeft + (colors % 2) * 296;
                add(field.page, L"STATIC", field.label, SS_CENTERIMAGE, left, top, 140, 24, label);
                add(field.page, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, left + 142, top, 72, 24,
                    id);
                add(field.page, L"BUTTON", L"選択...", WS_TABSTOP | BS_OWNERDRAW, left + 220,
                    top - 1, 64, 26, kIdFirstColorButton + i);
                top += colors++ % 2 * 32;
                break;
            }
            }
        }

        // (Below the last of them.)
        add(kConversion, L"STATIC", L"", 0, kLeft + 20, y[kConversion] + 2, kInner - 20, 40, kIdGpuStatus);

        // Spellings.
        HWND spellings = add(kNotation, WC_LISTVIEWW, L"",
                             WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                                 LVS_NOSORTHEADER,
                             kLeft, y[kNotation] + 10, kInner, 320, kIdNotationList);
        addColumns(spellings, {{L"選べる表記", 330}, {L"先に出す表記", 225}});
        add(kNotation, L"STATIC", L"選んだ語で先に出す表記", SS_CENTERIMAGE, kLeft,
            y[kNotation] + 342, 190, 24, -1);
        add(kNotation, L"COMBOBOX", L"", WS_TABSTOP | CBS_DROPDOWNLIST, kLeft + 200,
            y[kNotation] + 342, 200, 160, kIdNotationForm);
        add(kNotation, L"STATIC",
            L"文の途中の語にも効きます。元の表記は次の候補に残り、自分で選んで学習した候補が優先します。",
            0, kLeft, y[kNotation] + 378, kInner, 40, -1);
        notation_.load(narrow(notationPath()));
        for (size_t i = 0; i < notation_.groups().size(); ++i) {
            std::wstring forms;
            for (const auto &form : notation_.groups()[i].forms) {
                forms += (forms.empty() ? L"" : L" / ") + widen(form.name);
            }
            addRow(spellings, static_cast<int>(i), {forms, L""});
        }

        // The language model.
        add(kAssistant, L"STATIC",
            L"ollama や llama-server などで、このパソコンで動かしている LLM を使います。文章を選択して "
            L"Alt+; を押し、「LLM で書き換える」を選ぶと、誤字を直す・丁寧にする・短くする・英語にする・"
            L"自分の指示から選べます。書き換えた文を見て、Enter で置き換えます。\n\n"
            L"送るのは、選択した文章と指示だけです。ほかのパソコンには送りません。",
            0, kLeft, y[kAssistant] + 10, kInner, 100, -1);

        // Colors.
        add(kView, L"STATIC",
            L"#RRGGBB の形で書くか、ボタンで選びます。空の色は、配色に合わせて決まります。", 0,
            kLeft, y[kView] + 6, kInner, 20, -1);
        add(kView, L"BUTTON", L"色をすべて既定に戻す", WS_TABSTOP, kLeft, y[kView] + 34, 180, 28,
            kIdColorReset);
        add(kView, L"STATIC", L"見本", 0, kLeft, y[kView] + 74, kInner, 20, -1);
        add(kView, L"STATIC", L"", SS_OWNERDRAW, kLeft, y[kView] + 96, kInner,
            kHeight - 56 - (y[kView] + 96), kIdColorPreview);

        // Keys.
        HWND keys = add(kKeys, WC_LISTVIEWW, L"",
                        WS_TABSTOP | LVS_REPORT | LVS_SINGLESEL | LVS_SHOWSELALWAYS |
                            LVS_NOSORTHEADER,
                        kLeft, kTop, kInner, 430, kIdKeyList);
        addColumns(keys, {{L"操作", 280}, {L"キー", 270}});
        SendMessageW(keys, LVM_SETEXTENDEDLISTVIEWSTYLE, 0,
                     LVS_EX_FULLROWSELECT | LVS_EX_LABELTIP); // (some are longer than that)
        add(kKeys, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft, kTop + 442, 340, 24, kIdKeyEdit);
        add(kKeys, L"BUTTON", L"割り当てる", WS_TABSTOP, kLeft + 350, kTop + 441, 110, 26, kIdKeySet);
        add(kKeys, L"BUTTON", L"既定に戻す", WS_TABSTOP, kLeft + 470, kTop + 441, 110, 26,
            kIdKeyDefault);
        add(kKeys, L"STATIC",
            L"操作を選び、キーを空白で区切って書きます（例: space Control+j F7）。none でキーなしにします。",
            0, kLeft, kTop + 476, kInner, 40, -1);

        // The user's words.
        HWND words = add(kWords, WC_LISTVIEWW, L"",
                         WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kLeft,
                         kTop, kInner, 236, kIdWordList);
        addColumns(words, {{L"読み", 150}, {L"語", 180}, {L"品詞", 90}, {L"コメント", 135}});
        add(kWords, L"BUTTON", L"追加...", WS_TABSTOP, kLeft, kTop + 246, 100, 28, kIdWordAdd);
        add(kWords, L"BUTTON", L"編集...", WS_TABSTOP, kLeft + 108, kTop + 246, 100, 28, kIdWordEdit);
        add(kWords, L"BUTTON", L"削除", WS_TABSTOP, kLeft + 216, kTop + 246, 100, 28, kIdWordRemove);
        add(kWords, L"BUTTON", L"ファイルから取り込む...", WS_TABSTOP, kLeft + 404, kTop + 246, 180,
            28, kIdWordImport);
        add(kWords, L"STATIC", L"", 0, kLeft, kTop + 282, kInner, 20, kIdWordStatus);
        // Those for a purpose.
        add(kWords, L"BUTTON", L"用途別の辞書のフォルダーを開く", WS_TABSTOP, kLeft, y[kWords], 240,
            28, kIdOpenDictionaries);
        add(kWords, L"STATIC", L"1 つのファイルが 1 つの辞書です。上に書かない辞書は、いつも使います。",
            0, kLeft + 250, y[kWords], kInner - 250, 34, -1);
        // The candidates not to show.
        add(kBlocked, L"STATIC", L"候補に出さない語（変換中に Ctrl+Shift+Delete で加えます）", 0,
            kLeft, kTop, kInner, 20, -1);
        HWND blocked = add(kBlocked, WC_LISTVIEWW, L"",
                           WS_TABSTOP | LVS_REPORT | LVS_SHOWSELALWAYS | LVS_NOSORTHEADER, kLeft,
                           kTop + 28, kInner, 450, kIdBlockedList);
        addColumns(blocked, {{L"読み", 200}, {L"語", 355}});
        add(kBlocked, L"BUTTON", L"出すようにする", WS_TABSTOP, kLeft, kTop + 490, 140, 28,
            kIdBlockedRemove);
        add(kBlocked, L"STATIC", L"", SS_CENTERIMAGE, kLeft + 152, kTop + 490, kInner - 152, 28,
            kIdBlockedStatus);

        // Learning.
        add(kLearning, L"STATIC", L"", 0, kLeft, y[kLearning] + 14, kInner, 20, kIdHistoryStatus);
        add(kLearning, L"BUTTON", L"学習をすべて消去...", WS_TABSTOP, kLeft, y[kLearning] + 40, 180,
            28, kIdClearHistory);
        add(kLearning, L"BUTTON", L"文章から学ぶ(&T)...", WS_TABSTOP, kLeft + 190,
            y[kLearning] + 40, 200, 28, kIdLearnFrom);
        add(kLearning, L"STATIC", L"", 0, kLeft, y[kLearning] + 84, kInner, 40, kIdStatsSummary);
        add(kLearning, L"STATIC", L"探す(&S)", SS_CENTERIMAGE, kLeft, y[kLearning] + 130, 60, 24,
            -1);
        add(kLearning, L"EDIT", L"", WS_TABSTOP | ES_AUTOHSCROLL, kLeft + 64, y[kLearning] + 130,
            240, 24, kIdHistorySearch);
        add(kLearning, L"BUTTON", L"選んだ候補の学習を削除", WS_TABSTOP, kLeft + kInner - 220,
            y[kLearning] + 128, 220, 28, kIdHistoryRemove);
        HWND stats = add(kLearning, WC_LISTVIEWW, L"",
                         WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS, kLeft,
                         y[kLearning] + 162, kInner, kHeight - 72 - (y[kLearning] + 162), kIdStatsList);
        addColumns(stats, {{L"語", 240}, {L"読み", 240}, {L"回数", 75}});

        // How much was written.
        const int usage = y[kUsage] + 8;
        for (const auto &[left, title, number, conversions] :
             {std::tuple(0, L"今日", kIdUsageToday, kIdUsageTodayConversions),
              std::tuple(200, L"この 30 日", kIdUsageTotal, kIdUsageTotalConversions)}) {
            add(kUsage, L"STATIC", title, 0, kLeft + left, usage, 190, 20, -1);
            SendMessageW(add(kUsage, L"STATIC", L"", 0, kLeft + left, usage + 20, 190, 30, number),
                         WM_SETFONT, reinterpret_cast<WPARAM>(largeFont_), TRUE);
            add(kUsage, L"STATIC", L"", 0, kLeft + left, usage + 50, 190, 20, conversions);
        }
        add(kUsage, L"STATIC", L"1 日に入力した文字数", 0, kLeft, usage + 82, kInner, 20, -1);
        registerUsageGraph();
        add(kUsage, kUsageGraphClass, L"1 日に入力した文字数のグラフ。数は下の表にあります", 0, kLeft,
            usage + 104, kInner, 200, kIdUsageGraph);
        HWND days = add(kUsage, WC_LISTVIEWW, L"",
                        WS_TABSTOP | LVS_REPORT | LVS_NOSORTHEADER | LVS_SHOWSELALWAYS, kLeft,
                        usage + 314, kInner, kHeight - 104 - (usage + 314), kIdUsageList);
        addColumns(days, {{L"日付", 220}, {L"文字数", 120}, {L"変換の回数", 120}});
        for (const WPARAM numbers : {WPARAM{1}, WPARAM{2}}) {
            LVCOLUMNW column{};
            column.mask = LVCF_FMT;
            column.fmt = LVCFMT_RIGHT;
            SendMessageW(days, LVM_SETCOLUMNW, numbers, reinterpret_cast<LPARAM>(&column));
        }
        add(kUsage, L"BUTTON", L"記録を消す...", WS_TABSTOP, kLeft, kHeight - 94, 140, 28,
            kIdUsageClear);
        add(kUsage, L"STATIC", L"数だけを、このパソコンに残します。", SS_CENTERIMAGE, kLeft + 152,
            kHeight - 94, kInner - 152, 28, -1);

        // Other.
        add(kOther, L"BUTTON", L"設定ファイルのフォルダーを開く", WS_TABSTOP, kLeft, y[kOther] + 14,
            240, 28, kIdOpenFolder);
        add(kOther, L"STATIC",
            L"バックアップ: 設定、ユーザー辞書、用途別の辞書、学習した候補、候補に出さない語、自分の表（ローマ字、同時押し）を 1 つの"
            L"ファイルにします。暗号化しません。入力した語句が入るので、人に渡さないでください。",
            0, kLeft, y[kOther] + 58, kInner, 40, -1);
        add(kOther, L"BUTTON", L"ファイルに保存...", WS_TABSTOP, kLeft, y[kOther] + 102, 180, 28,
            kIdBackup);
        add(kOther, L"BUTTON", L"ファイルから戻す...", WS_TABSTOP, kLeft + 190, y[kOther] + 102,
            180, 28, kIdRestore);
        add(kOther, L"STATIC", L"Aster " + widen(update::currentVersion()), 0, kLeft,
            y[kOther] + 146, kInner, 20, -1);

        add(-1, L"BUTTON", L"OK", WS_TABSTOP | BS_DEFPUSHBUTTON, kWidth - 304, kHeight - 40, 92, 28,
            IDOK);
        add(-1, L"BUTTON", L"キャンセル", WS_TABSTOP, kWidth - 206, kHeight - 40, 92, 28, IDCANCEL);
        add(-1, L"BUTTON", L"適用", WS_TABSTOP, kWidth - 108, kHeight - 40, 92, 28, kIdApply);
    }

    HWND fieldNamed(const char *key) const {
        for (int i = 0; i < kFieldCount; ++i) {
            if (std::string_view(kFields[i].key) == key) {
                return item(kIdFirstField + i);
            }
        }
        return nullptr;
    }

    // The list in step with the field, which is what is saved.
    void showNotation() {
        notation_.prefer(trimmed(windowText(fieldNamed("Notation"))));
        HWND list = item(kIdNotationList);
        for (size_t i = 0; i < notation_.groups().size(); ++i) {
            const auto &group = notation_.groups()[i];
            setCell(list, static_cast<int>(i), 1,
                    group.preferred ? widen(group.forms[*group.preferred].name) : L"");
        }
        showNotationForms();
    }

    // Those of the selected word.
    void showNotationForms() {
        const auto rows = selectedRows(item(kIdNotationList));
        HWND combo = item(kIdNotationForm);
        EnableWindow(combo, !rows.empty());
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        if (rows.empty()) {
            return;
        }
        const auto &group = notation_.groups()[static_cast<size_t>(rows.front())];
        SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(L"（決めない）"));
        for (const auto &form : group.forms) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(widen(form.name).c_str()));
        }
        SendMessageW(combo, CB_SETCURSEL, group.preferred ? *group.preferred + 1 : 0, 0);
    }

    void chooseNotation() {
        const auto rows = selectedRows(item(kIdNotationList));
        const LRESULT chosen = SendMessageW(item(kIdNotationForm), CB_GETCURSEL, 0, 0);
        if (rows.empty() || chosen < 0) {
            return;
        }
        const std::string names = notation_.settingWith(
            static_cast<size_t>(rows.front()),
            chosen > 0 ? std::optional<size_t>(static_cast<size_t>(chosen) - 1) : std::nullopt);
        SetWindowTextW(fieldNamed("Notation"), widen(names).c_str()); // (and showNotation)
    }

    // What the server says about the GPU.
    void showGpu() {
        std::wstring text;
        if (Settings::load().getBool("UseGpu", false)) {
            const GpuState state = readGpuState(narrow(gpuStatePath()));
            switch (state.kind) {
            case GpuState::Kind::None: text = L"次に入力を始めたときに GPU を試します。"; break;
            case GpuState::Kind::Trying: text = L"GPU を試しています..."; break;
            case GpuState::Kind::Gpu:
                text = L"GPU で動いています: " + widen(state.detail);
                break;
            case GpuState::Kind::Cpu:
                text = L"CPU で動いています。";
                if (state.detail == kGpuCrashed) {
                    text += L"GPU を使っている間に止まったためです。もう一度試すには、"
                            L"いったん無効にして適用し、有効に戻します。";
                } else if (state.detail == kGpuNotFound) {
                    text += L"Vulkan で使える GPU が見つかりません。";
                } else {
                    text += L"GPU で正しく動きませんでした。";
                }
                break;
            }
        }
        HWND label = item(kIdGpuStatus);
        if (windowText(label) != text) {
            SetWindowTextW(label, text.c_str());
            InvalidateRect(label, nullptr, TRUE);
        }
    }

    void showPage(int page) {
        if (page == kConversion) {
            showGpu();
            SetTimer(hwnd_, kGpuTimer, 1000, nullptr); // (it takes a moment)
        } else {
            KillTimer(hwnd_, kGpuTimer);
        }
        if (page == kBlocked) {
            loadBlocked(); // (blocked while the window was open)
        } else if (page == kLearning) {
            showHistory(); // (learned meanwhile)
        } else if (page == kUsage) {
            loadUsage();
        }
        if (page != kFound) {
            page_ = page;
        }
        SendMessageW(item(kIdPages), LB_SETCURSEL,
                     page == kFound ? static_cast<WPARAM>(-1) : static_cast<WPARAM>(page), 0);
        for (int i = 0; i < kPageCount; ++i) {
            for (const HWND control : pages_[i]) {
                ShowWindow(control, i == page ? SW_SHOW : SW_HIDE);
            }
        }
    }

    // Searching -----------------------------------------------------------------

    struct Place {
        std::wstring label;
        int page;
        int control;
        int row = -1; // in the list of keys
    };

    // What is in the window besides the settings.
    std::vector<Place> places() const {
        std::vector<Place> all;
        for (int i = 0; i < kFieldCount; ++i) {
            all.push_back({kFields[i].label, kFields[i].page, kIdFirstField + i});
        }
        for (const auto &[label, page, control] :
             {std::tuple<const wchar_t *, int, int>{L"ローマ字表を編集する（キーとかなの割り当て、インポート）", kInput, kIdEditRomaji},
              {L"同時に押して語を入れるキーの組を編集する（D+S → です）", kInput, kIdEditChords},
              {L"ユーザー辞書の語を追加・編集・削除する", kWords, kIdWordList},
              {L"ほかの IME の辞書をファイルから取り込む（インポート）", kWords, kIdWordImport},
              {L"用途別の辞書のフォルダーを開く", kWords, kIdOpenDictionaries},
              {L"候補に出さない語をまた出すようにする", kBlocked, kIdBlockedList},
              {L"学習をすべて消去する", kLearning, kIdClearHistory},
              {L"文章から学ぶ（自分で書いたテキストファイル）", kLearning, kIdLearnFrom},
              {L"学習した候補を探して削除する、よく選ぶ候補を見る", kLearning, kIdHistorySearch},
              {L"入力の記録を消す", kUsage, kIdUsageClear},
              {L"設定ファイルのフォルダーを開く", kOther, kIdOpenFolder},
              {L"バックアップをファイルに保存する", kOther, kIdBackup},
              {L"バックアップをファイルから戻す", kOther, kIdRestore}}) {
            all.push_back({label, page, control});
        }
        for (size_t i = 0; i < keys_.size(); ++i) {
            all.push_back({L"キー: " + keys_[i].label, kKeys, kIdKeyList, static_cast<int>(i)});
        }
        return all;
    }

    // What can be chosen in a list (かな入力), but not the fonts.
    std::string choicesOf(int id) const {
        std::string all;
        HWND control = item(id);
        wchar_t type[32] = {};
        GetClassNameW(control, type, 32);
        if (lstrcmpiW(type, L"COMBOBOX") == 0 &&
            kFields[id - kIdFirstField].kind != Kind::Font) {
            const LRESULT count = SendMessageW(control, CB_GETCOUNT, 0, 0);
            for (LRESULT i = 0; i < count; ++i) {
                std::wstring text(
                    static_cast<size_t>(std::max<LRESULT>(
                        SendMessageW(control, CB_GETLBTEXTLEN, static_cast<WPARAM>(i), 0), 0)) + 1,
                    L'\0');
                SendMessageW(control, CB_GETLBTEXT, static_cast<WPARAM>(i),
                             reinterpret_cast<LPARAM>(text.data()));
                all += " " + narrow(text.c_str());
            }
        }
        return all;
    }

    void search() {
        const std::string query = trimmed(windowText(item(kIdSearch)));
        if (query.empty()) {
            found_.clear();
            SendMessageW(item(kIdFound), LVM_DELETEALLITEMS, 0, 0);
            showPage(page_);
            return;
        }
        found_.clear();
        for (auto &place : places()) {
            std::string text = narrow(place.label);
            if (place.control >= kIdFirstField) { // by its name in config.ini too
                text += std::string(" ") + kFields[place.control - kIdFirstField].key;
                text += choicesOf(place.control);
            } else if (place.row >= 0) {
                text += " " + keys_[static_cast<size_t>(place.row)].key;
            }
            if (findsSetting(text + " " + narrow(kPageNames[place.page]), query)) {
                found_.push_back(std::move(place));
            }
        }
        HWND list = item(kIdFound);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < found_.size(); ++i) {
            addRow(list, static_cast<int>(i), {found_[i].label, kPageNames[found_[i].page]});
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        if (!found_.empty()) {
            selectRow(list, 0);
        }
        SetWindowTextW(item(kIdFoundStatus), found_.empty()
                                                 ? L"見つかりません。"
                                                 : L"選ぶと、その設定に移ります。");
        showPage(kFound);
    }

    // Goes to what was chosen among the found ones.
    void goToFound() {
        const auto rows = selectedRows(item(kIdFound));
        if (rows.empty() || static_cast<size_t>(rows.front()) >= found_.size()) {
            return;
        }
        const Place place = found_[static_cast<size_t>(rows.front())];
        showPage(place.page);
        if (place.row >= 0) {
            selectRow(item(kIdKeyList), place.row);
        }
        SetFocus(item(place.control));
    }

    bool searching() const { return IsWindowVisible(item(kIdFound)); }

    // Settings ----------------------------------------------------------------

    void load() {
        const Settings settings = Settings::load();
        for (int i = 0; i < kFieldCount; ++i) {
            const Field &field = kFields[i];
            HWND control = item(kIdFirstField + i);
            switch (field.kind) {
            case Kind::Check:
                SendMessageW(control, BM_SETCHECK,
                             settings.getBool(field.key, std::string(field.fallback) == "true")
                                 ? BST_CHECKED : BST_UNCHECKED, 0);
                break;
            case Kind::KanaInput:
                SendMessageW(control, CB_SETCURSEL, settings.getBool(field.key, false) ? 1 : 0, 0);
                break;
            case Kind::Number:
                SetWindowTextW(control,
                               std::to_wstring(settings.getInt(field.key, std::atoi(field.fallback),
                                                               field.min, field.max)).c_str());
                break;
            case Kind::Text:
            case Kind::Short:
            case Kind::Color:
                SetWindowTextW(control, widen(settings.get(field.key, field.fallback)).c_str());
                break;
            case Kind::Font:
                SetWindowTextW(control, widen(settings.get(field.key, field.fallback)).c_str());
                break;
            case Kind::ColorScheme:
                SendMessageW(control, CB_SETCURSEL,
                             static_cast<WPARAM>(ColorSettings::read([&](const char *key) {
                                                     return settings.get(key);
                                                 }).scheme),
                             0);
                break;
            case Kind::AlnumWidth: {
                const std::string now = settings.get(field.key, field.fallback);
                const auto it = std::find_if(std::begin(kAlnumWidths), std::end(kAlnumWidths),
                                             [&](const char *name) { return now == name; });
                SendMessageW(control, CB_SETCURSEL,
                             it == std::end(kAlnumWidths)
                                 ? 0
                                 : static_cast<WPARAM>(it - std::begin(kAlnumWidths)),
                             0);
                break;
            }
            case Kind::FuriganaStyle: {
                const std::string now = settings.get(field.key, field.fallback);
                const auto it = std::find_if(std::begin(kFuriganaStyles), std::end(kFuriganaStyles),
                                             [&](const char *name) { return now == name; });
                SendMessageW(control, CB_SETCURSEL,
                             it == std::end(kFuriganaStyles)
                                 ? 0
                                 : static_cast<WPARAM>(it - std::begin(kFuriganaStyles)),
                             0);
                break;
            }
            case Kind::Punctuation: {
                const std::string now = settings.get(field.key, field.fallback);
                const auto it = std::find_if(std::begin(kPunctuations), std::end(kPunctuations),
                                             [&](const char *name) { return now == name; });
                SendMessageW(control, CB_SETCURSEL,
                             it == std::end(kPunctuations)
                                 ? 0
                                 : static_cast<WPARAM>(it - std::begin(kPunctuations)),
                             0);
                break;
            }
            case Kind::RomajiTable: {
                listRomaji();
                showRomaji(settings.get(field.key));
                break;
            }
            case Kind::ChordTable: listChords(settings.get(field.key)); break;
            }
            loaded_[i] = value(i);
        }

        keys_.clear();
        auto addKey = [&](const char *key, const char *fallback, const std::wstring &label, bool hotkey) {
            keys_.push_back({key, fallback, label, settings.get(key), hotkey});
            loadedKeys_[key] = keys_.back().value;
        };
        addKey("KeyToggle", "Zenkaku_Hankaku Alt+grave", L"Aster のオン / オフ", true);
        addKey("KeyOn", "Ime_On", L"Aster をオンにする", true);
        addKey("KeyOff", "Ime_Off", L"Aster をオフにする", true);
        for (const auto &action : keyActions()) {
            addKey((std::string("Key") + action.name).c_str(), action.defaults,
                   widen(action.description), false);
        }
        HWND list = item(kIdKeyList);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < keys_.size(); ++i) {
            addRow(list, static_cast<int>(i), {keys_[i].label, shownKeys(keys_[i])});
        }
        selectRow(list, 0);
    }

    static std::wstring shownKeys(const KeyRow &row) {
        const std::string &keys = row.value.empty() ? row.fallback : row.value;
        return keys.empty() || keys == "none" ? L"（なし）" : widen(keys);
    }

    // What is set in the window, as config.ini has it ("": the default).
    std::string value(int i) const {
        const Field &field = kFields[i];
        HWND control = item(kIdFirstField + i);
        std::string now;
        switch (field.kind) {
        case Kind::Check:
            now = SendMessageW(control, BM_GETCHECK, 0, 0) == BST_CHECKED ? "true" : "false";
            break;
        case Kind::KanaInput:
            now = SendMessageW(control, CB_GETCURSEL, 0, 0) == 1 ? "true" : "false";
            break;
        case Kind::RomajiTable:
            now = trimmed(windowText(control));
            if (now == narrow(kRomajiStandard)) {
                now.clear();
            } else if (now == narrow(kRomajiAzik)) {
                now = "azik";
            } else if (now == narrow(kRomajiOwn)) {
                now = kOwnRomajiTable;
            }
            break;
        case Kind::ChordTable: {
            const LRESULT chosen = SendMessageW(control, CB_GETCURSEL, 0, 0);
            now = chosen >= 0 && chosen < static_cast<LRESULT>(chordNames_.size())
                      ? chordNames_[static_cast<size_t>(chosen)]
                      : std::string();
            break;
        }
        case Kind::AlnumWidth:
            now = kAlnumWidths[std::clamp<LRESULT>(SendMessageW(control, CB_GETCURSEL, 0, 0), 0,
                                                   std::size(kAlnumWidths) - 1)];
            break;
        case Kind::FuriganaStyle:
            now = kFuriganaStyles[std::clamp<LRESULT>(SendMessageW(control, CB_GETCURSEL, 0, 0), 0,
                                                   std::size(kFuriganaStyles) - 1)];
            break;
        case Kind::Punctuation:
            now = kPunctuations[std::clamp<LRESULT>(SendMessageW(control, CB_GETCURSEL, 0, 0), 0,
                                                    std::size(kPunctuations) - 1)];
            break;
        case Kind::ColorScheme:
            now = kSchemes[std::clamp<LRESULT>(SendMessageW(control, CB_GETCURSEL, 0, 0), 0, 2)];
            break;
        case Kind::Color:
            now = trimmed(windowText(control));
            if (const auto color = parseColor(now)) {
                now = formatColor(*color);
            }
            break;
        default:
            now = trimmed(windowText(control));
            break;
        }
        return now == field.fallback ? std::string() : now;
    }

    void complain(int page, HWND control, const std::wstring &text) {
        showPage(page);
        MessageBoxW(hwnd_, text.c_str(), L"Aster の設定", MB_OK | MB_ICONWARNING);
        SetFocus(control);
    }

    // Writes what changed. False: something is wrong, and was told.
    bool apply() {
        // (Keys written but not yet assigned.)
        if (const int row = keyRow(); row >= 0) {
            const KeyRow &key = keys_[static_cast<size_t>(row)];
            const std::string text = trimmed(windowText(item(kIdKeyEdit)));
            if (text != (key.value.empty() ? key.fallback : key.value) && !setKey(text)) {
                return false;
            }
        }
        std::map<std::string, std::string> changes;
        for (int i = 0; i < kFieldCount; ++i) {
            const Field &field = kFields[i];
            const std::string now = value(i);
            if (now == loaded_[i]) {
                continue;
            }
            HWND control = item(kIdFirstField + i);
            if (field.kind == Kind::Number && !now.empty()) {
                const long n = now.size() > 4 ? -1 : std::strtol(now.c_str(), nullptr, 10);
                if (n < field.min || n > field.max) {
                    complain(field.page, control,
                             L"「" + std::wstring(field.label) + L"」は " +
                                 std::to_wstring(field.min) + L" から " +
                                 std::to_wstring(field.max) + L" までの数にしてください。");
                    return false;
                }
            }
            if (field.kind == Kind::Short && !now.empty() && !parseKeyBinding(now)) {
                complain(field.page, control, L"「" + widen(now) + L"」というキーはありません。");
                return false;
            }
            if (std::string_view(field.key) == "AssistantUrl" && !now.empty() && !assistantAddress(now)) {
                complain(field.page, control,
                         L"「" + widen(now) +
                             L"」は使えません。\nこのパソコンで動いているサーバーの URL を書いてください"
                             L"（例: http://localhost:11434）。ほかのパソコンには、文章を送りません。");
                return false;
            }
            if (std::string_view(field.key) == "AssistantModel" && runsElsewhere(now)) {
                complain(field.page, control,
                         L"「" + widen(now) +
                             L"」は使えません。\nollama が、文章をこのパソコンの外に送るモデルです。"
                             L"このパソコンで動くモデルの名前を書いてください。");
                return false;
            }
            if (std::string_view(field.key) == "AppSettings") {
                if (const auto unknown = unknownAppSettings(now); !unknown.empty()) {
                    complain(field.page, control,
                             L"「" + widen(unknown[0]) +
                                 L"」が分かりません。\n「アプリ = 設定=値, 設定=値; アプリ = …」の形で書いてください。"
                                 L"変えられるのは、次の設定です。\n" +
                                 widen(appSettingNames()));
                    return false;
                }
            }
            if (field.kind == Kind::Color && !now.empty() && !parseColor(now)) {
                complain(field.page, control,
                         L"「" + std::wstring(field.label) +
                             L"」の色は #RRGGBB の形で書いてください（例: #E4DAF6）。");
                return false;
            }
            if (field.kind == Kind::RomajiTable && !now.empty() && now != "azik" &&
                !RomajiTable::load(narrow(romajiTablePath(now)))) {
                complain(field.page, control, kNoRomaji);
                return false;
            }
            if (field.kind == Kind::ChordTable && !now.empty() &&
                !ChordTable::load(narrow(chordTablePath(now)))) {
                complain(field.page, control, kNoChords);
                return false;
            }
            changes[field.key] = now;
        }
        for (const auto &row : keys_) {
            if (row.value != loadedKeys_[row.key]) {
                changes[row.key] = row.value;
            }
        }
        if (changes.empty()) {
            return true;
        }
        if (!Settings::save(changes)) {
            MessageBoxW(hwnd_, (L"設定を保存できません。\n" + Settings::path()).c_str(),
                        L"Aster の設定", MB_OK | MB_ICONERROR);
            return false;
        }
        for (int i = 0; i < kFieldCount; ++i) {
            loaded_[i] = value(i);
        }
        for (const auto &row : keys_) {
            loadedKeys_[row.key] = row.value;
        }
        tellServer(protocol::Type::Preload); // reads the settings again
        return true;
    }

    // The romaji table ------------------------------------------------------------

    static int fieldOf(Kind kind) { // the only one
        int i = 0;
        while (kFields[i].kind != kind) {
            ++i;
        }
        return i;
    }

    static int romajiField() { return fieldOf(Kind::RomajiTable); }

    // The tables to choose from.
    void listRomaji() {
        HWND combo = item(kIdFirstField + romajiField());
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        for (const wchar_t *name : {kRomajiStandard, kRomajiAzik, kRomajiOwn}) {
            if (name != kRomajiOwn || RomajiTable::load(narrow(romajiTablePath(kOwnRomajiTable)))) {
                SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(name));
            }
        }
    }

    void showRomaji(const std::string &name) {
        SetWindowTextW(item(kIdFirstField + romajiField()),
                       name.empty()              ? kRomajiStandard
                       : name == "azik"          ? kRomajiAzik
                       : name == kOwnRomajiTable ? kRomajiOwn
                                                 : widen(name).c_str());
    }

    void editRomaji() {
        const int field = romajiField();
        const std::string name = value(field);
        RomajiEditor editor(readTable(romajiTablePath("azik")));
        if (name == "azik" ? !editor.start(RomajiEditor::Base::Azik)
                           : !name.empty() && !editor.open(readTable(romajiTablePath(name)))) {
            complain(kFields[field].page, item(kIdFirstField + field), kNoRomaji);
            return;
        }
        editRomajiTable(hwnd_, font_, dpi_, editor, [&](HWND window) {
            return saveRomaji(window, editor, name == kOwnRomajiTable);
        });
    }

    // Keeps the table, and has it used, at once. `own`: it was the user's own
    // table before. False: not saved.
    bool saveRomaji(HWND window, const RomajiEditor &editor, bool own) {
        const std::wstring path = romajiTablePath(kOwnRomajiTable);
        std::error_code ec;
        const bool changed = editor.changed(); // (always without a base)
        if (changed && !own && std::filesystem::exists(path, ec) &&
            MessageBoxW(window, L"前に作った「自分の表」があります。この表に置き換えますか？",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
            return false;
        }
        const std::string name = changed                                     ? kOwnRomajiTable
                                 : editor.base() == RomajiEditor::Base::Azik ? "azik"
                                                                             : "";
        if ((changed && !writeTable(path, editor.text())) ||
            !Settings::save({{kFields[romajiField()].key, name}})) {
            MessageBoxW(window, L"保存できません。", L"Aster の設定", MB_OK | MB_ICONERROR);
            return false;
        }
        if (!changed && own) {
            std::filesystem::remove(linkTarget(std::filesystem::path(path)), ec);
        }
        listRomaji();
        showRomaji(name);
        loaded_[romajiField()] = name;
        return true;
    }

    // The table of chords ---------------------------------------------------------

    // The tables to choose from, with the one that is `name`.
    void listChords(const std::string &name) {
        HWND combo = item(kIdFirstField + fieldOf(Kind::ChordTable));
        std::error_code ec;
        SendMessageW(combo, CB_RESETCONTENT, 0, 0);
        chordNames_.clear();
        auto add = [&](const std::string &one, const std::wstring &text) {
            SendMessageW(combo, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(text.c_str()));
            if (one == name) {
                SendMessageW(combo, CB_SETCURSEL, chordNames_.size(), 0);
            }
            chordNames_.push_back(one);
        };
        add("", L"使わない");
        add(kStandardChordTable, L"付属の表");
        if (name == kOwnChordTable ||
            std::filesystem::exists(chordTablePath(kOwnChordTable), ec)) {
            add(kOwnChordTable, L"自分の表");
        }
        if (std::find(chordNames_.begin(), chordNames_.end(), name) == chordNames_.end()) {
            add(name, widen(name));
        }
        showChords();
    }

    // How many chords the table has, and what cannot be used.
    void showChords() {
        const std::string name = value(fieldOf(Kind::ChordTable));
        const auto table = name.empty() ? nullptr : ChordTable::load(narrow(chordTablePath(name)));
        const std::wstring text = name.empty() ? L"D と S を同時に押すと「です」のように、語を 1 回で入れます。"
                                  : table      ? widen(describeChords(*table))
                                               : kNoChords;
        if (text != windowText(item(kIdChordStatus))) {
            SetWindowTextW(item(kIdChordStatus), text.c_str());
        }
    }

    // The user's own table, in a text editor: at first a copy of the one that
    // comes with Aster. It is used at once.
    void editChords() {
        const std::wstring path = chordTablePath(kOwnChordTable);
        const int field = fieldOf(Kind::ChordTable);
        std::error_code ec;
        if (!std::filesystem::exists(path, ec)) {
            const std::string standard = readTable(chordTablePath(kStandardChordTable));
            if (standard.empty() || !writeTable(path, standard)) {
                MessageBoxW(hwnd_, (L"保存できません。\n" + path).c_str(), L"Aster の設定",
                            MB_OK | MB_ICONERROR);
                return;
            }
        }
        if (!Settings::save({{kFields[field].key, kOwnChordTable}})) {
            MessageBoxW(hwnd_, (L"設定を保存できません。\n" + Settings::path()).c_str(),
                        L"Aster の設定", MB_OK | MB_ICONERROR);
            return;
        }
        listChords(kOwnChordTable);
        loaded_[field] = kOwnChordTable;
        if (!openText(path)) {
            MessageBoxW(hwnd_,
                        (L"ファイルを開けません。テキストエディターで開いてください。\n" + path).c_str(),
                        L"Aster の設定", MB_OK | MB_ICONWARNING);
        }
    }

    // Opens a file as Windows does, or with the program in $ASTER_EDITOR (tests).
    bool openText(const std::wstring &path) {
        wchar_t editor[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"ASTER_EDITOR", editor, MAX_PATH);
        const bool set = length > 0 && length < MAX_PATH;
        const std::wstring quoted = L"\"" + path + L"\"";
        const HINSTANCE result =
            ShellExecuteW(hwnd_, L"open", set ? editor : path.c_str(), set ? quoted.c_str() : nullptr,
                          nullptr, SW_SHOWNORMAL);
        return reinterpret_cast<INT_PTR>(result) > 32;
    }

    // The user's own texts. (Tests name them in $ASTER_TEXTS, with | between.)
    std::vector<std::wstring> chooseTexts() {
        std::vector<std::wstring> files;
        std::wstring names(32768, L'\0');
        if (const DWORD n = GetEnvironmentVariableW(L"ASTER_TEXTS", names.data(),
                                                    static_cast<DWORD>(names.size()));
            n > 0 && n < names.size()) {
            std::wistringstream parts(names.substr(0, n));
            for (std::wstring file; std::getline(parts, file, L'|');) {
                files.push_back(file);
            }
            return files;
        }
        OPENFILENAMEW open{};
        open.lStructSize = sizeof(open);
        open.hwndOwner = hwnd_;
        open.lpstrFilter = L"テキスト (*.txt;*.md;*.csv;*.html)\0*.txt;*.md;*.csv;*.html\0"
                           L"すべてのファイル\0*.*\0";
        open.lpstrFile = names.data();
        open.nMaxFile = static_cast<DWORD>(names.size());
        open.lpstrTitle = L"自分で書いた文章を選ぶ（いくつでも）";
        open.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR | OFN_EXPLORER |
                     OFN_ALLOWMULTISELECT;
        if (!GetOpenFileNameW(&open)) {
            return files;
        }
        // One path, or a folder and the names in it, each with a zero after it.
        const std::wstring first = names.c_str();
        for (size_t at = first.size() + 1; at < names.size() && names[at] != L'\0';
             at += files.back().size() - first.size()) {
            files.push_back(first + L'\\' + (names.c_str() + at));
        }
        if (files.empty()) {
            files.push_back(first);
        }
        return files;
    }

    std::wstring chooseFile(const wchar_t *title) {
        wchar_t path[MAX_PATH] = {};
        OPENFILENAMEW open{};
        open.lStructSize = sizeof(open);
        open.hwndOwner = hwnd_;
        open.lpstrFilter = L"テキスト (*.txt;*.tsv)\0*.txt;*.tsv\0すべてのファイル\0*.*\0";
        open.lpstrFile = path;
        open.nMaxFile = MAX_PATH;
        open.lpstrTitle = title;
        open.Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        return GetOpenFileNameW(&open) ? path : L"";
    }

    // Colors --------------------------------------------------------------------

    // As the candidate window will have them.
    CandidateColors colors() const {
        return currentColors(ColorSettings::read([this](const char *key) {
            for (int i = 0; i < kFieldCount; ++i) {
                if (std::string(kFields[i].key) == key) {
                    return value(i);
                }
            }
            return std::string();
        }));
    }

    // Those that have kana, without those for vertical writing (@).
    static void listFonts(HWND combo) {
        LOGFONTW want{};
        want.lfCharSet = SHIFTJIS_CHARSET;
        HDC dc = GetDC(nullptr);
        EnumFontFamiliesExW(
            dc, &want,
            [](const LOGFONTW *font, const TEXTMETRICW *, DWORD, LPARAM to) -> int {
                HWND list = reinterpret_cast<HWND>(to);
                const auto name = reinterpret_cast<LPARAM>(font->lfFaceName);
                if (font->lfFaceName[0] != L'@' &&
                    SendMessageW(list, CB_FINDSTRINGEXACT, static_cast<WPARAM>(-1), name) ==
                        CB_ERR) {
                    SendMessageW(list, CB_ADDSTRING, 0, name);
                }
                return 1;
            },
            reinterpret_cast<LPARAM>(combo), 0);
        ReleaseDC(nullptr, dc);
    }

    // The fonts as the candidate window will have them.
    HFONT candidateFont(bool small_) const {
        const std::wstring family = trimmedWide(windowText(fieldNamed("CandidateFont")));
        const int typed = _wtoi(windowText(fieldNamed("CandidateFontSize")).c_str());
        const int points = typed < kMinCandidatePoints || typed > kMaxCandidatePoints
                               ? kCandidatePoints
                               : typed;
        return CreateFontW(-MulDiv(small_ ? smallPoints(points) : points, dpi_, 72), 0, 0, 0,
                           FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, OUT_DEFAULT_PRECIS,
                           CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY, DEFAULT_PITCH,
                           family.empty() ? kCandidateFont : family.c_str());
    }

    static std::wstring trimmedWide(const std::wstring &text) { return widen(trimmed(text)); }

    static COLORREF colorOf(const CandidateColors &colors, const std::string &key) {
        return key == "ColorBackground"     ? colors.background
               : key == "ColorText"         ? colors.text
               : key == "ColorSelected"     ? colors.selected
               : key == "ColorSelectedText" ? colors.selectedText
               : key == "ColorComment"      ? colors.comment
                                            : colors.border;
    }

    void showColors() {
        InvalidateRect(item(kIdColorPreview), nullptr, TRUE);
        for (int i = 0; i < kFieldCount; ++i) {
            if (kFields[i].kind == Kind::Color) {
                InvalidateRect(item(kIdFirstColorButton + i), nullptr, TRUE);
            }
        }
    }

    void chooseColor(int i) {
        CHOOSECOLORW choose{};
        choose.lStructSize = sizeof(choose);
        choose.hwndOwner = hwnd_;
        choose.rgbResult = colorOf(colors(), kFields[i].key);
        choose.lpCustColors = customColors_;
        choose.Flags = CC_RGBINIT | CC_FULLOPEN;
        if (ChooseColorW(&choose)) {
            SetWindowTextW(item(kIdFirstField + i), widen(formatColor(choose.rgbResult)).c_str());
        }
    }

    void resetColors() {
        for (int i = 0; i < kFieldCount; ++i) {
            if (kFields[i].kind == Kind::Color) {
                SetWindowTextW(item(kIdFirstField + i), L"");
            } else if (kFields[i].kind == Kind::ColorScheme) {
                SendMessageW(item(kIdFirstField + i), CB_SETCURSEL, 0, 0);
            }
        }
        showColors();
    }

    static void fill(HDC dc, const RECT &rc, COLORREF color) {
        HBRUSH brush = CreateSolidBrush(color);
        FillRect(dc, &rc, brush);
        DeleteObject(brush);
    }

    static void frame(HDC dc, const RECT &rc, COLORREF color) {
        HBRUSH brush = CreateSolidBrush(color);
        FrameRect(dc, &rc, brush);
        DeleteObject(brush);
    }

    static void drawText(HDC dc, const wchar_t *text, RECT rc, COLORREF color, UINT align) {
        SetTextColor(dc, color);
        DrawTextW(dc, text, -1, &rc, align | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
    }

    void drawItem(const DRAWITEMSTRUCT &draw) const {
        const CandidateColors c = colors();
        const int id = static_cast<int>(draw.CtlID);
        RECT rc = draw.rcItem;
        HGDIOBJ old = SelectObject(draw.hDC, font_);
        SetBkMode(draw.hDC, TRANSPARENT);
        if (id == kIdColorPreview) {
            fill(draw.hDC, rc, GetSysColor(COLOR_BTNFACE));
            HFONT normal = candidateFont(false), comments = candidateFont(true);
            const struct {
                const wchar_t *number, *text, *comment;
            } rows[] = {{L"1.", L"橋", L"川に架ける"}, {L"2.", L"箸", L"食事に使う"},
                        {L"3.", L"端", L"物のへり"}};
            constexpr wchar_t kMeaning[] = L"川や道の上に渡した通路";
            auto measure = [&](HFONT font, const wchar_t *text) {
                SelectObject(draw.hDC, font);
                SIZE size{};
                GetTextExtentPoint32W(draw.hDC, text, lstrlenW(text), &size);
                return size;
            };
            const SIZE number = measure(normal, L"1. "), word = measure(normal, L"橋"),
                       comment = measure(comments, rows[0].comment),
                       meaning = measure(comments, kMeaning);
            const int row = word.cy + px(6), edge = px(6);
            const int width = std::max({number.cx + word.cx + px(10) + comment.cx, meaning.cx,
                                        static_cast<LONG>(px(140))}) + 2 * edge;
            rc.right = std::min<LONG>(rc.right, rc.left + width);
            rc.bottom = std::min<LONG>(rc.bottom, rc.top + 3 * row + meaning.cy + px(8) + 2 * edge);
            fill(draw.hDC, rc, c.background);
            frame(draw.hDC, rc, c.border);
            int top = rc.top + edge;
            for (const auto &line : rows) {
                const bool selected = &line == rows;
                if (selected) {
                    fill(draw.hDC, {rc.left + 1, top, rc.right - 1, top + row}, c.selected);
                }
                const COLORREF faint = selected ? c.selectedComment : c.comment;
                const RECT inside{rc.left + edge, top, rc.right - edge, top + row};
                SelectObject(draw.hDC, normal);
                drawText(draw.hDC, line.number, inside, faint, DT_LEFT);
                drawText(draw.hDC, line.text,
                         {inside.left + number.cx, inside.top, inside.right, inside.bottom},
                         selected ? c.selectedText : c.text, DT_LEFT);
                SelectObject(draw.hDC, comments);
                drawText(draw.hDC, line.comment, inside, faint, DT_RIGHT);
                top += row;
            }
            fill(draw.hDC, {rc.left + edge, top + px(3), rc.right - edge, top + px(3) + 1},
                 c.border);
            drawText(draw.hDC, kMeaning,
                     {rc.left + edge, top + px(5), rc.right - edge, rc.bottom - px(4)}, c.text,
                     DT_LEFT);
            SelectObject(draw.hDC, font_);
            DeleteObject(normal);
            DeleteObject(comments);
        } else if (id == kIdPages) {
            if (draw.itemID == static_cast<UINT>(-1)) {
                SelectObject(draw.hDC, old);
                return;
            }
            const bool selected = draw.itemState & ODS_SELECTED;
            fill(draw.hDC, rc, GetSysColor(selected ? COLOR_HIGHLIGHT : COLOR_WINDOW));
            drawText(draw.hDC, kPageNames[draw.itemID],
                     {rc.left + px(10), rc.top, rc.right, rc.bottom},
                     GetSysColor(selected ? COLOR_HIGHLIGHTTEXT : COLOR_WINDOWTEXT), DT_LEFT);
            if ((draw.itemState & ODS_FOCUS) && !(draw.itemState & ODS_NOFOCUSRECT)) {
                SetTextColor(draw.hDC, GetSysColor(COLOR_WINDOWTEXT));
                DrawFocusRect(draw.hDC, &rc);
            }
        } else if (id >= kIdFirstColorButton && id < kIdFirstColorButton + kFieldCount) {
            const COLORREF color = colorOf(c, kFields[id - kIdFirstColorButton].key);
            const bool light = GetRValue(color) * 299 + GetGValue(color) * 587 +
                                   GetBValue(color) * 114 >= 128 * 1000;
            fill(draw.hDC, rc, color);
            frame(draw.hDC, rc, GetSysColor(COLOR_BTNSHADOW));
            const COLORREF text = light ? RGB(0, 0, 0) : RGB(255, 255, 255);
            drawText(draw.hDC, L"選択...", rc, text, DT_CENTER);
            if (draw.itemState & ODS_FOCUS) {
                InflateRect(&rc, -px(2), -px(2));
                frame(draw.hDC, rc, text);
            }
        }
        SelectObject(draw.hDC, old);
    }

    // Keys ----------------------------------------------------------------------

    int keyRow() const {
        const auto rows = selectedRows(item(kIdKeyList));
        return rows.empty() || rows[0] >= static_cast<int>(keys_.size()) ? -1 : rows[0];
    }

    void showKey() {
        const int i = keyRow();
        if (i >= 0) {
            const KeyRow &row = keys_[static_cast<size_t>(i)];
            SetWindowTextW(item(kIdKeyEdit),
                           widen(row.value.empty() ? row.fallback : row.value).c_str());
        }
    }

    bool setKey(const std::string &text) {
        const int i = keyRow();
        if (i < 0) {
            return true;
        }
        KeyRow &row = keys_[static_cast<size_t>(i)];
        std::vector<std::string> unknown;
        if (row.hotkey) {
            parseHotkeys(text, &unknown);
        } else {
            parseKeyBindings(text, &unknown);
        }
        if (!unknown.empty()) {
            complain(kKeys, item(kIdKeyEdit), L"「" + widen(unknown[0]) + L"」というキーはありません。");
            return false;
        }
        row.value = text == row.fallback ? std::string() : text;
        setCell(item(kIdKeyList), i, 1, shownKeys(row));
        showKey();
        return true;
    }

    // The user's words ------------------------------------------------------------

    void loadWords() {
        UserDictionary dictionary;
        std::error_code ec;
        const std::wstring path = userDictionaryPath();
        readable_ = !std::filesystem::exists(path, ec) || dictionary.load(narrow(path));
        words_ = dictionary.words();
        HWND list = item(kIdWordList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < words_.size(); ++i) {
            addRow(list, static_cast<int>(i),
                   {widen(words_[i].reading), widen(words_[i].text), widen(words_[i].pos),
                    widen(words_[i].comment)});
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        for (const int id : {kIdWordAdd, kIdWordImport}) {
            EnableWindow(item(id), readable_);
        }
        status(readable_ ? std::to_wstring(words_.size()) +
                               L" 語。ここでの変更はすぐに保存され、次の変換から使われます。"
                         : L"辞書のファイルを読み込めません（文字コードは UTF-8 か UTF-16 です）: " + path);
        showWordButtons();
    }

    void loadBlocked() {
        BlockList list;
        list.setPath(narrow(blockedPath()));
        list.refresh();
        blocked_.assign(list.entries().begin(), list.entries().end());
        HWND rows = item(kIdBlockedList);
        SendMessageW(rows, WM_SETREDRAW, FALSE, 0);
        SendMessageW(rows, LVM_DELETEALLITEMS, 0, 0);
        for (size_t i = 0; i < blocked_.size(); ++i) {
            addRow(rows, static_cast<int>(i),
                   {blocked_[i].first.empty() ? L"（すべての読み）" : widen(blocked_[i].first),
                    widen(blocked_[i].second)});
        }
        SendMessageW(rows, WM_SETREDRAW, TRUE, 0);
        SetWindowTextW(item(kIdBlockedStatus), (std::to_wstring(blocked_.size()) + L" 語").c_str());
        showBlockedButton();
    }

    void showBlockedButton() {
        EnableWindow(item(kIdBlockedRemove), selectedCount(item(kIdBlockedList)) > 0);
    }

    void unblock() {
        BlockList list;
        list.setPath(narrow(blockedPath()));
        for (const int row : selectedRows(item(kIdBlockedList))) {
            const auto &[reading, text] = blocked_[static_cast<size_t>(row)];
            if (!list.remove(reading, text)) {
                MessageBoxW(hwnd_, (L"保存できません。\n" + blockedPath()).c_str(), L"Aster の設定",
                            MB_OK | MB_ICONERROR);
                break;
            }
        }
        loadBlocked();
    }

    void showWordButtons() {
        const LRESULT count = selectedCount(item(kIdWordList));
        EnableWindow(item(kIdWordEdit), count == 1);
        EnableWindow(item(kIdWordRemove), count > 0);
    }

    void status(const std::wstring &text) { SetWindowTextW(item(kIdWordStatus), text.c_str()); }

    void selectWord(const UserWord &word) {
        for (size_t i = 0; i < words_.size(); ++i) {
            if (words_[i].reading == word.reading && words_[i].text == word.text) {
                selectRow(item(kIdWordList), static_cast<int>(i));
                return;
            }
        }
    }

    void cannotSave() {
        MessageBoxW(hwnd_, (L"辞書を保存できません。\n" + userDictionaryPath()).c_str(),
                    L"Aster の設定", MB_OK | MB_ICONERROR);
    }

    void alreadyThere() {
        MessageBoxW(hwnd_, L"同じ読みと語がもう登録されています。", L"Aster の設定",
                    MB_OK | MB_ICONINFORMATION);
    }

    void addWord() {
        UserWord word;
        if (!WordWindow::ask(hwnd_, font_, dpi_, word, true)) {
            return;
        }
        const int added = addUserWords(narrow(userDictionaryPath()), {word});
        if (added < 0) {
            cannotSave();
        } else if (added == 0) {
            alreadyThere();
        }
        loadWords();
        selectWord(word);
    }

    void editWord() {
        const auto rows = selectedRows(item(kIdWordList));
        if (rows.size() != 1) {
            return;
        }
        const UserWord old = words_[static_cast<size_t>(rows[0])];
        UserWord word = old;
        if (!WordWindow::ask(hwnd_, font_, dpi_, word, false) || word == old) {
            return;
        }
        changeWord(hwnd_, old, word);
        loadWords();
        selectWord(word);
    }

    void removeWords() {
        std::vector<UserWord> words;
        for (const int row : selectedRows(item(kIdWordList))) {
            words.push_back(words_[static_cast<size_t>(row)]);
        }
        if (words.empty()) {
            return;
        }
        const std::wstring question =
            words.size() == 1 ? L"「" + widen(words[0].text) + L"」を削除しますか？"
                              : std::to_wstring(words.size()) + L" 語を削除しますか？";
        if (MessageBoxW(hwnd_, question.c_str(), L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) !=
            IDOK) {
            return;
        }
        if (removeUserWords(narrow(userDictionaryPath()), words) < 0) {
            cannotSave();
        }
        loadWords();
    }

    void importWords() {
        const std::wstring path =
            chooseFile(L"取り込むファイル（Mozc、Google 日本語入力、MS-IME の書き出し）");
        if (path.empty()) {
            return;
        }
        UserDictionary dictionary;
        if (!dictionary.load(narrow(path)) || dictionary.empty()) {
            MessageBoxW(hwnd_,
                        L"単語が見つかりません。読み、語、品詞をタブで区切った UTF-8 か UTF-16 の"
                        L"ファイルを選んでください。",
                        L"Aster の設定", MB_OK | MB_ICONWARNING);
            return;
        }
        const int added = addUserWords(narrow(userDictionaryPath()), dictionary.words());
        if (added < 0) {
            cannotSave();
        }
        loadWords();
        if (added >= 0) {
            status(std::to_wstring(added) + L" 語を取り込みました（登録済みの語を除く）。");
        }
    }

    // How much was written on each day ---------------------------------------------

    void loadUsage() {
        constexpr int kDays = 30;
        const auto days =
            parseUsage(fileContents(std::filesystem::path(usagePath())).value_or(std::string()));
        const auto shown = lastDays(days, localToday(), kDays);
        UsageDay sum;
        for (const auto &day : shown) {
            sum.characters += day.characters;
            sum.conversions += day.conversions;
        }
        for (const auto &[of, number, conversions] :
             {std::tuple(&shown.back(), kIdUsageToday, kIdUsageTodayConversions),
              std::tuple(static_cast<const UsageDay *>(&sum), kIdUsageTotal, kIdUsageTotalConversions)}) {
            SetWindowTextW(item(number), (widen(groupDigits(of->characters)) + L" 文字").c_str());
            SetWindowTextW(item(conversions),
                           (L"変換 " + widen(groupDigits(of->conversions)) + L" 回").c_str());
        }
        showUsage(item(kIdUsageGraph), shown);
        HWND list = item(kIdUsageList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        int row = 0;
        for (auto day = days.rbegin(); day != days.rend(); ++day) { // (the last one first)
            addRow(list, row++, {widen(longDate(day->day)), widen(groupDigits(day->characters)),
                                 widen(groupDigits(day->conversions))});
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        EnableWindow(item(kIdUsageClear), !days.empty());
    }

    void clearUsage() {
        if (MessageBoxW(hwnd_, L"すべての日の文字数と変換の回数を消しますか？元に戻せません。",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return;
        }
        SharedFile file; // (the server reads it again before it writes)
        file.setPath(narrow(usagePath()));
        if (!file.write("")) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + usagePath()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        loadUsage();
    }

    // Learning --------------------------------------------------------------------

    void showHistory() {
        history_ = UserHistory();
        history_.load(narrow(historyPath()));
        HistoryChanges::find(narrow(historyPath())).apply(history_); // (not taken yet)
        const size_t count = history_.size();
        SetWindowTextW(item(kIdHistoryStatus),
                       (L"学習した候補: " + std::to_wstring(count) + L" 件").c_str());
        EnableWindow(item(kIdClearHistory), count > 0);
        showStats();
    }

    // What was learned, in figures (read from the files: the server is not asked).
    void showStats() {
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        auto stats = history_.stats(history_.size(), now);
        BlockList blocked;
        blocked.setPath(narrow(blockedPath()));
        blocked.refresh();
        SetWindowTextW(item(kIdStatsSummary),
                       (L"選んだ回数の合計: " + std::to_wstring(stats.choices) +
                        L" 回。この 1 週間に選んだ候補: " + std::to_wstring(stats.lastWeek) +
                        L" 件\nユーザー辞書: " + std::to_wstring(words_.size()) +
                        L" 語。候補に出さない語: " + std::to_wstring(blocked.entries().size()) + L" 語")
                           .c_str());
        byCount_ = std::move(stats.top);
        listLearned();
    }

    // The learned texts that have what is searched for in them.
    void listLearned() {
        const std::string search = trimmed(windowText(item(kIdHistorySearch)));
        listed_.clear();
        HWND list = item(kIdStatsList);
        SendMessageW(list, WM_SETREDRAW, FALSE, 0);
        SendMessageW(list, LVM_DELETEALLITEMS, 0, 0);
        SendMessageW(list, LVM_SETITEMCOUNT, byCount_.size(), 0); // (as many as there may be)
        for (const auto &entry : byCount_) {
            if (entry.text.find(search) == std::string::npos &&
                entry.reading.find(search) == std::string::npos) {
                continue;
            }
            addRow(list, static_cast<int>(listed_.size()),
                   {widen(entry.text), widen(entry.reading), std::to_wstring(entry.count)});
            listed_.push_back(entry);
        }
        SendMessageW(list, WM_SETREDRAW, TRUE, 0);
        showHistoryButton();
    }

    void showHistoryButton() {
        EnableWindow(item(kIdHistoryRemove), selectedCount(item(kIdStatsList)) > 0);
    }

    void forgetSelected() {
        HistoryChanges changes;
        const int64_t now = static_cast<int64_t>(std::time(nullptr));
        for (const int row : selectedRows(item(kIdStatsList))) {
            const auto &entry = listed_[static_cast<size_t>(row)];
            changes.forgotten.push_back({entry.reading, entry.text, std::max(now, entry.time)});
        }
        if (changes.forgotten.empty()) {
            return;
        }
        if (!changes.leave(narrow(historyPath()))) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + historyPath()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        tellServer(protocol::Type::Preload); // (takes them)
        showHistory();
    }

    // Looks for words to learn in texts that the user wrote. (This window has no
    // model: the program of the server does it, or the one in $ASTER_SERVER.)
    void learnFromTexts() {
        const auto files = chooseTexts();
        if (files.empty()) {
            return;
        }
        wchar_t server[MAX_PATH] = {};
        const DWORD length = GetEnvironmentVariableW(L"ASTER_SERVER", server, MAX_PATH);
        const auto words = chooseTextWords(
            hwnd_, font_, dpi_,
            length > 0 && length < MAX_PATH
                ? std::wstring(server)
                : installDirectory(reinterpret_cast<const void *>(&chooseTextWords)) +
                      L"\\aster-server.exe",
            files);
        if (words.empty()) {
            return;
        }
        HistoryChanges changes;
        for (const auto &word : words) {
            changes.learned.push_back(
                {word.reading, word.text, static_cast<int64_t>(std::time(nullptr)), 1, {}});
        }
        if (!changes.leave(narrow(historyPath()))) {
            MessageBoxW(hwnd_, (L"保存できません。\n" + historyPath()).c_str(), L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        tellServer(protocol::Type::Preload); // (takes them)
        showHistory();
    }

    // Backup ----------------------------------------------------------------------

    static backup::Paths backupPaths() {
        return {"windows", narrow(Settings::path()), narrow(userDictionaryPath()),
                narrow(historyPath()), narrow(blockedPath()),
                narrow(romajiTablePath(kOwnRomajiTable)), narrow(chordTablePath(kOwnChordTable))};
    }

    void tell(const std::wstring &text, UINT icon) {
        MessageBoxW(hwnd_, text.c_str(), L"Aster の設定", MB_OK | icon);
    }

    void backUp() {
        wchar_t path[MAX_PATH] = L"aster-backup.txt";
        OPENFILENAMEW file{};
        file.lStructSize = sizeof(file);
        file.hwndOwner = hwnd_;
        file.lpstrFilter = L"テキスト (*.txt)\0*.txt\0すべてのファイル\0*.*\0";
        file.lpstrFile = path;
        file.nMaxFile = MAX_PATH;
        file.lpstrTitle = L"バックアップの保存先";
        file.lpstrDefExt = L"txt";
        file.Flags = OFN_OVERWRITEPROMPT | OFN_PATHMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR;
        if (!GetSaveFileNameW(&file)) {
            return;
        }
        switch (backup::save(backupPaths(), narrow(path))) {
        case backup::Error::None: tell(L"バックアップを保存しました。", MB_ICONINFORMATION); break;
        case backup::Error::CannotWrite:
            tell(L"ファイルに書き込めません。", MB_ICONERROR);
            break;
        default: tell(L"Aster の設定か辞書のファイルを読み込めません。", MB_ICONERROR); break;
        }
    }

    void restoreBackup() {
        const std::wstring path = chooseFile(L"戻すバックアップ");
        if (path.empty() ||
            MessageBoxW(hwnd_,
                        L"辞書、学習した候補、候補に出さない語は、今あるものに加えます（消しません）。\n"
                        L"設定（この画面で変更中のものも含む）と、自分の表（ローマ字、同時押し）は、バックアップの"
                        L"ものに置き換えます（直前のものは、名前の最後に .bak を付けて残します）。\n\n"
                        L"バックアップから戻しますか？",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONQUESTION) != IDOK) {
            return;
        }
        backup::Restored done;
        const auto error = backup::restore(backupPaths(), narrow(path), &done);
        if (error == backup::Error::None || error == backup::Error::CannotWrite) {
            tellServer(protocol::Type::Preload);
            if (done.settings) {
                load();
            } else { // (there may be tables to choose now)
                const std::string name = value(romajiField());
                listRomaji();
                showRomaji(name);
                listChords(value(fieldOf(Kind::ChordTable)));
            }
            loadWords();
            loadBlocked();
            showHistory();
        }
        switch (error) {
        case backup::Error::None:
            tell(L"バックアップから戻しました。\n加えたもの: ユーザー辞書 " +
                     std::to_wstring(done.words) + L" 語、用途別の辞書 " +
                     std::to_wstring(done.dictionaries) + L" 個、候補に出さない語 " +
                     std::to_wstring(done.blocked) + L" 語。学習した候補 " +
                     std::to_wstring(done.learned) + L" 件を、今あるものと合わせました。" +
                     (done.otherSettings ? L"\n設定は、ほかの OS のものなので使いませんでした。" : L""),
                 MB_ICONINFORMATION);
            break;
        case backup::Error::CannotRead:
            tell(L"バックアップか、Aster の設定か辞書のファイルを読み込めません。何も変えていません。",
                 MB_ICONERROR);
            break;
        case backup::Error::Damaged:
            tell(L"ファイルが壊れているか、Aster のバックアップではありません。何も変えていません。",
                 MB_ICONERROR);
            break;
        case backup::Error::Newer:
            tell(L"新しい版の Aster のバックアップです。Aster を更新してください。何も変えていません。",
                 MB_ICONERROR);
            break;
        case backup::Error::CannotWrite:
            tell(L"一部のファイルに書き込めませんでした。", MB_ICONERROR);
            break;
        }
    }

    void clearHistory() {
        const bool shared = !Settings::load().get("SyncFolder").empty();
        if (MessageBoxW(hwnd_,
                        shared ? L"学習した候補をすべて消去しますか？"
                                 L"共有しているほかの端末からも消えます。元に戻せません。"
                               : L"学習した候補をすべて消去しますか？元に戻せません。",
                        L"Aster の設定", MB_OKCANCEL | MB_ICONWARNING | MB_DEFBUTTON2) != IDOK) {
            return;
        }
        const std::filesystem::path path(historyPath());
        auto gone = [&path] {
            std::error_code ec;
            const auto size = std::filesystem::file_size(path, ec);
            return ec ? !std::filesystem::exists(path, ec) : size == 0;
        };
        // The server has it in memory, and would write it again.
        if (tellServer(protocol::Type::ClearHistory)) {
            for (int i = 0; i < 30 && !gone(); ++i) {
                Sleep(100);
            }
        } else {
            // Emptied, not removed: the server tells the devices it shares
            // with from that (Sync::foundEmpty).
            std::ofstream(path, std::ios::binary | std::ios::trunc).close();
        }
        if (!gone()) {
            MessageBoxW(hwnd_, L"学習を消去できませんでした。", L"Aster の設定",
                        MB_OK | MB_ICONERROR);
        }
        showHistory();
    }

    // ---------------------------------------------------------------------------

    void command(int id, int code) {
        if (id >= kIdFirstField && id < kIdFirstField + kFieldCount) {
            const Kind kind = kFields[id - kIdFirstField].kind;
            if ((kind == Kind::Color && code == EN_CHANGE) ||
                (kind == Kind::ColorScheme && code == CBN_SELCHANGE)) {
                showColors();
            }
            if ((kind == Kind::Font && (code == CBN_EDITCHANGE || code == CBN_SELCHANGE)) ||
                (code == EN_CHANGE &&
                 std::string_view(kFields[id - kIdFirstField].key) == "CandidateFontSize")) {
                // (The text is there only after the choice.)
                PostMessageW(hwnd_, kShowPreview, 0, 0);
            }
            if (code == EN_CHANGE && std::string_view(kFields[id - kIdFirstField].key) == "Notation") {
                showNotation();
            }
            if (kind == Kind::ChordTable && code == CBN_SELCHANGE) {
                showChords();
            }
            return;
        }
        if (id >= kIdFirstColorButton && id < kIdFirstColorButton + kFieldCount) {
            chooseColor(id - kIdFirstColorButton);
            return;
        }
        switch (id) {
        case IDOK:
            if (searching() && (GetFocus() == item(kIdSearch) || GetFocus() == item(kIdFound))) {
                goToFound(); // (Enter)
            } else if (apply()) {
                DestroyWindow(hwnd_);
            }
            break;
        case IDCANCEL:
            if (code == 0 && GetFocus() == item(kIdSearch) && searching()) { // Escape
                SetWindowTextW(item(kIdSearch), L"");
            } else {
                DestroyWindow(hwnd_);
            }
            break;
        case kIdPages:
            if (code == LBN_SELCHANGE) {
                showPage(static_cast<int>(SendMessageW(item(kIdPages), LB_GETCURSEL, 0, 0)));
            }
            break;
        case kIdSearch:
            if (code == EN_CHANGE) {
                search();
            }
            break;
        case kIdApply: apply(); break;
        case kIdKeySet: setKey(trimmed(windowText(item(kIdKeyEdit)))); break;
        case kIdKeyDefault: setKey(""); break;
        case kIdBrowseRomaji:
            if (const std::wstring path = chooseFile(L"ローマ字表"); !path.empty()) {
                showRomaji(narrow(path));
            }
            break;
        case kIdEditRomaji: editRomaji(); break;
        case kIdEditChords: editChords(); break;
        case kIdWordAdd: addWord(); break;
        case kIdWordEdit: editWord(); break;
        case kIdWordRemove: removeWords(); break;
        case kIdWordImport: importWords(); break;
        case kIdBlockedRemove: unblock(); break;
        case kIdClearHistory: clearHistory(); break;
        case kIdHistoryRemove: forgetSelected(); break;
        case kIdLearnFrom: learnFromTexts(); break;
        case kIdUsageClear: clearUsage(); break;
        case kIdBackup: backUp(); break;
        case kIdRestore: restoreBackup(); break;
        case kIdNotationForm:
            if (code == CBN_SELCHANGE) {
                chooseNotation();
            }
            break;
        case kIdHistorySearch:
            if (code == EN_CHANGE) {
                listLearned();
            }
            break;
        case kIdOpenFolder: {
            const std::wstring folder = roamingDirectory();
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case kIdOpenDictionaries: {
            const std::filesystem::path folder =
                std::filesystem::path(userDictionaryPath()).parent_path() / L"dictionaries";
            std::error_code ec;
            std::filesystem::create_directories(folder, ec);
            ShellExecuteW(hwnd_, L"open", folder.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
            break;
        }
        case kIdColorReset: resetColors(); break;
        default: break;
        }
    }

    void notify(const NMHDR &header) {
        if (header.idFrom == kIdFound && (header.code == NM_CLICK || header.code == NM_DBLCLK)) {
            PostMessageW(hwnd_, kGoToFound, 0, 0); // (once the list is done with the click)
        } else if (header.idFrom == kIdKeyList && header.code == LVN_ITEMCHANGED) {
            showKey();
        } else if (header.idFrom == kIdWordList && header.code == LVN_ITEMCHANGED) {
            showWordButtons();
        } else if (header.idFrom == kIdWordList && header.code == NM_DBLCLK) {
            editWord();
        } else if (header.idFrom == kIdBlockedList && header.code == LVN_ITEMCHANGED) {
            showBlockedButton();
        } else if (header.idFrom == kIdStatsList && header.code == LVN_ITEMCHANGED) {
            showHistoryButton();
        } else if (header.idFrom == kIdNotationList && header.code == LVN_ITEMCHANGED) {
            showNotationForms();
        }
    }

    static LRESULT CALLBACK proc(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
        if (message == WM_NCCREATE) {
            auto *self = static_cast<SettingsWindow *>(
                reinterpret_cast<CREATESTRUCTW *>(lParam)->lpCreateParams);
            self->hwnd_ = hwnd;
            SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(self));
        }
        auto *self = reinterpret_cast<SettingsWindow *>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        switch (message) {
        case WM_COMMAND:
            if (self) {
                self->command(LOWORD(wParam), HIWORD(wParam));
            }
            return 0;
        case WM_NOTIFY:
            if (self) {
                self->notify(*reinterpret_cast<const NMHDR *>(lParam));
            }
            return 0;
        case WM_TIMER:
            if (self && wParam == kGpuTimer) {
                self->showGpu();
            }
            return 0;
        case WM_DRAWITEM:
            if (self) {
                self->drawItem(*reinterpret_cast<const DRAWITEMSTRUCT *>(lParam));
            }
            return TRUE;
        case WM_ACTIVATE: // (back from the text editor)
            if (self && LOWORD(wParam) != WA_INACTIVE) {
                PostMessageW(hwnd, kShowChords, 0, 0);
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        case kShowChords:
            if (self && self->item(kIdChordStatus)) {
                self->showChords();
            }
            return 0;
        case WM_SETTINGCHANGE: // the mode of Windows, dark or light
            if (self) {
                self->showColors();
            }
            return DefWindowProcW(hwnd, message, wParam, lParam);
        case kShowPreview:
            if (self) {
                InvalidateRect(self->item(kIdColorPreview), nullptr, TRUE);
            }
            return 0;
        case kGoToFound:
            if (self && self->searching()) {
                self->goToFound();
            }
            return 0;
        case WM_DESTROY: PostQuitMessage(0); return 0;
        default: return DefWindowProcW(hwnd, message, wParam, lParam);
        }
    }

    HWND hwnd_ = nullptr;
    HFONT font_ = nullptr;
    HFONT largeFont_ = nullptr;
    int dpi_ = 96;
    int page_ = 0; // shown, or shown before the search
    std::vector<Place> found_;
    COLORREF customColors_[16] = {}; // of the window that chooses a color
    std::vector<HWND> pages_[kPageCount];
    std::string loaded_[kFieldCount]; // as in config.ini
    std::vector<std::string> chordNames_; // in the list of them
    std::vector<KeyRow> keys_;
    std::map<std::string, std::string> loadedKeys_;
    std::vector<UserWord> words_; // as listed
    std::vector<BlockList::Entry> blocked_; // as listed
    UserHistory history_;
    Notation notation_;
    std::vector<UserHistory::Entry> byCount_; // all of it, chosen most often first
    std::vector<UserHistory::Entry> listed_;  // those the list shows
    bool readable_ = true;
};

// aster-settings --edit-word <reading> <word> (both as toHex makes them): only
// changes a word that was just added to the dictionary.
int editWord(const std::string &typed, const std::string &text) {
    const std::string reading = normalizeUserReading(typed); // as it is in the file
    UserWord word{reading, text, "名詞", ""};
    if (reading.empty() || text.empty()) {
        return 2;
    }
    UserDictionary dictionary;
    dictionary.load(narrow(userDictionaryPath()));
    for (const auto &known : dictionary.words()) {
        if (known.reading == reading && known.text == text) {
            word = known;
        }
    }
    const UserWord old = word;
    HFONT font = messageFont();
    int result = 1;
    // (Asked again with what was entered, when it could not be taken.)
    while (WordWindow::ask(nullptr, font, screenDpi(), word, false)) {
        if (word == old || changeWord(nullptr, old, word)) {
            result = 0;
            break;
        }
    }
    DeleteObject(font);
    return result;
}

int run() {
    int count = 0;
    if (wchar_t **arguments = CommandLineToArgvW(GetCommandLineW(), &count)) {
        const bool edit = count == 4 && lstrcmpW(arguments[1], L"--edit-word") == 0;
        const std::string reading = edit ? fromHex(narrow(arguments[2])) : std::string();
        const std::string text = edit ? fromHex(narrow(arguments[3])) : std::string();
        LocalFree(arguments);
        if (edit) {
            return editWord(reading, text);
        }
    }
    // One window: bring the one that is open to the front.
    if (instanceSuffix().empty()) {
        if (HWND open = FindWindowW(kSettingsClass, nullptr)) {
            if (IsIconic(open)) {
                ShowWindow(open, SW_RESTORE);
            }
            SetForegroundWindow(open);
            return 0;
        }
    }
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_LISTVIEW_CLASSES |
                                                        ICC_STANDARD_CLASSES};
    InitCommonControlsEx(&controls);
    SettingsWindow window;
    if (!window.create()) {
        return 1;
    }
    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        if (!IsDialogMessageW(window.hwnd(), &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    return 0;
}

} // namespace
} // namespace aster::win

int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int) {
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    const int r = aster::win::run();
    CoUninitialize();
    return r;
}
