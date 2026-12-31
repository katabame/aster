// Shows the candidate window in each color scheme and checks its colors, and
// that an emoji is drawn in color (DirectWrite): GDI would draw it in the text
// color. Saves what it saw as BMPs for a look. Needs a desktop: run explicitly.
//
//     aster-candidate-test [directory for screenshots]

#include "tip/candidatewindow.h"
#include "tip/dll.h"

#include "common.h"
#include "tip/comptr.h"

#include <windows.h>

#include <ole2.h>
#include <uiautomation.h>

#include <atomic>
#include <thread>

#include <cstdio>
#include <string>
#include <vector>

HINSTANCE aster::win::g_module = GetModuleHandleW(nullptr);

namespace {

struct Capture {
    int width = 0;
    int height = 0;
    std::vector<unsigned char> bgra; // top-down rows
};

void pumpMessages(DWORD milliseconds) {
    const DWORD end = GetTickCount() + milliseconds;
    while (GetTickCount() < end) {
        MSG msg;
        while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
            DispatchMessageW(&msg);
        }
        Sleep(10);
    }
}

// The candidate window as it is drawn (it paints itself on WM_PAINT).
bool capture(Capture &out) {
    HWND hwnd = FindWindowW(L"AsterCandidateWindow", nullptr);
    if (!hwnd || !IsWindowVisible(hwnd)) {
        std::fprintf(stderr, "no candidate window\n");
        return false;
    }
    RedrawWindow(hwnd, nullptr, nullptr, RDW_INVALIDATE | RDW_UPDATENOW);
    RECT rc;
    GetClientRect(hwnd, &rc);
    out.width = rc.right;
    out.height = rc.bottom;
    HDC windowDc = GetDC(hwnd);
    HDC memory = CreateCompatibleDC(windowDc);
    BITMAPINFO info{};
    info.bmiHeader.biSize = sizeof(info.bmiHeader);
    info.bmiHeader.biWidth = out.width;
    info.bmiHeader.biHeight = -out.height;
    info.bmiHeader.biPlanes = 1;
    info.bmiHeader.biBitCount = 32;
    info.bmiHeader.biCompression = BI_RGB;
    void *bits = nullptr;
    HBITMAP bitmap = CreateDIBSection(windowDc, &info, DIB_RGB_COLORS, &bits, nullptr, 0);
    HGDIOBJ old = SelectObject(memory, bitmap);
    // Asks the window to paint into the bitmap, as it does on the screen.
    SendMessageW(hwnd, WM_PRINTCLIENT, reinterpret_cast<WPARAM>(memory), PRF_CLIENT);
    GdiFlush();
    out.bgra.assign(static_cast<unsigned char *>(bits),
                    static_cast<unsigned char *>(bits) + out.width * out.height * 4);
    SelectObject(memory, old);
    DeleteObject(bitmap);
    DeleteDC(memory);
    ReleaseDC(hwnd, windowDc);
    return out.width > 0 && out.height > 0;
}

// Pixels of a strong red (the apple emoji), which neither the text nor the
// window's own colors (gray, lavender) come close to.
int redPixels(const Capture &c) {
    int n = 0;
    for (size_t i = 0; i + 3 < c.bgra.size(); i += 4) {
        const int b = c.bgra[i], g = c.bgra[i + 1], r = c.bgra[i + 2];
        if (r > 170 && g < 110 && b < 110 && r - g > 90) {
            ++n;
        }
    }
    return n;
}

void saveBmp(const Capture &c, const char *path) {
    BITMAPFILEHEADER file{};
    BITMAPINFOHEADER header{};
    header.biSize = sizeof(header);
    header.biWidth = c.width;
    header.biHeight = -c.height;
    header.biPlanes = 1;
    header.biBitCount = 32;
    header.biCompression = BI_RGB;
    file.bfType = 0x4d42;
    file.bfOffBits = sizeof(file) + sizeof(header);
    file.bfSize = file.bfOffBits + static_cast<DWORD>(c.bgra.size());
    FILE *f = std::fopen(path, "wb");
    if (!f) {
        return;
    }
    fwrite(&file, sizeof(file), 1, f);
    fwrite(&header, sizeof(header), 1, f);
    fwrite(c.bgra.data(), 1, c.bgra.size(), f);
    fclose(f);
}

