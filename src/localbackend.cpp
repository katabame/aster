#include "localbackend.h"

#include "synckey.h"

#include "computed.h"
#include "kana.h"
#include "segments.h"
#include "utf8.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <utility>

namespace aster {

namespace {

int64_t nowSeconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

} // namespace

void RecentRequests::add(const ConversionRequest &request) {
    constexpr size_t kRemembered = 16;
    if (request.kind != RequestKind::Conversion && request.kind != RequestKind::Prediction) {
        return;
    }
    items_.push_front({toU8(request.kana), request.condition.leftContext});
    if (items_.size() > kRemembered) {
        items_.pop_back();
    }
}

std::string RecentRequests::contextOf(const std::string &reading) const {
    if (items_.empty()) {
        return {};
    }
    // (The choice may be of the start of what the latest request was for.)
    if (items_.front().reading.compare(0, reading.size(), reading) == 0) {
        return items_.front().leftContext;
    }
    for (const auto &item : items_) {
        if (item.reading == reading) {
            return item.leftContext;
        }
    }
    return {};
}

LocalBackend::LocalBackend(ResultCallback onResult, ErrorCallback onError)
    : onResult_(std::move(onResult)), onError_(std::move(onError)),
      assistant_([this](uint64_t id, Assistant::Answer answer) {
          ConversionResult result;
          result.id = id;
          result.kind = RequestKind::Assist;
          result.modelAvailable = true;
          (answer.text.empty() ? result.learned : result.candidates)
              .push_back(std::move(answer.text.empty() ? answer.error : answer.text));
          onResult_(std::move(result));
      }),
      worker_([this](ConversionResult result) { deliver(std::move(result)); },
              [this](const std::string &error) { onError_(error); }) {}

LocalBackend::~LocalBackend() {
    {
        std::lock_guard lock(mutex_);
        stopping_ = true;
    }
    syncWake_.notify_all();
    if (syncThread_.joinable()) {
        syncThread_.join();
    }
}

void LocalBackend::setSyncFolder(const std::string &folder, std::chrono::milliseconds interval) {
    std::lock_guard lock(mutex_);
    const auto key = folder.empty() ? std::nullopt : readSyncKey(historyPath_);
    const bool sameKey = key == syncKey_;
    syncKey_ = key;
    if (folder == syncFolder_) {
        if (!sameKey) {
            syncSoon(); // (the settings window changed it just now)
        }
        return;
    }
    syncFolder_ = folder;
    syncInterval_ = interval;
    if (folder.empty()) {
        sync_.reset();
        return;
    }
    if (!syncThread_.joinable()) {
        syncThread_ = std::thread([this] { syncLoop(); });
    }
    syncSoon();
}

Sync *LocalBackend::sync() {
    if (syncFolder_.empty() || historyPath_.empty()) {
        return nullptr;
    }
    if (!sync_) {
        const auto path = pathFromUtf8(historyPath_), state = path.parent_path() / "sync-state.tsv";
        std::error_code ec;
        if (std::filesystem::exists(state, ec) && !fileContents(state)) {
            return nullptr; // (another program has it: this would be taken for another device)
        }
        sync_ = std::make_unique<Sync>(toU8Path(state));
        sync_->setBlockedPath(blockedPath_);
        // Emptying the file is how to clear the history by hand.
        if (std::filesystem::exists(path, ec) && std::filesystem::file_size(path, ec) == 0 && !ec &&
            history_.size() == 0) {
            sync_->foundEmpty(nowSeconds());
        }
    }
    return sync_.get();
}

void LocalBackend::syncSoon() {
    syncDue_ = true;
    syncWake_.notify_all();
}

void LocalBackend::syncLoop() {
    SyncFolder files;
    std::string complained; // the folder an error was told about
    bool again = true; // something went wrong, or nothing was done yet
    bool left = false; // nothing is encrypted here any more: the file that is has to go
    size_t written = 0; // bytes, the last time
    std::unique_lock lock(mutex_);
    // (At the end, what changed since the last time is written, too.)
    while (!stopping_ || (syncDue_ && !again)) {
        const bool last = stopping_;
        const bool due = std::exchange(syncDue_, false) || again;
        const std::string folder = syncFolder_, history = historyPath_;
        std::string error;
        if (sync()) {
            // The folder may be slow: conversions do not wait for it.
            lock.unlock();
            const auto key = readSyncKey(history);
            const bool lost = !key && isSyncKeyLost(history);
            const bool newKey = !lost && files.setKey(key);
            left = newKey ? !key : left;
            const auto others = files.read(pathFromUtf8(folder));
            lock.lock();
            if (stopping_ && !last) {
                syncDue_ = due;
                continue;
            }
            Sync *sync = this->sync();
            if (!sync || folder != syncFolder_) {
                continue;
            }
            if (!others) {
                error = "no sync folder " + folder;
            } else if (lost) {
                error = "cannot read " + syncKeyPath(history) + ": nothing is shared";
            } else if (files.needsKey(sync->fileName())) {
                error = "the files in the sync folder are encrypted: this device needs the "
                        "passphrase (see the settings window)";
                if (left) { // (it may have been written just when the key went)
                    const auto own = pathFromUtf8(folder) / Sync::encryptedName(sync->fileName());
                    lock.unlock();
                    left = !removeFile(own);
                    lock.lock();
                }
            } else if (const bool words = again || newKey || files.changed() ||
                                          sync->dictionaryChanged(userDictionaryPath_);
                       due || words || sync->blockedChanged()) {
                if ((sync->update(history_, userDictionaryPath_, *others, nowSeconds(), words) ||
                     historyUnsaved_) &&
                    !saveHistory()) {
                    error = "failed to save " + historyPath_;
                }
                // Without the state, deletions made here would be lost.
                if (!sync->save()) {
                    error = "failed to save the state of the sync";
                }
                const std::string contents = sync->contents(history_);
                written = contents.size();
                const auto path = pathFromUtf8(folder) / sync->fileName();
                lock.unlock();
                if (!files.writeOwn(path, contents)) {
                    error = "failed to write to the sync folder " + folder;
                }
                lock.lock();
            }
        }
        again = !error.empty();
        if (error.empty()) {
            complained.clear();
        } else if (complained != folder && !stopping_) {
            complained = folder;
            lock.unlock();
            onError_(error);
            lock.lock();
        }
        syncWake_.wait_for(lock, syncInterval_, [this] { return stopping_ || syncDue_; });
        // Changes come in groups (a sentence at a time), and the other program
        // has to send a large file again for each: 1.5 MB once a minute.
        const std::chrono::milliseconds group(std::max<size_t>(2000, written / 25));
        syncWake_.wait_for(lock, std::min(2 * syncInterval_, group), [this] { return stopping_; });
    }
}

void LocalBackend::setOptions(const ZenzOptions &options) {
    std::lock_guard lock(mutex_); // (the worker gets the options last set, too)
    if (optionsSet_ && options == options_) {
        return; // keep the loaded model
    }
    options_ = options;
    optionsSet_ = true;
    worker_.setOptions(options);
}

void LocalBackend::setHistoryPath(const std::string &path) {
    std::lock_guard lock(mutex_);
    if (path == historyPath_) {
        return;
    }
    historyPath_ = path;
    history_.clear();
    std::string counts;
    if (!path.empty()) {
        history_.load(path);
        counts = toU8Path(pathFromUtf8(path).parent_path() / "word-counts.tsv");
    }
    counts_.setPath(counts);
    phrases_.setPath(path.empty() ? std::string()
                                  : toU8Path(pathFromUtf8(path).parent_path() / "phrase-counts.tsv"));
    backups_.setFolder(path.empty() ? std::string() : backup::autoFolder(path));
    std::error_code ec;
    const auto size = path.empty() ? 1 : std::filesystem::file_size(pathFromUtf8(path), ec);
    if (size == 0 || ec == std::errc::no_such_file_or_directory) {
        clearCounts(); // (all was cleared by hand)
        if (size == 0 && !ec) { // (a file that is not there may be lost: then they are needed)
            backups_.forgetAll();
        }
    }
    historyDirectoryTime_ = {};
    sync_.reset();
    syncSoon();
}

void LocalBackend::setUserDictionaryPath(const std::string &path) {
    std::lock_guard lock(mutex_);
    if (path != userDictionaryPath_) {
        userDictionaryPath_ = path;
        dictionaries_.setPath(path);
        userDictionary_.reset();
        worker_.setUserDictionary(nullptr);
        syncSoon();
    }
}

void LocalBackend::setBlockedPath(const std::string &path) {
    std::lock_guard lock(mutex_);
    if (path != blockedPath_) {
        blockedPath_ = path;
        if (sync_) {
            sync_->setBlockedPath(path);
        }
        syncSoon();
    }
}

void LocalBackend::setNotation(const std::string &path, const std::string &setting,
                               const std::string &ownPath, NumberStyle numbers,
                               const std::string &latinPath, LatinStyle latin) {
    std::shared_ptr<Notation> notation;
    const auto own = OwnNotation::load(ownPath);
    {
        std::lock_guard lock(mutex_);
        if (!own) {
            return; // (another program writes it: as it was, until the next time)
        }
        const std::string now = path + '\n' + setting + '\n' +
                                std::to_string(static_cast<int>(numbers)) + '\n' + latinPath +
                                '\n' + std::to_string(static_cast<int>(latin)) + '\n' + own->text();
        if (now == notation_) {
            return;
        }
        notation_ = now;
    }
    // (Which words can be written in two ways is of use without any preference: Proofread.)
    notation = std::make_shared<Notation>();
    if ((path.empty() || !notation->load(path)) &&
        setting.find_first_not_of(" \t") != std::string::npos) {
        onError_("cannot read the spellings (notation.tsv)");
    }
    notation->prefer(setting);
    notation->setOwn(*own);
    notation->setNumbers(numbers);
    LatinNames names;
    names.setStyle(latin);
    if (latin == LatinStyle::All && !latinPath.empty() && !names.load(latinPath)) {
        onError_("cannot read the names (latin-names.tsv)");
    }
    notation->setLatin(std::move(names));
    worker_.setNotation(std::move(notation));
}

void LocalBackend::setAppDictionaries(const std::string &list) {
    std::lock_guard lock(mutex_);
    dictionaries_.setPrograms(list);
}

void LocalBackend::setKeepContexts(bool keep) {
    std::lock_guard lock(mutex_);
    keepContexts_ = keep;
}

void LocalBackend::refreshUserDictionary(const std::string &program) {
    std::vector<std::string> errors;
    dictionaries_.refresh(errors);
    for (const auto &error : errors) {
        onError_(error);
    }
    if (auto words = dictionaries_.forProgram(program); words != userDictionary_) {
        userDictionary_ = std::move(words);
        worker_.setUserDictionary(userDictionary_);
    }
}

void LocalBackend::refreshChoices() {
    if (history_.revision() == choicesRevision_) {
        return;
    }
    choicesRevision_ = history_.revision();
    auto choices = std::make_shared<ConversionWorker::Choices>();
    choices->reserve(history_.size());
    for (const auto &entry : history_.entries()) {
        choices->push_back({entry.reading, entry.text});
    }
    worker_.setChoices(std::move(choices));
}

bool LocalBackend::saveHistory() {
    historyUnsaved_ = !history_.save(historyPath_);
    return !historyUnsaved_;
}

void LocalBackend::takeHistoryChanges() {
    // (The changes are for what is in the file: they wait until it can be read.)
    if (historyPath_.empty() || !history_.catchUp(historyPath_)) {
        return;
    }
    // (A new file changes the time of its directory.)
    std::error_code ec;
    const auto time =
        std::filesystem::last_write_time(pathFromUtf8(historyPath_).parent_path(), ec);
    const bool recent =
        !ec && std::filesystem::file_time_type::clock::now() - time < std::chrono::seconds(5);
    if (ec || (time == historyDirectoryTime_ && !recent)) {
        return;
    }
    historyDirectoryTime_ = time;
    std::vector<std::filesystem::path> files;
    HistoryChanges changes = HistoryChanges::find(historyPath_, &files);
    if (files.empty()) {
        return;
    }
    if (Sync *sync = this->sync()) {
        for (const auto &[entry, when] : changes.forgets(history_)) {
            sync->forgot(*entry, when);
        }
        for (auto &entry : changes.learned) { // (later than when it was deleted)
            entry.time = sync->timeFor(entry.reading, entry.text, entry.time);
        }
        sync->save();
        syncSoon();
    }
    changes.apply(history_);
    for (const auto &gone : changes.forgotten) {
        backups_.forget(gone.reading, gone.text);
    }
    if (saveHistory()) { // (else they are taken again)
        for (const auto &file : files) {
            removeFile(file); // (the settings window may be reading it)
        }
    }
}

void LocalBackend::submit(ConversionRequest request) {
    if (request.kind == RequestKind::Phrase) {
        notePhrase(request);
        return;
    }
    if (request.kind == RequestKind::Assist) {
        askAssistant(request);
        return;
    }
    if (request.kind == RequestKind::Phrases) {
        listPhrases(request);
        return;
    }
    {
        std::lock_guard lock(mutex_);
        refreshUserDictionary(request.program);
        if (request.kind == RequestKind::Suggest) {
            suggesting_[request.id] = typed_;
            worker_.submit(std::move(request));
            return;
        }
        takeHistoryChanges();
        refreshChoices();
        // (These follow a commit by themselves.)
        typed_ += request.kind != RequestKind::Next && request.kind != RequestKind::Review &&
                  request.kind != RequestKind::Proofread;
        latestId_ = request.id;
        latest_ = request;
        recent_.add(request);
    }
    worker_.submit(std::move(request));
}

void LocalBackend::askAssistant(const ConversionRequest &request) {
    const size_t separator = request.kana.find(kSegmentsSeparator);
    if (separator == std::u32string::npos) {
        assistant_.cancel();
        return;
    }
    assistant_.ask(request.id, toU8(request.kana.substr(0, separator)),
                   toU8(request.kana.substr(separator + 1)));
}

// The phrases among the user's words: the abbreviations, those with marks, and long ones.
void LocalBackend::listPhrases(const ConversionRequest &request) {
    constexpr size_t kMost = 500, kMostBytes = 400000, kLong = 16;
    ConversionResult result;
    result.id = request.id;
    result.kind = RequestKind::Phrases;
    result.kana = request.kana;
    result.length = request.length;
    result.modelAvailable = true;
    {
        std::lock_guard lock(mutex_);
        refreshUserDictionary(request.program);
        size_t bytes = 0;
        for (auto &word : userDictionary_ ? userDictionary_->words() : std::vector<UserWord>()) {
            if (word.pos != "短縮よみ" && !expandTemplate(word.text, std::tm{}) &&
                toU32(word.text).size() < kLong) {
                continue;
            }
            bytes += word.text.size() + word.reading.size();
            if (result.candidates.size() >= kMost || bytes > kMostBytes) {
                break;
            }
            result.candidates.push_back(std::move(word.text));
            result.learned.push_back(std::move(word.reading));
        }
    }
    onResult_(std::move(result));
}

// A sentence committed in pieces: learned as a whole once it was written again.
void LocalBackend::notePhrase(const ConversionRequest &request) {
    const size_t separator = request.kana.find(kSegmentsSeparator);
    if (separator == std::u32string::npos || separator == 0 ||
        separator + 1 >= request.kana.size()) {
        return;
    }
    const std::string reading = toU8(request.kana.substr(0, separator));
    const std::string text = toU8(request.kana.substr(separator + 1));
    {
        std::lock_guard lock(mutex_);
        takeHistoryChanges(); // (it may have been forgotten just now)
        if (!phrases_.count(reading, text, nowSeconds())) {
            return;
        }
    }
    record(reading, text, request.condition.leftContext);
}

void LocalBackend::cancel() { worker_.cancel(); }

void LocalBackend::preload() {
    {
        std::lock_guard lock(mutex_);
        takeHistoryChanges();
        refreshChoices();
    }
    worker_.preload();
}

void LocalBackend::noteUsage(size_t characters, size_t conversions) {
    if (onUsage_) {
        onUsage_(characters, conversions);
    }
}

void LocalBackend::notePace(const Pace &pace) {
    if (onPace_) {
        onPace_(pace);
    }
}

void LocalBackend::forget(const std::string &reading, const std::string &text) {
    std::string error;
    {
        std::lock_guard lock(mutex_);
        phrases_.never(text, nowSeconds()); // (a sentence that was not wanted)
        if (Sync *sync = this->sync()) {
            for (const auto &entry : history_.entries()) {
                if (entry.text == text && entry.reading.compare(0, reading.size(), reading) == 0) {
                    sync->forgot(entry, nowSeconds());
                }
            }
            sync->save();
            syncSoon();
        }
        if (history_.forget(reading, text) && !historyPath_.empty() &&
            !saveHistory()) {
            error = "failed to save " + historyPath_;
        }
        backups_.forget(reading, text);
    }
    if (!error.empty()) {
        onError_(error);
    }
}

void LocalBackend::addWord(const std::string &reading, const std::string &text) {
    std::vector<UserWord> words(1);
    words[0].reading = reading;
    words[0].text = text;
    std::string error;
    {
        std::lock_guard lock(mutex_);
        if (!userDictionaryPath_.empty() && addUserWords(userDictionaryPath_, words) < 0) {
            error = "failed to save " + userDictionaryPath_;
        }
        syncSoon();
    }
    if (!error.empty()) {
        onError_(error);
    }
}

// What else is known of how the user writes, next to the history.
void LocalBackend::clearCounts() {
    counts_.clear();
    phrases_.clear();
    if (!historyPath_.empty()) {
        // (The last two also if they could not be read.)
        for (const char *name : {"forms.tsv", "emoji-used.tsv", "word-counts.tsv", "phrase-counts.tsv",
                                 "texts-seen.tsv"}) {
            removeFile(pathFromUtf8(historyPath_).parent_path() / name);
        }
    }
}

void LocalBackend::clearHistory() {
    std::string error;
    {
        std::lock_guard lock(mutex_);
        takeHistoryChanges(); // (cleared, too)
        if (Sync *sync = this->sync()) {
            sync->clearedAll(history_, nowSeconds());
            sync->save();
            syncSoon();
        }
        history_.clear();
        backups_.forgetAll();
        clearCounts();
        if (!historyPath_.empty() && !saveHistory()) {
            error = "failed to save " + historyPath_;
        }
    }
    if (!error.empty()) {
        onError_(error);
    }
}

void LocalBackend::record(const std::string &reading, const std::string &text) {
    std::string leftContext;
    {
        std::lock_guard lock(mutex_);
        leftContext = recent_.contextOf(reading);
    }
    record(reading, text, leftContext);
}

void LocalBackend::record(const std::string &reading, const std::string &text,
                          const std::string &leftContext) {
    std::string error;
    {
        std::lock_guard lock(mutex_);
        int64_t time = nowSeconds();
        if (Sync *sync = this->sync()) {
            time = sync->timeFor(reading, text, time);
            syncSoon();
        }
        history_.record(reading, text, keepContexts_ ? leftContext : std::string(), time);
        if (!historyPath_.empty()) {
            historyUnsaved_ = !history_.saveLatest(historyPath_);
            if (historyUnsaved_) {
                error = "failed to save " + historyPath_;
            }
        }
    }
    if (!error.empty()) {
        onError_(error);
    }
}

void LocalBackend::deliver(ConversionResult result) {
    {
        std::lock_guard lock(mutex_);
        bool latest = result.id == latestId_;
        if (result.kind == RequestKind::Suggest) {
            const auto asked = suggesting_.find(result.id);
            if (!result.candidates.empty()) {
                const std::string &reading = result.learned[0], &text = result.candidates[0];
                if (counts_.count(reading, text, nowSeconds()) && asked != suggesting_.end() &&
                    asked->second == typed_) { // (else it would not be seen: the next time)
                    counts_.offered(reading, text, nowSeconds());
                } else {
                    result.candidates.clear();
                    result.learned.clear();
                }
            }
            suggesting_.erase(result.id);
        }
        if (result.kind == RequestKind::Reading) {
            // A text chosen before: its reading is known.
            if (latest && latest_.useHistory) {
                if (std::string reading = history_.readingOf(
                        toU8(result.kana),
                        result.candidates.empty() ? std::string() : result.candidates.front());
                    !reading.empty()) {
                    result.candidates = {std::move(reading)};
                }
            }
        }
        if (result.kind == RequestKind::Next) {
            if (latest && latest_.useHistory) {
                // What the user wrote there before comes first.
                std::vector<std::string> texts, readings;
                for (auto &entry : history_.next(latest_.condition.leftContext,
                                                 static_cast<size_t>(latest_.numCandidates))) {
                    texts.push_back(std::move(entry.text));
                    readings.push_back(std::move(entry.reading));
                }
                for (size_t i = 0; i < result.candidates.size(); ++i) {
                    if (std::find(texts.begin(), texts.end(), result.candidates[i]) ==
                        texts.end()) {
                        texts.push_back(std::move(result.candidates[i]));
                        readings.push_back(std::move(result.learned[i]));
                    }
                }
                result.candidates = std::move(texts);
                result.learned = std::move(readings);
            }
        }
        if (result.kind == RequestKind::Correction) {
            if (latest && latest_.useHistory && !result.candidates.empty()) {
                // The way the user writes it.
                const auto found =
                    history_.find(toU8(result.kana), latest_.condition.leftContext);
                if (!found.empty() && found.front().fits) {
                    result.candidates = {found.front().text};
                }
            }
        }
        // The rest is for what was typed: the candidates of the other kinds are
        // no ways to write their `kana` (which may be the reading of a word).
        latest = latest && (result.kind == RequestKind::Conversion ||
                            result.kind == RequestKind::Prediction);
        if (latest && userDictionary_) {
            // The user's own words come before the model's.
            auto words = result.kind == RequestKind::Prediction
                             ? userDictionary_->predict(toU8(result.kana),
                                                        static_cast<size_t>(latest_.numCandidates))
                             : userDictionary_->lookup(toU8(katakanaToHiragana(
                                   result.kana.substr(0, result.length))));
            for (auto &candidate : result.candidates) {
                if (std::find(words.begin(), words.end(), candidate) == words.end()) {
                    words.push_back(std::move(candidate));
                }
            }
            result.candidates = std::move(words);
        }
        if (latest && latest_.useHistory) {
            if (result.kind == RequestKind::Prediction) {
                result.learned = history_.predict(toU8(result.kana),
                                                  static_cast<size_t>(latest_.numCandidates),
                                                  latest_.condition.leftContext);
            } else {
                auto &candidates = result.candidates;
                for (auto &found : history_.find(toU8(result.kana.substr(0, result.length)),
                                                 latest_.condition.leftContext)) {
                    if (!found.fits) {
                        // Not first, but near the top; twice says so.
                        if (std::find(candidates.begin(), candidates.end(), found.text) ==
                            candidates.end()) {
                            candidates.insert(candidates.begin() + (candidates.empty() ? 0 : 1),
                                              found.text);
                        }
                        candidates.push_back(found.text);
                    }
                    result.learned.push_back(std::move(found.text));
                }
            }
        }
    }
    onResult_(std::move(result));
}

} // namespace aster
