#include <json-c/json.h>
#include <unistd.h>

#include <map>
#include <memory>
#include <set>
#include <utility>

#include "common.h"
using namespace std;
using P = fs::path;
namespace {
void need(bool ok, string msg) {
  if (!ok) fail(msg);
}
struct Json {
  json_object* j{};
  Json operator[](const char* k) const { return {json_object_object_get(j, k)}; }
  string str() const {
    auto s = json_object_get_string(j);
    return s ? s : "";
  }
  vector<Json> list() const {
    vector<Json> a;
    if (json_object_is_type(j, json_type_array))
      for (size_t i = 0; i < json_object_array_length(j); i++)
        a.push_back({json_object_array_get_idx(j, i)});
    return a;
  }
  Args strings() const {
    Args a;
    for (auto v : list()) a.push_back(v.str());
    return a;
  }
};
using Owner = unique_ptr<json_object, decltype(&json_object_put)>;
Owner parse(string s) {
  Owner o(json_tokener_parse(s.c_str()), json_object_put);
  need(bool(o), "invalid CMake JSON");
  return o;
}
string enc(string s) {
  Owner o(json_object_new_string(s.c_str()), json_object_put);
  string raw = json_object_to_json_string_ext(
      o.get(), JSON_C_TO_STRING_PLAIN | JSON_C_TO_STRING_NOSLASHESCAPE);
  if (raw.find_first_of("\x7f") == string::npos &&
      ranges::all_of(raw, [](unsigned char c) { return c < 128; }))
    return raw;
  string out;
  auto escape = [&](unsigned u) {
    char buf[7];
    snprintf(buf, sizeof buf, "\\u%04x", u & 65535);
    out += buf;
  };
  for (size_t i = 0; i < raw.size(); i++) {
    unsigned u = (unsigned char)raw[i];
    if (u < 127) {
      out += raw[i];
      continue;
    }
    if (u >= 128) {
      need(u >= 194 && u <= 244, "Invalid UTF-8");
      int more = u < 224 ? 1 : u < 240 ? 2 : 3;
      u &= 127 >> (more + 1);
      while (more--) {
        unsigned c = (unsigned char)raw.at(++i);
        need((c & 192) == 128, "Invalid UTF-8");
        u = u * 64 + (c & 63);
      }
    }
    if (u > 65535) {
      u -= 65536;
      escape(0xd800 + (u >> 10));
      u = 0xdc00 + (u & 1023);
    }
    escape(u);
  }
  return out;
}
string enc(Args v) {
  string s = "[";
  for (auto& x : v) {
    if (s != "[") s += ", ";
    s += enc(x);
  }
  return s + "]";
}
struct Fields {
  map<string, string> values;
  map<string, Args> lists;
  string table(string k) {
    string s = "\n[" + k + "]\n";
    for (auto& [n, v] : values) {
      bool flag = (k.starts_with("targets.") && n == "excluded") ||
                  (k.starts_with("tests.") && !k.ends_with(".env") && (n == "serial" || n == "will_fail"));
      s += n + " = " + (flag ? v : enc(v)) + "\n";
    }
    for (auto& [n, v] : lists) s += n + " = " + enc(v) + "\n";
    return s;
  }
};
string sub(string s, string a, string b) {
  for (size_t i = 0; (i = s.find(a, i)) != string::npos; i += b.size()) s.replace(i, a.size(), b);
  return s;
}
bool under(P p, P base) {
  auto rel = p.lexically_relative(base);
  return !rel.empty() && *rel.begin() != "..";
}
bool has(const Args& a, string x) { return find(a.begin(), a.end(), x) != a.end(); }
Args split(string s, char c = ';') {
  istringstream in(s);
  Args out;
  while (getline(in, s, c)) out.push_back(s);
  return out;
}
Args shell(string s) {
  char q = 0;
  string a;
  Args out;
  bool esc = false;
  for (char c : s) {
    if (esc) {
      a += c;
      esc = false;
    } else if (c == '\\' && q != '\'')
      esc = true;
    else if (q) {
      if (c == q)
        q = 0;
      else
        a += c;
    } else if (c == '\'' || c == '"')
      q = c;
    else if (isspace((unsigned char)c)) {
      if (!a.empty()) out.push_back(exchange(a, {}));
    } else
      a += c;
  }
  need(!q && !esc, "invalid quoting " + s);
  if (!a.empty()) out.push_back(a);
  return out;
}
void writeText(P p, string s) {
  ofstream f(p);
  f.exceptions(ios::badbit | ios::failbit);
  f << s;
  f.close();
}
struct Temp {
  P p;
  Temp(P base) {
    string s = base / "cdev-XXXXXX";
    need(mkdtemp(s.data()), "cannot create temporary directory");
    p = s;
  }
  ~Temp() {
    error_code e;
    fs::remove_all(p, e);
  }
};
string ask(string prompt) {
  cout << prompt << flush;
  string s;
  need(bool(getline(cin, s)), "input cancelled");
  return s;
}
string lower(string s) {
  for (char& c : s) c = tolower((unsigned char)c);
  return s;
}
bool yes(string s) { return lower(s) == "y" || lower(s) == "yes"; }
struct Import {
  P root = fs::current_path(), assets = "cdev-migration", manifest = "cdev.toml";
  Temp tmp{fs::temp_directory_path()}, local{root};
  P b = tmp.p, stage = local.p / "snapshot", reply = b / ".cmake/api/v1/reply";
  string cfg, ns;
  map<string,string> standards, extensions;
  bool snapshot, adapter;
  map<string, P> sources;
  map<string, string> cache, aliases, artifacts, discover;
  set<string> excluded, installed;
  map<string, Json> targets, real;
  vector<Json> dirs;
  vector<Owner> objects;
  map<P, Fields> generators;
  set<P> scanned_includes, shared_dirs;
  vector<P> templates;
  Fields install;
  Json read(P p) {
    objects.push_back(parse(read_file(p)));
    return {objects.back().get()};
  }
  Json api(string k) {
    for (auto& e : fs::directory_iterator(reply))
      if (e.path().filename().string().starts_with(k + "-v")) return read(e.path());
    fail("Missing File API " + k);
  }
#include "evaluated_config.inc"
#include "evaluated_install.inc"
#include "evaluated_targets.inc"
#include "evaluated_tests.inc"
};
}  // namespace
int evaluated(Args args, bool trust, string cli) {
  try {
    Import graph;
    graph.configure(args, trust);
    graph.load();
    string text = graph.emit();
    need(!text.contains(graph.b.string()), "Unresolved temporary build path");
    P file = graph.local.p / "manifest";
    writeText(file, text);
    need(!fs::exists(fs::symlink_status(graph.assets)), "Output appeared during migration");
    fs::rename(graph.stage, graph.assets);
    bool linked = false;
    try {
      fs::create_hard_link(file, graph.manifest);
      linked = true;
      need(!execute({cli, "validate", "--config", graph.cfg}), "Native validation failed");
    } catch (...) {
      if (linked) fs::remove(graph.manifest);
      fs::remove_all(graph.assets);
      throw;
    }
    cout << "Created cdev.toml: " << graph.real.size() << " native targets for " << graph.cfg
         << " with " << graph.installed.size()
         << " install targets. Review snapshot before building.\n";
    return 0;
  } catch (exception& e) {
    fail("Migration stopped: " + string(e.what()) + ". Keep the original workflow with --cmake.");
  }
}
