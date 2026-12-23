// Lexicon layer: base dictionary + incremental hotword dictionary + personal
// frequency dictionary, with a single ranking function shared by all sources.
//
// Storage is plain UTF-8 JSON under the YIM data directory:
//   base_dict.json   read-only base dictionary (installed with the app)
//   hotwords.json    hotword snapshot written by yim_service.exe (never by the TIP)
//   personal.json    per-user commit counts written by the TIP
//
// The TSF DLL only reads/writes these local files. Network updates happen in the
// background service, which replaces hotwords.json atomically.
#pragma once

#include <array>
#include <cstdint>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#include "common/json.h"
#include "common/paths.h"

namespace yim {

struct Candidate {
    std::wstring word;
    std::wstring pinyin;  // canonical dictionary key that produced this candidate
    double score = 0.0;
    double baseWeight = 0.0;
    double hotWeight = 0.0;
    double personalBoost = 0.0;
    int personalCount = 0;
    bool exact = false;        // full pinyin key equals the typed input
    bool abbreviated = false;  // matched via initials / mixed full-pinyin + initials
    bool approximate = false;  // abbreviation used at least one fuzzy (inexact short) part
    bool sentence = false;     // multi-word sentence/phrase conversion candidate
    bool typo = false;         // matched after a one-edit typo correction (missing/extra/swapped/wrong letter)
    bool rawFallback = false;  // synthesized by the TIP when no dictionary match exists
};

struct LexiconStats {
    size_t baseEntries = 0;
    size_t hotEntries = 0;
    size_t personalEntries = 0;
    int hotVersion = 0;
    std::string hotUpdatedAt;
    std::string hotSource;
    std::string hotError;
};

struct HotwordsValidation {
    int version = 0;
    std::string updatedAt;
    std::string source;
    size_t entryCount = 0;
};

class LexiconStore {
public:
    // Ranking constants (documented in README).
    static constexpr double kExactBonus = 120.0;
    static constexpr double kPrefixPenaltyPerChar = 12.0;
    static constexpr double kAbbreviationPenalty = 40.0;
    // Extra penalty per inexact ("fuzzy") short syllable part, e.g. ju -> jia in "juru" -> 加入.
    // Kept large enough that precise prefixes / strict abbreviations (e.g. bbql -> 芭比Q了)
    // stay ahead of loose approximations, while fuzzy candidates still fill in when needed.
    static constexpr double kFuzzyPartPenalty = 150.0;
    // Per-word cost for multi-word sentence segmentation: preferring fewer/longer words
    // makes 你好+世界 beat 你+好+世界 when converting a whole pinyin sentence.
    static constexpr double kSentenceWordPenalty = 1080.0;
    // One-typo tolerance (missing / extra / swapped / substituted letter) over common words.
    static constexpr double kTypoPenalty = 330.0;
    static constexpr double kSentenceTypoPenalty = 330.0;
    static constexpr double kTypoMinWeight = 700.0;
    static constexpr double kPersonalWeight = 1000.0;
    static constexpr size_t kDefaultMaxCandidates = 9;
    static constexpr int kMaxPersonalCount = 1000000;

    LexiconStore() = default;
    explicit LexiconStore(const std::wstring& dataDir);

    void SetDataDir(const std::wstring& dataDir);
    const std::wstring& dataDir() const { return dataDir_; }

    std::wstring BasePath() const;
    std::wstring BaseTsvPath() const;
    std::wstring HotPath() const;
    std::wstring PersonalPath() const;

    // Loads base (fatal on failure), then hot and personal (non-fatal warnings are
    // appended to *error). Returns false only if the base dictionary cannot be used.
    bool Initialize(std::string* error = nullptr);

    // Cheap stat-based reload check; safe to call at the start of every query.
    void ReloadHotIfChanged();

    bool ReloadHot(bool force = false, std::string* error = nullptr);
    bool LoadBase(std::string* error = nullptr);
    bool LoadPersonal(std::string* error = nullptr);
    bool SavePersonal(std::string* error = nullptr);

    // Exact, plain-prefix, initials (缩写) and mixed full-pinyin/initials lookup over
    // all three sources, merged and ranked.
    std::vector<Candidate> Query(const std::wstring& rawInput,
                                 size_t maxCandidates = kDefaultMaxCandidates);

    // Records a committed candidate under its canonical pinyin key and persists personal.json.
    bool RecordCommit(const std::wstring& canonicalPinyin, const std::wstring& word,
                      std::string* error = nullptr);

    LexiconStats Stats() const;

    // Normalizes user input: lowercase ASCII letters only ('a'-'z').
    static std::wstring NormalizePinyin(const std::wstring& raw);

    // Structural validation used by the service before replacing hotwords.json.
    static bool ValidateHotwordsDocument(const JsonValue& doc, HotwordsValidation* out,
                                         std::string* error = nullptr);
    static bool ValidateHotwordsText(const std::string& jsonText, HotwordsValidation* out,
                                     std::string* error = nullptr);

private:
    struct BaseEntry {
        std::wstring word;
        double weight = 0.0;
    };
    struct HotEntry {
        std::wstring word;
        double weight = 0.0;
        std::wstring source;
    };
    struct PersonalEntry {
        int count = 0;
        int64_t lastUsed = 0;
    };
    struct SentenceWordRef {
        std::wstring key;
        std::wstring word;
        double weight = 0.0;
    };
    std::unordered_map<std::wstring, std::vector<SentenceWordRef>> sentenceAbbrevIndex_;
    std::unordered_map<std::wstring, std::vector<SentenceWordRef>> sentenceTypoIndex_;
    bool sentenceAbbrevIndexBuilt_ = false;

    bool LoadBaseLocked(std::string* error);
    void RebuildBaseBuckets();
    void ReloadBaseIfChangedLocked();
    // Multi-word sentence/phrase conversion over the full dictionary (full pinyin input).
    std::vector<Candidate> BuildSentenceCandidatesLocked(const std::wstring& input, size_t maxSentences);
    // Index of frequent words by syllable initials (e.g. 什么 -> "sm") so sentences can mix
    // full pinyin with abbreviations like "nishuoshishm" -> 你说是什么.
    std::vector<Candidate> CollectSentenceWordsLocked(const std::wstring& segment);
    std::vector<Candidate> LookupTypoWordsLocked(const std::wstring& input, double penalty);
    void EnsureSentenceAbbrevIndexLocked();
    bool LoadHotLocked(std::string* error);
    bool LoadPersonalLocked(std::string* error);
    bool SavePersonalLocked(std::string* error);
    void ReloadHotIfChangedLocked();
    static std::wstring MakePersonalKey(const std::wstring& pinyin, const std::wstring& word);

    mutable std::mutex mutex_;
    std::wstring dataDir_;
    std::unordered_map<std::wstring, std::vector<BaseEntry>> base_;
    // First-letter index over base_ (pointers stay valid because base_ is immutable after load).
    std::array<std::vector<const std::pair<const std::wstring, std::vector<BaseEntry>>*>, 26> baseBuckets_;
    std::unordered_map<std::wstring, std::vector<HotEntry>> hot_;
    std::unordered_map<std::wstring, PersonalEntry> personal_;

    FileStamp baseStamp_;
    FileStamp baseTsvStamp_;
    FileStamp hotStamp_;
    int hotVersion_ = 0;
    std::string hotUpdatedAt_;
    std::string hotSource_;
    std::string hotError_;
    size_t baseEntryCount_ = 0;
    size_t hotEntryCount_ = 0;
    bool baseLoaded_ = false;
};

}  // namespace yim
