// Developer diagnostic: query the lexicon the same way the TIP does.
// Usage: yim_lexquery [--data-dir DIR] <input> [maxCandidates]
#include <windows.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

#include "common/paths.h"
#include "common/utf.h"
#include "core/lexicon.h"

using namespace yim;

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::wstring dataDir = GetYimDataDir();
    std::wstring input;
    size_t maxCandidates = 20;
    for (int i = 1; i < argc; ++i) {
        std::wstring arg = argv[i];
        if (arg == L"--data-dir" && i + 1 < argc) {
            dataDir = argv[++i];
        } else if (input.empty()) {
            input = arg;
        } else {
            maxCandidates = static_cast<size_t>(_wtoi(arg.c_str()));
        }
    }
    if (input.empty()) {
        std::printf("usage: yim_lexquery [--data-dir DIR] <input> [maxCandidates]\n");
        return 2;
    }
    LexiconStore store(dataDir);
    std::string error;
    if (!store.Initialize(&error)) {
        std::printf("init failed: %s\n", error.c_str());
        return 1;
    }
    const LexiconStats stats = store.Stats();
    std::printf("base=%zu hot=%zu personal=%zu hotVersion=%d\n", stats.baseEntries, stats.hotEntries,
                stats.personalEntries, stats.hotVersion);
    const auto results = store.Query(input, maxCandidates);
    int index = 0;
    for (const Candidate& c : results) {
        std::printf("%2d. %-12s pinyin=%-18s score=%7.1f base=%6.1f hot=%5.1f personal=%2d exact=%d abbrev=%d approx=%d raw=%d\n",
                    ++index, WideToUtf8(c.word).c_str(), WideToUtf8(c.pinyin).c_str(), c.score, c.baseWeight,
                    c.hotWeight, c.personalCount, c.exact ? 1 : 0, c.abbreviated ? 1 : 0, c.approximate ? 1 : 0,
                    c.rawFallback ? 1 : 0);
    }
    if (results.empty()) std::printf("(no results)\n");
    return 0;
}