aster::SessionView view(std::vector<std::string> texts) {
    aster::SessionView v;
    v.conversion = true;
    v.selected = 0;
    for (auto &t : texts) {
        v.candidates.push_back({std::move(t), ""});
    }
    v.description = "バラ科リンゴ属の落葉高木";
    return v;
}

int failures = 0;

void expect(const std::string &name, bool ok) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", name.c_str());
    failures += ok ? 0 : 1;
}

// How many pixels have exactly this color.
int pixels(const Capture &c, COLORREF color) {
    int n = 0;
    for (size_t i = 0; i + 3 < c.bgra.size(); i += 4) {
        n += RGB(c.bgra[i + 2], c.bgra[i + 1], c.bgra[i]) == color ? 1 : 0;
    }
    return n;
}

// Draws the window in these colors, with and without an emoji.
void check(const std::string &name, const aster::win::ColorSettings &settings,
           const std::string &directory) {
    aster::win::CandidateWindow window([](int) {});
    window.setColors(settings);
    const RECT anchor{100, 100, 200, 120};

    Capture plain, emoji;
    window.show(view({"林檎", "りんご", "リンゴ"}), anchor);
    pumpMessages(300);
    bool ok = capture(plain);
    window.show(view({"林檎", "🍎", "りんご"}), anchor);
    pumpMessages(300);
    ok = ok && capture(emoji);
    expect(name + "-shown", ok);
    if (!ok) {
        return;
    }
    if (!directory.empty()) {
        saveBmp(emoji, (directory + "/candidates-" + name + ".bmp").c_str());
    }

    const int without = redPixels(plain);
    const int with = redPixels(emoji);
    std::printf("red pixels: %d without the emoji, %d with it (%dx%d)\n", without, with,
                emoji.width, emoji.height);
    expect(name + "-no-red", without <= 5);
    expect(name + "-emoji-in-color", with >= 20);

    // Most of three rows and the meaning is background, most of one selected.
    const aster::win::CandidateColors colors = aster::win::currentColors(settings);
    const int all = plain.width * plain.height;
    expect(name + "-background", pixels(plain, colors.background) > all * 2 / 5);
    expect(name + "-selected", pixels(plain, colors.selected) > all / 10);
    expect(name + "-border",
           pixels(plain, colors.border) >= 2 * (plain.width + plain.height) - 4);

    // Colors changed while it is hidden are there when it appears again.
    aster::win::ColorSettings other;
    other.background = RGB(1, 2, 3);
    other.scheme = aster::win::ColorScheme::Dark;
    window.hide();
    window.setColors(other);
    window.show(view({"林檎"}), anchor);
    pumpMessages(100);
    expect(name + "-changed", capture(plain) && pixels(plain, RGB(1, 2, 3)) > 100);
    const LONG height = plain.height;
    window.setFont(L"Yu Gothic UI", 24);
    window.show(view({"林檎"}), anchor);
    pumpMessages(100);
    expect(name + "-larger", capture(plain) && plain.height > height * 3 / 2);
    if (!directory.empty()) {
        window.show(view({"橋", "箸", "端"}), anchor);
        pumpMessages(100);
        if (capture(plain)) {
            saveBmp(plain, (directory + "/candidates-" + name + "-large.bmp").c_str());
        }
    }
    // Whether it is on: a letter in the middle of a small window.
    window.setFont(L"Yu Gothic UI", aster::win::kCandidatePoints);
    window.setColors(settings);
    for (const auto &[letter, file] : {std::pair{"あ", "on"}, std::pair{"A", "off"}}) {
        window.hide();
        aster::SessionView mode;
        mode.candidates.push_back({letter, ""});
        window.show(mode, anchor, true);
        pumpMessages(100);
        Capture drawn;
        const bool shown = capture(drawn);
        // (How far the first and the last column with something in it are.)
        int first = drawn.width, last = -1;
        for (int x = 2; x < drawn.width - 2; ++x) {
            for (int y = 2; y < drawn.height - 2; ++y) {
                const unsigned char *at = &drawn.bgra[(y * drawn.width + x) * 4];
                if (RGB(at[2], at[1], at[0]) != colors.background) {
                    first = std::min(first, x);
                    last = std::max(last, x);
                }
            }
        }
        const int left = first, right = drawn.width - 1 - last;
        std::printf("     mode %s: %dx%d, %d and %d\n", file, drawn.width, drawn.height, left, right);
        expect(name + "-mode-" + file, shown && drawn.width <= drawn.height * 3 / 2 && last > 0 &&
                                           std::abs(left - right) <= drawn.width / 4);
        if (!directory.empty()) {
            saveBmp(drawn, (directory + "/mode-" + file + "-" + name + ".bmp").c_str());
        }
    }
    window.hide();
}

