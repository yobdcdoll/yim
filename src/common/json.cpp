#include "json.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <functional>

namespace yim {

namespace {

const std::string& EmptyString() {
    static const std::string kEmpty;
    return kEmpty;
}

const std::vector<JsonValue>& EmptyItems() {
    static const std::vector<JsonValue> kEmpty;
    return kEmpty;
}

void AppendUtf8(std::string* out, unsigned int cp) {
    if (cp <= 0x7F) {
        out->push_back(static_cast<char>(cp));
    } else if (cp <= 0x7FF) {
        out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp <= 0xFFFF) {
        out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out->push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

void EscapeString(const std::string& s, std::string* out) {
    out->push_back('"');
    for (unsigned char c : s) {
        switch (c) {
            case '"': out->append("\\\""); break;
            case '\\': out->append("\\\\"); break;
            case '\b': out->append("\\b"); break;
            case '\f': out->append("\\f"); break;
            case '\n': out->append("\\n"); break;
            case '\r': out->append("\\r"); break;
            case '\t': out->append("\\t"); break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out->append(buf);
                } else {
                    out->push_back(static_cast<char>(c));
                }
        }
    }
    out->push_back('"');
}

class Parser {
public:
    explicit Parser(const std::string& text) : text_(text) {}

    bool Parse(JsonValue* out, std::string* error) {
        SkipWs();
        if (!ParseValue(out, 0)) {
            if (error) *error = error_;
            return false;
        }
        SkipWs();
        if (pos_ != text_.size()) {
            if (error) *error = "unexpected trailing characters at offset " + std::to_string(pos_);
            return false;
        }
        return true;
    }

private:
    void SkipWs() {
        while (pos_ < text_.size()) {
            char c = text_[pos_];
            if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                ++pos_;
            } else {
                break;
            }
        }
    }

    bool Fail(const std::string& msg) {
        if (error_.empty()) error_ = msg + " at offset " + std::to_string(pos_);
        return false;
    }

    bool ParseValue(JsonValue* out, int depth) {
        if (depth > 64) return Fail("maximum nesting depth exceeded");
        if (pos_ >= text_.size()) return Fail("unexpected end of input");
        char c = text_[pos_];
        if (c == '{') return ParseObject(out, depth);
        if (c == '[') return ParseArray(out, depth);
        if (c == '"') {
            std::string s;
            if (!ParseString(&s)) return false;
            *out = JsonValue(std::move(s));
            return true;
        }
        if (c == 't') {
            if (text_.compare(pos_, 4, "true") == 0) { pos_ += 4; *out = JsonValue(true); return true; }
            return Fail("invalid literal");
        }
        if (c == 'f') {
            if (text_.compare(pos_, 5, "false") == 0) { pos_ += 5; *out = JsonValue(false); return true; }
            return Fail("invalid literal");
        }
        if (c == 'n') {
            if (text_.compare(pos_, 4, "null") == 0) { pos_ += 4; *out = JsonValue(); return true; }
            return Fail("invalid literal");
        }
        if (c == '-' || (c >= '0' && c <= '9')) return ParseNumber(out);
        return Fail("unexpected character");
    }

    bool ParseObject(JsonValue* out, int depth) {
        ++pos_;  // '{'
        JsonValue obj = JsonValue::MakeObject();
        SkipWs();
        if (pos_ < text_.size() && text_[pos_] == '}') {
            ++pos_;
            *out = std::move(obj);
            return true;
        }
        while (true) {
            SkipWs();
            if (pos_ >= text_.size() || text_[pos_] != '"') return Fail("expected string key");
            std::string key;
            if (!ParseString(&key)) return false;
            SkipWs();
            if (pos_ >= text_.size() || text_[pos_] != ':') return Fail("expected ':'");
            ++pos_;
            SkipWs();
            JsonValue val;
            if (!ParseValue(&val, depth + 1)) return false;
            obj[key] = std::move(val);
            SkipWs();
            if (pos_ >= text_.size()) return Fail("unterminated object");
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == '}') {
                ++pos_;
                *out = std::move(obj);
                return true;
            }
            return Fail("expected ',' or '}'");
        }
    }

    bool ParseArray(JsonValue* out, int depth) {
        ++pos_;  // '['
        JsonValue arr = JsonValue::MakeArray();
        SkipWs();
        if (pos_ < text_.size() && text_[pos_] == ']') {
            ++pos_;
            *out = std::move(arr);
            return true;
        }
        while (true) {
            SkipWs();
            JsonValue val;
            if (!ParseValue(&val, depth + 1)) return false;
            arr.Push(std::move(val));
            SkipWs();
            if (pos_ >= text_.size()) return Fail("unterminated array");
            if (text_[pos_] == ',') {
                ++pos_;
                continue;
            }
            if (text_[pos_] == ']') {
                ++pos_;
                *out = std::move(arr);
                return true;
            }
            return Fail("expected ',' or ']'");
        }
    }

