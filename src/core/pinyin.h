// Pinyin syllable table + segmentation helpers for abbreviation matching.
//
// A dictionary pinyin key is stored without syllable separators (e.g. "zhongguo").
// Input matching supports full pinyin, initials, and mixed forms uniformly:
// the input is split into one non-empty prefix per syllable, so
//   nihao  -> ni + hao      (full)
//   nh     -> n  + h        (initials)
//   nhao   -> n  + hao      (initial + full)
//   zhg    -> zh + g        (zhong + guo)
//   wsm    -> w  + s  + m   (wei + shen + me)
// All possible syllable segmentations of the key are explored (e.g. "xian" can be
// [xian] or [xi, an], "fangan" can be [fan, gan] or [fang, an]), so ambiguous keys
// still match the intended shorthand.
#pragma once

#include <string>

namespace yim {

bool IsPinyinSyllable(const std::wstring& syllable);

// True when the entire lowercase ASCII string can be segmented into valid pinyin syllables.
bool IsSegmentablePinyin(const std::wstring& pinyin);

// True when `input` can be segmented into exactly one non-empty prefix per syllable of
// `key` (any valid syllable segmentation of the key is considered). Keys that are not
// pure Mandarin pinyin (hotwords such as "yyds", "shuanq", "citywalk") fall back to
// single-letter syllables so their full spelling still matches.
// Caller has already excluded exact and plain-prefix matches; `input` is lowercase a-z.
bool MatchPinyinAbbreviation(const std::wstring& key, const std::wstring& input);

// As above, but also tolerates a short (<= 2 letters) part that starts with the syllable's
// initial while differing in later letters (e.g. "juru" -> 进入 jinru / 加入 jiaru /
// 假如 jiaru / 卷入 juanru / 介入 jieru). Returns the minimum number of such fuzzy parts
// (0 = strict initials/mixed match), or -1 when the key does not match at all.
int MatchPinyinAbbreviationFuzzy(const std::wstring& key, const std::wstring& input);

}  // namespace yim
