#pragma once

// -----------------------------------------------------------------------------
// Redux v11.47: a small JSON value for native code (parse + write).
//
// Used by sio_local_2313.h / clans_local_2313.h to read request arguments that
// the game serialized (BestHTTP Json.Encode) and to build replies and the
// persisted clan state. Objects keep insertion order; numbers are doubles.
// -----------------------------------------------------------------------------

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace mini_json {

struct Value {
    enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
    bool b = false;
    double n = 0.0;
    std::string s;
    std::vector<Value> items;                          // Array
    std::vector<std::pair<std::string, Value>> fields;  // Object

    Value() = default;
    static Value null() { return Value(); }
    static Value boolean(bool v) { Value x; x.kind = Bool; x.b = v; return x; }
    static Value number(double v) { Value x; x.kind = Number; x.n = v; return x; }
    static Value string(std::string v) { Value x; x.kind = String; x.s = std::move(v); return x; }
    static Value array() { Value x; x.kind = Array; return x; }
    static Value object() { Value x; x.kind = Object; return x; }

    bool is_null() const { return kind == Null; }
    bool is_object() const { return kind == Object; }
    bool is_array() const { return kind == Array; }

    const Value* get(const std::string& key) const {
        if (kind != Object) return nullptr;
        for (const auto& f : fields) if (f.first == key) return &f.second;
        return nullptr;
    }
    Value* get(const std::string& key) {
        if (kind != Object) return nullptr;
        for (auto& f : fields) if (f.first == key) return &f.second;
        return nullptr;
    }
    // Sets (replaces or appends) a member of an object.
    Value& set(const std::string& key, Value v) {
        if (kind != Object) { *this = object(); }
        for (auto& f : fields) {
            if (f.first == key) { f.second = std::move(v); return f.second; }
        }
        fields.emplace_back(key, std::move(v));
        return fields.back().second;
    }
    void erase(const std::string& key) {
        for (size_t i = 0; i < fields.size(); ++i) {
            if (fields[i].first == key) { fields.erase(fields.begin() + static_cast<long>(i)); return; }
        }
    }
    void push(Value v) {
        if (kind != Array) { *this = array(); }
        items.push_back(std::move(v));
    }

    // Lenient readers: numbers may arrive as strings and vice versa.
    std::string text(const std::string& key, const std::string& fallback = "") const {
        const Value* v = get(key);
        if (v == nullptr) return fallback;
        return v->as_text(fallback);
    }
    std::string as_text(const std::string& fallback = "") const {
        if (kind == String) return s;
        if (kind == Number) {
            char buf[48];
            if (std::fabs(n - std::round(n)) < 1e-9 && std::fabs(n) < 9e15) {
                std::snprintf(buf, sizeof(buf), "%lld", static_cast<long long>(std::llround(n)));
            } else {
                std::snprintf(buf, sizeof(buf), "%.17g", n);
            }
            return buf;
        }
        if (kind == Bool) return b ? "true" : "false";
        return fallback;
    }
    int64_t integer(const std::string& key, int64_t fallback = 0) const {
        const Value* v = get(key);
        if (v == nullptr) return fallback;
        return v->as_int(fallback);
    }
    int64_t as_int(int64_t fallback = 0) const {
        if (kind == Number) return static_cast<int64_t>(std::llround(n));
        if (kind == Bool) return b ? 1 : 0;
        if (kind == String && !s.empty()) {
            char* end = nullptr;
            const double d = std::strtod(s.c_str(), &end);
            if (end != nullptr && end != s.c_str()) return static_cast<int64_t>(std::llround(d));
        }
        return fallback;
    }
};

namespace detail {

struct Parser {
    const char* p;
    const char* end;
    int depth = 0;

    void ws() { while (p < end && (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')) ++p; }

    static void put_utf8(std::string& out, uint32_t cp) {
        if (cp < 0x80) out += static_cast<char>(cp);
        else if (cp < 0x800) { out += static_cast<char>(0xC0 | (cp >> 6)); out += static_cast<char>(0x80 | (cp & 0x3F)); }
        else if (cp < 0x10000) {
            out += static_cast<char>(0xE0 | (cp >> 12)); out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
            out += static_cast<char>(0x80 | (cp & 0x3F));
        } else {
            out += static_cast<char>(0xF0 | (cp >> 18)); out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F)); out += static_cast<char>(0x80 | (cp & 0x3F));
        }
    }
    bool hex4(uint32_t& out) {
        if (end - p < 4) return false;
        out = 0;
        for (int i = 0; i < 4; ++i) {
            const char c = *p++;
            out <<= 4;
            if (c >= '0' && c <= '9') out |= static_cast<uint32_t>(c - '0');
            else if (c >= 'a' && c <= 'f') out |= static_cast<uint32_t>(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') out |= static_cast<uint32_t>(c - 'A' + 10);
            else return false;
        }
        return true;
    }
    bool str(std::string& out) {
        if (p >= end || *p != '"') return false;
        ++p;
        while (p < end && *p != '"') {
            char c = *p++;
            if (c != '\\') { out += c; continue; }
            if (p >= end) return false;
            c = *p++;
            switch (c) {
                case '"': out += '"'; break;
                case '\\': out += '\\'; break;
                case '/': out += '/'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'n': out += '\n'; break;
                case 'r': out += '\r'; break;
                case 't': out += '\t'; break;
                case 'u': {
                    uint32_t cp = 0;
                    if (!hex4(cp)) return false;
                    if (cp >= 0xD800 && cp < 0xDC00 && end - p >= 6 && p[0] == '\\' && p[1] == 'u') {
                        p += 2;
                        uint32_t lo = 0;
                        if (!hex4(lo)) return false;
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    }
                    put_utf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        if (p >= end) return false;
        ++p;
        return true;
    }
    bool value(Value& out) {
        if (++depth > 64) return false;
        ws();
        if (p >= end) return false;
        bool ok = true;
        if (*p == '{') {
            ++p;
            out = Value::object();
            ws();
            if (p < end && *p == '}') { ++p; --depth; return true; }
            while (ok) {
                ws();
                std::string key;
                if (!str(key)) return false;
                ws();
                if (p >= end || *p != ':') return false;
                ++p;
                Value v;
                if (!value(v)) return false;
                out.fields.emplace_back(std::move(key), std::move(v));
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == '}') { ++p; break; }
                return false;
            }
        } else if (*p == '[') {
            ++p;
            out = Value::array();
            ws();
            if (p < end && *p == ']') { ++p; --depth; return true; }
            while (ok) {
                Value v;
                if (!value(v)) return false;
                out.items.push_back(std::move(v));
                ws();
                if (p < end && *p == ',') { ++p; continue; }
                if (p < end && *p == ']') { ++p; break; }
                return false;
            }
        } else if (*p == '"') {
            out = Value::string("");
            if (!str(out.s)) return false;
        } else if (end - p >= 4 && std::string(p, 4) == "true") {
            out = Value::boolean(true); p += 4;
        } else if (end - p >= 5 && std::string(p, 5) == "false") {
            out = Value::boolean(false); p += 5;
        } else if (end - p >= 4 && std::string(p, 4) == "null") {
            out = Value(); p += 4;
        } else {
            char* stop = nullptr;
            const std::string tail(p, static_cast<size_t>(end - p > 64 ? 64 : end - p));
            const double d = std::strtod(tail.c_str(), &stop);
            if (stop == tail.c_str()) return false;
            p += (stop - tail.c_str());
            out = Value::number(d);
        }
        --depth;
        return true;
    }
};

inline void escape(std::string& out, const std::string& s) {
    out += '"';
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    std::snprintf(buf, sizeof(buf), "\\u%04x", c);
                    out += buf;
                } else {
                    out += static_cast<char>(c);
                }
        }
    }
    out += '"';
}

inline void write(std::string& out, const Value& v) {
    switch (v.kind) {
        case Value::Null: out += "null"; break;
        case Value::Bool: out += v.b ? "true" : "false"; break;
        case Value::Number: out += v.as_text("0"); break;
        case Value::String: escape(out, v.s); break;
        case Value::Array:
            out += '[';
            for (size_t i = 0; i < v.items.size(); ++i) {
                if (i) out += ',';
                write(out, v.items[i]);
            }
            out += ']';
            break;
        case Value::Object:
            out += '{';
            for (size_t i = 0; i < v.fields.size(); ++i) {
                if (i) out += ',';
                escape(out, v.fields[i].first);
                out += ':';
                write(out, v.fields[i].second);
            }
            out += '}';
            break;
    }
}

}  // namespace detail

inline bool parse(const std::string& text, Value& out) {
    detail::Parser parser{text.data(), text.data() + text.size()};
    if (!parser.value(out)) return false;
    parser.ws();
    return parser.p == parser.end;
}

inline std::string dump(const Value& v) {
    std::string out;
    detail::write(out, v);
    return out;
}

}  // namespace mini_json
