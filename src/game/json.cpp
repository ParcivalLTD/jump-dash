#include "game/json.h"

#include <cstdlib>
#include <fstream>
#include <sstream>

namespace jd::json {

const Value* Value::find(const char* key) const {
  if (type_ != Type::Object) return nullptr;
  for (const auto& kv : members_) {
    if (kv.first == key) return &kv.second;
  }
  return nullptr;
}

class Parser {
 public:
  Parser(const std::string& text, std::string* error) : s_(text), error_(error) {}

  bool run(Value* out) {
    // Skip a UTF-8 BOM. It is not JSON, but Notepad and PowerShell's `Out-File
    // -Encoding utf8` both emit one, and without this a hand-edited level fails
    // to load with a baffling "expected a value" at line 1 col 1.
    if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF &&
        static_cast<unsigned char>(s_[1]) == 0xBB &&
        static_cast<unsigned char>(s_[2]) == 0xBF) {
      i_ = 3;
    }
    skip_ws();
    if (!parse_value(out, 0)) return false;
    skip_ws();
    if (i_ != s_.size()) return fail("trailing content after top-level value");
    return true;
  }

 private:
  static constexpr int kMaxDepth = 64;

  bool fail(const std::string& msg) {
    if (error_ && error_->empty()) {
      size_t line = 1, col = 1;
      for (size_t k = 0; k < i_ && k < s_.size(); ++k) {
        if (s_[k] == '\n') { ++line; col = 1; } else { ++col; }
      }
      std::ostringstream os;
      os << "line " << line << " col " << col << ": " << msg;
      *error_ = os.str();
    }
    return false;
  }

  bool eof() const { return i_ >= s_.size(); }
  char peek() const { return s_[i_]; }

  void skip_ws() {
    while (!eof()) {
      char c = s_[i_];
      if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
        ++i_;
      } else {
        break;
      }
    }
  }

  bool literal(const char* lit) {
    size_t n = 0;
    while (lit[n] != '\0') ++n;
    if (s_.compare(i_, n, lit) != 0) return false;
    i_ += n;
    return true;
  }

  bool parse_value(Value* out, int depth) {
    if (depth > kMaxDepth) return fail("nesting too deep");
    if (eof()) return fail("unexpected end of input");
    char c = peek();
    switch (c) {
      case '{': return parse_object(out, depth);
      case '[': return parse_array(out, depth);
      case '"':
        out->type_ = Type::String;
        return parse_string(&out->str_);
      case 't':
        if (!literal("true")) return fail("invalid literal");
        out->type_ = Type::Bool;
        out->bool_ = true;
        return true;
      case 'f':
        if (!literal("false")) return fail("invalid literal");
        out->type_ = Type::Bool;
        out->bool_ = false;
        return true;
      case 'n':
        if (!literal("null")) return fail("invalid literal");
        out->type_ = Type::Null;
        return true;
      default: return parse_number(out);
    }
  }

  bool parse_object(Value* out, int depth) {
    out->type_ = Type::Object;
    ++i_;  // '{'
    skip_ws();
    if (!eof() && peek() == '}') { ++i_; return true; }
    for (;;) {
      skip_ws();
      if (eof() || peek() != '"') return fail("expected a string key");
      std::string key;
      if (!parse_string(&key)) return false;
      skip_ws();
      if (eof() || peek() != ':') return fail("expected ':' after key");
      ++i_;
      skip_ws();
      Value v;
      if (!parse_value(&v, depth + 1)) return false;
      out->members_.emplace_back(std::move(key), std::move(v));
      skip_ws();
      if (eof()) return fail("unterminated object");
      if (peek() == ',') { ++i_; continue; }
      if (peek() == '}') { ++i_; return true; }
      return fail("expected ',' or '}'");
    }
  }

  bool parse_array(Value* out, int depth) {
    out->type_ = Type::Array;
    ++i_;  // '['
    skip_ws();
    if (!eof() && peek() == ']') { ++i_; return true; }
    for (;;) {
      skip_ws();
      Value v;
      if (!parse_value(&v, depth + 1)) return false;
      out->arr_.push_back(std::move(v));
      skip_ws();
      if (eof()) return fail("unterminated array");
      if (peek() == ',') { ++i_; continue; }
      if (peek() == ']') { ++i_; return true; }
      return fail("expected ',' or ']'");
    }
  }

  bool parse_string(std::string* out) {
    ++i_;  // opening quote
    out->clear();
    while (!eof()) {
      char c = s_[i_++];
      if (c == '"') return true;
      if (c != '\\') {
        out->push_back(c);
        continue;
      }
      if (eof()) break;
      char esc = s_[i_++];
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
          if (i_ + 4 > s_.size()) return fail("truncated \\u escape");
          unsigned cp = 0;
          for (int k = 0; k < 4; ++k) {
            char h = s_[i_++];
            cp <<= 4;
            if (h >= '0' && h <= '9') cp |= static_cast<unsigned>(h - '0');
            else if (h >= 'a' && h <= 'f') cp |= static_cast<unsigned>(h - 'a' + 10);
            else if (h >= 'A' && h <= 'F') cp |= static_cast<unsigned>(h - 'A' + 10);
            else return fail("bad hex digit in \\u escape");
          }
          // Levels are ASCII in practice; encode the BMP code point as UTF-8 and
          // do not attempt surrogate pairing.
          if (cp < 0x80) {
            out->push_back(static_cast<char>(cp));
          } else if (cp < 0x800) {
            out->push_back(static_cast<char>(0xC0 | (cp >> 6)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
          } else {
            out->push_back(static_cast<char>(0xE0 | (cp >> 12)));
            out->push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
            out->push_back(static_cast<char>(0x80 | (cp & 0x3F)));
          }
          break;
        }
        default: return fail("unknown escape sequence");
      }
    }
    return fail("unterminated string");
  }

  bool parse_number(Value* out) {
    size_t start = i_;
    if (!eof() && (peek() == '-' || peek() == '+')) ++i_;
    bool any = false;
    while (!eof() && peek() >= '0' && peek() <= '9') { ++i_; any = true; }
    if (!eof() && peek() == '.') {
      ++i_;
      while (!eof() && peek() >= '0' && peek() <= '9') { ++i_; any = true; }
    }
    if (any && !eof() && (peek() == 'e' || peek() == 'E')) {
      ++i_;
      if (!eof() && (peek() == '-' || peek() == '+')) ++i_;
      while (!eof() && peek() >= '0' && peek() <= '9') ++i_;
    }
    if (!any) return fail("expected a value");
    out->type_ = Type::Number;
    out->num_ = std::strtod(s_.substr(start, i_ - start).c_str(), nullptr);
    return true;
  }

  const std::string& s_;
  std::string* error_;
  size_t i_ = 0;
};

bool parse(const std::string& text, Value* out, std::string* error) {
  if (error) error->clear();
  Parser p(text, error);
  return p.run(out);
}

bool parse_file(const std::string& path, Value* out, std::string* error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    if (error) *error = "cannot open file";
    return false;
  }
  std::ostringstream os;
  os << in.rdbuf();
  return parse(os.str(), out, error);
}

}  // namespace jd::json
