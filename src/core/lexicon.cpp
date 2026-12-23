#include "lexicon.h"

#include <algorithm>
#include <cmath>

#include "common/utf.h"
#include "core/pinyin.h"

namespace yim {

namespace {

constexpr wchar_t kKeySeparator = L'\x1f';

bool IsValidNormalizedPinyin(const std::wstring& p) {
    if (p.empty()) return false;
    for (wchar_t c : p) {
        if (c < L'a' || c > L'z') return false;
    }
    return true;
}

// Raw pinyin may contain ASCII letters and apostrophe syllable separators only.
bool IsValidRawPinyin(const std::string& rawUtf8) {
    std::wstring raw = Utf8ToWide(rawUtf8);
    bool hasLetter = false;
    for (wchar_t c : raw) {
        if ((c >= L'a' && c <= L'z') || (c >= L'A' && c <= L'Z')) {
            hasLetter = true;
        } else if (c != L'\'') {
            return false;
        }
    }
    return hasLetter;
}

}  // namespace

LexiconStore::LexiconStore(const std::wstring& dataDir) : dataDir_(dataDir) {}

void LexiconStore::SetDataDir(const std::wstring& dataDir) {
    std::lock_guard<std::mutex> lock(mutex_);
    dataDir_ = dataDir;
}

std::wstring LexiconStore::BasePath() const {
    return JoinPath(dataDir_, L"base_dict.json");
}

std::wstring LexiconStore::BaseTsvPath() const {
    return JoinPath(dataDir_, L"base_dict.tsv");
}

void LexiconStore::RebuildBaseBuckets() {
    for (auto& bucket : baseBuckets_) bucket.clear();
    for (auto& kv : base_) {
        if (kv.first.empty()) continue;
        const wchar_t c = kv.first[0];
        if (c >= L'a' && c <= L'z') {
            baseBuckets_[static_cast<size_t>(c - L'a')].push_back(&kv);
        }
    }
}

std::wstring LexiconStore::HotPath() const {
    return JoinPath(dataDir_, L"hotwords.json");
}

std::wstring LexiconStore::PersonalPath() const {
    return JoinPath(dataDir_, L"personal.json");
}

std::wstring LexiconStore::NormalizePinyin(const std::wstring& raw) {
    std::wstring out;
    out.reserve(raw.size());
    for (wchar_t c : raw) {
        if (c >= L'A' && c <= L'Z') {
            out.push_back(static_cast<wchar_t>(c - L'A' + L'a'));
        } else if (c >= L'a' && c <= L'z') {
            out.push_back(c);
        }
    }
    return out;
}

std::wstring LexiconStore::MakePersonalKey(const std::wstring& pinyin, const std::wstring& word) {
    std::wstring key;
    key.reserve(pinyin.size() + 1 + word.size());
    key.append(pinyin);
    key.push_back(kKeySeparator);
    key.append(word);
    return key;
}

bool LexiconStore::Initialize(std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (error) error->clear();
    bool baseOk = LoadBaseLocked(error);
    if (!baseOk) return false;

    std::string hotErr;
    if (!LoadHotLocked(&hotErr) && error && !hotErr.empty()) {
        *error += hotErr;
    }
    std::string personalErr;
    if (!LoadPersonalLocked(&personalErr) && error && !personalErr.empty()) {
        if (!error->empty()) error->push_back(';');
        *error += personalErr;
    }
    return true;
}

bool LexiconStore::LoadBase(std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    return LoadBaseLocked(error);
}

bool LexiconStore::LoadBaseLocked(std::string* error) {
    auto fail = [&](const std::string& msg) {
        if (error) *error = "base_dict load failed: " + msg;
        return false;
    };
    std::wstring path = BasePath();
    std::string bytes;
    if (!ReadFileBytes(path, &bytes)) return fail("cannot read " + WideToUtf8(path));
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    JsonValue doc;
    std::string parseErr;
    if (!JsonValue::Parse(bytes, &doc, &parseErr)) return fail("invalid JSON: " + parseErr);
    if (!doc.IsObject()) return fail("root must be an object");
    const JsonValue* entries = doc.Find("entries");
    if (!entries || !entries->IsArray()) return fail("missing entries array");

    std::unordered_map<std::wstring, std::vector<BaseEntry>> next;
    next.reserve(300000);
    auto addEntry = [&next](const std::wstring& pinyin, std::wstring word, double weight) {
        auto& bucket = next[pinyin];
        for (BaseEntry& existing : bucket) {
            if (existing.word == word) {
                existing.weight = std::max(existing.weight, weight);
                return false;
            }
        }
        bucket.push_back(BaseEntry{std::move(word), weight});
        return true;
    };

    size_t count = 0;
    for (const JsonValue& item : entries->Items()) {
        if (!item.IsObject()) continue;
        const JsonValue* pv = item.Find("pinyin");
        const JsonValue* wv = item.Find("word");
        if (!pv || !pv->IsString() || !wv || !wv->IsString()) continue;
        std::wstring pinyin = NormalizePinyin(Utf8ToWide(pv->AsString()));
        std::wstring word = Utf8ToWide(wv->AsString());
        if (!IsValidNormalizedPinyin(pinyin) || word.empty()) continue;
        double weight = JsonNumber(item, "weight", 100.0);
        if (!(weight >= 0.0)) weight = 0.0;
        addEntry(pinyin, std::move(word), weight);
        ++count;
    }

    // Optional complete lexicon (generated from jieba frequencies): TSV lines
    // "pinyin<TAB>word<TAB>weight"; '#' starts a comment line.
    const std::wstring tsvPath = BaseTsvPath();
    std::string tsvBytes;
    if (ReadFileBytes(tsvPath, &tsvBytes)) {
        size_t pos = 0;
        const size_t total = tsvBytes.size();
        while (pos < total) {
            size_t end = tsvBytes.find('\n', pos);
            if (end == std::string::npos) end = total;
            size_t lineEnd = end;
            if (lineEnd > pos && tsvBytes[lineEnd - 1] == '\r') --lineEnd;
            if (lineEnd > pos && tsvBytes[pos] != '#') {
                const size_t t1 = tsvBytes.find('\t', pos);
                const size_t t2 = (t1 != std::string::npos && t1 < lineEnd) ? tsvBytes.find('\t', t1 + 1)
                                                                             : std::string::npos;
                if (t1 != std::string::npos && t2 != std::string::npos && t2 < lineEnd) {
                    std::wstring pinyin;
                    pinyin.reserve(t1 - pos);
                    bool ok = true;
                    for (size_t i = pos; i < t1; ++i) {
                        unsigned char c = static_cast<unsigned char>(tsvBytes[i]);
                        if (c >= 'A' && c <= 'Z') c = static_cast<unsigned char>(c - 'A' + 'a');
                        if (c < 'a' || c > 'z') {
                            ok = false;
                            break;
                        }
                        pinyin.push_back(static_cast<wchar_t>(c));
                    }
                    double weight = 0.0;
                    bool hasDigit = false;
                    bool fraction = false;
                    double scale = 0.1;
                    if (ok && !pinyin.empty()) {
                        for (size_t i = t2 + 1; i < lineEnd; ++i) {
                            const char c = tsvBytes[i];
                            if (c >= '0' && c <= '9') {
                                hasDigit = true;
                                if (!fraction) {
                                    weight = weight * 10.0 + static_cast<double>(c - '0');
                                } else {
                                    weight += static_cast<double>(c - '0') * scale;
                                    scale *= 0.1;
                                }
                            } else if (c == '.' && !fraction) {
                                fraction = true;
                            } else {
                                ok = false;
                                break;
                            }
                        }
                    }
                    if (ok && hasDigit && weight >= 0.0) {
                        std::wstring word =
                            Utf8ToWide(std::string_view(tsvBytes).substr(t1 + 1, t2 - t1 - 1));
                        if (!word.empty()) {
                            addEntry(pinyin, std::move(word), weight);
                            ++count;
                        }
                    }
                }
            }
            pos = end + 1;
        }
    }

    if (next.empty()) return fail("dictionary has no valid entries");
    base_ = std::move(next);
    baseEntryCount_ = count;
    baseStamp_ = GetFileStamp(path);
    baseTsvStamp_ = GetFileStamp(tsvPath);
    baseLoaded_ = true;
    sentenceAbbrevIndexBuilt_ = false;
    sentenceAbbrevIndex_.clear();
    sentenceTypoIndex_.clear();
    RebuildBaseBuckets();
    return true;
}

void LexiconStore::ReloadBaseIfChangedLocked() {
    if (dataDir_.empty()) return;
    const FileStamp stamp = GetFileStamp(BaseTsvPath());
    if (stamp == baseTsvStamp_) return;
    std::string error;
    if (!LoadBaseLocked(&error)) {
        // Keep serving the previous snapshot; wait for the next file change.
        baseTsvStamp_ = stamp;
    }
}

bool LexiconStore::ValidateHotwordsDocument(const JsonValue& doc, HotwordsValidation* out,
                                            std::string* error) {
    auto fail = [&](const std::string& msg) {
        if (error) *error = msg;
        return false;
    };
    if (!doc.IsObject()) return fail("root must be an object");
    const JsonValue* schema = doc.Find("schema");
    if (!schema || !schema->IsNumber() || schema->AsNumber() != 1.0) {
        return fail("unsupported or missing schema (expected 1)");
    }
    const JsonValue* version = doc.Find("version");
    if (!version || !version->IsNumber() || version->AsNumber() < 1.0 ||
        std::floor(version->AsNumber()) != version->AsNumber()) {
        return fail("version must be a positive integer");
    }
    const JsonValue* entries = doc.Find("entries");
    if (!entries || !entries->IsArray()) return fail("missing entries array");
    if (entries->Items().empty()) return fail("entries must not be empty");

    HotwordsValidation result;
    result.version = static_cast<int>(version->AsNumber());
    result.updatedAt = JsonString(doc, "updated_at");
    result.source = JsonString(doc, "source");
    for (size_t i = 0; i < entries->Items().size(); ++i) {
        const JsonValue& item = entries->Items()[i];
        const std::string where = "entries[" + std::to_string(i) + "]";
        if (!item.IsObject()) return fail(where + " is not an object");
        std::string pinyinRaw = JsonString(item, "pinyin");
        std::string wordUtf8 = JsonString(item, "word");
        if (pinyinRaw.empty() || wordUtf8.empty()) return fail(where + " needs pinyin and word");
        if (!IsValidRawPinyin(pinyinRaw)) {
            return fail(where + " has invalid pinyin");
        }
        if (Utf8ToWide(wordUtf8).empty()) return fail(where + " has invalid UTF-8 word");
        const JsonValue* weight = item.Find("weight");
        if (weight && !weight->IsNumber()) return fail(where + " weight must be a number");
        if (weight && (weight->AsNumber() < 0.0 || weight->AsNumber() > 1000000.0)) {
            return fail(where + " weight out of range");
        }
    }
    result.entryCount = entries->Items().size();
    if (out) *out = result;
    if (error) error->clear();
    return true;
}

bool LexiconStore::ValidateHotwordsText(const std::string& jsonText, HotwordsValidation* out,
                                        std::string* error) {
    std::string text = jsonText;
    if (text.size() >= 3 && static_cast<unsigned char>(text[0]) == 0xEF &&
        static_cast<unsigned char>(text[1]) == 0xBB && static_cast<unsigned char>(text[2]) == 0xBF) {
        text.erase(0, 3);
    }
    JsonValue doc;
    std::string parseErr;
    if (!JsonValue::Parse(text, &doc, &parseErr)) {
        if (error) *error = "invalid JSON: " + parseErr;
        return false;
    }
    return ValidateHotwordsDocument(doc, out, error);
}

bool LexiconStore::ReloadHot(bool force, std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!force) {
        FileStamp current = GetFileStamp(HotPath());
        if (current == hotStamp_) return true;
    }
    return LoadHotLocked(error);
}

