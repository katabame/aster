#pragma once

#include "http.h"

#include <windows.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

namespace aster::win {

// Some models are large, and only for those who want them: those that translate (translation.h),
// of which one is chosen in a list, and the one that ranks the candidates again (languagemodel.h).
// This fetches one when it is asked for, and takes it away again. Its controls are those of
// ids.h, in the window.
class ModelPage {
public:
    enum class Purpose { Translate, Rank };
    struct Model; // (what is fetched, and what is told about it)
    struct About;
    ModelPage(HWND window, Purpose purpose);
    ~ModelPage(); // (what is not all there yet goes)
    ModelPage(const ModelPage &) = delete;
    ModelPage &operator=(const ModelPage &) = delete;

    void fill(); // the list, once it is there
    void show();
    void choose(); // another one in the list
    void press();  // the button
    void tick();   // of its timer, which runs while it is fetched
    std::function<void()> onFetched; // once one is there

private:
    enum class Stage {
        Idle,
        Fetching,
        Checking,
        // How that ended.
        Done,
        Stopped,
        NotFetched,
        NotSaved, // code_: of the error
        Wrong,    // it is another file
        InUse,    // so it cannot be taken away
    };
    struct Source {
        std::string url;
        uint64_t size = 0; // bytes
        std::string sha256;
    };
    Source sourceOf(size_t model) const;
    std::wstring pathOf(size_t model) const;
    bool agrees() const; // to the terms of the model that is chosen, if it has some

    HWND item(int id) const { return GetDlgItem(window_, id); }
    bool busy() const;
    void fetch(); // on the thread
    void stop();
    void end(Stage stage, unsigned long code = 0);

    const HWND window_;
    const About &about_;
    size_t model_ = 0; // the one that is chosen (of its models)
    Source source_;
    std::wstring path_;
    std::unique_ptr<Http> http_; // (one that was cancelled answers nothing any more)
    mutable std::mutex mutex_;   // guards the four below
    Stage stage_ = Stage::Idle;
    uint64_t fetched_ = 0;
    unsigned long code_ = 0;
    bool stopped_ = false;
    std::wstring told_; // in the window
    std::thread thread_;
};

} // namespace aster::win
