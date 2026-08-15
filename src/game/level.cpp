#include "game/level.h"

#include <algorithm>
#include <sstream>

#include "game/json.h"

namespace jd {
namespace {

bool parse_type(const std::string& s, ObstacleType* out) {
  if (s == "spike") { *out = ObstacleType::Spike; return true; }
  if (s == "block") { *out = ObstacleType::Block; return true; }
  return false;
}

}  // namespace

bool Level::load(const std::string& path, Level* out, std::string* error) {
  json::Value root;
  std::string jerr;
  if (!json::parse_file(path, &root, &jerr)) {
    if (error) *error = path + ": " + jerr;
    return false;
  }

  // Accept either a bare array of obstacles or an object carrying metadata.
  const json::Value* obstacles = nullptr;
  if (root.is_array()) {
    obstacles = &root;
  } else if (root.is_object()) {
    obstacles = root.find("obstacles");
    if (!obstacles || !obstacles->is_array()) {
      if (error) *error = path + ": object form needs an \"obstacles\" array";
      return false;
    }
    if (const json::Value* n = root.find("name"); n && n->is_string()) {
      out->name = n->string();
    }
    if (const json::Value* l = root.find("length"); l && l->is_number()) {
      out->length = static_cast<float>(l->number());
    }
  } else {
    if (error) *error = path + ": top level must be an array or object";
    return false;
  }

  if (out->name.empty()) out->name = path;
  out->obstacles.clear();
  out->obstacles.reserve(obstacles->size());

  size_t index = 0;
  for (const json::Value& item : obstacles->items()) {
    auto reject = [&](const char* why) {
      if (error) {
        std::ostringstream os;
        os << path << ": obstacle[" << index << "]: " << why;
        *error = os.str();
      }
      return false;
    };
    if (!item.is_object()) return reject("must be an object");

    const json::Value* t = item.find("type");
    const json::Value* x = item.find("x");
    const json::Value* y = item.find("y");
    if (!t || !t->is_string()) return reject("missing string \"type\"");
    if (!x || !x->is_number()) return reject("missing numeric \"x\"");
    if (!y || !y->is_number()) return reject("missing numeric \"y\"");

    Obstacle o;
    if (!parse_type(t->string(), &o.type)) return reject("unknown type (want spike or block)");
    o.x = static_cast<float>(x->number());
    o.y = static_cast<float>(y->number());
    if (o.y < 0.0f) return reject("y must be >= 0");
    out->obstacles.push_back(o);
    ++index;
  }

  std::sort(out->obstacles.begin(), out->obstacles.end(),
            [](const Obstacle& a, const Obstacle& b) { return a.x < b.x; });

  // A level with no explicit length ends one full jump past the last obstacle.
  if (out->length <= 0.0f) {
    float last = out->obstacles.empty() ? 0.0f : out->obstacles.back().x;
    out->length = last + 10.0f;
  }
  return true;
}

}  // namespace jd