void LexiconStore::ReloadHotIfChanged() {
    std::lock_guard<std::mutex> lock(mutex_);
    ReloadHotIfChangedLocked();
}

void LexiconStore::ReloadHotIfChangedLocked() {
    FileStamp current = GetFileStamp(HotPath());
    if (current == hotStamp_) return;
    std::string err;
    LoadHotLocked(&err);
}

bool LexiconStore::LoadHotLocked(std::string* error) {
    std::wstring path = HotPath();
    FileStamp stamp = GetFileStamp(path);
    if (!stamp.exists) {
        // No hotword file yet: valid state, nothing to add.
        hot_.clear();
        sentenceAbbrevIndexBuilt_ = false;
        sentenceAbbrevIndex_.clear();
        sentenceTypoIndex_.clear();
        hotEntryCount_ = 0;
        hotVersion_ = 0;
        hotUpdatedAt_.clear();
        hotSource_.clear();
        hotError_.clear();
        hotStamp_ = stamp;
        if (error) error->clear();
        return true;
    }
    std::string bytes;
    if (!ReadFileBytes(path, &bytes)) {
        hotError_ = "hotwords load failed: cannot read " + WideToUtf8(path);
        if (error) *error = hotError_;
        return false;
    }
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    JsonValue doc;
    std::string parseErr;
    if (!JsonValue::Parse(bytes, &doc, &parseErr)) {
        hotError_ = "hotwords load failed: invalid JSON: " + parseErr;
        if (error) *error = hotError_;
        return false;
    }
    HotwordsValidation validation;
    std::string validationErr;
    if (!ValidateHotwordsDocument(doc, &validation, &validationErr)) {
        hotError_ = "hotwords load failed: " + validationErr;
        if (error) *error = hotError_;
        return false;
    }

    std::unordered_map<std::wstring, std::vector<HotEntry>> next;
    size_t count = 0;
    for (const JsonValue& item : doc.Find("entries")->Items()) {
        std::wstring pinyin = NormalizePinyin(Utf8ToWide(JsonString(item, "pinyin")));
        std::wstring word = Utf8ToWide(JsonString(item, "word"));
        double weight = JsonNumber(item, "weight", 500.0);
        if (weight < 0.0) weight = 0.0;
        std::wstring source = Utf8ToWide(JsonString(item, "source", validation.source));
        auto& bucket = next[pinyin];
        bool merged = false;
        for (HotEntry& existing : bucket) {
            if (existing.word == word) {
                existing.weight = std::max(existing.weight, weight);
                merged = true;
                break;
            }
        }
        if (!merged) bucket.push_back(HotEntry{word, weight, source});
        ++count;
    }
    hot_ = std::move(next);
    sentenceAbbrevIndexBuilt_ = false;
    sentenceAbbrevIndex_.clear();
    sentenceTypoIndex_.clear();
    hotEntryCount_ = count;
    hotVersion_ = validation.version;
    hotUpdatedAt_ = validation.updatedAt;
    hotSource_ = validation.source;
    hotError_.clear();
    hotStamp_ = stamp;
    if (error) error->clear();
    return true;
}

