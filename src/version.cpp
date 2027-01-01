#include <set>

#include "common.h"
#include "semver.h"

// Blank comments and quoted arguments without shifting source offsets.
static std::string mask(std::string s) {
  for (size_t i = 0; i < s.size();) {
    auto begin = i;
    bool comment = s[i] == '#';
    if (comment) ++i;
    if (s[i] == '[' && s.find_first_not_of('=', i + 1) < s.size() &&
        s[s.find_first_not_of('=', i + 1)] == '[') {
      auto last = s.find_first_not_of('=', i + 1);
      auto close = "]" + s.substr(i + 1, last - i - 1) + "]";
      auto end = s.find(close, last + 1);
      if (end == s.npos) fail("unterminated bracket argument");
      i = end + close.size();
    } else if (comment)
      i = std::min(s.size(), s.find('\n', i));
    else if (s[i] == '"') {
      ++i;
      while (i < s.size() && s[i] != '"') i += s[i] == '\\' ? 2 : 1;
      if (i >= s.size()) fail("unterminated string");
      ++i;
    } else {
      ++i;
      continue;
    }
    std::fill(s.begin() + begin, s.begin() + i, comment ? ' ' : '@');
  }
  return s;
}
void version(Args a) {
  using namespace std;
  fs::path path = "CMakeLists.txt";
  if (fs::is_symlink(path) || fs::hard_link_count(path) != 1) fail("unsafe CMakeLists.txt");
  string source = read_file(path), code = mask(source);
  regex project(R"(\bproject\s*\()", regex::icase);
  if (distance(sregex_iterator(code.begin(), code.end(), project), sregex_iterator{}) != 1)
    fail("need one literal project() declaration");
  regex spec(R"(\bproject\s*\(\s*[\w.+-]+\s+VERSION\s+([0-9]+\.[0-9]+\.[0-9]+)(?=\s|\)))",
             regex::icase);
  smatch m;
  if (!regex_search(code, m, spec) ||
      regex_search(m.prefix().str(),
                   regex(R"(\b(if|function|macro|foreach|while)\s*\()", regex::icase)))
    fail("need unconditional project(name VERSION X.Y.Z ...)");
  string old = m[1];
  if (a.empty()) {
    cout << old << '\n';
    return;
  }
  string next = option(a, "--set");
  if (next.empty()) {
    int index = flag(a, "--major") ? 0 : flag(a, "--minor") ? 1 : flag(a, "--patch") ? 2 : -1;
    if (index < 0) fail("choose --set X.Y.Z, --major, --minor or --patch");
    next = increment_version(old, index);
  }
  done(a);
  if (!regex_match(next, regex(R"((0|[1-9][0-9]*)\.(0|[1-9][0-9]*)\.(0|[1-9][0-9]*))")))
    fail("expected X.Y.Z");
  vector<tuple<size_t, size_t, string>> replacements{{m.position(1), old.size(), next}};
  regex metadata(
      R"(\bset\s*\(\s*(CPACK_PACKAGE_VERSION(?:_MAJOR|_MINOR|_PATCH)?|PROJECT_VERSION|CMAKE_PROJECT_VERSION)\s+([^)]*)\))",
      regex::icase);
  set<string> seen;
  for (auto it = sregex_iterator(code.begin(), code.end(), metadata); it != sregex_iterator{};
       ++it) {
    auto key = (*it)[1].str();
    transform(key.begin(), key.end(), key.begin(), ::toupper);
    if (!key.starts_with("CPACK_") || !seen.insert(key).second) fail("ambiguous version metadata");
    auto part = [&](string v) {
      if (key.ends_with("_MAJOR")) return v.substr(0, v.find('.'));
      if (key.ends_with("_MINOR")) return v.substr(v.find('.') + 1, v.rfind('.') - v.find('.') - 1);
      if (key.ends_with("_PATCH")) return v.substr(v.rfind('.') + 1);
      return v;
    };
    size_t pos = it->position(2);
    auto val = source.substr(pos, it->length(2));
    if (val.starts_with('"')) {
      ++pos;
      val.erase(0, 1);
    }
    auto literal = val.substr(0, val.find_first_of("\" \t\r\n"));
    auto suffix = key.substr(string("CPACK_PACKAGE_VERSION").size());
    if ((literal == "${PROJECT_VERSION" + suffix + "}" ||
         literal == "${CMAKE_PROJECT_VERSION" + suffix + "}") &&
        val.find_first_not_of("\" \t\r\n", literal.size()) == string::npos)
      continue;
    if (!val.starts_with(part(old)) ||
        val.find_first_not_of("\" \t\r\n", part(old).size()) != string::npos)
      fail("inconsistent CPack version");
    replacements.emplace_back(pos, part(old).size(), part(next));
  }
  regex package_file(R"(\bwrite_basic_package_version_file\s*\([^)]*\bVERSION\s+([^\s)]+))",
                     regex::icase);
  for (auto it = sregex_iterator(code.begin(), code.end(), package_file); it != sregex_iterator{};
       ++it) {
    size_t pos = it->position(1);
    auto value = source.substr(pos, it->length(1));
    if (value.starts_with('"') && value.ends_with('"')) {
      ++pos;
      value = value.substr(1, value.size() - 2);
    }
    if (value == "${PROJECT_VERSION}" || value == "${CMAKE_PROJECT_VERSION}") continue;
    if (value != old) fail("inconsistent package config version");
    replacements.emplace_back(pos, old.size(), next);
  }
  sort(replacements.rbegin(), replacements.rend());
  for (auto& [pos, len, value] : replacements) source.replace(pos, len, value);
  auto tmp = path.string() + ".cdev.tmp";
  ofstream out(tmp, ios::noreplace);
  if (!out) fail("cannot create temporary file");
  try {
    out << source;
    out.close();
    if (!out) fail("write failed");
    fs::permissions(tmp, fs::status(path).permissions());
    fs::rename(tmp, path);
  } catch (...) {
    fs::remove(tmp);
    throw;
  }
  cout << next << '\n';
}
