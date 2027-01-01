#include <fcntl.h>
#include <sys/file.h>

#include "packages.h"
namespace native {
string fingerprint_text(string s) {
  auto dir = local(fs::current_path(), state_dir());
  fs::create_directories(dir);
  string p = dir / ".hash.XXXXXX";
  auto fd = mkstemp(p.data());
  check(fd >= 0, "cannot create checksum file");
  close(fd);
  struct Temp {
    string path;
    ~Temp() { unlink(path.c_str()); }
  } guard{p};
  write_file(p, s);
  return sha(p);
}
namespace {
string requested(Build& b, const string& provider) {
  Value data;
  auto config = b.w.root["packages"];
  put(config, "provider", provider);
  data.fields["packages"] = config;
  for (auto [alias, d] : b.w.deps) {
    put(d, "_base", Path(d.get("_base")).lexically_relative(fs::current_path()));
    data.fields["requests"].fields[alias] = d;
  }
  for (auto& [name, target] : b.w.targets) {
    auto& t = data.fields["targets"].fields[name];
    put(t, "standard", target.standard);
    if (target.uses_c) put(t, "c_standard", target.c_standard);
    for (auto& p : scopes) t.fields[p + "links"] = strings(target.settings.at(p + "links"));
  }
  return json(data);
}
void hash_headers(Value& files, Path directory) {
  auto base = fs::canonical(directory);
  if (base == "/usr/include" || base == "/usr/local/include" || base == "/" ||
      !fs::is_directory(base))
    return;
  Args batch = {"sha256sum", "--zero", "--"};
  auto flush = [&] {
    if (batch.size() == 3) return;
    auto data = capture(batch);
    size_t offset = 0;
    for (size_t i = 3; i < batch.size(); ++i) {
      auto end = data.find('\0', offset);
      check(end != string::npos && end >= offset + 66, "invalid checksum output");
      put(files, batch[i], data.substr(offset, 64));
      offset = end + 1;
    }
    batch.resize(3);
  };
  for (auto it = fs::recursive_directory_iterator(base); it != fs::recursive_directory_iterator{};
       ++it) {
    auto path = it->path();
    if (it->is_directory() && has({".git", ".cpp-init", ".cdev-cpp"}, path.filename()))
      it.disable_recursion_pending();
    if (it->is_regular_file()) {
#ifdef __APPLE__
      put(files, path, sha(path));
#else
      batch.push_back(path);
#endif
      if (batch.size() >= 64) flush();
    }
  }
  flush();
}
void assumptions(Build& b, Request& req) {
  for (auto& [alias, d] : b.w.deps) {
    auto& record = req.record.fields["dependencies"].fields[alias];
    if (d.contains("git")) {
      put(record, "revision", b.revisions.at(alias));
      put(record, "adapter", b.adapters.at(alias));
      put(record, "cache_key", b.dependency_keys.at(alias));
      put(record, "source", d.get("git"));
    }
    auto& usage = b.w.external.at(alias);
    auto& files = record.fields["files"];
    for (auto& [key, list] : usage) {
      record.fields["usage"].fields[key] = strings(list);
      for (auto& item : list)
        if (Path(item).is_absolute() && fs::is_regular_file(item)) put(files, item, sha(item));
    }
    if (d.contains("native")) {
      auto meta = sdk_path(fs::absolute(d.get("prefix", "/usr/local")), d.get("native"));
      put(files, meta, sha(meta));
    }
    if (d.contains("pkg_config")) {
      auto cmd = pkg_config_command(d);
      append(cmd, {"--modversion", d.get("pkg_config")});
      put(record, "version", trim(capture(cmd)));
      cmd[cmd.size() - 2] = "--variable=pcfiledir";
      auto folder = trim(capture(cmd));
      auto file = d.get("pkg_config") + ".pc";
      auto pc = Path(folder) / file;
      if (!fs::is_regular_file(pc)) pc = Path(replace_all(folder, "\\ ", " ")) / file;
      check(fs::is_regular_file(pc), "missing pkg-config metadata " + pc.string());
      put(files, pc, sha(pc));
      for (auto& opt : usage["options"])
        if (opt.starts_with("-I") && opt.size() > 2) hash_headers(files, opt.substr(2));
      Args dirs;
      for (auto& item : usage["libraries"])
        if (item.starts_with("-L")) dirs.push_back(item);
      for (auto& item : usage["libraries"])
        if (item.starts_with("-l") && item.size() > 2) {
          for (string ext : {b.w.darwin ? ".dylib" : ".so", ".a"}) {
            auto file = "lib" + item.substr(2) + ext;
            Args query = {b.cxx};
            append(query, dirs);
            query.push_back("-print-file-name=" + file);
            Path resolved = trim(capture(query));
            for (auto& dir : dirs) {
              auto candidate = Path(dir.substr(2)) / file;
              if (fs::is_regular_file(candidate)) {
                resolved = candidate;
                break;
              }
            }
            if (resolved.is_absolute() && fs::is_regular_file(resolved)) {
              put(files, resolved, sha(resolved));
              break;
            }
          }
        }
    }
    for (auto& inc : usage["includes"]) hash_headers(files, inc);
  }
}
}  // namespace
void reconcile(Build& b, Request& req) {
  auto path = local(fs::current_path(), lock_path());
  auto& w = b.w;
  bool external =
      ranges::any_of(w.deps, [](auto& pair) { return pair.second.contains("package"); });
  if (!req.locked && !req.sync && !external && !fs::exists(path) && req.provider.empty()) return;
  auto guard = local(fs::current_path(), state_dir() + "/sync.lock");
  fs::create_directories(guard.parent_path());
  struct File {
    int fd;
    ~File() {
      if (fd >= 0) close(fd);
    }
  } file{open(guard.c_str(), O_CLOEXEC | O_NOFOLLOW | O_CREAT | O_RDWR, 0600)};
  check(file.fd >= 0 && !flock(file.fd, LOCK_EX | LOCK_NB), "another sync in progress");
  check(!fs::exists(path) || fs::is_regular_file(path), "unsafe lockfile");
  auto old = fs::exists(path) ? read_file(path) : string{};
  Value lock;
  if (fs::exists(path)) {
    lock = parse_json(old);
    lock.keys({"schema", "resolutions"});
    check(lock.get("schema") == "1" && lock["resolutions"].kind == 't', "unsupported lockfile");
  }
  put(lock, "schema", "1");
  auto key = array_json({w.config, b.profile, b.identity});
  auto& entry = lock.fields["resolutions"].fields[key];
  req.previous = entry;
  auto configured = w.root["packages"].get("provider", "vcpkg");
  if (req.provider.empty()) req.provider = configured;
  auto request = requested(b, req.provider);
  auto standard_request = requested(b, configured);
  if (req.locked && !entry.contains("provider")) request = standard_request;
  bool matches = entry.get("request") == request;
  if (req.locked) check(matches, "locked configuration or request mismatch, run sync");
  if (!req.allow_build && !matches && external)
    fail("missing dependency resolution, sync or build first");
  if (!matches || req.update) req.previous = Value{};
  for (auto& [alias, d] : w.deps)
    if (d.contains("git")) {
      auto rev = req.previous["dependencies"][alias].get("revision");
      if (req.locked)
        check(regex_match(rev, regex("([0-9a-f]{40}|[0-9a-f]{64})")), "missing locked Git revision");
      if (!rev.empty()) put(d, "ref", rev);
    }
  put(req.record, "request", request);
  put(req.record, "abi", b.abi());
  for (auto key : {"SDKROOT", "MACOSX_DEPLOYMENT_TARGET", "CPATH", "C_INCLUDE_PATH", "CPLUS_INCLUDE_PATH",
                   "LIBRARY_PATH", "INCLUDE", "LIB", "CMAKE_PREFIX_PATH", "PKG_CONFIG_PATH",
                   "PKG_CONFIG_LIBDIR", "PKG_CONFIG_SYSROOT_DIR", "CMAKE_INCLUDE_PATH",
                   "CMAKE_LIBRARY_PATH", "CMAKE_FRAMEWORK_PATH", "COMPILER_PATH", "GCC_EXEC_PREFIX"})
    if (!env(key).empty()) put(req.record.fields["environment"], key, env(key));
  if (req.locked)
    check(json(req.record["environment"]) == json(req.previous["environment"]),
          "locked environment mismatch");
  if (req.plan) {
    packages(b, req);
    return;
  }
  b.resolve(req.allow_build);
  if (external) packages(b, req);
  if (req.missing.empty()) put(req.record, "request", standard_request);
  b.resolved = true;
  assumptions(b, req);
  if (req.locked || !req.allow_build) {
    check(json(entry) == json(req.record), "locked identity mismatch");
    req.stage_receipt();
    req.pending.clear();
    return;
  }
  entry = req.record;
  auto content = json(lock) + "\n";
  auto doc = local(fs::current_path(), manifest_path());
  check(
      read_file(doc) == req.original && (!fs::exists(path) ? old.empty() : read_file(path) == old),
      "concurrent project edit");
  bool change = req.document != req.original;
  req.stage_receipt();
  if (change) write_file(doc, req.document);
  try {
    write_file(path, content);
    req.pending.clear();
  } catch (...) {
    if (change) write_file(doc, req.original);
    throw;
  }
}
}  // namespace native