bool LexiconStore::LoadPersonal(std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    return LoadPersonalLocked(error);
}

bool LexiconStore::LoadPersonalLocked(std::string* error) {
    if (error) error->clear();
    std::wstring path = PersonalPath();
    std::string bytes;
    if (!ReadFileBytes(path, &bytes)) {
        personal_.clear();
        return true;  // First run: no personal dictionary yet.
    }
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        bytes.erase(0, 3);
    }
    JsonValue doc;
    std::string parseErr;
    if (!JsonValue::Parse(bytes, &doc, &parseErr)) {
        personal_.clear();
        if (error) *error = "personal.json ignored (invalid JSON: " + parseErr + ")";
        return false;
    }
    const JsonValue* entries = doc.IsObject() ? doc.Find("entries") : nullptr;
    if (!entries || !entries->IsArray()) {
        personal_.clear();
        if (error) *error = "personal.json ignored (missing entries array)";
        return false;
    }
    std::unordered_map<std::wstring, PersonalEntry> next;
    for (const JsonValue& item : entries->Items()) {
        if (!item.IsObject()) continue;
        std::wstring pinyin = NormalizePinyin(Utf8ToWide(JsonString(item, "pinyin")));
        std::wstring word = Utf8ToWide(JsonString(item, "word"));
        if (!IsValidNormalizedPinyin(pinyin) || word.empty()) continue;
        // Older builds could record raw-pinyin fallbacks (pinyin == word); ignore that noise.
        if (pinyin == word) continue;
        double countValue = JsonNumber(item, "count", 0.0);
        if (countValue < 1.0) continue;
        int count = static_cast<int>(std::min<double>(countValue, kMaxPersonalCount));
        int64_t lastUsed = static_cast<int64_t>(JsonNumber(item, "last_used", 0.0));
        next[MakePersonalKey(pinyin, word)] = PersonalEntry{count, lastUsed};
    }
    personal_ = std::move(next);
    return true;
}

