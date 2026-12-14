// Shows the candidate window with an emoji and checks that the emoji is drawn
// in color (DirectWrite): GDI would draw it in the text color. Saves what it
// saw as a BMP for a look. Needs a desktop: run explicitly.
//
//     aster-candidate-test [out.bmp]

#include "tip/candidatewindow.h"
#include "tip/dll.h"

#include <windows.h>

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

} // namespace

int main(int argc, char **argv) {
    aster::win::CandidateWindow window([](int) {});
    const RECT anchor{100, 100, 200, 120};

    window.show(view({"林檎", "りんご", "リンゴ"}), anchor);
    pumpMessages(300);
    Capture plain;
    if (!capture(plain)) {
        return 1;
    }
    window.show(view({"林檎", "🍎", "りんご"}), anchor);
    pumpMessages(300);
    Capture emoji;
    if (!capture(emoji)) {
        return 1;
    }
    if (argc > 1) {
        saveBmp(emoji, argv[1]);
    }
    window.hide();

    const int without = redPixels(plain);
    const int with = redPixels(emoji);
    std::printf("red pixels: %d without the emoji, %d with it (%dx%d)\n", without, with,
                emoji.width, emoji.height);
    if (without > 5) {
        std::printf("FAIL: red pixels without an emoji\n");
        return 1;
    }
    if (with < 20) {
        std::printf("FAIL: the emoji is not drawn in color\n");
        return 1;
    }
    std::printf("ok: the emoji is drawn in color\n");
    return 0;
}
