// glslc that keeps what it made: the shaders of llama.cpp take 2 minutes in
// CI, and ccache does not know glslc. build.ps1 puts it beside glslc.exe
// (.cache/vulkan/bin); what it keeps is in .cache/vulkan-shaders.
//
// A shader is taken from there if its text, all it includes, the arguments
// and the version of glslc are the same. Anything unusual goes to glslc.

#include <windows.h>

#include <bcrypt.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <set>
#include <string>

namespace fs = std::filesystem;

namespace {

std::optional<std::string> read(const fs::path &path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        return std::nullopt;
    }
    return std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// With its length: what follows cannot be taken for a part of it.
void add(std::string &key, const std::string &text) {
    key += std::to_string(text.size()) + ":" + text;
}

// The file and all it includes, whether or not an #if leaves it out.
bool addSource(std::string &key, const fs::path &path, std::set<fs::path> &seen) {
    if (!seen.insert(path.lexically_normal()).second) {
        return true;
    }
    const auto text = read(path);
    if (!text) {
        return false;
    }
    add(key, path.filename().string());
    add(key, *text);
    for (size_t at = 0; (at = text->find("include", at)) != std::string::npos; at += 7) {
        const auto hash = text->find_last_not_of(" \t", at - 1);
        if (at == 0 || hash == std::string::npos || (*text)[hash] != '#') {
            continue;
        }
        const auto open = text->find_first_not_of(" \t", at + 7);
        const auto close = open == std::string::npos ? open : text->find_first_of("\"\r\n", open + 1);
        if (close == std::string::npos || (*text)[open] != '"' || (*text)[close] != '"' ||
            !addSource(key, path.parent_path() / text->substr(open + 1, close - open - 1), seen)) {
            return false;
        }
    }
    return true;
}

std::string sha256(std::string &data) {
    unsigned char hash[32];
    if (BCryptHash(BCRYPT_SHA256_ALG_HANDLE, nullptr, 0, reinterpret_cast<PUCHAR>(data.data()),
                   static_cast<ULONG>(data.size()), hash, sizeof hash) != 0) {
        return {};
    }
    std::string hex;
    for (const auto byte : hash) {
        char two[3];
        std::snprintf(two, sizeof two, "%02x", byte);
        hex += two;
    }
    return hex;
}

// What the result is kept as; empty: not to be kept.
std::string keyOf(int argc, char **argv, const fs::path &stamp, fs::path &output) {
    const auto version = read(stamp);
    if (!version) {
        return {};
    }
    std::string key;
    add(key, *version);
    std::set<fs::path> seen;
    for (int i = 1; i < argc; ++i) {
        const std::string arg = argv[i];
        if (arg == "-o" && i + 1 < argc) {
            output = argv[++i];
        } else if (arg.starts_with("-D") || arg.starts_with("-fshader-stage=") ||
                   arg.starts_with("--target-env=") || arg == "-O" || arg == "-g") {
            add(key, arg);
        } else if (arg.starts_with("-") || !seen.empty() || !addSource(key, arg, seen)) {
            return {}; // (-MD, too: one variant of each shader lists what it includes)
        }
    }
    return seen.empty() || output.extension() != ".spv" ? std::string{} : sha256(key);
}

int run(const fs::path &program) {
    // The arguments as they came, after our own name.
    const wchar_t *rest = GetCommandLineW();
    for (bool quoted = false; *rest && (quoted || (*rest != L' ' && *rest != L'\t')); ++rest) {
        quoted ^= *rest == L'"';
    }
    std::wstring command = L"\"" + program.wstring() + L"\"" + rest;
    STARTUPINFOW startup{};
    startup.cb = sizeof startup;
    startup.dwFlags = STARTF_USESTDHANDLES;
    startup.hStdInput = GetStdHandle(STD_INPUT_HANDLE);
    startup.hStdOutput = GetStdHandle(STD_OUTPUT_HANDLE);
    startup.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    PROCESS_INFORMATION process{};
    if (!CreateProcessW(program.c_str(), command.data(), nullptr, nullptr, TRUE, 0, nullptr, nullptr,
                        &startup, &process)) {
        std::fprintf(stderr, "cannot run glslc.exe: error %lu\n", GetLastError());
        return 1;
    }
    WaitForSingleObject(process.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(process.hProcess, &code);
    return static_cast<int>(code);
}

} // namespace

int main(int argc, char **argv) {
    wchar_t self[32768];
    GetModuleFileNameW(nullptr, self, static_cast<DWORD>(std::size(self)));
    const auto bin = fs::path(self).parent_path();
    const auto glslc = bin / "glslc.exe";
    const auto kept = bin.parent_path().parent_path() / "vulkan-shaders";

    fs::path output;
    const auto key = keyOf(argc, argv, bin.parent_path() / "stamp", output);
    if (key.empty()) {
        return run(glslc);
    }
    std::error_code error;
    const auto file = kept / (key + ".spv");
    if (fs::copy_file(file, output, fs::copy_options::overwrite_existing, error)) {
        return 0;
    }
    const int code = run(glslc);
    if (code == 0) {
        // Never half a file under its final name. (Not kept: no harm done.)
        const auto part = kept / (key + "." + std::to_string(GetCurrentProcessId()));
        fs::create_directories(kept, error);
        if (fs::copy_file(output, part, fs::copy_options::overwrite_existing, error)) {
            fs::rename(part, file, error);
        }
        if (error) {
            fs::remove(part, error);
        }
    }
    return code;
}