bool LexiconStore::SavePersonal(std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    return SavePersonalLocked(error);
}

bool LexiconStore::SavePersonalLocked(std::string* error) {
    if (error) error->clear();
    JsonValue doc = JsonValue::MakeObject();
    doc["schema"] = JsonValue(1.0);
    doc["updated_at"] = JsonValue(Iso8601UtcNow());
    JsonValue entries = JsonValue::MakeArray();
    std::vector<std::pair<std::wstring, PersonalEntry>> sorted(personal_.begin(), personal_.end());
    std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) {
        if (a.second.count != b.second.count) return a.second.count > b.second.count;
        if (a.second.lastUsed != b.second.lastUsed) return a.second.lastUsed > b.second.lastUsed;
        return a.first < b.first;
    });
    for (const auto& kv : sorted) {
        size_t sep = kv.first.find(kKeySeparator);
        if (sep == std::wstring::npos) continue;
        JsonValue item = JsonValue::MakeObject();
        item["pinyin"] = JsonValue(WideToUtf8(kv.first.substr(0, sep)));
        item["word"] = JsonValue(WideToUtf8(kv.first.substr(sep + 1)));
        item["count"] = JsonValue(static_cast<double>(kv.second.count));
        item["last_used"] = JsonValue(static_cast<double>(kv.second.lastUsed));
        entries.Push(std::move(item));
    }
    doc["entries"] = std::move(entries);
    std::wstring path = PersonalPath();
    std::wstring text = Utf8ToWide(doc.Dump(2));
    text.push_back(L'\n');
    if (!AtomicWriteFile(path, text)) {
        if (error) *error = "failed to write " + WideToUtf8(path);
        return false;
    }
    return true;
}

