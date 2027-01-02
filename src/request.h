#pragma once

#include "pace.h"

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aster {

// Conditions given to zenz-v3 along with the reading.
struct ZenzCondition {
    std::string profile;     // U+EE03 (v3)
    std::string topic;       // U+EE04
    std::string style;       // U+EE05
    std::string preference;  // U+EE06
    std::string leftContext; // U+EE02
    std::string rightContext; // U+EE07 (v3.2): the text right of the caret

    bool operator==(const ZenzCondition &) const = default;
};

enum class RequestKind {
    Conversion, // convert kana[0, length)
    Prediction, // suggestions while typing: kana as typed plus predicted continuation
    Reading,    // how the text in `kana` is read: the only candidate (none: not
                // known; servers before 0.10.0 answer with a conversion)
    Correction, // `kana` has the keys typed (arigatuo): if they are a slip, the
                // result's `kana` is the reading meant and its only candidate
                // the conversion (servers before 0.12.0 answer as above)
    Segments,   // `kana` has a reading, U+EE01 and what it was converted to:
                // `candidates` are its segments and `learned` their readings
                // (servers before 0.15.0 answer as above)
    Next,       // nothing is typed (`kana` is only U+EE01): `candidates` are
                // what may come after the left context, `learned` their readings
    Review,     // `kana` has a reading, U+EE01, what was committed for it, U+EE01
                // and for each kana 1 if it is to stay as it is: the only
                // candidate is that with a word in other kanji (none: it is
                // right; servers before 0.17.0 answer both as above)
    Proofread,  // `kana` is a sentence as it was written: `candidates` are the
                // words that may be meant instead of some of it, and `learned`
                // says where each goes (begin, length: "3 2"; servers before
                // 0.18.0 answer as above)
    Suggest,    // `kana` has the reading and the text of two commits, one after
                // the other, with U+EE01 between the four: the only candidate is
                // the word they make, if it is worth registering and was
                // written often enough, and `learned` its reading. It neither
                // supersedes a request nor is superseded (servers before 0.18.0
                // answer as above)
    Phrase,     // `kana` has the reading and the text of a sentence committed in
                // pieces, with U+EE01 between them: once it was written often
                // enough, it is learned as a whole. Nothing is answered (servers
                // before 0.20.0 answer with a conversion; sent only when the
                // setting PredictPhrases is on)
    Restyle,    // `kana` is a text as it was written: the only candidate is the
                // text with its sentences in the other style, and `learned`
                // says which ("polite" or "plain"), how many were changed and how
                // many could not be (none: no sentence ends in either; servers
                // before 0.20.0 answer with a conversion)
    English,    // `kana` has the keys typed (githubnipushsuru): if there are
                // English words among the romaji, the result's `kana` is the
                // reading with them left in (githubにpushする), its candidates
                // are the words and `learned` how they are usually written
                // (GitHub). While more is being typed, U+EE01 comes before the
                // keys that make no whole kana yet, and the reading is for the
                // first `length` of the result (servers before 0.21.0 answer
                // with a conversion)
    Respell,    // `kana` is a text as it was written: the only candidate is the
                // text with its words as the setting Notation has them, and
                // `learned` says how many were changed (servers before 0.21.0
                // answer with a conversion)
    Period,     // `kana` has the keys typed, as for English, and a period at their
                // end (main.): the only candidate is the word before it, if that
                // may be the name of a file or a site that goes on (none: it is the
                // end of a sentence; servers before 0.22.0 answer with a conversion)
    Assist,     // `kana` has an instruction, U+EE01 and a text that a language
                // model on this computer is to rewrite by it: the only candidate is
                // what it wrote (none: `learned` says why, for the user). It takes
                // as long as that model does, beside the other requests. An empty
                // `kana`: nothing is waited for any more, and nothing is answered
                // (servers before 0.24.0 answer with a conversion)
    Pace,       // `kana` says how what was committed just now was typed (paceText).
                // Nothing is answered (servers before 0.26.0 answer with a
                // conversion; sent only when the numbers are kept or shown)
    Words,      // `kana` has a reading that is still typed and, after U+EE01, what it
                // was converted to, if it was: `candidates` are its segments as they
                // are read (none: they cannot be told; servers before 0.29.0 answer
                // with a conversion)
    Honorific,  // `kana` is a text as it was written: `candidates` are the texts with it said
                // out of respect, and `learned` the kind of each, for the user (servers
                // before 0.29.0 answer with a conversion)
    Phrases,    // (`kana` is only U+EE01): `candidates` are the phrases of the user's
                // dictionaries as they are there, and `learned` their readings (servers
                // before 0.31.0 answer with a conversion)
};

// A conversion of all of the reading for which only one candidate is asked is a live one: it is
// looked for quickly (Zenz::convertQuickly), and the beginning of one that is longer than this may
// stay as it was converted before (longreading.h).
constexpr size_t kLongReading = 40; // kana

struct ConversionRequest {
    uint64_t id = 0;
    RequestKind kind = RequestKind::Conversion;
    std::u32string kana;     // whole reading being composed
    size_t length = 0;       // number of leading characters to convert
    ZenzCondition condition;
    int numCandidates = 6;
    bool useHistory = true;  // consult the learned history (false in password fields)
    // The application (its name or path), for its dictionaries. Not sent to the
    // Windows server, which sees who asks.
    std::string program;

    bool operator==(const ConversionRequest &) const = default;
};

struct ConversionResult {
    uint64_t id = 0;
    RequestKind kind = RequestKind::Conversion;
    std::u32string kana; // the request's reading
    size_t length = 0;   // the request's length
    bool modelAvailable = false;
    // Candidates for kana[0, length): the user's own words of the reading, then
    // the model's.
    std::vector<std::string> candidates;
    // Learned texts: for a conversion, those chosen before for kana[0, length),
    // most recent first; for a prediction, those whose reading starts with kana.
    // For a conversion, one that `candidates` has twice was chosen after other
    // text than this: it stays where it is there instead of coming first (the
    // text service before 0.12.0 puts it first all the same).
    std::vector<std::string> learned;

    bool operator==(const ConversionResult &) const = default;
};

// Where conversions run: in-process (LocalBackend) or in another process (the
// Windows conversion server). Results are delivered to the input session by
// the platform glue, on the thread the session lives on.
class Backend {
public:
    virtual ~Backend() = default;
    // Starts a request; it supersedes the previous one, which may then never
    // produce a result.
    virtual void submit(ConversionRequest request) = 0;
    // Drops any queued or running request.
    virtual void cancel() = 0;
    // Loads the model in the background if it is not loaded yet.
    virtual void preload() = 0;
    // Learns that `text` was committed for `reading`.
    virtual void record(const std::string &reading, const std::string &text) = 0;
    // Forgets that `text` was chosen for `reading` (or one starting with it).
    virtual void forget(const std::string & /*reading*/, const std::string & /*text*/) {}
    // Adds a word to the user's dictionary.
    virtual void addWord(const std::string & /*reading*/, const std::string & /*text*/) {}
    // Text was committed: how many characters, and whether it was a
    // conversion (counted for the Discord presence; nothing else is kept).
    virtual void noteUsage(size_t /*characters*/, size_t /*conversions*/) {}
    // How that was typed.
    virtual void notePace(const Pace & /*pace*/) {}
};

} // namespace aster
