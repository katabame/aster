#pragma once

// Controls of the settings window (its test works them by these numbers).

namespace aster::win {

constexpr wchar_t kSettingsClass[] = L"AsterSettings";
constexpr wchar_t kWordClass[] = L"AsterSettingsWord";

enum SettingsControl : int {
    // (IDOK and IDCANCEL are 1 and 2.)
    kIdPages = 100,
    kIdApply,
    kIdKeyList,
    kIdKeyEdit,
    kIdKeySet,
    kIdKeyDefault,
    kIdBrowseRomaji,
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
    kIdOpenDictionaries,
    kIdBackup,
    kIdRestore,
    kIdGpuStatus,
    kIdSearch,
    kIdFound,
    kIdFoundStatus,
    // The window of one word.
    kIdReading = 200,
    kIdText,
    kIdPos,
    kIdComment,
    // The settings, in the order of kFields (main.cpp).
    kIdFirstField = 1000,
    kIdFirstLabel = 2000,
    kIdFirstColorButton = 3000, // chooses the color of the field
};

} // namespace aster::win