// Large letters: all of the candidates are on the screen, and not over the
// composition.
void checkPlace() {
    aster::win::CandidateWindow window([](int) {});
    window.setFont(L"Yu Gothic UI", aster::win::kMaxCandidatePoints);
    MONITORINFO monitor{sizeof(monitor)};
    GetMonitorInfoW(MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY), &monitor);
    const RECT work = monitor.rcWork;
    auto placed = [&](size_t count, const std::string &text, const RECT &anchor, bool beside) {
        aster::SessionView v = view(std::vector<std::string>(count, text));
        v.pageSize = static_cast<int>(count);
        window.show(v, anchor);
        pumpMessages(50);
        RECT at{}, both{};
        GetWindowRect(FindWindowW(L"AsterCandidateWindow", nullptr), &at);
        std::printf("     %ld,%ld-%ld,%ld of %ld,%ld\n", at.left, at.top, at.right, at.bottom,
                    work.right, work.bottom);
        return at.left >= work.left && at.top >= work.top && at.right <= work.right &&
               at.bottom <= work.bottom && !(beside && IntersectRect(&both, &at, &anchor));
    };
    const LONG middle = (work.top + work.bottom) / 2;
    const RECT left{work.left + 50, middle - 10, work.left + 150, middle + 10};
    const RECT right{work.right - 150, middle - 10, work.right - 50, middle + 10};
    expect("place-beside", placed(9, "橋", left, true));
    expect("place-beside-left", placed(9, "橋", right, true));
    expect("place-many", placed(22, "橋", left, false));
    expect("place-long", placed(3, "今日はいい天気なので少し遠くの公園まで歩いて行くことにしました", left, false));
}

// Ten a page: the tenth has the number of its key, 0 (and not 10., which is wider).
void checkTen(const std::string &directory) {
    aster::win::CandidateWindow window([](int) {});
    auto drawn = [&](size_t count) {
        aster::SessionView v = view(std::vector<std::string>(count, "橋"));
        v.pageSize = 10;
        v.description.clear();
        window.show(v, {200, 200, 300, 220});
        pumpMessages(50);
        Capture c;
        capture(c);
        return c;
    };
    const Capture nine = drawn(9), ten = drawn(10);
    expect("ten-numbers", nine.width > 0 && ten.width == nine.width && ten.height > nine.height);
    if (!directory.empty()) {
        saveBmp(ten, (directory + "/ten.bmp").c_str());
    }
}

} // namespace

