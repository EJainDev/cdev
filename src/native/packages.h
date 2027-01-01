#pragma once
#include "native.h"
namespace native {
inline Value scalar(string s) { return {s, 's'}; }
inline string json(const Value& v) {
  if (v.kind != 't' && v.kind != 'a') return quote(v.text);
  Args entries;
  if (v.kind == 'a') {
    for (auto& item : v.items) entries.push_back(json(item));
    return "[" + join(entries, ",") + "]";
  }
  for (auto& [key, item] : v.fields) entries.push_back(quote(key) + ":" + json(item));
  return "{" + join(entries, ",") + "}";
}
inline Value strings(Args a) {
  Value v{"", 'a'};
  for (auto& s : a) v.items.push_back(scalar(s));
  return v;
}
inline void put(Value& v, string k, string s) { v.fields[k] = scalar(s); }
inline string sha(Path p) {
#ifdef __APPLE__
  auto s = trim(capture({"shasum", "-a", "256", "--", p}));
#else
  auto s = trim(capture({"sha256sum", "--", p}));
#endif
  check(s.size() >= 64, "cannot checksum " + p.string());
  return s.substr(s.starts_with("\\") ? 1 : 0, 64);
}
inline Args pkg_config_command(const Value& d) {
  if (!d.contains("prefix")) return {"pkg-config"};
  Path prefix = fs::absolute(d.get("prefix"));
  check(!prefix.string().contains(':'), "invalid pkg-config prefix");
  Args paths;
  for (auto dir : {"lib/pkgconfig", "lib64/pkgconfig", "share/pkgconfig"})
    paths.push_back(prefix / dir);
  if (!env("PKG_CONFIG_PATH").empty()) paths.push_back(env("PKG_CONFIG_PATH"));
  return {"env", "PKG_CONFIG_PATH=" + join(paths, ":"), "pkg-config"};
}
string fingerprint_text(string);
Value parse_manifest(string);
string dependency_edit(string, Args&, string);
string set_project_version(string, string);
string set_provider(string, string);
Settings probe(Build&, Path, const Value&, string, bool);
struct Request {
  string provider, document, original;
  bool plan = false, approve = false;
  bool locked = false, update = false, allow_build = true, sync = false;
  Value previous, record;
  Path pending, backup;
  void stage_receipt() {
    if (!pending.empty()) {
      write_file(pending / "receipt", fingerprint_text(json(record["provider"])));
    }
  }
  ~Request() {
    if (pending.empty()) return;
    error_code ec;
    if (fs::exists(pending, ec)) {
      string failed = pending.string() + ".failed.XXXXXX";
      if (!mkdtemp(failed.data())) return;
      fs::rename(pending, Path(failed) / "cache", ec);
    }
    if (!backup.empty()) fs::rename(backup, pending, ec);
  }
  map<string, Value> missing;
};
void packages(Build&, Request&);
Path registry(Build&, Request&, string, Path, string);
void reconcile(Build&, Request&);
}  // namespace native
