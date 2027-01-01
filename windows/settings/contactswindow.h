#pragma once

#include "contacts.h"

#include <windows.h>

#include <vector>

namespace aster::win {

// Shows the names of an address book in a modal window, and returns those that are to become
// words (none: it was closed). `there`: how many the dictionary of names has already, which they
// take the place of.
std::vector<UserWord> chooseContacts(HWND owner, HFONT font, int dpi, const Contacts &contacts, size_t there);

} // namespace aster::win
