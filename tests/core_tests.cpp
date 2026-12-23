// Unit tests for YIM's dependency-free core layer. Run via `ctest` or yim_core_tests.exe.
#include <cstdio>
#include <string>
#include <vector>

#include "common/json.h"
#include "common/paths.h"
#include "common/utf.h"
#include "core/lexicon.h"
#include "core/pinyin.h"

using namespace yim;

static int g_checks = 0;
static int g_failures = 0;

#define CHECK(cond)                                                                      \
    do {                                                                                 \
        ++g_checks;                                                                      \
        if (!(cond)) {                                                                   \
            ++g_failures;                                                                \
            std::fwprintf(stderr, L"FAIL %ls:%d: %ls\n", __FILEW__, __LINE__, L#cond);   \
        }                                                                                \
    } while (0)

#define CHECK_EQ_W(actual, expected)                                                               \
    do {                                                                                           \
        ++g_checks;                                                                                \
        std::wstring a_ = (actual);                                                                \
        std::wstring e_ = (expected);                                                              \
        if (a_ != e_) {                                                                            \
            ++g_failures;                                                                          \
            std::fwprintf(stderr, L"FAIL %ls:%d: got [%ls], expected [%ls]\n", __FILEW__, __LINE__, \
                          a_.c_str(), e_.c_str());                                                 \
        }                                                                                          \
    } while (0)

namespace {

std::wstring SourceFile(const wchar_t* name) {
    return JoinPath(Utf8ToWide(YIM_SOURCE_DATA_DIR), name);
}

void CopyRaw(const std::wstring& from, const std::wstring& to) {
    std::string bytes;
    bool ok = ReadFileBytes(from, &bytes);
    CHECK(ok);
    if (ok) CHECK(AtomicWriteFile(to, bytes));
}

void CopyBaseFiles(const std::wstring& dir) {
    CopyRaw(SourceFile(L"base_dict.json"), JoinPath(dir, L"base_dict.json"));
    CopyRaw(SourceFile(L"base_dict.tsv"), JoinPath(dir, L"base_dict.tsv"));
}

bool ContainsWord(const std::vector<Candidate>& candidates, const std::wstring& word);

bool WriteRaw(const std::wstring& path, const std::string& text) {
    return AtomicWriteFile(path, text);
}

std::wstring MakeTestDir(const std::wstring& root, const wchar_t* name) {
    std::wstring dir = JoinPath(root, name);
    EnsureDirectory(dir);
    return dir;
}

void TestJson() {
    JsonValue value;
    std::string error;
    CHECK(JsonValue::Parse("{\"a\":1,\"b\":[true,null,\"x\\n\\u4f60\\u597d\"],\"c\":{\"k\":-2.5e1}}", &value, &error));
    CHECK(value.IsObject());
    CHECK(value.Find("a") && value.Find("a")->AsNumber() == 1.0);
    const JsonValue* b = value.Find("b");
    CHECK(b && b->IsArray() && b->Items().size() == 3);
    if (b && b->Items().size() == 3) {
        CHECK(b->Items()[0].AsBool());
        CHECK(b->Items()[1].IsNull());
        CHECK_EQ_W(Utf8ToWide(b->Items()[2].AsString()), L"x\n你好");
    }
    CHECK(value.Find("c") && value.Find("c")->Find("k")->AsNumber() == -25.0);

    // Round trip serialization.
    std::string dumped = value.Dump(2);
    JsonValue reparsed;
    CHECK(JsonValue::Parse(dumped, &reparsed, &error));
    CHECK(reparsed.Find("b") && reparsed.Find("b")->Items().size() == 3);

    // Escapes, including surrogate pair -> UTF-8 -> UTF-16.
    JsonValue emoji;
    CHECK(JsonValue::Parse("\"\\ud83d\\ude00\"", &emoji, &error));
    CHECK_EQ_W(Utf8ToWide(emoji.AsString()), L"😀");

    // Invalid inputs are rejected cleanly.
    std::vector<std::string> invalid = {"", "{", "{\"a\":}", "[1,]", "\"unterminated", "01", "{\"a\":1} extra", "\"\\ud800\""};
    for (const std::string& s : invalid) {
        JsonValue bad;
        CHECK(!JsonValue::Parse(s, &bad, &error));
    }

    // Object/array builders.
    JsonValue obj = JsonValue::MakeObject();
    obj["entries"] = JsonValue::MakeArray();
    JsonValue item = JsonValue::MakeObject();
    item["word"] = JsonValue("你好");
    item["count"] = JsonValue(3.0);
    obj["entries"].Push(std::move(item));
    CHECK(obj.Dump(0) == "{\"entries\":[{\"count\":3,\"word\":\"你好\"}]}");
}

void TestNormalize() {
    CHECK_EQ_W(LexiconStore::NormalizePinyin(L"Ni3 Hao!"), L"nihao");
    CHECK_EQ_W(LexiconStore::NormalizePinyin(L"  zhōng  "), L"zhng");
    CHECK(LexiconStore::NormalizePinyin(L"123").empty());
}

void TestValidation() {
    std::string bytes;
    CHECK(ReadFileBytes(SourceFile(L"hotwords.seed.json"), &bytes));
    HotwordsValidation info;
    std::string error;
    CHECK(LexiconStore::ValidateHotwordsText(bytes, &info, &error));
    CHECK(info.version == 1);
    CHECK(info.entryCount == 16);

    CHECK(LexiconStore::ValidateHotwordsText(
        "{\"schema\":1,\"version\":2,\"entries\":[{\"pinyin\":\"nihao\",\"word\":\"你好\",\"weight\":5}]}", &info, &error));
    CHECK(info.version == 2 && info.entryCount == 1);

    CHECK(!LexiconStore::ValidateHotwordsText(
        "{\"schema\":2,\"version\":2,\"entries\":[{\"pinyin\":\"nihao\",\"word\":\"你好\",\"weight\":5}]}", &info, &error));
    CHECK(!LexiconStore::ValidateHotwordsText(
        "{\"schema\":1,\"version\":0,\"entries\":[{\"pinyin\":\"nihao\",\"word\":\"你好\"}]}", &info, &error));
    CHECK(!LexiconStore::ValidateHotwordsText(
        "{\"schema\":1,\"version\":1,\"entries\":[]}", &info, &error));
    CHECK(!LexiconStore::ValidateHotwordsText(
        "{\"schema\":1,\"version\":1,\"entries\":[{\"pinyin\":\"ni hao!\",\"word\":\"你好\"}]}", &info, &error));
    CHECK(!LexiconStore::ValidateHotwordsText(
        "{\"schema\":1,\"version\":1,\"entries\":[{\"pinyin\":\"nihao\",\"word\":\"\"}]}", &info, &error));
    CHECK(!LexiconStore::ValidateHotwordsText(
        "{\"schema\":1,\"version\":1,\"entries\":[{\"pinyin\":\"nihao\",\"word\":\"你好\",\"weight\":\"high\"}]}", &info, &error));
    CHECK(!LexiconStore::ValidateHotwordsText("not json", &info, &error));
}

void TestBaseAndRanking(const std::wstring& tempRoot) {
    std::wstring dir = MakeTestDir(tempRoot, L"base_ranking");
    CopyBaseFiles(dir);
    CopyRaw(SourceFile(L"hotwords.seed.json"), JoinPath(dir, L"hotwords.json"));

    LexiconStore store(dir);
    std::string error;
    CHECK(store.Initialize(&error));
    CHECK(error.empty());
    LexiconStats stats = store.Stats();
    CHECK(stats.baseEntries > 200);
    CHECK(stats.hotEntries == 16);
    CHECK(stats.hotVersion == 1);

    auto nihao = store.Query(L"nihao");
    CHECK(!nihao.empty());
    CHECK_EQ_W(nihao[0].word, L"你好");
    CHECK(nihao[0].exact);
    CHECK(nihao[0].baseWeight == 1000.0);
    bool hasNihaoVariant = false;
    for (const auto& c : nihao) {
        if (c.word == L"拟好") hasNihaoVariant = true;
    }
    CHECK(hasNihaoVariant);
    // Exact-pinyin words (你好, 拟好, 泥号) come before the prefix prediction 你好吗.
    CHECK(nihao.size() >= 4 && nihao[3].word == L"你好吗" && !nihao[3].exact);

    auto p = store.Query(L"pinyin");
    CHECK(!p.empty());
    CHECK_EQ_W(p[0].word, L"拼音");

    auto tige = store.Query(L"tigejianyi");
    CHECK(!tige.empty());
    CHECK_EQ_W(tige[0].word, L"提个建议");

    auto ni = store.Query(L"ni");
    CHECK(!ni.empty());
    CHECK_EQ_W(ni[0].word, L"你");
    CHECK(ni.size() <= LexiconStore::kDefaultMaxCandidates);
    // With the complete lexicon there are many exact single-character "ni" words, so
    // prefix prediction 你好 no longer fits in the default 9-slot page; ask for more.
    CHECK(ContainsWord(store.Query(L"ni", 50), L"你好"));

    auto n = store.Query(L"n");
    CHECK(!n.empty());
    CHECK_EQ_W(n[0].word, L"你");

    auto zundu = store.Query(L"zundu");
    CHECK(!zundu.empty());
    CHECK_EQ_W(zundu[0].word, L"尊嘟");
    CHECK(zundu[0].hotWeight == 900.0);
    auto zundujiadu = store.Query(L"zundujiadu");
    CHECK(!zundujiadu.empty());
    CHECK_EQ_W(zundujiadu[0].word, L"尊嘟假嘟");
    CHECK(zundujiadu[0].hotWeight == 950.0);

    auto yyds = store.Query(L"YYDS");  // case-insensitive
    CHECK(!yyds.empty());
    CHECK_EQ_W(yyds[0].word, L"永远的神");

    auto prefixed = store.Query(L"zhongg");
    CHECK(!prefixed.empty());
    CHECK_EQ_W(prefixed[0].word, L"中国");

    CHECK(store.Query(L"vvvvvv").empty());
    CHECK(store.Query(L"").empty());
    CHECK(store.Query(L"123").empty());
    CHECK(store.Query(L"nihao", 1).size() == 1);

    // Appending to base_dict.tsv is noticed lazily by the next query (no restart/reload call).
    std::string tsvBytes;
    CHECK(ReadFileBytes(JoinPath(dir, L"base_dict.tsv"), &tsvBytes));
    tsvBytes += "qiqiqu\t测试新增\t900\n";
    CHECK(WriteRaw(JoinPath(dir, L"base_dict.tsv"), tsvBytes));
    auto appended = store.Query(L"qiqiqu");
    CHECK(!appended.empty());
    CHECK_EQ_W(appended[0].word, L"测试新增");
    CHECK(appended[0].exact);
}

void TestPersonal(const std::wstring& tempRoot) {
    std::wstring dir = MakeTestDir(tempRoot, L"personal");
    CopyBaseFiles(dir);
    CopyRaw(SourceFile(L"hotwords.seed.json"), JoinPath(dir, L"hotwords.json"));

    LexiconStore store(dir);
    std::string error;
    CHECK(store.Initialize(&error));
    auto before = store.Query(L"nihao");
    CHECK(!before.empty() && before[0].word == L"你好");

    // One commit of the second candidate should promote it above the base favourite.
    CHECK(store.RecordCommit(L"nihao", L"拟好", &error));
    auto after = store.Query(L"nihao");
    CHECK(after.size() >= 2);
    CHECK_EQ_W(after[0].word, L"拟好");
    CHECK(after[0].personalCount == 1);
    CHECK(after[0].personalBoost == LexiconStore::kPersonalWeight);
    CHECK(after[1].word == L"你好");

    // Persisted to disk.
    std::string bytes;
    CHECK(ReadFileBytes(JoinPath(dir, L"personal.json"), &bytes));
    CHECK(bytes.find("拟好") != std::string::npos);
    CHECK(bytes.find("\"count\": 1") != std::string::npos);

    // A fresh store (simulating a new host process) loads the personal dictionary and keeps the order.
    LexiconStore reopened(dir);
    CHECK(reopened.Initialize(&error));
    auto reopenedResult = reopened.Query(L"nihao");
    CHECK(!reopenedResult.empty());
    CHECK_EQ_W(reopenedResult[0].word, L"拟好");
    CHECK(reopenedResult[0].personalCount == 1);
    CHECK(reopened.Stats().personalEntries == 1);

    // A second commit increases the count; prefix query on a shorter input also sees it.
    CHECK(store.RecordCommit(L"nihao", L"拟好", &error));
    auto twice = store.Query(L"nihao");
    CHECK(twice[0].personalCount == 2);
    CHECK(twice[0].personalBoost > LexiconStore::kPersonalWeight * 1.5);
    auto shortInput = store.Query(L"nih");
    CHECK(!shortInput.empty());
    CHECK_EQ_W(shortInput[0].word, L"拟好");

    // Personal entries survive even if the word is not in base/hot (novel word via hotword that later disappears).
    // Corrupt personal.json should not crash; it resets to empty and init still succeeds.
    WriteRaw(JoinPath(dir, L"personal.json"), "{broken");
    LexiconStore corrupt(dir);
    error.clear();
    CHECK(corrupt.Initialize(&error));
    CHECK(!error.empty());
    CHECK(corrupt.Stats().personalEntries == 0);
    CHECK(corrupt.Query(L"nihao")[0].word == L"你好");

    // Legacy raw-pinyin records (pinyin == word) are ignored and do not pollute ranking.
    WriteRaw(JoinPath(dir, L"personal.json"),
             "{\"schema\":1,\"entries\":[{\"pinyin\":\"tigejianyi\",\"word\":\"tigejianyi\",\"count\":9},"
             "{\"pinyin\":\"nihao\",\"word\":\"拟好\",\"count\":1}]}");
    LexiconStore cleaned(dir);
    error.clear();
    CHECK(cleaned.Initialize(&error));
    CHECK(cleaned.Stats().personalEntries == 1);
    auto cleanedResult = cleaned.Query(L"tigejianyi");
    CHECK(!cleanedResult.empty());
    CHECK_EQ_W(cleanedResult[0].word, L"提个建议");
}

void TestHotReload(const std::wstring& tempRoot) {
    std::wstring dir = MakeTestDir(tempRoot, L"hot_reload");
    CopyBaseFiles(dir);
    CopyRaw(SourceFile(L"hotwords.seed.json"), JoinPath(dir, L"hotwords.json"));

    LexiconStore store(dir);
    std::string error;
    CHECK(store.Initialize(&error));
    CHECK(store.Query(L"citywalk").empty());
    auto before = store.Query(L"chengshi");
    CHECK(!before.empty());
    CHECK_EQ_W(before[0].word, L"城市");
    CHECK(before[0].hotWeight == 400.0);

    // Simulate what yim_service.exe does after fetching a new snapshot: atomic file replace.
    std::string v2;
    CHECK(ReadFileBytes(SourceFile(L"hotwords.v2.sample.json"), &v2));
    CHECK(WriteRaw(JoinPath(dir, L"hotwords.json"), v2));

    // Query notices the changed file stamp and reloads lazily. Base already contains 城市,
    // so the hotword 城市漫步 is merged into the candidate list rather than replacing it.
    auto after = store.Query(L"chengshi");
    CHECK(after.size() >= 2);
    bool sawCity = false;
    bool sawCityWalk = false;
    for (const Candidate& c : after) {
        if (c.word == L"城市") sawCity = true;
        if (c.word == L"城市漫步") {
            sawCityWalk = true;
            CHECK(c.hotWeight == 900.0);
        }
    }
    CHECK(sawCity && sawCityWalk);
    auto fullWalk = store.Query(L"chengshimanbu");
    CHECK(!fullWalk.empty());
    CHECK_EQ_W(fullWalk[0].word, L"城市漫步");
    auto citywalk = store.Query(L"citywalk");
    CHECK(!citywalk.empty());
    CHECK_EQ_W(citywalk[0].word, L"城市漫步");
    auto qingxu = store.Query(L"qingxu");
    CHECK(!qingxu.empty());
    CHECK_EQ_W(qingxu[0].word, L"情绪价值");
    CHECK(store.Stats().hotVersion == 2);

    // Invalid hotword file: keep serving the last good snapshot and report the error.
    CHECK(WriteRaw(JoinPath(dir, L"hotwords.json"), "{\"schema\":1,\"version\":3,\"entries\":[]}"));
    auto still = store.Query(L"citywalk");
    CHECK(!still.empty());
    CHECK_EQ_W(still[0].word, L"城市漫步");
    CHECK(!store.Stats().hotError.empty());

    // Missing hotwords.json entirely: base dictionary still works.
    DeleteFileW(JoinPath(dir, L"hotwords.json").c_str());
    auto baseOnly = store.Query(L"nihao");
    CHECK(!baseOnly.empty());
    CHECK_EQ_W(baseOnly[0].word, L"你好");
    CHECK(store.Stats().hotEntries == 0);
}

bool ContainsWord(const std::vector<Candidate>& candidates, const std::wstring& word) {
    for (const Candidate& c : candidates) {
        if (c.word == word) return true;
    }
    return false;
}

void TestPinyinMatching() {
    // Syllable segmentation and abbreviation/mixed matching primitives.
    CHECK(IsPinyinSyllable(L"zhong"));
    CHECK(IsPinyinSyllable(L"guo"));
    CHECK(!IsPinyinSyllable(L"q"));
    CHECK(IsSegmentablePinyin(L"zhongguo"));
    CHECK(IsSegmentablePinyin(L"tigejianyi"));
    CHECK(!IsSegmentablePinyin(L"yyds"));  // non-pinyin hotword key falls back to single letters
    CHECK(MatchPinyinAbbreviation(L"zhongguo", L"zg"));
    CHECK(MatchPinyinAbbreviation(L"zhongguo", L"zhg"));
    CHECK(MatchPinyinAbbreviation(L"zhongguo", L"zhongg"));
    CHECK(MatchPinyinAbbreviation(L"zhongguo", L"zhguo"));
    CHECK(MatchPinyinAbbreviation(L"nihao", L"nh"));
    CHECK(MatchPinyinAbbreviation(L"nihao", L"nih"));
    CHECK(MatchPinyinAbbreviation(L"nihao", L"nhao"));
    CHECK(MatchPinyinAbbreviation(L"weishenme", L"wsm"));
    CHECK(MatchPinyinAbbreviation(L"weishenme", L"weism"));
    CHECK(MatchPinyinAbbreviation(L"fangan", L"fg"));   // [fan, gan]
    CHECK(MatchPinyinAbbreviation(L"fangan", L"fga"));  // [fan, ga]
    CHECK(MatchPinyinAbbreviation(L"xian", L"xa"));     // [xi, an]
    CHECK(MatchPinyinAbbreviation(L"yyds", L"yyds"));   // single-letter fallback
    // Short inexact parts: "ju" loosely matches jia/jin (fuzzy), "juan" stays strict.
    CHECK(MatchPinyinAbbreviationFuzzy(L"jiaru", L"juru") == 1);
    CHECK(MatchPinyinAbbreviationFuzzy(L"juanru", L"juru") == 0);
    CHECK(MatchPinyinAbbreviationFuzzy(L"juren", L"juru") == 1);
    CHECK(MatchPinyinAbbreviationFuzzy(L"jing", L"juru") == -1);  // no fuzzy match for single-syllable keys
    CHECK(MatchPinyinAbbreviation(L"nihao", L"nhx"));             // hx loosely matches hao
    CHECK(!MatchPinyinAbbreviation(L"zhongguo", L"xx"));
    CHECK(!MatchPinyinAbbreviation(L"nihao", L"zz"));
}

void TestAbbreviations(const std::wstring& tempRoot) {
    std::wstring dir = MakeTestDir(tempRoot, L"abbreviations");
    CopyBaseFiles(dir);
    CopyRaw(SourceFile(L"hotwords.seed.json"), JoinPath(dir, L"hotwords.json"));

    LexiconStore store(dir);
    std::string error;
    CHECK(store.Initialize(&error));

    // Pure initials.
    auto wsm = store.Query(L"wsm");
    CHECK(!wsm.empty());
    CHECK_EQ_W(wsm[0].word, L"为什么");
    CHECK(wsm[0].abbreviated && !wsm[0].exact);

    auto nh = store.Query(L"nh");
    CHECK(!nh.empty());
    CHECK_EQ_W(nh[0].word, L"你好");
    CHECK(nh[0].abbreviated);
    auto nhAll = store.Query(L"nh", 100);
    CHECK(nhAll.size() > 8);  // full dictionary yields many initials matches

    auto zg = store.Query(L"zg");
    CHECK(!zg.empty());
    CHECK_EQ_W(zg[0].word, L"中国");
    CHECK(zg[0].abbreviated);
    CHECK(ContainsWord(zg, L"这个"));

    auto bzd = store.Query(L"bzd");
    CHECK(!bzd.empty());
    CHECK_EQ_W(bzd[0].word, L"不知道");
    CHECK(bzd[0].abbreviated);

    auto zd = store.Query(L"zd");
    CHECK(zd.size() >= 2);
    CHECK_EQ_W(zd[0].word, L"知道");
    CHECK(ContainsWord(zd, L"尊嘟"));  // hotword abbreviation

    // Full pinyin remains available and exact-ranked.
    auto full = store.Query(L"weishenme");
    CHECK(!full.empty());
    CHECK_EQ_W(full[0].word, L"为什么");
    CHECK(full[0].exact && !full[0].abbreviated);

    // Expanded common-word dictionary: full pinyin / initials that were missing before.
    auto kandao = store.Query(L"kandao");
    CHECK(!kandao.empty());
    CHECK_EQ_W(kandao[0].word, L"看到");
    CHECK(kandao[0].exact);
    auto sm = store.Query(L"sm");
    CHECK(sm.size() >= 5);
    CHECK_EQ_W(sm[0].word, L"什么");
    CHECK(ContainsWord(sm, L"说明"));
    CHECK(ContainsWord(sm, L"生命"));
    auto smAll = store.Query(L"sm", 50);
    CHECK(smAll.size() >= 15);
    CHECK(ContainsWord(smAll, L"扫描"));
    CHECK(ContainsWord(smAll, L"神秘"));
    CHECK(ContainsWord(smAll, L"数码"));
    auto yh = store.Query(L"yh");
    CHECK(ContainsWord(yh, L"银行"));
    auto yy = store.Query(L"yy");
    CHECK(ContainsWord(yy, L"音乐"));
    // "juru" is itself the full pinyin of 沮洳 (ju + ru), so that exact match ranks first;
    // fuzzy short-part tolerance still adds 进入, 加入, 假如, 卷入, 介入 ... behind it.
    auto juru = store.Query(L"juru", 50);
    CHECK(juru.size() >= 5);
    CHECK_EQ_W(juru[0].word, L"沮洳");
    CHECK(juru[0].exact && !juru[0].abbreviated && !juru[0].approximate);
    CHECK(ContainsWord(juru, L"加入"));
    CHECK(ContainsWord(juru, L"进入"));
    CHECK(ContainsWord(juru, L"假如"));
    CHECK(ContainsWord(juru, L"介入"));
    CHECK(ContainsWord(juru, L"卷入"));
    bool jiaruApproximate = false;
    bool juanruStrict = false;
    for (const Candidate& c : juru) {
        if (c.word == L"加入" && c.abbreviated && c.approximate) jiaruApproximate = true;
        if (c.word == L"卷入" && c.abbreviated && !c.approximate) juanruStrict = true;
    }
    CHECK(jiaruApproximate);
    CHECK(juanruStrict);

    // Whole-sentence / long-phrase conversion (full pinyin segmented into multiple words).
    auto s1 = store.Query(L"woxiangqubeijing");
    CHECK(!s1.empty());
    CHECK_EQ_W(s1[0].word, L"我想去北京");
    CHECK(s1[0].sentence);
    auto s2 = store.Query(L"jintiantianqizhenhao");
    CHECK(!s2.empty());
    CHECK_EQ_W(s2[0].word, L"今天天气真好");
    CHECK(s2[0].sentence);
    auto s3 = store.Query(L"nihaoshijie");
    CHECK(!s3.empty());
    CHECK_EQ_W(s3[0].word, L"你好世界");
    CHECK(s3[0].sentence);
    CHECK(s3.size() >= 2);  // alternative segmentations offered too
    auto s4 = store.Query(L"woaibeijing");
    CHECK(!s4.empty());
    CHECK_EQ_W(s4[0].word, L"我爱北京");
    auto s5 = store.Query(L"wobuzhidao");
    CHECK(!s5.empty());
    CHECK_EQ_W(s5[0].word, L"我不知道");
    auto s6 = store.Query(L"womenyiqiqu");
    CHECK(!s6.empty());
    CHECK_EQ_W(s6[0].word, L"我们一起去");
    // Sentences may mix full pinyin and abbreviations (shm = 什么, shen+me initials).
    auto sMix = store.Query(L"nishuoshishm");
    CHECK(!sMix.empty());
    CHECK_EQ_W(sMix[0].word, L"你说是什么");
    CHECK(sMix[0].sentence);
    auto sMix2 = store.Query(L"womenzoule");
    CHECK(!sMix2.empty());
    CHECK_EQ_W(sMix2[0].word, L"我们走了");
    CHECK(sMix2[0].sentence);
    // Shortened single-syllable word (sh -> 是 shi) plus colloquial reading shei -> 谁.
    auto sMix3 = store.Query(L"nishshei");
    CHECK(!sMix3.empty());
    CHECK_EQ_W(sMix3[0].word, L"你是谁");
    CHECK(sMix3[0].sentence);
    auto shei = store.Query(L"shei");
    CHECK(!shei.empty());
    CHECK_EQ_W(shei[0].word, L"谁");
    CHECK(shei[0].exact);

    // One-typo tolerance: missing / extra / swapped / substituted letter.
    auto typo1 = store.Query(L"kandso");   // substitution a -> s
    CHECK(!typo1.empty());
    CHECK_EQ_W(typo1[0].word, L"看到");
    auto typo2 = store.Query(L"nihaoo");   // extra letter
    CHECK(!typo2.empty());
    CHECK_EQ_W(typo2[0].word, L"你好");
    CHECK(typo2[0].typo);
    auto typo3 = store.Query(L"zhognguo");  // swapped adjacent letters
    CHECK(!typo3.empty());
    CHECK_EQ_W(typo3[0].word, L"中国");
    CHECK(typo3[0].typo);
    auto typo4 = store.Query(L"shjie");    // missing letter
    CHECK(!typo4.empty());
    CHECK_EQ_W(typo4[0].word, L"世界");
    auto typo5 = store.Query(L"beijign");  // swap at the end
    CHECK(!typo5.empty());
    CHECK_EQ_W(typo5[0].word, L"北京");
    CHECK(typo5[0].sentence == false);
    // Typo tolerance inside sentences.
    auto sTypo1 = store.Query(L"woxiangqubeijin");   // missing g in beijing
    CHECK(!sTypo1.empty());
    CHECK_EQ_W(sTypo1[0].word, L"我想去北京");
    CHECK(sTypo1[0].sentence);
    auto sTypo2 = store.Query(L"woxiangqubeijign");  // swapped g/n in beijing
    CHECK(!sTypo2.empty());
    CHECK_EQ_W(sTypo2[0].word, L"我想去北京");
    auto sTypo3 = store.Query(L"jintiantianqizhenha");  // missing o in hao
    CHECK(!sTypo3.empty());
    CHECK_EQ_W(sTypo3[0].word, L"今天天气真好");
    // Single-word queries are unaffected by sentence conversion.
    auto single = store.Query(L"nihao");
    CHECK(!single.empty());
    CHECK_EQ_W(single[0].word, L"你好");
    CHECK(!single[0].sentence);
    auto kandaoBack = store.Query(L"kandao");
    CHECK(!kandaoBack.empty());
    CHECK_EQ_W(kandaoBack[0].word, L"看到");
    CHECK(!kandaoBack[0].sentence);

    // Mixed full pinyin + initials.
    auto weism = store.Query(L"weism");
    CHECK(!weism.empty());
    CHECK_EQ_W(weism[0].word, L"为什么");
    CHECK(weism[0].abbreviated && !weism[0].exact);

    auto nhao = store.Query(L"nhao");
    CHECK(!nhao.empty());
    CHECK_EQ_W(nhao[0].word, L"你好");
    CHECK(nhao[0].abbreviated);

    auto zhg = store.Query(L"zhg");
    CHECK(!zhg.empty());
    CHECK_EQ_W(zhg[0].word, L"中国");
    CHECK(zhg[0].abbreviated);

    auto zhguo = store.Query(L"zhguo");
    CHECK(!zhguo.empty());
    CHECK_EQ_W(zhguo[0].word, L"中国");
    CHECK(zhguo[0].abbreviated);

    auto nhm = store.Query(L"nhm");
    CHECK(!nhm.empty());
    CHECK_EQ_W(nhm[0].word, L"你好吗");
    CHECK(nhm[0].abbreviated);

    // Full-prefix classification is kept for inputs that are prefixes of the full pinyin.
    auto nih = store.Query(L"nih");
    CHECK(!nih.empty());
    CHECK_EQ_W(nih[0].word, L"你好");
    CHECK(!nih[0].abbreviated);

    auto zhongg = store.Query(L"zhongg");
    CHECK(!zhongg.empty());
    CHECK_EQ_W(zhongg[0].word, L"中国");
    CHECK(!zhongg[0].abbreviated);

    // "sh" is both a full-pinyin prefix (是/时/...) and an abbreviation (上海 shanghai).
    auto sh = store.Query(L"sh");
    CHECK(!sh.empty());
    CHECK(ContainsWord(sh, L"上海"));
    bool shanghaiAbbreviated = false;
    for (const Candidate& c : sh) {
        if (c.word == L"上海") shanghaiAbbreviated = c.abbreviated;
    }
    CHECK(shanghaiAbbreviated);

    // Hotwords with non-pinyin keys still match their full spelling and usable shorthands.
    auto yyds = store.Query(L"yyds");
    CHECK(!yyds.empty());
    CHECK_EQ_W(yyds[0].word, L"永远的神");
    CHECK(yyds[0].exact);
    auto yyd = store.Query(L"yyd");  // plain prefix of the hotword key
    CHECK(ContainsWord(yyd, L"永远的神"));
    auto zdjd = store.Query(L"zdjd");
    CHECK(!zdjd.empty());
    CHECK_EQ_W(zdjd[0].word, L"尊嘟假嘟");
    CHECK(zdjd[0].abbreviated);
    auto bbql = store.Query(L"bbql");
    CHECK(!bbql.empty());
    CHECK_EQ_W(bbql[0].word, L"芭比Q了");
    CHECK(bbql[0].abbreviated);
    auto sq = store.Query(L"sq");
    CHECK(ContainsWord(sq, L"栓Q"));
    auto shuanq = store.Query(L"shuanq");
    CHECK(!shuanq.empty());
    CHECK_EQ_W(shuanq[0].word, L"栓Q");
    CHECK(shuanq[0].exact);

    // No syllable starts with "v", so this cannot match even with fuzzy tolerance.
    CHECK(store.Query(L"vvv").empty());
    CHECK(store.Query(L"vvvvvv").empty());

    // Personal frequency must not let a loose/fuzzy match jump ahead of a precise abbreviation.
    // ("nhm" -> 你好吗 strictly; 你好 only matches approximately.)
    CHECK(store.RecordCommit(L"nihao", L"你好"));
    CHECK(store.RecordCommit(L"nihao", L"你好"));
    auto nhmAfter = store.Query(L"nhm");
    CHECK(!nhmAfter.empty());
    CHECK_EQ_W(nhmAfter[0].word, L"你好吗");
    bool fuzzyNotBoosted = false;
    for (const Candidate& c : nhmAfter) {
        if (c.word == L"你好" && c.approximate) {
            fuzzyNotBoosted = (c.personalBoost == 0.0);
        }
    }
    CHECK(fuzzyNotBoosted);
}

void TestMissingBase(const std::wstring& tempRoot) {
    std::wstring dir = MakeTestDir(tempRoot, L"missing_base");
    std::wstring stale = JoinPath(dir, L"base_dict.json");
    DeleteFileW(stale.c_str());
    LexiconStore store(dir);
    std::string error;
    CHECK(!store.Initialize(&error));
    CHECK(!error.empty());
}

}  // namespace

int wmain() {
    wchar_t tempPath[MAX_PATH];
    DWORD n = GetTempPathW(MAX_PATH, tempPath);
    CHECK(n > 0 && n < MAX_PATH);
    wchar_t leaf[64];
    std::swprintf(leaf, 64, L"yim_core_tests_%lu_%llu", GetCurrentProcessId(),
                  static_cast<unsigned long long>(GetTickCount64()));
    std::wstring tempRoot = JoinPath(tempPath, leaf);
    EnsureDirectory(tempRoot);

    TestJson();
    TestNormalize();
    TestValidation();
    TestBaseAndRanking(tempRoot);
    TestPersonal(tempRoot);
    TestHotReload(tempRoot);
    TestPinyinMatching();
    TestAbbreviations(tempRoot);
    TestMissingBase(tempRoot);

    std::wprintf(L"core_tests: %d checks, %d failures\n", g_checks, g_failures);
    if (g_failures == 0) {
        // Best-effort cleanup.
        std::wstring cmd = L"cmd /c rmdir /s /q \"" + tempRoot + L"\"";
        _wsystem(cmd.c_str());
    } else {
        std::fwprintf(stderr, L"Test artifacts kept at: %ls\n", tempRoot.c_str());
    }
    return g_failures == 0 ? 0 : 1;
}
