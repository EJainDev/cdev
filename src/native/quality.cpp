#include "native.h"
#include "replacements.h"
namespace native {
namespace {
const string format_config = "BasedOnStyle: LLVM\n";
const string tidy_config = "Checks: '-*,bugprone-*,performance-*,modernize-use-nullptr'\n";

bool within(Path file, Path parent) {
  auto rel = file.lexically_relative(parent);
  return !rel.empty() && *rel.begin() != "..";
}
bool owned(Path file, Path out) {
  if (!within(file, fs::current_path()) || within(file, out) || fs::weakly_canonical(file) != file)
    return false;
  for (auto& part : file.lexically_relative(fs::current_path())) {
    auto s = part.string();
    if (has({"build", "out", "vendor", "external", "third_party", "third-party", "deps", "_deps",
             "generated", ".git", ".cache", ".cpp-init", ".cdev-cpp", "node_modules", "CMakeFiles"},
            s) ||
        s.starts_with("cmake-build-"))
      return false;
  }
  return true;
}
bool source(Path f) {
  return has(
      {".cpp", ".cc", ".cxx", ".cppm", ".ixx", ".c", ".h", ".hpp", ".hxx", ".hh", ".inl", ".ipp"},
      f.extension());
}
void defaults(Path path, const string& data) {
  check(!fs::is_symlink(path), "unsafe config " + path.string());
  if (!fs::exists(path)) write_file(path, data);
}
using Patches = map<Path, set<Patch>>;
// Accept only clang-tidy's single-line scalar representation. Never evaluate YAML.
string scalar(string text) {
  text = trim(text);
  check(!text.empty() && text.front() != '|' && text.front() != '>', "unsupported multiline fix");
  if (text.front() == '"') return parse_json(text).text;
  if (text.front() == '\'') {
    check(text.size() >= 2 && text.back() == '\'', "unsupported fix quoting");
    return replace_all(text.substr(1, text.size() - 2), "''", "'");
  }
  return text;
}
void collect(Path yaml, const set<Path>& allowed, Patches& fixes) {
  if (!fs::exists(yaml)) return;
  istringstream in(read_file(yaml));
  auto field = [&](string prefix) {
    string s;
    check(bool(getline(in, s)) && trim(s).starts_with(prefix), "unsupported clang-tidy fix format");
    return trim(trim(s).substr(prefix.size()));
  };
  for (string line; getline(in, line);) {
    line = trim(line);
    if (!line.starts_with("- FilePath:")) continue;
    Path path = scalar(line.substr(11));
    check(allowed.contains(path) && fs::canonical(path) == path,
          "refusing fix outside selection " + path.string());
    Patch p{stoull(field("Offset:")), stoull(field("Length:")), scalar(field("ReplacementText:"))};
    fixes[path].insert(p);
  }
}
void commit(const map<Path, string>& old, const map<Path, string>& updated) {
  map<Path, fs::perms> modes;
  for (auto& [p, text] : updated) {
    check(fs::canonical(p) == p && read_file(p) == old.at(p),
          "file changed during analysis " + p.string());
    modes[p] = fs::status(p).permissions();
  }
  vector<Path> changed;
  try {
    for (auto& [p, text] : updated) {
      if (text == old.at(p)) continue;
      write_file(p, text);
      changed.push_back(p);
      fs::permissions(p, modes[p]);
    }
  } catch (...) {
    for (auto& p : changed) {
      write_file(p, old.at(p));
      fs::permissions(p, modes[p]);
    }
    throw;
  }
}
void apply_fixes(const map<Path, string>& old, const Patches& fixes) {
  map<Path, string> updated;
  for (auto& [path, patches] : fixes) {
    updated[path] = replace_ranges(old.at(path), patches);
  }
  commit(old, updated);
}
}  // namespace

int Build::quality(string op, Args args, Args names) {
  bool format = op == "format";
  bool edit = format ? !flag(args, "--check") : flag(args, "--fix");
  string tool = format ? "clang-format" : "clang-tidy";
  check(available(tool), "missing " + tool + " on PATH");
  vector<Path> filters;
  for (;;) {
    auto s = option(args, "--path");
    if (s.empty()) break;
    auto path = local(fs::current_path(), s);
    check(fs::exists(path) && owned(path, out), "unavailable or excluded path " + s);
    filters.push_back(path);
  }
  done(args);
  set<Path> files, units;
  auto add = [&](Path p, bool unit = false) {
    if (!p.is_absolute() || !owned(p, out) || !source(p) || !fs::is_regular_file(p)) return;
    if (!filters.empty() && ranges::none_of(filters, [&](auto& f) { return within(p, f); })) return;
    files.insert(p);
    if (unit) units.insert(p);
  };
  auto walk = [&](Path dir) {
    if (!fs::is_directory(dir) || !owned(dir, out)) return;
    for (auto it = fs::recursive_directory_iterator(dir); it != fs::recursive_directory_iterator();
         ++it) {
      if (!owned(it->path(), out) || it->is_symlink()) {
        it.disable_recursion_pending();
        continue;
      }
      if (it->is_directory()) {
        if (fs::exists(it->path() / ".cdev.json") || fs::exists(it->path() / ".cpp-init.json") || fs::exists(it->path() / "CMakeCache.txt"))
          it.disable_recursion_pending();
      } else
        add(it->path());
    }
  };
  for (auto& [n, t] : w.targets) {
    if (!names.empty() && !has(names, n)) continue;
    for (auto& f : t.files) add(f, true);
    for (auto& d : t.headers) walk(d);
    for (auto& prefix : scopes)
      for (auto& d : t.settings[prefix + "includes"]) walk(d);
  }
  if (names.empty()) walk(fs::current_path());
  check(format ? !files.empty() : !units.empty(), "no matching project files");
  map<Path, string> old, updated;
  for (auto& f : files) old[f] = read_file(f);
  if (format) {
    if (edit) defaults(".clang-format", format_config);
    size_t changed = 0;
    for (auto& f : files) {
      auto text = capture({tool, "--style=file", "--fallback-style=LLVM", f});
      if (text != old.at(f)) {
        ++changed;
        updated[f] = text;
        cout << f.lexically_relative(fs::current_path()).string() << '\n';
      }
    }
    if (edit) commit(old, updated);
    cout << files.size() << " checked, " << changed << (edit ? " formatted" : " need formatting")
         << '\n';
    return !edit && changed ? 1 : 0;
  }
  if (edit) defaults(".clang-tidy", tidy_config);
  for (auto& [dst, step] : w.steps)
    check(fs::is_regular_file(out / dst), "missing generated output " + dst + ", build first");
  mark();
  generate(false);
  auto db = parse_json(read_file(out / "compile_commands.json"));
  vector<Value> entries;
  for (auto& entry : db.items) {
    Path file = entry.get("file");
    if (!units.contains(file)) continue;
    auto object = Path(entry.get("output"));
    if (!names.empty() && !has(names, object.parent_path().filename())) continue;
    for (auto& a : entry.list("arguments")) {
      if (a.starts_with("-fmodule-file="))
        check(fs::exists(out / a.substr(a.rfind('=') + 1)), "missing module artifact, build first");
      check(a != "-fmodules" || !has(entry.list("arguments"), "-Mno-modules"),
            "GCC module flags unsupported by clang-tidy, configure and build with Clang first");
    }
    entries.push_back(entry);
  }
  check(!entries.empty(), "no matching translation units");
  string tmp = out / ".lint.XXXXXX";
  check(mkdtemp(tmp.data()), "cannot stage lint");
  struct Temp {
    Path dir;
    ~Temp() {
      error_code ec;
      fs::remove_all(dir, ec);
    }
  } stage{tmp};
  Patches patches;
  auto analyze = [&](bool collect_fixes) {
    size_t count = 0;
    int result = 0;
    for (auto& entry : entries) {
      Path file = entry.get("file"), yaml = stage.dir / "fix.yaml";
      write_file(stage.dir / "compile_commands.json",
                 "[{\"directory\":" + quote(out) + ",\"file\":" + quote(file) +
                     ",\"arguments\":" + array_json(entry.list("arguments")) + "}]");
      Args cmd = {tool, "-p", stage.dir, file};
      bool config = false;
      for (auto dir = file.parent_path(); within(dir, fs::current_path());
           dir = dir.parent_path()) {
        if (fs::exists(dir / ".clang-tidy")) {
          config = true;
          break;
        }
        if (dir == fs::current_path()) break;
      }
      if (!config)
        cmd.push_back("--config={Checks: '-*,bugprone-*,performance-*,modernize-use-nullptr'}");
      if (collect_fixes)
        cmd.push_back("--export-fixes=" + yaml.string());
      else
        cmd.push_back("--warnings-as-errors=*");
      int status = execute(cmd);
      if (collect_fixes) {
        if (status) return status;
        collect(yaml, files, patches);
        fs::remove(yaml);
      }
      if (status) result = status;
      ++count;
    }
    cout << count << " translation units checked\n";
    return result;
  };
  if (edit) {
    if (int rc = analyze(true)) return rc;
    apply_fixes(old, patches);
    cout << patches.size() << " files fixed\n";
  }
  return analyze(false);
}
}  // namespace native
