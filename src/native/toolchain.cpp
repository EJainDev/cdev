#include <sys/stat.h>

#include "native.h"
namespace native {
namespace {
string fingerprint(Path path) {
  if (!fs::is_regular_file(path)) return path.string();
  struct stat st{};
  check(stat(path.c_str(), &st) == 0, "cannot inspect toolchain");
#ifdef __APPLE__
  auto changed = st.st_ctimespec;
#else
  auto changed = st.st_ctim;
#endif
  return to_string(st.st_dev) + "@" + to_string(st.st_ino) + "@" + to_string(changed.tv_sec) + "@" +
         to_string(changed.tv_nsec) + "@" + fs::canonical(path).string() + "@" +
         to_string(fs::file_size(path)) + "@" +
         to_string(fs::last_write_time(path).time_since_epoch().count());
}
}  // namespace
void Build::select(Args& args, const Value& state, bool acquire) {
  Value settings;
  if (!profile.empty()) {
    settings = manifest(local(fs::current_path(), "toolchains/" + profile + ".toml"));
    settings.keys({"compiler", "cc", "archiver", "flags", "link_flags", "target", "sysroot", "cache",
                   "executor", "cross"});
  }
  check(profile == state.get("profile", profile), "profile mismatch, select a fresh --build-dir");
  executor = option(args, "--executor", settings.get("executor", executor));
  check(has({"ninja", "make"}, executor), "expected --executor ninja or make");
  check(state.get("executor", executor) == executor,
        "executor changed, select a fresh --build-dir");
  check(available(executor), "missing " + executor);
  if (executor == "make") {
    auto v = capture({"make", "--version"});
    check(regex_search(v, regex(R"(^GNU Make (4\.([3-9]|[1-9][0-9]+)|[5-9]\.))")),
          "GNU Make 4.3+ required");
  }
  cache = option(args, "--cache", settings.get("cache", state.get("cache")));
  if (cache == "none") cache.clear();
  if (!cache.empty()) {
    check(has({"ccache", "sccache"}, cache), "unknown compiler cache");
    check(available(cache), "missing " + cache);
  }
  auto& project = w.root["project"];
  for (auto& [alias, dep] : w.deps) {
    if (!dep.contains("native")) continue;
    auto path = sdk_path(fs::absolute(dep.get("prefix", "/usr/local")), id(dep.get("native")));
    if (!fs::is_regular_file(path)) continue;
    auto meta = parse_json(read_file(path));
    auto languages = meta["targets"][alias.substr(alias.rfind(':') + 1)].list("languages");
    w.uses_c |= has(languages, "C");
    w.uses_cpp |= has(languages, "CXX");
  }
  auto primary = option(args, "--compiler", settings.get("compiler"));
  auto explicit_cc = option(args, "--cc");
  cc = explicit_cc.empty() ? settings.get("cc", state.get("cc", env("CC"))) : explicit_cc;
  if (w.uses_cpp || !w.uses_c) {
    if (!primary.empty()) cxx = primary;
    if (cxx.empty()) cxx = env("CXX");
    if (cxx.empty()) cxx = project.get("snapshot_compiler");
    if (cxx.empty()) cxx = managed("gcc", "", acquire);
    cxx = compiler_path(cxx);
  } else if (!primary.empty() && explicit_cc.empty() && !settings.contains("cc")) cc = primary;
  if (w.uses_c) {
    if (cc.empty()) cc = project.get("snapshot_cc");
    if (cc.empty() && w.uses_cpp) {
      auto partner = regex_replace(cxx, regex(R"((g\+\+|clang\+\+|c\+\+)(-[0-9.]+)?$)"),
                                   cxx.contains("clang++") ? "clang$2" : cxx.contains("g++") ? "gcc$2" : "cc$2");
      if (partner != cxx && !access(partner.c_str(), X_OK)) cc = partner;
    }
    if (cc.empty() && !w.uses_cpp) cc = selected_c_driver();
    if (cc.empty()) cc = available("cc") ? "cc" : available("gcc") ? "gcc" : "clang";
    cc = compiler_path(cc);
    check(!Path(cc).filename().string().contains("++"), "expected C driver for --cc");
    check(project.get("snapshot_cc", cc) == cc, "C compiler differs from migration snapshot");
    if (!w.uses_cpp) cxx = cc;
  } else cc.clear();
  check(project.get("snapshot_config", w.config) == w.config, "configuration differs from migration snapshot");
  check(project.get("snapshot_compiler", cxx) == cxx, "compiler differs from migration snapshot");
  auto name = Path(cxx).filename();
  msvc = name == "cl" || name == "cl.exe";
  check(!w.uses_c || !msvc, "native C requires a GCC or Clang style driver");
  if (w.root["project"].contains("requires_gcc")) {
    check(!msvc && capture({cxx, "--version"}).contains("Free Software Foundation") &&
              stoi(capture({cxx, "-dumpversion"})) >= 16,
          "project requires GCC 16 or newer");
  }
  flags = settings.list("flags");
  link_flags = settings.list("link_flags");
  archiver = settings.get("archiver", msvc ? "lib.exe" : "ar");
  auto target = settings.get("target"), sysroot = settings.get("sysroot");
  check(has({"true", "false"}, settings.get("cross", "false")), "expected boolean cross");
  cross = settings.get("cross") == "true" || !target.empty();
  w.windows = msvc;
  if (!target.empty()) w.darwin = target.contains("darwin") || target.contains("apple-macos");
  if (!target.empty()) w.coff = target.contains("windows") || target.contains("mingw");
  if (msvc) {
    check(w.deps.empty(), "MSVC external dependencies unsupported");
    check(executor == "ninja", "MSVC requires Ninja");
    check(!env("VCToolsInstallDir").empty() && !env("WindowsSdkDir").empty() &&
              !env("INCLUDE").empty() && !env("LIB").empty() && available(archiver),
          "MSVC developer SDK environment required");
    check(target.empty() && sysroot.empty() && cache.empty(), "unsupported MSVC profile");
    check(capture({cxx, "/?"}).contains("Microsoft"), "Microsoft cl required");
  }
  for (auto& f : {target.empty() ? string{} : "--target=" + target,
                  sysroot.empty() ? string{} : "--sysroot=" + sysroot})
    if (!f.empty()) {
      flags.push_back(f);
      link_flags.push_back(f);
    }
  if (w.uses_c && w.uses_cpp) {
    auto machine = [&](string driver) {
      Args cmd = {driver};
      append(cmd, flags);
      cmd.push_back("-dumpmachine");
      return trim(capture(cmd));
    };
    check(machine(cc) == machine(cxx), "C and C++ compiler target mismatch");
  }
  identity = fingerprint(cxx) + "|" + abi() + "|" + fingerprint(compiler_path(archiver)) +
             (cross ? "|cross" : "|host");
  check(identity == state.get("identity", identity),
        "compiler or ABI changed, use a fresh --build-dir");
  if (cross || !flags.empty() || !link_flags.empty())
    for (auto& [n, d] : w.deps)
      check(d.contains("native") || (!cross && d.contains("git")),
            "profile needs explicit target-native dependencies for " + n);
}
void Build::mark() {
  write_file(project_file(out / ".cdev.json", out / ".cpp-init.json"),
             "{\"root\":" + quote(fs::current_path()) + ",\"config\":" + quote(w.config) +
                 ",\"cc\":" + quote(cc) + ",\"compiler\":" + quote(cxx) + ",\"identity\":" + quote(identity) +
                 ",\"executor\":" + quote(executor) + ",\"cache\":" + quote(cache) +
                 ",\"profile\":" + quote(profile) + ",\"flags\":" + array_json(flags) +
                 ",\"link_flags\":" + array_json(link_flags) + ",\"msvc\":" +
                 quote(msvc ? "yes" : "no") + ",\"cross\":" + quote(cross ? "yes" : "no") + "}");
}
string Build::abi(bool use_c, bool use_cpp) const {
  if (!use_c) return driver_abi(cxx, false);
  auto c = "C|" + fingerprint(cc) + "|" + driver_abi(cc, true);
  return use_cpp ? c + "|CXX|" + driver_abi(cxx, false) : c;
}
string Build::driver_abi(string driver, bool c) const {
  if (msvc)
    return join(
        {cxx, env("VCToolsVersion"), env("WindowsSDKVersion"), env("VSCMD_ARG_TGT_ARCH"), w.config},
        "|");
  auto query = [&](string key) {
    Args cmd = {driver};
    append(cmd, flags);
    cmd.push_back(key);
    return trim(capture(cmd));
  };
  auto version = query("--version");
  return join({query("-dumpmachine"), version.substr(0, version.find('\n')),
               c ? fingerprint(query("-print-file-name=libc.so")) : fingerprint(query(w.coff     ? "-print-file-name=libstdc++.dll.a"
                                 : w.darwin ? "-print-file-name=libc++.dylib"
                                            : "-print-file-name=libstdc++.so")),
               w.config, array_json(flags), array_json(link_flags)},
              "|");
}
}  // namespace native