std::vector<Candidate> LexiconStore::Query(const std::wstring& rawInput, size_t maxCandidates) {
    std::lock_guard<std::mutex> lock(mutex_);
    ReloadBaseIfChangedLocked();
    ReloadHotIfChangedLocked();

    std::vector<Candidate> results;
    std::wstring input = NormalizePinyin(rawInput);
    if (input.empty() || maxCandidates == 0) return results;

    // Match classification is shared by every entry with the same canonical pinyin key.
    enum class MatchKind { None, Exact, Prefix, Abbreviation };
    struct KeyMatch {
        MatchKind kind = MatchKind::None;
        double adjust = 0.0;
        int fuzzyParts = 0;
    };
    std::unordered_map<std::wstring, KeyMatch> keyMatches;
    keyMatches.reserve(1024 + hot_.size());
    auto classify = [&](const std::wstring& key) -> KeyMatch {
        auto it = keyMatches.find(key);
        if (it != keyMatches.end()) return it->second;
        KeyMatch match;
        // Every match form starts with input[0] and consumes at least as many key
        // characters as there are input characters, so other keys can be skipped early.
        if (key.empty() || key[0] != input[0] || input.size() > key.size()) {
            keyMatches.emplace(key, match);
            return match;
        }
        if (key == input) {
            match.kind = MatchKind::Exact;
            match.adjust = kExactBonus;
        } else {
            const bool plainPrefix = key.size() > input.size() && key.compare(0, input.size(), input) == 0;
            const double prefixAdjust =
                plainPrefix ? -kPrefixPenaltyPerChar * static_cast<double>(key.size() - input.size()) : 0.0;
            const int fuzzyParts = input.size() >= 2 ? MatchPinyinAbbreviationFuzzy(key, input) : -1;
            const bool abbreviation = fuzzyParts >= 0;
            const double abbreviationAdjust =
                abbreviation ? -(kAbbreviationPenalty + kFuzzyPartPenalty * static_cast<double>(fuzzyParts)) : 0.0;
            if (plainPrefix && (!abbreviation || prefixAdjust >= abbreviationAdjust)) {
                // Plain full-pinyin prefix (typing ahead, possibly mid-syllable).
                match.kind = MatchKind::Prefix;
                match.adjust = prefixAdjust;
            } else if (abbreviation) {
                // Initials, or a mix of full pinyin and initials (wsm / nhao / zhg / weism).
                // Short inexact parts are tolerated with an extra penalty (juru -> 进入/加入/
                // 假如/卷入/介入). An input like "sh" can be both a prefix (shi...) and
                // initials (shanghai); the better-scoring interpretation wins.
                match.kind = MatchKind::Abbreviation;
                match.adjust = abbreviationAdjust;
                match.fuzzyParts = fuzzyParts;
            }
        }
        keyMatches.emplace(key, match);
        return match;
    };

    struct Accum {
        std::wstring word;
        std::wstring pinyin;
        double base = 0.0;
        double hot = 0.0;
        double adjust = 0.0;
        bool exact = false;
        bool abbreviated = false;
        bool approximate = false;
        int personalCount = 0;
        int64_t lastUsed = 0;
    };
    std::unordered_map<std::wstring, Accum> merged;
    merged.reserve(64);

    auto add = [&](const std::wstring& key, const KeyMatch& match, const std::wstring& word, double baseWeight,
                   double hotWeight, int personalCount, int64_t lastUsed) {
        std::wstring id = MakePersonalKey(key, word);
        auto& acc = merged[id];
        if (acc.word.empty()) {
            acc.word = word;
            acc.pinyin = key;
            acc.adjust = match.adjust;
            acc.exact = (match.kind == MatchKind::Exact);
            acc.abbreviated = (match.kind == MatchKind::Abbreviation);
            acc.approximate = acc.abbreviated && match.fuzzyParts > 0;
        }
        acc.base += baseWeight;
        acc.hot += hotWeight;
        if (personalCount > 0) {
            // Personal entries are unique per (pinyin, word), so assignment is fine.
            acc.personalCount = personalCount;
            acc.lastUsed = lastUsed;
        }
    };

    // Every match form starts with the same initial letter, so only the matching
    // first-letter bucket of the (large) base lexicon needs to be examined.
    for (const auto* kv : baseBuckets_[static_cast<size_t>(input[0] - L'a')]) {
        const KeyMatch match = classify(kv->first);
        if (match.kind == MatchKind::None) continue;
        for (const BaseEntry& e : kv->second) add(kv->first, match, e.word, e.weight, 0.0, 0, 0);
    }
    for (const auto& kv : hot_) {
        const KeyMatch match = classify(kv.first);
        if (match.kind == MatchKind::None) continue;
        for (const HotEntry& e : kv.second) add(kv.first, match, e.word, 0.0, e.weight, 0, 0);
    }
    for (const auto& kv : personal_) {
        size_t sep = kv.first.find(kKeySeparator);
        if (sep == std::wstring::npos) continue;
        std::wstring key = kv.first.substr(0, sep);
        const KeyMatch match = classify(key);
        if (match.kind == MatchKind::None) continue;
        add(key, match, kv.first.substr(sep + 1), 0.0, 0.0, kv.second.count, kv.second.lastUsed);
    }

    results.reserve(merged.size());
    for (const auto& kv : merged) {
        const Accum& acc = kv.second;
        Candidate c;
        c.word = acc.word;
        c.pinyin = acc.pinyin;
        c.baseWeight = acc.base;
        c.hotWeight = acc.hot;
        c.personalCount = acc.personalCount;
        c.exact = acc.exact;
        c.abbreviated = acc.abbreviated;
        c.approximate = acc.approximate;
        // Fuzzy/approximate matches are ranked purely by dictionary weight/frequency. Boosting
        // them with personal counts would let loose matches (e.g. wsm -> 我们) hijack precise
        // abbreviations (wsm -> 为什么) once those words have been used before.
        if (c.personalCount > 0 && !c.approximate) {
            c.personalBoost = kPersonalWeight * std::log2(1.0 + static_cast<double>(c.personalCount));
        }
        // A hotword overrides the base weight of the same word instead of stacking on top
        // of it, so a hotword for a long word cannot outrank core prefix candidates just
        // by combining both weights (e.g. "n" should still surface 你 first, not 内卷).
        c.score = std::max(c.baseWeight, c.hotWeight) + c.personalBoost + acc.adjust;
        results.push_back(std::move(c));
    }

    // Full-pinyin exact matches always come first; everything else (plain prefixes,
    // abbreviation/mixed matches and typo corrections) competes by score, with prefixes
    // winning ties and typo corrections losing ties against normal matches.
    auto compareCandidates = [](const Candidate& a, const Candidate& b) {
        if (a.exact != b.exact) return a.exact;
        if (a.score != b.score) return a.score > b.score;
        if (a.abbreviated != b.abbreviated) return !a.abbreviated;
        if (a.approximate != b.approximate) return !a.approximate;
        if (a.typo != b.typo) return !a.typo;
        if (a.pinyin.size() != b.pinyin.size()) return a.pinyin.size() < b.pinyin.size();
        if (a.baseWeight != b.baseWeight) return a.baseWeight > b.baseWeight;
        return a.word < b.word;
    };
    std::sort(results.begin(), results.end(), compareCandidates);
    // Whole-pinyin sentence/phrase conversion: segment the input into dictionary words
    // (e.g. woxiangqubeijing -> 我想去北京, nihaoshijie -> 你好世界). Only kicks in when the
    // best segmentation has at least two words and the input is long enough to be a phrase
    // (>= 5 letters; 4-letter inputs like juru are single words and would otherwise be split
    // into two single-character words).
    if (input.size() >= 5) {
        std::vector<Candidate> sentences = BuildSentenceCandidatesLocked(input, 3);
        if (!sentences.empty()) {
            std::vector<Candidate> combined;
            combined.reserve(sentences.size() + results.size());
            auto alreadyHas = [&combined](const std::wstring& word) {
                for (const Candidate& c : combined) {
                    if (c.word == word) return true;
                }
                return false;
            };
            for (Candidate& s : sentences) {
                if (!alreadyHas(s.word)) combined.push_back(std::move(s));
            }
            for (Candidate& c : results) {
                if (!alreadyHas(c.word)) combined.push_back(std::move(c));
            }
            results = std::move(combined);
        }
    }
    // Single-word typo correction for common words: missing / extra / swapped / wrong
    // letter (e.g. kandso -> 看到, nihaoo -> 你好, zhognguo -> 中国, shjie -> 世界).
    // Typo candidates compete by score (penalty 330) instead of being force-prepended, so a
    // valid prefix/abbreviation (zhongg -> 中国, nhao -> 你好, zhguo -> 中国) keeps priority.
    if (input.size() >= 4 && input.size() <= 24 &&
        (results.empty() || (!results[0].exact && !results[0].sentence))) {
        std::vector<Candidate> typos = LookupTypoWordsLocked(input, kTypoPenalty);
        if (!typos.empty()) {
            bool added = false;
            for (Candidate& t : typos) {
                bool exists = false;
                for (const Candidate& c : results) {
                    if (c.word == t.word) {
                        exists = true;
                        break;
                    }
                }
                if (!exists) {
                    results.push_back(std::move(t));
                    added = true;
                }
                if (results.size() >= 64) break;
            }
            if (added) std::sort(results.begin(), results.end(), compareCandidates);
        }
    }
    if (results.size() > maxCandidates) results.resize(maxCandidates);
    return results;
}