// What a program that reads the screen out gets of the window: as such a program, through UI
// Automation, on a thread of its own.
void checkAccess() {
    aster::win::CandidateWindow window({});
    aster::SessionView view;
    view.preedit = {{"意思", true}};
    view.conversion = true;
    view.candidates = {{"意思", "思い"}, {"医師", "いしゃ"}, {"石", ""}};
    view.selected = 0;
    const RECT anchor{200, 200, 260, 220};
    window.show(view, anchor);
    view.selected = 1;
    view.description = "病気を治す人";
    window.show(view, anchor);
    HWND hwnd = FindWindowW(L"AsterCandidateWindow", nullptr);
    std::wstring found;
    std::atomic<bool> done{false};
    std::thread reader([&] {
        CoInitializeEx(nullptr, COINIT_MULTITHREADED);
        {
            using aster::win::ComPtr;
            ComPtr<IUIAutomation> automation;
            ComPtr<IUIAutomationElement> list;
            if (FAILED(CoCreateInstance(__uuidof(CUIAutomation), nullptr, CLSCTX_INPROC_SERVER,
                                        __uuidof(IUIAutomation), automation.putVoid())) ||
                FAILED(automation->ElementFromHandle(hwnd, list.put())) || !list) {
                found = L"no automation";
            } else {
                BSTR id = nullptr;
                list->get_CurrentAutomationId(&id);
                found = std::wstring(id ? id : L"") + L":";
                SysFreeString(id);
                ComPtr<IUIAutomationTreeWalker> walker;
                ComPtr<IUIAutomationElement> item;
                automation->get_ControlViewWalker(walker.put());
                if (walker) {
                    walker->GetFirstChildElement(list.get(), item.put());
                } else {
                    found += L"no walker";
                }
                while (item) {
                    BSTR name = nullptr;
                    item->get_CurrentName(&name);
                    ComPtr<IUIAutomationSelectionItemPattern> pattern;
                    item->GetCurrentPatternAs(UIA_SelectionItemPatternId, __uuidof(IUIAutomationSelectionItemPattern),
                                              pattern.putVoid());
                    BOOL selected = FALSE;
                    if (pattern) {
                        pattern->get_CurrentIsSelected(&selected);
                    }
                    found += (selected ? L"*" : L"") + std::wstring(name ? name : L"") + L"|";
                    SysFreeString(name);
                    ComPtr<IUIAutomationElement> next;
                    walker->GetNextSiblingElement(item.get(), next.put());
                    item = next;
                }
            }
        }
        CoUninitialize();
        done = true;
    });
    for (int i = 0; i < 500 && !done; ++i) {
        pumpMessages(20); // (the window answers)
    }
    if (!done) {
        std::fprintf(stderr, "FAIL access: no answer\n");
        std::_Exit(1);
    }
    reader.join();
    const std::wstring want = L"IME_Candidate_Window:意思、思い|*医師、いしゃ、病気を治す人|石|";
    const bool wine = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "wine_get_version") != nullptr;
    if (found != want) {
        std::fprintf(stderr, "%s access: got '%s'\n", wine ? "(Wine)" : "FAIL", aster::win::narrow(found).c_str());
        failures += wine ? 0 : 1;
    } else {
        std::printf("ok   access\n");
    }
}

int main(int argc, char **argv) {
    const std::string directory = argc > 1 ? argv[1] : "";
    using aster::win::ColorScheme;
    aster::win::ColorSettings settings;
    check("system", settings, directory);
    settings.scheme = ColorScheme::Light;
    check("light", settings, directory);
    settings.scheme = ColorScheme::Dark;
    check("dark", settings, directory);
    settings.scheme = ColorScheme::System;
    settings.background = RGB(0xe8, 0xf4, 0xff);
    settings.selected = RGB(0x00, 0x3c, 0x78);
    settings.selectedText = RGB(0xff, 0xff, 0xff);
    settings.border = RGB(0x00, 0x3c, 0x79);
    check("own", settings, directory);
    checkPlace();
    checkTen(directory);
    checkAccess();
    return failures == 0 ? 0 : 1;
}
