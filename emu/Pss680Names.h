#pragma once
#include <array>

namespace pss680 {

const char* voiceName(int index0to99);
const char* voiceCategory(int index0to99);
const char* styleName(int index0to99);
const char* drumPadName(int set0to3, int pad0to7);
const char* drumPadShortName(int set0to3, int pad0to7);
const char* effectName(int effect0to5);
const char* synthParamName(int param0to8);
const char* funcParamName(int func0to6);
const char* sinTblName(int tbl0to3);

} // namespace pss680