namespace {

// Minimum effective weight for words indexed for abbreviation matches inside sentences.
constexpr double kSentenceAbbrevMinWeight = 700.0;
constexpr double kSentenceAbbrevPenalty = 400.0;
constexpr double kSentencePrefixPenalty = 30.0;
constexpr size_t kMaxAbbrevSegmentLen = 8;

// Optimal string alignment (restricted Damerau-Levenshtein) distance; used to verify
// one-typo candidates (insert / delete / substitute / adjacent swap).
int DamerauLevenshtein(const std::wstring& a, const std::wstring& b) {
    const size_t n = a.size(), m = b.size();
    if (n == 0) return static_cast<int>(m);
    if (m == 0) return static_cast<int>(n);
    std::vector<int> prev2(m + 1, 0), prev(m + 1, 0), cur(m + 1, 0);
    for (size_t j = 0; j <= m; ++j) prev[j] = static_cast<int>(j);
    for (size_t i = 1; i <= n; ++i) {
        cur[0] = static_cast<int>(i);
        for (size_t j = 1; j <= m; ++j) {
            const int cost = a[i - 1] == b[j - 1] ? 0 : 1;
            int best = std::min(prev[j] + 1, std::min(cur[j - 1] + 1, prev[j - 1] + cost));
            if (i > 1 && j > 1 && a[i - 1] == b[j - 2] && a[i - 2] == b[j - 1]) {
                best = std::min(best, prev2[j - 2] + 1);
            }
            cur[j] = best;
        }
        prev2 = prev;
        prev = cur;
    }
    return prev[m];
}

void CollectKeyInitials(const std::wstring& key, size_t pos, std::wstring& current,
                        std::vector<std::wstring>& signatures) {
    if (pos == key.size()) {
        if (!current.empty()) signatures.push_back(current);
        return;
    }
    const size_t maxLen = std::min<size_t>(6, key.size() - pos);
    for (size_t len = 1; len <= maxLen; ++len) {
        if (!IsPinyinSyllable(key.substr(pos, len))) continue;
        current.push_back(key[pos]);
        CollectKeyInitials(key, pos + len, current, signatures);
        current.pop_back();
    }
}

}  // namespace

void LexiconStore::EnsureSentenceAbbrevIndexLocked() {
    if (sentenceAbbrevIndexBuilt_) return;
    sentenceAbbrevIndex_.clear();
    sentenceTypoIndex_.clear();
    auto addWord = [&](const std::wstring& key, const std::wstring& word, double weight) {
        if (weight < kSentenceAbbrevMinWeight) return;
        if (key.empty() || !IsSegmentablePinyin(key)) return;
        std::vector<std::wstring> signatures;
        std::wstring current;
        CollectKeyInitials(key, 0, current, signatures);
        if (signatures.empty()) return;
        std::sort(signatures.begin(), signatures.end());
        signatures.erase(std::unique(signatures.begin(), signatures.end()), signatures.end());
        for (const std::wstring& sig : signatures) {
            // Single-syllable words are stored under their one-letter initial (used for
            // shortened prefix input such as sh -> 是 shi); multi-syllable words under
            // their full initials signature (e.g. shm -> sm for 什么 shenme).
            sentenceAbbrevIndex_[sig].push_back(SentenceWordRef{key, word, weight});
        }
    };
    auto addTypoWord = [&](const std::wstring& key, const std::wstring& word, double weight) {
        if (weight < kTypoMinWeight || key.size() < 3) return;
        const SentenceWordRef ref{key, word, weight};
        auto addTo = [&](const std::wstring& bucket) {
            if (bucket.empty()) return;
            auto& vec = sentenceTypoIndex_[bucket];
            for (SentenceWordRef& existing : vec) {
                if (existing.key == key && existing.word == word) {
                    if (weight > existing.weight) existing.weight = weight;
                    return;
                }
            }
            vec.push_back(ref);
        };
        addTo(key);
        std::wstring del;
        del.reserve(key.size() - 1);
        for (size_t i = 0; i < key.size(); ++i) {
            del.clear();
            del.append(key, 0, i);
            del.append(key, i + 1, std::wstring::npos);
            addTo(del);
        }
    };
    for (const auto& kv : base_) {
        for (const BaseEntry& e : kv.second) {
            addWord(kv.first, e.word, e.weight);
            addTypoWord(kv.first, e.word, e.weight);
        }
    }
    for (const auto& kv : hot_) {
        for (const HotEntry& e : kv.second) {
            addWord(kv.first, e.word, e.weight);
            addTypoWord(kv.first, e.word, e.weight);
        }
    }
    sentenceAbbrevIndexBuilt_ = true;
}

