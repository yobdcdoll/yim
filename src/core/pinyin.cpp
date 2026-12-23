#include "pinyin.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <vector>

namespace yim {

namespace {

const wchar_t* const kSyllables[] = {
#include "core/pinyin_syllables.inc"
};

constexpr size_t kSyllableCount = sizeof(kSyllables) / sizeof(kSyllables[0]);
constexpr size_t kMaxSyllableLen = 6;

bool IsSyllableAt(const std::wstring& text, size_t pos, size_t len) {
    if (len == 0 || len > kMaxSyllableLen || pos + len > text.size()) return false;
    size_t lo = 0;
    size_t hi = kSyllableCount;
    while (lo < hi) {
        const size_t mid = lo + (hi - lo) / 2;
        const int cmp = text.compare(pos, len, kSyllables[mid]);
        if (cmp == 0) return true;
        if (cmp < 0) {
            hi = mid;
        } else {
            lo = mid + 1;
        }
    }
    return false;
}

}  // namespace

bool IsPinyinSyllable(const std::wstring& syllable) {
    if (syllable.empty() || syllable.size() > kMaxSyllableLen) return false;
    return IsSyllableAt(syllable, 0, syllable.size());
}

bool IsSegmentablePinyin(const std::wstring& pinyin) {
    if (pinyin.empty()) return false;
    const size_t n = pinyin.size();
    std::vector<uint8_t> reachable(n + 1, 0);
    reachable[0] = 1;
    for (size_t i = 0; i < n; ++i) {
        if (!reachable[i]) continue;
        const size_t maxLen = std::min(kMaxSyllableLen, n - i);
        for (size_t len = 1; len <= maxLen; ++len) {
            if (IsSyllableAt(pinyin, i, len)) reachable[i + len] = 1;
        }
    }
    return reachable[n] != 0;
}

bool MatchPinyinAbbreviation(const std::wstring& key, const std::wstring& input) {
    const size_t kn = key.size();
    const size_t in = input.size();
    if (kn == 0 || in == 0 || in > kn) return false;

    // Non-pinyin dictionary keys (e.g. hotword "yyds") are treated as a run of
    // single-letter syllables so their full spelling (and prefixes) still work.
    const bool allowSingleLetters = !IsSegmentablePinyin(key);

    std::vector<int8_t> memo((kn + 1) * (in + 1), -1);
    auto indexOf = [in](size_t kp, size_t ip) { return kp * (in + 1) + ip; };

    std::function<bool(size_t, size_t)> dfs = [&](size_t kp, size_t ip) -> bool {
        if (kp == kn) return ip == in;
        if (ip == in) return false;
        // Every remaining syllable consumes at least one key char and one input char.
        if (in - ip > kn - kp) return false;
        int8_t& cached = memo[indexOf(kp, ip)];
        if (cached != -1) return cached != 0;
        cached = 0;

        const size_t maxLen = std::min(kMaxSyllableLen, kn - kp);
        for (size_t len = 1; len <= maxLen; ++len) {
            const bool validToken = IsSyllableAt(key, kp, len) || (allowSingleLetters && len == 1);
            if (!validToken) continue;
            const size_t maxPart = std::min(len, in - ip);
            for (size_t part = 1; part <= maxPart; ++part) {
                // The input part must be a prefix of this syllable.
                if (key.compare(kp, part, input, ip, part) != 0) continue;
                if (dfs(kp + len, ip + part)) {
                    cached = 1;
                    return true;
                }
            }
        }
        return false;
    };
    return dfs(0, 0);
}

}  // namespace yim
