#pragma once

#include <windows.h>

// Controls of the settings window (its test works them by these numbers).

namespace aster::win {

constexpr wchar_t kSettingsClass[] = L"AsterSettings";
constexpr wchar_t kWordClass[] = L"AsterSettingsWord";
constexpr wchar_t kRomajiClass[] = L"AsterSettingsRomaji";
constexpr wchar_t kChordClass[] = L"AsterSettingsChords";
constexpr wchar_t kNotationClass[] = L"AsterSettingsNotation";
constexpr wchar_t kRuleClass[] = L"AsterSettingsRule";
constexpr wchar_t kTextWordsClass[] = L"AsterSettingsTextWords";
constexpr wchar_t kContactsClass[] = L"AsterSettingsContacts";
constexpr wchar_t kKeyPresetClass[] = L"AsterSettingsKeyPreset";
constexpr wchar_t kHandwritingClass[] = L"AsterSettingsHandwriting";
constexpr wchar_t kGuideClass[] = L"AsterSettingsGuide";
constexpr wchar_t kUsageGraphClass[] = L"AsterSettingsUsage";
constexpr wchar_t kPassphraseClass[] = L"AsterSettingsPassphrase";

// To the window: shows the page of new versions (aster-settings --updates, when one is open).
constexpr UINT kShowUpdates = WM_APP + 4;
// Its timers.
constexpr UINT_PTR kGpuTimer = 1, kUpdatesTimer = 2, kTranslatorTimer = 3, kLanguageModelTimer = 4;

enum SettingsControl : int {
    // (IDOK and IDCANCEL are 1 and 2.)
    kIdPages = 100,
    kIdApply,
    kIdKeyList,
    kIdKeyEdit,
    kIdKeySet,
    kIdKeyDefault,
    kIdKeyPreset,
    kIdBrowseRomaji,
    kIdImportLayout,
    kIdWordList,
    kIdWordAdd,
    kIdWordEdit,
    kIdWordRemove,
    kIdWordImport,
    kIdWordStatus,
    kIdClearHistory,
    kIdHistoryStatus,
    kIdOpenFolder,
    kIdColorPreview,
    kIdColorReset,
    kIdBlockedList,
    kIdBlockedRemove,
    kIdBlockedStatus,
    kIdStatsSummary,
    kIdStatsList,
    kIdHistorySearch,
    kIdHistoryRemove,
    kIdNotationList,
    kIdNotationForm,
    kIdOwnNotation,
    kIdOpenDictionaries,
    kIdBackup,
    kIdRestore,
    kIdBackups,
    kIdRestoreMade,
    kIdGpuStatus,
    kIdSearch,
    kIdFound,
    kIdFoundStatus,
    kIdEditRomaji,
    kIdEditChords,
    kIdFitChords,
    kIdGuide,
    kIdTrial,
    kIdChordStatus,
    kIdLearnFrom,
    kIdLearnFolder,
    kIdDiagnosis,
    kIdDiagnosisSummary,
    kIdDiagnosisAgain,
    kIdDiagnosisCopy,
    kIdHistoryKind,
    kIdHistoryAll,
    kIdUsageToday,
    kIdUsageTodayConversions,
    kIdUsageTodayPace,
    kIdUsageTotal,
    kIdUsageTotalConversions,
    kIdUsageTotalPace,
    kIdUsageMeasure,
    kIdUsageGraph,
    kIdUsageList,
    kIdUsageClear,
    kIdEncryption,
    kIdEncrypt,
    kIdStopEncrypting,
    kIdUpdateStatus,
    kIdUpdate,
    kIdUpdateProgress,
    kIdReleases,
    kIdReleasePage,
    kIdReleaseNotes,
    kIdTranslator,
    kIdTranslatorStatus,
    kIdTranslatorProgress,
    kIdTranslatorModel,
    kIdLanguageModel,
    kIdLanguageModelStatus,
    kIdLanguageModelProgress,
    kIdNotationLearned,
    kIdNotationStyles,
    // The window of one word.
    kIdReading = 200,
    kIdText,
    kIdPos,
    kIdComment,
    // The window of a romaji table, or of the chords, and that of one rule or chord.
    kIdGuideTitle = 250,
    kIdGuideText,
    kIdGuideSample,
    kIdGuideTrial,
    kIdGuideBack,
    kIdGuideNext,
    kIdGuideOption, // and those after it
    kIdWriting = 270,
    kIdWritingFound,
    kIdWritingUndo,
    kIdWritingClear,
    kIdWritingStatus,
    kIdTimingProgress = 280,
    kIdTimingSentence,
    kIdTimingTyped,
    kIdTimingStatus,
    kIdTimingUse,
    kIdRuleSearch = 300,
    kIdRuleList,
    kIdRuleAdd,
    kIdRuleEdit,
    kIdRuleRemove,
    kIdRuleRestore,
    kIdRuleImport,
    kIdRuleExport,
    kIdRuleTry,
    kIdRuleTyped,
    kIdRuleStatus,
    kIdRuleSave,
    kIdRuleKeys,
    kIdRuleSuggest,
    kIdRuleKana,
    kIdRuleNext,
    kIdLongVowel,
    kIdWritingStyle,
    kIdWritingStyleAbout,
    // The window of the words found in texts.
    kIdTextStatus = 400,
    kIdTextProgress,
    kIdTextAll,
    kIdTextList,
    kIdContactsText,
    kIdContactsList,
    // The window with the keys of other input methods.
    kIdKeyPresetText = 450,
    kIdKeyPresetList,
    kIdKeyPresetOption, // (and those after it)
    // The window of a passphrase.
    kIdPassphrase = 500,
    kIdPassphraseMake,
    // The settings, in the order of kFields (main.cpp).
    kIdFirstField = 1000,
    kIdFirstLabel = 2000,
    kIdFirstColorButton = 3000, // chooses the color of the field
};

} // namespace aster::win
