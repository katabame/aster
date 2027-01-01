// The part of the session that puts in what is on the clipboard (KeyAction::PasteAs), without
// its line breaks, quoted, or changed as a selected text can be. The clipboard is read when
// that is asked for, and never else.

#include "session.h"

#include "letters.h"
#include "pastetext.h"
#include "utf8.h"

#include <utility>

namespace aster {

bool Session::openPaste() {
    if (host_.sensitive()) {
        return false;
    }
    dismissAfterCommit();
    updateUI(); // (before what is told)
    if (host_.trying()) { // (there it cannot be read)
        host_.notify("試し打ちの欄では貼り付けられません");
        return true;
    }
    std::u32string text = plainPaste(toU32(host_.clipboardText()));
    if (host_.runsLines()) {
        text = joinLines(text, false);
    }
    if (text.empty()) {
        host_.notify("クリップボードに文字がありません");
        return true;
    }
    if (text.size() > kMaxSelection) {
        host_.notify("長すぎるので、整えられません（" + std::to_string(kMaxSelection) + " 文字まで）");
        return true;
    }
    from_ = From::Clipboard;
    clip_ = toU8(text);
    menu_ = Menu{};
    menu_->text = clip_;
    menu_->chosen = KeyAction::PasteAs;
    auto &pastes = menu_->pastes;
    pastes.push_back({"文字だけを貼り付ける", clip_});
    if (const std::u32string joined = joinLines(text, false); joined != text) {
        pastes.push_back({"改行を取る", toU8(joined)});
        if (const std::u32string paragraphs = joinLines(text, true);
            paragraphs != text && paragraphs != joined) {
            pastes.push_back({"段落の中の改行だけを取る", toU8(paragraphs)});
        }
    }
    if (!host_.runsLines()) {
        pastes.push_back({"引用にする", toU8(quoteLines(text))});
    }
    if (!respellable(clip_).empty()) {
        pastes.push_back({"表記をそろえる（設定のとおりに）", {}, KeyAction::Respell});
    }
    if (!restylable(clip_).empty()) {
        pastes.push_back({"文体をそろえる（です・ます / だ・である）", {}, KeyAction::Restyle});
    }
    if (!honorable(clip_).empty()) {
        pastes.push_back({"敬語にする（尊敬語、謙譲語）", {}, KeyAction::Honorific});
    }
    if (!translatable(clip_).empty()) {
        pastes.push_back({becomesJapanese(toU32(clip_)) ? "日本語にする" : "英語にする", {},
                          KeyAction::Translate});
    }
    if (!assistable(clip_).empty()) {
        pastes.push_back({"LLM で書き換える", {}, KeyAction::Assist});
    }
    // (New ones go to the end: those who choose by the digits know where the others are.)
    auto add = [&](const char *name, const std::u32string &written) {
        if (!written.empty()) {
            pastes.push_back({name, toU8(written)});
        }
    };
    const std::u32string clean = withoutTracking(text);
    add("URL から追跡用の印を取る", clean);
    add("URL の %E3… を日本語に戻す", readableAddresses(clean.empty() ? text : clean));
    if (!host_.runsLines()) {
        const std::u32string table = markdownTable(text), code = table.empty() ? codeBlock(text) : table;
        add("Markdown の表にする", table);
        add("コードブロックにする（```）", table.empty() ? code : std::u32string());
        add("箇条書きにする（- ）", code.empty() ? bulletList(text) : std::u32string());
    }
    updateUI();
    return true;
}

void Session::choosePaste(size_t index) {
    const Menu::Paste chosen = menu_->pastes[index];
    if (chosen.then == KeyAction::Assist) { // (the list stays, with what may be asked for)
        menu_->commands = config_.assistantCommands;
        menu_->chosen = KeyAction::Assist;
        menu_->selected = 0;
        updateUI();
        return;
    }
    if (chosen.then == KeyAction::Honorific) { // (and until there is something to choose)
        askHonorifics();
        return;
    }
    menu_.reset();
    updateUI();
    if (chosen.then == KeyAction::Restyle) {
        restyleSelection();
    } else if (chosen.then == KeyAction::Respell) {
        respellSelection();
    } else if (chosen.then == KeyAction::Translate) {
        translate();
    } else {
        pasteText(chosen.text, {});
    }
}

// Puts it in, as if it had been typed. Ctrl+BackSpace takes it away.
void Session::pasteText(const std::string &pasted, const std::string &told) {
    const std::string text =
        host_.runsLines() ? toU8(joinLines(plainPaste(toU32(pasted)), false)) : pasted;
    clip_.clear();
    clear();
    pieces_.clear();
    host_.commit(text);
    noteAdded(toU32(text));
    Undo undo;
    undo.text = undo.shown = text;
    undo_ = std::move(undo); // (not among the last commits: it is on the clipboard)
    updateUI();
    if (!told.empty()) {
        host_.notify(told);
    }
}

} // namespace aster
