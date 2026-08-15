#pragma once

#include <string>
#include <utility>
#include <vector>

// A deliberately small, strict JSON reader. It exists so the only third-party
// runtime dependency stays SDL2 (and later OpenCV) — see DECISIONS.md. It runs at
// level-load time only and is not on any latency-critical path.
namespace jd::json {

enum class Type { Null, Bool, Number, String, Array, Object };

class Value {
 public:
  Type type() const { return type_; }
  bool is_null() const { return type_ == Type::Null; }
  bool is_number() const { return type_ == Type::Number; }
  bool is_string() const { return type_ == Type::String; }
  bool is_array() const { return type_ == Type::Array; }
  bool is_object() const { return type_ == Type::Object; }

  double number(double fallback = 0.0) const {
    return type_ == Type::Number ? num_ : fallback;
  }
  bool boolean(bool fallback = false) const {
    return type_ == Type::Bool ? bool_ : fallback;
  }
  const std::string& string() const { return str_; }

  const std::vector<Value>& items() const { return arr_; }
  size_t size() const { return type_ == Type::Array ? arr_.size() : members_.size(); }

  // Returns nullptr when this is not an object or the key is absent.
  const Value* find(const char* key) const;

 private:
  friend class Parser;
  Type type_ = Type::Null;
  double num_ = 0.0;
  bool bool_ = false;
  std::string str_;
  std::vector<Value> arr_;
  std::vector<std::pair<std::string, Value>> members_;
};

// Parses `text`. On failure returns false and fills `error` with a message that
// includes a line and column.
bool parse(const std::string& text, Value* out, std::string* error);

// Convenience: reads a whole file, then parses it.
bool parse_file(const std::string& path, Value* out, std::string* error);

}  // namespace jd::json