std::vector<Candidate> LexiconStore::CollectSentenceWordsLocked(const std::wstring& segment) {
    // Word options for one segment of sentence input (Candidate.word / .score = effective
    // weight): exact full-pinyin keys first, otherwise initials/mixed abbreviations from
    // the frequent-word index (e.g. shm -> 什么 shenme, sh+m).
    std::vector<Candidate> words;
    if (segment.empty()) return words;

    auto addWord = [&](const std::wstring& word, double weight, bool abbreviated, bool approximate) {
        for (Candidate& existing : words) {
            if (existing.word == word) {
                if (weight > existing.score) {
                    existing.score = weight;
                    existing.abbreviated = abbreviated;
                    existing.approximate = approximate;
                }
                return;
            }
        }
        Candidate c;
        c.word = word;
        c.pinyin = segment;
        c.score = weight;
        c.abbreviated = abbreviated;
        c.approximate = approximate;
        words.push_back(std::move(c));
    };

    const auto baseIt = base_.find(segment);
    if (baseIt != base_.end()) {
        for (const BaseEntry& e : baseIt->second) addWord(e.word, e.weight, false, false);
    }
    const auto hotIt = hot_.find(segment);
    if (hotIt != hot_.end()) {
        for (const HotEntry& e : hotIt->second) addWord(e.word, e.weight, false, false);
    }
    if (!words.empty()) {
        double bestExact = 0.0;
        for (const Candidate& c : words) bestExact = std::max(bestExact, c.score);
        // Common exact words are trusted; weak/rare exact matches (e.g. 被进 for "beijin") let
        // stronger abbreviation/typo corrections (北京) compete.
        if (bestExact >= 900.0 || (segment.size() >= 4 && bestExact >= kTypoMinWeight)) {
            std::sort(words.begin(), words.end(), [](const Candidate& a, const Candidate& b) {
                if (a.score != b.score) return a.score > b.score;
                return a.word < b.word;
            });
            if (words.size() > 2) words.resize(2);
            return words;
        }
    }

    if (segment.size() >= 2 && segment.size() <= kMaxAbbrevSegmentLen) {
        EnsureSentenceAbbrevIndexLocked();
        // Shortened single-syllable words: sh -> 是 (shi), ni... prefix of a common syllable.
        const auto singleIt = sentenceAbbrevIndex_.find(std::wstring(1, segment[0]));
        if (singleIt != sentenceAbbrevIndex_.end()) {
            for (const SentenceWordRef& ref : singleIt->second) {
                if (ref.key.size() >= segment.size() && ref.key.compare(0, segment.size(), segment) == 0) {
                    addWord(ref.word, ref.weight - kSentencePrefixPenalty, true, false);
                }
            }
        }
        const size_t tailBits = segment.size() - 1;
        const uint64_t combos = uint64_t{1} << tailBits;
        for (uint64_t mask = 1; mask < combos; ++mask) {
            std::wstring sig;
            sig.push_back(segment[0]);
            for (size_t bit = 0; bit < tailBits; ++bit) {
                if (mask & (uint64_t{1} << bit)) sig.push_back(segment[bit + 1]);
            }
            if (sig.size() < 2) continue;
            const auto idxIt = sentenceAbbrevIndex_.find(sig);
            if (idxIt == sentenceAbbrevIndex_.end()) continue;
            for (const SentenceWordRef& ref : idxIt->second) {
                const int fuzzyParts = MatchPinyinAbbreviationFuzzy(ref.key, segment);
                if (fuzzyParts < 0) continue;
                // Abbreviations inside a sentence are penalised more than standalone ones so
                // full-pinyin segmentations win when they exist; fuzzy parts cost extra.
                const double weight = ref.weight - kSentenceAbbrevPenalty - kFuzzyPartPenalty * fuzzyParts;
                addWord(ref.word, weight, true, fuzzyParts > 0);
            }
        }
    }

    // One-typo tolerance for full-pinyin words (e.g. beijin -> 北京, shjie -> 世界).
    if (segment.size() >= 4) {
        const std::vector<Candidate> typos = LookupTypoWordsLocked(segment, kSentenceTypoPenalty);
        for (const Candidate& t : typos) addWord(t.word, t.score, false, true);
    }

    std::sort(words.begin(), words.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score > b.score;
        return a.word < b.word;
    });
    if (words.size() > 2) words.resize(2);
    return words;
}

