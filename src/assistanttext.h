#pragma once

// Rewriting text with a language model on this computer: what the settings say,
// and what is shown of it (for the part that asks the model, see assistant.h).

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace aster {

// What may be asked for: how it is called in the list, and what the model is told.
struct AssistantCommand {
    std::string name;
    std::string instruction;

    bool operator==(const AssistantCommand &) const = default;
};

// What stands for an instruction where not a language model is asked, but the small one that
// only translates (translation.h).
inline constexpr const char *kToEnglish = "英語にする（Aster の翻訳モデル）";

// Where the interface begins (http://localhost:11434/v1), for a setting like
// localhost:11434 or http://127.0.0.1:8080/v1/. nullopt: that is not on this
// computer, or no address.
std::optional<std::string> assistantAddress(std::string_view url);

// Whether a model of such a server does not run there: ollama sends what is for
// one of its cloud (gpt-oss:120b-cloud, glm-4.6:cloud) on to its own computers.
bool runsElsewhere(std::string_view model);

// What follows it, where a text is sent.
constexpr std::string_view kAssistantChat = "/chat/completions";

// The commands that there always are, and those of a setting such as
// "敬語 = 取引先への敬語にする; 関西弁にする" (more than ten do not fit: left out).
std::vector<AssistantCommand> assistantCommands(std::string_view own);

// What differs between two texts, to be shown: "検当 → 検討、本読 → 本を読". Empty:
// nothing, or too much for that.
std::string changesBetween(std::u32string_view before, std::u32string_view after);

} // namespace aster
