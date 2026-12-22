// Minimal JSON DOM/parser/serializer used by YIM's lexicons, IPC and service.
// Kept dependency-free so both the TSF DLL and the background service can use it.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace yim {

class JsonValue {
public:
    enum class Type { Null, Bool, Number, String, Array, Object };

    JsonValue();
    explicit JsonValue(bool value);
    explicit JsonValue(double value);
    explicit JsonValue(std::string value);
    JsonValue(const char* value);

    static JsonValue MakeArray();
    static JsonValue MakeObject();

    Type type() const { return type_; }
    bool IsNull() const { return type_ == Type::Null; }
    bool IsBool() const { return type_ == Type::Bool; }
    bool IsNumber() const { return type_ == Type::Number; }
    bool IsString() const { return type_ == Type::String; }
    bool IsArray() const { return type_ == Type::Array; }
    bool IsObject() const { return type_ == Type::Object; }

    bool AsBool(bool fallback = false) const;
    double AsNumber(double fallback = 0.0) const;
    const std::string& AsString() const;

    const std::vector<JsonValue>& Items() const;
    std::vector<JsonValue>& MutableItems();

    const JsonValue* Find(const std::string& key) const;
    JsonValue& operator[](const std::string& key);
    void Push(JsonValue value);

    std::string Dump(int indent = 2) const;
    static bool Parse(const std::string& text, JsonValue* out, std::string* error = nullptr);

private:
    Type type_ = Type::Null;
    bool bool_ = false;
    double number_ = 0.0;
    std::string string_;
    std::vector<JsonValue> array_;
    std::map<std::string, JsonValue> object_;
};

// Convenience accessors for optional fields.
std::string JsonString(const JsonValue& object, const std::string& key, const std::string& fallback = {});
double JsonNumber(const JsonValue& object, const std::string& key, double fallback = 0.0);
bool JsonBool(const JsonValue& object, const std::string& key, bool fallback = false);

}  // namespace yim
