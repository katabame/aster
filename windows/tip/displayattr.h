#pragma once

#include "tsfcompat.h"

namespace aster::win {

// The two looks of the composition: text being typed (dotted underline) and
// the segment being converted (thick underline).
enum class AttrKind { Input, Converted };

HRESULT createDisplayAttributeInfo(AttrKind kind, ITfDisplayAttributeInfo **out);
HRESULT createDisplayAttributeEnum(IEnumTfDisplayAttributeInfo **out);
const GUID &attributeGuid(AttrKind kind);

} // namespace aster::win
