#include "../semver.h"
#include "packages.h"
namespace native {
string compiler_path(string c) {
  if (c.contains('/')) {
    check(access(c.c_str(), X_OK) == 0, "missing compiler " + c);
    return fs::absolute(c);
  }
  istringstream paths(env("PATH"));
  for (string p; getline(paths, p, ':');) {
    auto f = Path(p) / c;
    if (fs::is_regular_file(f) && !access(f.c_str(), X_OK)) return fs::absolute(f);
  }
  fail("missing compiler " + c);
}
void init_native(Path root, Args args) {
  bool lib = flag(args, "--lib");
  bool c = flag(args, "--c");
  auto stdver = c ? option(args, "--std", "17") : option(args, "--cpp", "26"), name = id(root.filename());
  done(args);
  if (c) check(has({"11","17","23"}, stdver), "invalid C standard");
  else check(has({"17", "20", "23", "26"}, stdver), "invalid C++ standard");
  check(!fs::exists(root) || fs::is_empty(root), "expected empty project directory");
  string text =
      "[project]\nname = " + quote(name) + "\nversion = \"0.1.0\"\nstandard = " + stdver + "\n";
  if (c) text += "language = \"c\"\n";
  string code = c ? "int main(void) { return 0; }\n" : "int main() { return 0; }\n";
  if (lib) {
    text += "\n[targets." + quote(name) +
            "]\ntype = \"static\"\npublic_includes = [\"include\"]\nheaders = [\"include\"]\n";
    if (c) {
      write_file(root / "include/api.h", "#pragma once\n#ifdef __cplusplus\nextern \"C\"\n#endif\nint answer(void);\n");
      code = "#include \"api.h\"\nint answer(void) { return 42; }\n";
    } else {
      write_file(root / "include/api.hpp", "#pragma once\nint answer();\n");
      code = "#include \"api.hpp\"\nint answer() { return 42; }\n";
    }
  } else
    text += "\n[tests.smoke]\ntarget = " + quote(name) + "\n";
  write_file(root / (c ? "src/main.c" : "src/main.cpp"), code);
  write_file(root / "cdev.toml", text);
}
void set_version(Workspace& w, Args args) {
  string next = option(args, "--set");
  for (int i = 0; i < 3; ++i)
    if (flag(args, Args{"--major", "--minor", "--patch"}[i])) {
      check(next.empty(), "conflicting versions");
      next = increment_version(w.version, i);
    }
  done(args);
  if (next.empty()) {
    cout << w.version << '\n';
    return;
  }
  check(regex_match(next, regex(R"((0|[1-9]\d*)(\.(0|[1-9]\d*)){2})")), "invalid version");
  string text = read_file(manifest_path());
  check(w.root["project"].contains("version"), "expected explicit project version");
  text = set_project_version(text, next);
  check(parse_manifest(text)["project"].get("version") == next, "cannot edit project version");
  write_file(manifest_path(), text);
  cout << next << '\n';
}
int dispatch(Path root, string op, Args args, Args extra) {
  if (op == "init") {
    init_native(root, args);
    return 0;
  }
  if (op == "toolchain" || op == "cache") return tools_command(op, args);
  fs::current_path(root);
  Request req;
  req.sync = has({"add", "remove", "update", "sync"}, op);
  req.allow_build = op != "lint";
  req.update = op == "update";
  auto config = option(args, "--config", "Release");
  string selected, dir;
  bool resolving = req.sync || op == "configure" || op == "build" || op == "lint";
  if (resolving) {
    req.locked = flag(args, "--locked");
    if (flag(args, "--offline")) {
      req.locked = true;
      req.allow_build = false;
    }
    req.provider = option(args, "--provider");
    check(req.provider.empty() ||
              has({"vcpkg", "conan", "apt", "dnf", "pacman", "brew", "winget"}, req.provider),
          "unknown provider");
    check(!req.locked || !req.sync || op == "sync", "locked mode forbids dependency edits");
  }
  if (op == "sync") {
    req.plan = flag(args, "--plan");
    req.approve = flag(args, "--install-system");
    if (req.plan || req.approve)
      check(!req.locked && req.plan != req.approve &&
                has({"apt", "dnf", "pacman", "brew", "winget"}, req.provider),
            "choose one system action and an explicit system provider, without --locked");
  }
  if (req.sync) {
    selected = option(args, "--profile");
    dir = option(args, "--build-dir");
  }
  req.original = read_file(manifest_path());
  req.document = req.sync ? dependency_edit(op, args, req.original) : req.original;
  Value replacement;
  if (req.sync) replacement = parse_manifest(req.document);
  Workspace w(config, req.sync ? &replacement : nullptr);
  if (op == "list") {
    done(args);
    for (auto& [n, d] : w.deps)
      cout << n << " " << d.get("_key") << " " << d.get("version") << '\n';
    return 0;
  }
  if (op == "validate") {
    done(args);
    return 0;
  }
  if (op == "version") {
    set_version(w, args);
    return 0;
  }
  if (op == "graph") {
    check(args.size() <= 1 && (args.empty() || w.targets.contains(args.front())), "unknown target");
    for (auto& n : w.order)
      if (args.empty() || args.front() == n)
        cout << n << " " << w.targets.at(n).kind << " " << join(w.usage(n)["links"]) << '\n';
    return 0;
  }
  string profile = req.sync ? selected : option(args, "--profile");
  string base = "build/native/";
  if (!profile.empty()) base += id(profile) + "/";
  Path out =
      local(fs::current_path(), dir.empty() ? option(args, "--build-dir", base + w.config) : dir);
  Value state;
  check(out != fs::current_path(), "unsafe build directory");
  auto marker = project_file(out / ".cdev.json", out / ".cpp-init.json");
  string cxx;
  if (fs::exists(out) && !fs::is_empty(out)) {
    check(fs::is_regular_file(marker) && !fs::is_symlink(marker), "unmanaged build directory");
    for (auto& e : fs::recursive_directory_iterator(out))
      check(!e.is_symlink(), "unsafe build symlink " + e.path().string());
    state = parse_json(read_file(marker));
    check(state.get("root") == fs::current_path().string() && state.get("config") == w.config,
          "build directory mismatch");
    check(state.get("profile") == profile, "profile mismatch, select a fresh --build-dir");
    cxx = state.get("compiler");
  }
  Build b{w, out, cxx};
  b.profile = profile;
  b.executor = state.get("executor", "ninja");
  check(has({"make", "ninja"}, b.executor), "invalid saved executor");
  w.windows = b.msvc = state.get("msvc") == "yes";
  if (op == "lint") check(available("clang-tidy"), "missing clang-tidy on PATH");
  b.cross = state.get("cross") == "yes";
  b.flags = state.list("flags");
  b.link_flags = state.list("link_flags");
  if (resolving || ((op == "install" || op == "package") && !cxx.empty()))
    b.select(args, state, req.allow_build);
  if (b.cross && (op == "test" || op == "run"))
    fail("cross binaries require the target environment");
  if (req.sync) {
    done(args);
    b.mark();
    reconcile(b, req);
    return 0;
  }
  Args names;
  if (op == "build" || op == "run" || op == "format" || op == "lint")
    for (;;) {
      auto n = option(args, "--target");
      if (n.empty()) break;
      check(w.targets.contains(n), "unknown target " + n);
      names.push_back(n);
    }
  if (op == "lint") {
    b.mark();
    reconcile(b, req);
  }
  if (op == "format" || op == "lint") return b.quality(op, args, names);
  if (op == "build" || op == "configure") {
    string jobs = op == "build" ? option(args, "--jobs", "1") : "1";
    done(args);
    check(regex_match(jobs, regex("[1-9][0-9]*")), "invalid jobs");
    b.mark();
    reconcile(b, req);
    b.generate();
    if (op == "configure") return 0;
    return b.invoke(names, jobs);
  }
  if (op == "test") return b.test(args, extra);
  if (op == "install" || op == "package") {
    check(!b.msvc, "MSVC export unsupported");
    Path prefix = op == "install" ? option(args, "--prefix", out / "install") : string{};
    done(args);
    b.distribute(op, prefix);
    return 0;
  }
  done(args);
  if (op == "clean") {
    check(fs::is_regular_file(marker), "configure first");
    return b.invoke({}, "1", true);
  }
  if (op == "run") {
    if (names.empty())
      for (auto& [n, t] : w.targets)
        if (t.kind == "executable") names.push_back(n);
    check(names.size() == 1 && w.targets.at(names.front()).kind == "executable",
          "select one executable with --target");
    Args cmd = {out / w.artifact(names.front())};
    append(cmd, extra);
    return execute(cmd);
  }
  fail("unsupported native command " + op);
}
}  // namespace native
int native_command(fs::path root, std::string op, Args a, Args extra) {
  return native::dispatch(root, op, a, extra);
}
