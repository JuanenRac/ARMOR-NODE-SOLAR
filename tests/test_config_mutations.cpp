// A.R.M.O.R. host test - the settings document with every member of it replaced, one at a time, by a value of the wrong kind, out of range or too long, and every object or list replaced
// by something else. Whatever the outcome, the loader must answer without crashing and say so honestly: it accepts exactly when it has no problem to report, and what it accepts
// writes out again. Deterministic: the list of replacements is fixed. No hardware.
// Copyright (C) 2026 JuanenRac (Electro Hobby 3D) <electrohobby3d@gmail.com>. GPL-3.0-or-later.
#include <cstdio>
#include <string>
#include <utility>
#include <vector>

#if __has_include("../core/solar_config.hpp")
#include "../core/solar_config.hpp"
#else
#include "../core/hmi_config.hpp"
#endif

namespace {
int g_failures = 0;
#define CHECK(x) do { if (!(x)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x); ++g_failures; } } while (0)

using Span = std::pair<std::size_t, std::size_t>;   // [begin, end) of a value in the text

// The end of the string that starts at `at` (the closing quote, past it).
std::size_t string_end(const std::string& text, std::size_t at) {
  std::size_t i = at + 1;
  while (i < text.size() && text[i] != '"') i += text[i] == '\\' ? 2 : 1;
  return i + 1;
}

// The end of the object or list that starts at `at`.
std::size_t container_end(const std::string& text, std::size_t at) {
  int depth = 0;
  for (std::size_t i = at; i < text.size(); ++i) {
    if (text[i] == '"') { i = string_end(text, i) - 1; continue; }
    if (text[i] == '{' || text[i] == '[') ++depth;
    if (text[i] == '}' || text[i] == ']') { if (--depth == 0) return i + 1; }
  }
  return text.size();
}

// Every value of a compact JSON text: the members after a colon and the items of a list, scalars and containers (the whole document excluded).
void collect(const std::string& text, std::size_t at, std::size_t end, std::vector<Span>& scalars, std::vector<Span>& containers) {
  std::size_t i = at;
  while (i < end) {
    const char c = text[i];
    if (c == '"') {
      const std::size_t stop = string_end(text, i);
      if (stop < text.size() && text[stop] == ':') { i = stop + 1; continue; }   // a key
      scalars.push_back({i, stop});
      i = stop;
    } else if (c == '{' || c == '[') {
      const std::size_t stop = container_end(text, i);
      if (i != 0) containers.push_back({i, stop});
      collect(text, i + 1, stop - 1, scalars, containers);
      i = stop;
    } else if (c == ',' || c == ':' || c == '}' || c == ']' || c == ' ') {
      ++i;
    } else {
      std::size_t stop = i;
      while (stop < end && text[stop] != ',' && text[stop] != '}' && text[stop] != ']') ++stop;
      scalars.push_back({i, stop});
      i = stop;
    }
  }
}

// Loads a document, checks the promises of the loader and returns whether it was accepted.
bool try_load(const std::string& document, const armor::config::Settings& base) {
  armor::config::Settings out;
  armor::config::Problems problems;
  const bool accepted = armor::config::load(document, base, out, problems);
  CHECK(accepted == problems.empty());
  if (accepted) CHECK(!armor::config::to_json(out, true).empty());
  return accepted;
}
}  // namespace

int main() {
  armor::config::Settings base = armor::config::default_settings("a1b2c3");
  base.sta.enabled = true;                                           // a node that can be reached
  base.sta.ssid = "house";
  base.sta.password = "a-long-password";
#if __has_include("../core/solar_config.hpp")
  base.ports[0].enabled = true;
#endif
  const std::string original = armor::config::to_json(base, true);
  CHECK(!original.empty() && original.front() == '{');
  const bool original_accepted = try_load(original, base);           // the document the node writes is one it reads

  std::vector<Span> scalars, containers;
  collect(original, 0, original.size(), scalars, containers);
  CHECK(scalars.size() > 50);

  const std::string very_long(300, 'a');
  const std::vector<std::string> junk_for_scalars = {"null", "true", "false", "0", "1", "-1", "2147483648", "99999999999999999999", "1.5", "\"\"", "\"x\"", "\"" + very_long + "\"", "[]", "{}", "[1]"};
  const std::vector<std::string> junk_for_containers = {"null", "1", "\"x\"", "[]", "{}", "[1,2,3]", "true", "{\"a\":1}"};

  std::size_t accepted = 0, refused = 0;
  for (const Span& span : scalars) {
    for (const std::string& junk : junk_for_scalars) {
      std::string mutated = original;
      mutated.replace(span.first, span.second - span.first, junk);
      (try_load(mutated, base) ? accepted : refused) += 1;
    }
  }
  for (const Span& span : containers) {
    for (const std::string& junk : junk_for_containers) {
      std::string mutated = original;
      mutated.replace(span.first, span.second - span.first, junk);
      (try_load(mutated, base) ? accepted : refused) += 1;
    }
  }
  CHECK(refused > 0);

  // the document itself, damaged
  CHECK(!try_load("", base) && !try_load("[]", base) && !try_load("null", base) && !try_load("{", base) && !try_load("\"x\"", base));
  CHECK(!try_load(original.substr(0, original.size() / 2), base));   // cut in half

  std::printf(g_failures == 0 ? "config mutations: all checks passed (%zu accepted, %zu refused, the document itself %s)\n" : "config mutations: failed (%zu accepted, %zu refused, the document itself %s)\n", accepted, refused, original_accepted ? "accepted" : "refused");
  return g_failures == 0 ? 0 : 1;
}