std::vector<Candidate> LexiconStore::LookupTypoWordsLocked(const std::wstring& input, double penalty) {
    std::vector<Candidate> out;
    if (input.size() < 4 || input.size() > 24) return out;
    EnsureSentenceAbbrevIndexLocked();
    auto considerBucket = [&](const std::wstring& bucket) {
        const auto it = sentenceTypoIndex_.find(bucket);
        if (it == sentenceTypoIndex_.end()) return;
        for (const SentenceWordRef& ref : it->second) {
            if (DamerauLevenshtein(input, ref.key) != 1) continue;
            const double score = ref.weight - penalty;
            Candidate* existing = nullptr;
            for (Candidate& c : out) {
                if (c.word == ref.word) {
                    existing = &c;
                    break;
                }
            }
            if (existing) {
                if (score > existing->score) {
                    existing->score = score;
                    existing->pinyin = ref.key;
                    existing->baseWeight = ref.weight;
                }
            } else {
                Candidate c;
                c.word = ref.word;
                c.pinyin = ref.key;
                c.score = score;
                c.baseWeight = ref.weight;
                c.typo = true;
                c.approximate = true;
                out.push_back(std::move(c));
            }
        }
    };
    considerBucket(input);
    for (size_t i = 0; i < input.size(); ++i) {
        std::wstring del = input.substr(0, i) + input.substr(i + 1);
        if (del.size() >= 3) considerBucket(del);
    }
    std::sort(out.begin(), out.end(), [](const Candidate& a, const Candidate& b) {
        if (a.score != b.score) return a.score > b.score;
        if (a.pinyin.size() != b.pinyin.size()) return a.pinyin.size() < b.pinyin.size();
        return a.word < b.word;
    });
    return out;
}

std::vector<Candidate> LexiconStore::BuildSentenceCandidatesLocked(const std::wstring& input, size_t maxSentences) {
    std::vector<Candidate> sentences;
    if (input.size() < 4 || maxSentences == 0) return sentences;

    struct Path {
        double score = 0.0;
        std::wstring text;
        int words = 0;
        int fullWords = 0;
    };
    constexpr size_t kMaxPathsPerPos = 3;
    const size_t n = input.size();
    std::vector<std::vector<Path>> best(n + 1);
    best[0].push_back(Path{0.0, std::wstring(), 0, 0});

    auto insertPath = [&](std::vector<Path>& list, Path&& candidate) {
        for (Path& existing : list) {
            if (existing.text == candidate.text) {
                if (candidate.score > existing.score) existing.score = candidate.score;
                return;
            }
        }
        list.push_back(std::move(candidate));
        std::sort(list.begin(), list.end(), [](const Path& a, const Path& b) {
            if (a.score != b.score) return a.score > b.score;
            if (a.fullWords != b.fullWords) return a.fullWords > b.fullWords;
            if (a.words != b.words) return a.words < b.words;
            return a.text < b.text;
        });
        if (list.size() > kMaxPathsPerPos) list.resize(kMaxPathsPerPos);
    };

    for (size_t pos = 0; pos < n; ++pos) {
        if (best[pos].empty()) continue;
        std::wstring segment;
        segment.reserve(std::min<size_t>(n - pos, 24));
        const size_t maxEnd = std::min(n, pos + 24);
        for (size_t end = pos + 1; end <= maxEnd; ++end) {
            segment.push_back(input[end - 1]);
            std::vector<Candidate> wordOptions = CollectSentenceWordsLocked(segment);
            if (wordOptions.empty()) continue;
            for (const Path& path : best[pos]) {
                for (const Candidate& option : wordOptions) {
                    Path next;
                    next.score = path.score + option.score - kSentenceWordPenalty;
                    next.words = path.words + 1;
                    next.fullWords = path.fullWords + (option.abbreviated ? 0 : 1);
                    next.text = path.text;
                    next.text += option.word;
                    insertPath(best[end], std::move(next));
                }
            }
        }
    }

    if (best[n].empty()) return sentences;
    if (best[n][0].words < 2) return sentences;
    for (const Path& path : best[n]) {
        // Require real full-pinyin words in the sentence (not just a chain of loose
        // abbreviations): keeps English/gibberish like citywalk from turning into Chinese.
        if (path.words < 2 || path.fullWords < 2) continue;
        Candidate c;
        c.word = path.text;
        c.pinyin = input;
        c.score = 1000000.0 + path.score;
        c.sentence = true;
        sentences.push_back(std::move(c));
        if (sentences.size() >= maxSentences) break;
    }
    return sentences;
}

bool LexiconStore::RecordCommit(const std::wstring& canonicalPinyin, const std::wstring& word,
                                std::string* error) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (error) error->clear();
    std::wstring pinyin = NormalizePinyin(canonicalPinyin);
    if (pinyin.empty() || word.empty()) {
        if (error) *error = "RecordCommit: empty pinyin or word";
        return false;
    }
    std::wstring key = MakePersonalKey(pinyin, word);
    auto& entry = personal_[key];
    if (entry.count < kMaxPersonalCount) ++entry.count;
    entry.lastUsed = static_cast<int64_t>(UnixTimeSeconds());
    return SavePersonalLocked(error);
}

LexiconStats LexiconStore::Stats() const {
    std::lock_guard<std::mutex> lock(mutex_);
    LexiconStats stats;
    stats.baseEntries = baseEntryCount_;
    stats.hotEntries = hotEntryCount_;
    stats.personalEntries = personal_.size();
    stats.hotVersion = hotVersion_;
    stats.hotUpdatedAt = hotUpdatedAt_;
    stats.hotSource = hotSource_;
    stats.hotError = hotError_;
    return stats;
}

}  // namespace yim
