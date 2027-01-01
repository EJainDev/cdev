#include <sys/utsname.h>

#include "packages.h"
#include "tool_version.h"
namespace native {
namespace {
Path storage() {
  auto current = env("CDEV_HOME"), legacy = env("CPP_INIT_HOME");
  check(current.empty() || legacy.empty() || current == legacy,
        "conflicting CDEV_HOME and CPP_INIT_HOME");
  Path home = current.empty() ? legacy : current;
  if (home.empty()) {
    Path data = env("XDG_DATA_HOME", env("HOME") + "/.local/share");
    auto old = data / "cpp-init";
    check(!fs::exists(fs::symlink_status(old / "catalog.json")) &&
              !fs::exists(fs::symlink_status(old / "selected-gcc")),
          "Legacy cpp-init configuration found. Set CDEV_HOME explicitly to choose a directory");
    home = data / "EJainDev/cdev-cpp";
  }
  check(home.is_absolute() && home != home.root_path() && !fs::is_symlink(home),
        "unsafe CDEV_HOME");
  home = fs::weakly_canonical(home);
  check(home != home.root_path(), "unsafe CDEV_HOME");
  return home;
}
string platform() {
  utsname info{};
  check(!uname(&info), "cannot identify host");
  return string(info.sysname) + "-" + info.machine;
}
string version_id(string v) {
  check(regex_match(v, regex("[0-9][0-9.a-zA-Z+-]*")), "expected exact tool version");
  return v;
}
string digest(Path path) { return sha(path); }
string inspect(Path dir, string name, string version) {
  auto receipt = local(dir, "receipt.json");
  check(fs::is_regular_file(receipt), "missing installation receipt " + dir.string());
  auto r = parse_json(read_file(receipt));
  auto file = local(dir, "payload/" + r.get("bin"));
  check(r.get("name") == name && r.get("version") == version && r.get("platform") == platform() &&
            fs::is_regular_file(file) && access(file.c_str(), X_OK) == 0 &&
            digest(file) == r.get("digest"),
        "tool identity mismatch " + name);
  return file;
}
// Pinned Linux distributions. A user catalog replaces these defaults in full.
constexpr auto registry_commit = "9eec002df1cd109f8f104cd966a763daf9751489";
Value defaults(string name) {
  check(platform() == "Linux-x86_64", "no trusted " + name + " distribution for " + platform());
  Value dist;
  auto add = [&](string version, string url, string bin, string hash) {
    dist.fields["stable"] = {version, 's'};
    auto& spec = dist.fields[version];
    spec.fields["platform"] = {platform(), 's'};
    spec.fields["source"] = {url, 's'};
    spec.fields["bin"] = {bin, 's'};
    spec.fields["sha256"] = {hash, 's'};
  };
  if (name == "gcc")
    add("16.2.0", "https://compiler-explorer.s3.amazonaws.com/opt/gcc-16.2.0.tar.xz",
        "gcc-16.2.0/bin/g++", "7bffbfc6b2eb997a7a6e3cbd013372b41de5746850ded8b6453f9820e5678828");
  if (name == "conan")
    add("2.36.0",
        "https://github.com/conan-io/conan/releases/download/2.36.0/conan-2.36.0-linux-x86_64.tgz",
        "bin/conan", "4dd3ecd493df1deb5cceb3ff782bf45e618baaa13015bd1f8a3a1fd48763ac91");
  if (name == "vcpkg")
    add("2026-11-30-43a535d19973ad34883828ded8ccac274e6905ed",
        "https://github.com/microsoft/vcpkg-tool/releases/download/2026-11-30/vcpkg-glibc",
        "registry/vcpkg", "3a5511d35669995261b4e9befe2a947d0f30633b5cd7f316cdbe27d21aff7d81");
  return dist;
}
string install(Path dir, string name, string version, Value spec, bool builtin) {
  auto uri = spec.get("source"), hash = spec.get("sha256"), bin = spec.get("bin");
  check(spec.get("platform") == platform() && regex_match(hash, regex("[0-9a-f]{64}")) &&
            (uri.starts_with("https://") || Path(uri).is_absolute()),
        "untrusted or incompatible tool distribution");
  bool registry = builtin && name == "vcpkg";
  if (registry)
    cout << "Includes https://github.com/microsoft/vcpkg.git at " << registry_commit << "\n";
  cout << "Install " << name << " " << version << " from " << uri << " (SHA256 " << hash
       << ")? [y/N] " << flush;
  string answer;
  check(getline(cin, answer) && (answer == "y" || answer == "yes"), "installation cancelled");
  fs::create_directories(dir.parent_path());
  auto temp = dir.string() + ".stage.XXXXXX";
  check(mkdtemp(temp.data()), "cannot stage tool");
  try {
    Path stage = temp, payload = stage / "payload", archive = stage / "package.tar";
    fs::create_directory(payload);
    if (uri.starts_with("https://"))
      capture({"curl", "-q", "--fail", "--proto", "=https", "--location", "--output", archive, "--",
               uri});
    else
      fs::copy_file(uri, archive);
    check(digest(archive) == hash, "checksum mismatch");
    if (registry) {
      auto root = payload / "registry";
      capture({"git", "clone", "--depth=1", "--branch", "2026.10.16", "--no-checkout",
               "https://github.com/microsoft/vcpkg.git", root});
      check(trim(capture({"git", "-C", root, "rev-parse", "HEAD"})) == registry_commit,
            "unexpected vcpkg registry commit");
      capture({"git", "-C", root, "checkout", "--detach", registry_commit});
      fs::rename(archive, root / "vcpkg");
      fs::permissions(root / "vcpkg", fs::perms::owner_exec, fs::perm_options::add);
    } else
      capture({"env", "-u", "TAR_OPTIONS", "tar", "--no-same-owner", "--no-same-permissions", "-xf",
               archive, "-C", payload});
    fs::remove(archive);
    for (auto& e : fs::recursive_directory_iterator(payload)) {
      auto rel = fs::canonical(e.path()).lexically_relative(payload);
      check(!rel.empty() && *rel.begin() != ".." && (e.is_directory() || e.is_regular_file()),
            "unsafe tool archive");
    }
    auto file = local(payload, bin);
    check(fs::is_regular_file(file) && !access(file.c_str(), X_OK), "missing tool executable");
    if (name == "gcc")
      check(trim(capture({file, "-dumpfullversion"})) == version &&
                capture({file, "-dumpmachine"}).starts_with(platform().substr(6) + "-"),
            "compiler version or platform mismatch");
    else
      check(reports_version(capture({file, name == "vcpkg" ? "version" : "--version"}), version),
            "tool version mismatch");
    write_file(stage / "receipt.json",
               "{\"name\":" + quote(name) + ",\"version\":" + quote(version) + ",\"platform\":" +
                   quote(platform()) + ",\"bin\":" + quote(bin) + ",\"source\":" + quote(uri) +
                   ",\"sha256\":" + quote(hash) + ",\"digest\":" + quote(digest(file)) + "}");
    fs::rename(stage, dir);
  } catch (...) {
    fs::remove_all(temp);
    throw;
  }
  return inspect(dir, name, version);
}
}  // namespace
string managed(string name, string version, bool allow_install) {
  auto home = storage(), selection = local(home, "selected-" + id(name));
  if (version.empty() && fs::is_regular_file(selection)) {
    version = trim(read_file(selection));
    if (version == "system" && name == "gcc") return compiler_path("g++");
  }
  auto base = local(home, "tools/" + name);
  if (!version.empty()) {
    auto dir = local(base, version_id(version));
    if (fs::exists(dir)) return inspect(dir, name, version);
  }
  auto catalog = local(home, "catalog.json");
  const bool builtin = !fs::exists(catalog);
  auto dist = builtin ? defaults(name) : parse_json(read_file(catalog))[name];
  if (version.empty()) version = dist.get("stable");
  auto dir = local(base, version_id(version));
  if (fs::exists(dir)) return inspect(dir, name, version);
  check(allow_install && dist.contains(version), "unavailable " + name + " " + version);
  return install(dir, name, version, dist[version], builtin);
}
string selected_c_driver() {
  auto selection = local(storage(), "selected-gcc");
  if (!fs::is_regular_file(selection)) return {};
  if (trim(read_file(selection)) == "system") return compiler_path("gcc");
  auto dir = Path(managed("gcc", "", false)).parent_path();
  auto driver = local(dir, "gcc");
  check(fs::is_regular_file(driver) && !access(driver.c_str(), X_OK),
        "selected GCC package lacks gcc, set CC or --cc");
  return driver.string();
}
int tools_command(string op, Args args) {
  check(!args.empty(), "expected action");
  auto action = args.front();
  args.erase(args.begin());
  if (op == "cache") {
    auto tool = args.empty() ? string("ccache") : args.front();
    check(args.size() <= 1 && has({"ccache", "sccache"}, tool) && has({"stats", "reset"}, action),
          "cache stats|reset [ccache|sccache]");
    check(available(tool), "missing " + tool);
    return execute({tool, action == "stats" ? "--show-stats" : "--zero-stats"});
  }
  auto home = storage(), base = local(home, "tools/gcc"), selection = local(home, "selected-gcc");
  if (action == "list") {
    done(args);
    if (fs::is_directory(base))
      for (auto& e : fs::directory_iterator(base))
        if (!e.is_symlink() && fs::is_regular_file(e.path() / "receipt.json"))
          cout << "gcc " << e.path().filename().string() << '\n';
    return 0;
  }
  if (action == "show") {
    if (flag(args, "--c")) {
      auto cc = option(args, "--cc", env("CC"));
      done(args);
      if (cc.empty()) cc = selected_c_driver();
      cc = compiler_path(cc.empty() ? "cc" : cc);
      cout << cc << "\n" << capture({cc, "--version"}) << capture({cc, "-dumpmachine"});
      return 0;
    }
    auto cxx = option(args, "--compiler", env("CXX"));
    done(args);
    if (cxx.empty()) cxx = managed("gcc", "", false);
    cxx = compiler_path(cxx);
    cout << cxx << "\n"
         << capture({cxx, "--version"}) << capture({cxx, "-dumpmachine"})
         << capture({cxx, "-print-file-name=libstdc++.so"});
    return 0;
  }
  check(args.size() == 1 && has({"install", "use", "remove"}, action),
        "toolchain install|use|remove VERSION");
  auto v = args.front();
  if (action == "use" && v == "system") {
    compiler_path("g++");
    write_file(selection, v);
    return 0;
  }
  auto dir = local(base, version_id(v));
  if (action == "remove") {
    check(!fs::exists(selection) || trim(read_file(selection)) != v,
          "change active toolchain first");
    inspect(dir, "gcc", v);
    fs::remove_all(dir);
    return 0;
  }
  cout << managed("gcc", v, action == "install") << '\n';
  if (action == "use") write_file(selection, v);
  return 0;
}
}  // namespace native