    bool ParseHex4(unsigned int* out) {
        if (pos_ + 4 > text_.size()) return Fail("truncated unicode escape");
        unsigned int v = 0;
        for (int i = 0; i < 4; ++i) {
            char c = text_[pos_ + i];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= static_cast<unsigned int>(c - '0');
            else if (c >= 'a' && c <= 'f') v |= static_cast<unsigned int>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= static_cast<unsigned int>(c - 'A' + 10);
            else return Fail("invalid unicode escape");
        }
        pos_ += 4;
        *out = v;
        return true;
    }

    bool ParseString(std::string* out) {
        ++pos_;  // opening quote
        while (pos_ < text_.size()) {
            unsigned char c = static_cast<unsigned char>(text_[pos_++]);
            if (c == '"') return true;
            if (c < 0x20) return Fail("unescaped control character in string");
            if (c != '\\') {
                out->push_back(static_cast<char>(c));
                continue;
            }
            if (pos_ >= text_.size()) return Fail("unterminated escape");
            char esc = text_[pos_++];
            switch (esc) {
                case '"': out->push_back('"'); break;
                case '\\': out->push_back('\\'); break;
                case '/': out->push_back('/'); break;
                case 'b': out->push_back('\b'); break;
                case 'f': out->push_back('\f'); break;
                case 'n': out->push_back('\n'); break;
                case 'r': out->push_back('\r'); break;
                case 't': out->push_back('\t'); break;
                case 'u': {
                    unsigned int cp = 0;
                    if (!ParseHex4(&cp)) return false;
                    if (cp >= 0xD800 && cp <= 0xDBFF) {
                        if (pos_ + 2 > text_.size() || text_[pos_] != '\\' || text_[pos_ + 1] != 'u') {
                            return Fail("missing low surrogate");
                        }
                        pos_ += 2;
                        unsigned int low = 0;
                        if (!ParseHex4(&low)) return false;
                        if (low < 0xDC00 || low > 0xDFFF) return Fail("invalid low surrogate");
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
                        return Fail("unexpected low surrogate");
                    }
                    AppendUtf8(out, cp);
                    break;
                }
                default:
                    return Fail("invalid escape sequence");
            }
        }
        return Fail("unterminated string");
    }

    bool ParseNumber(JsonValue* out) {
        size_t start = pos_;
        if (text_[pos_] == '-') ++pos_;
        if (pos_ >= text_.size()) return Fail("invalid number");
        if (text_[pos_] == '0') {
            ++pos_;
        } else if (text_[pos_] >= '1' && text_[pos_] <= '9') {
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        } else {
            return Fail("invalid number");
        }
        if (pos_ < text_.size() && text_[pos_] == '.') {
            ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') return Fail("invalid fraction");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        if (pos_ < text_.size() && (text_[pos_] == 'e' || text_[pos_] == 'E')) {
            ++pos_;
            if (pos_ < text_.size() && (text_[pos_] == '+' || text_[pos_] == '-')) ++pos_;
            if (pos_ >= text_.size() || text_[pos_] < '0' || text_[pos_] > '9') return Fail("invalid exponent");
            while (pos_ < text_.size() && text_[pos_] >= '0' && text_[pos_] <= '9') ++pos_;
        }
        std::string token = text_.substr(start, pos_ - start);
        char* end = nullptr;
        double d = std::strtod(token.c_str(), &end);
        if (end != token.c_str() + token.size() || !std::isfinite(d)) return Fail("invalid number value");
        *out = JsonValue(d);
        return true;
    }

    const std::string& text_;
    size_t pos_ = 0;
    std::string error_;
};

}  // namespace

JsonValue::JsonValue() = default;
JsonValue::JsonValue(bool value) : type_(Type::Bool), bool_(value) {}
JsonValue::JsonValue(double value) : type_(Type::Number), number_(value) {}
JsonValue::JsonValue(std::string value) : type_(Type::String), string_(std::move(value)) {}
JsonValue::JsonValue(const char* value) : type_(Type::String), string_(value ? value : "") {}

JsonValue JsonValue::MakeArray() {
    JsonValue v;
    v.type_ = Type::Array;
    return v;
}

JsonValue JsonValue::MakeObject() {
    JsonValue v;
    v.type_ = Type::Object;
    return v;
}

bool JsonValue::AsBool(bool fallback) const {
    return type_ == Type::Bool ? bool_ : fallback;
}

double JsonValue::AsNumber(double fallback) const {
    return type_ == Type::Number ? number_ : fallback;
}

const std::string& JsonValue::AsString() const {
    return type_ == Type::String ? string_ : EmptyString();
}

const std::vector<JsonValue>& JsonValue::Items() const {
    return type_ == Type::Array ? array_ : EmptyItems();
}

std::vector<JsonValue>& JsonValue::MutableItems() {
    if (type_ != Type::Array) {
        type_ = Type::Array;
        array_.clear();
    }
    return array_;
}

const JsonValue* JsonValue::Find(const std::string& key) const {
    if (type_ != Type::Object) return nullptr;
    auto it = object_.find(key);
    return it == object_.end() ? nullptr : &it->second;
}

JsonValue& JsonValue::operator[](const std::string& key) {
    if (type_ != Type::Object) {
        type_ = Type::Object;
        object_.clear();
    }
    return object_[key];
}

void JsonValue::Push(JsonValue value) {
    MutableItems().push_back(std::move(value));
}

std::string JsonValue::Dump(int indent) const {
    std::string out;
    std::function<void(const JsonValue&, int)> dump = [&](const JsonValue& val, int depth) {
        switch (val.type_) {
            case Type::Null:
                out.append("null");
                break;
            case Type::Bool:
                out.append(val.bool_ ? "true" : "false");
                break;
            case Type::Number: {
                char buf[64];
                if (!std::isfinite(val.number_)) {
                    out.append("null");
                    break;
                }
                if (std::floor(val.number_) == val.number_ && std::fabs(val.number_) < 9007199254740992.0) {
                    std::snprintf(buf, sizeof(buf), "%.0f", val.number_);
                } else {
                    std::snprintf(buf, sizeof(buf), "%.10g", val.number_);
                }
                out.append(buf);
                break;
            }
            case Type::String:
                EscapeString(val.string_, &out);
                break;
            case Type::Array: {
                if (val.array_.empty()) { out.append("[]"); break; }
                out.push_back('[');
                for (size_t i = 0; i < val.array_.size(); ++i) {
                    if (i) out.push_back(',');
                    if (indent > 0) {
                        out.push_back('\n');
                        out.append(static_cast<size_t>(depth + 1) * static_cast<size_t>(indent), ' ');
                    }
                    dump(val.array_[i], depth + 1);
                }
                if (indent > 0) {
                    out.push_back('\n');
                    out.append(static_cast<size_t>(depth) * static_cast<size_t>(indent), ' ');
                }
                out.push_back(']');
                break;
            }
            case Type::Object: {
                if (val.object_.empty()) { out.append("{}"); break; }
                out.push_back('{');
                bool first = true;
                for (const auto& kv : val.object_) {
                    if (!first) out.push_back(',');
                    first = false;
                    if (indent > 0) {
                        out.push_back('\n');
                        out.append(static_cast<size_t>(depth + 1) * static_cast<size_t>(indent), ' ');
                    }
                    EscapeString(kv.first, &out);
                    out.push_back(':');
                    if (indent > 0) out.push_back(' ');
                    dump(kv.second, depth + 1);
                }
                if (indent > 0) {
                    out.push_back('\n');
                    out.append(static_cast<size_t>(depth) * static_cast<size_t>(indent), ' ');
                }
                out.push_back('}');
                break;
            }
        }
    };
    dump(*this, 0);
    return out;
}

bool JsonValue::Parse(const std::string& text, JsonValue* out, std::string* error) {
    if (!out) return false;
    Parser parser(text);
    JsonValue value;
    if (!parser.Parse(&value, error)) return false;
    *out = std::move(value);
    return true;
}

std::string JsonString(const JsonValue& object, const std::string& key, const std::string& fallback) {
    const JsonValue* v = object.Find(key);
    return (v && v->IsString()) ? v->AsString() : fallback;
}

double JsonNumber(const JsonValue& object, const std::string& key, double fallback) {
    const JsonValue* v = object.Find(key);
    return (v && v->IsNumber()) ? v->AsNumber() : fallback;
}

bool JsonBool(const JsonValue& object, const std::string& key, bool fallback) {
    const JsonValue* v = object.Find(key);
    return (v && v->IsBool()) ? v->AsBool() : fallback;
}

}  // namespace yim
