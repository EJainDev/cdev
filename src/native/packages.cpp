#include "packages.h"

#include "provider_version.h"
namespace native {
namespace {
bool installed_package(Build& b, Value d, string alias) {
  auto version = d.get("version");
  check(regex_match(version, regex("[0-9]+([.][0-9]+){0,3}")), "expected exact package version");
  put(d, "cmake", id(d.get("package")));
  if (!d.list("features").empty() || !d.list("conan_options").empty()) return false;
  put(d, "_discovery", "true");
  auto folder = b.out / "discovery" / fingerprint_text(json(d) + alias + env("CMAKE_PREFIX_PATH"));
  try {
    b.w.external[alias] = probe(b, folder, d, alias, false);
    return true;
  } catch (const exception&) {
    return false;
  }
}
#include "system.inc"
// Overlay contents participate even when the provider would skip installation.
void provider_inputs(Value& provider, string name) {
  for (auto key : {"CFLAGS", "CXXFLAGS", "LDFLAGS", "CC", "CMAKE_TOOLCHAIN_FILE"})
    if (!env(key).empty()) put(provider.fields["environment"], key, env(key));
  for (auto key : {"CC", "CMAKE_TOOLCHAIN_FILE"}) {
    auto file = env(key);
    if (!file.empty() && fs::is_regular_file(file))
      put(provider.fields["input_files"], key, sha(file));
  }
  if (name == "conan") {
    put(provider, "home", env("CONAN_HOME", env("HOME") + "/.conan2"));
    return;
  }
  put(provider, "root", env("VCPKG_ROOT"));
  for (auto key : {"VCPKG_OVERLAY_PORTS", "VCPKG_OVERLAY_TRIPLETS"}) {
    istringstream paths(env(key));
    string dir;
    while (getline(paths, dir, ':')) {
      check(!dir.empty() && fs::is_directory(dir), "invalid vcpkg overlay");
      auto base = fs::canonical(dir);
      auto& files = provider.fields[key].fields[base.string()];
      for (auto& file : fs::recursive_directory_iterator(base)) {
        check(!file.is_symlink(), "unsafe vcpkg overlay symlink");
        if (file.is_regular_file())
          put(files, file.path().lexically_relative(base), sha(file.path()));
      }
    }
  }
}
void validate(const Request& r) {
  map<string, string> specs;
  for (auto& [alias, d] : r.missing) {
    auto name = d.get(r.provider);
    check(regex_match(
              name, regex(r.provider == "vcpkg" ? "[a-z0-9][a-z0-9-]*" : "[a-z0-9][a-z0-9_+.-]*")),
          "missing or invalid " + r.provider + " mapping for " + alias);
    auto [pos, created] = specs.emplace(name, json(d));
    check(created || pos->second == json(d), "conflicting requirements for " + name);
    auto features = d.list("features"), opts = d.list("conan_options");
    check(features.empty() || r.provider == "vcpkg" || !opts.empty(),
          "missing Conan options for features");
    check(opts.empty() || r.provider == "conan" || !features.empty(),
          "missing vcpkg features for options");
    set<string> keys;
    for (auto f : features)
      check(regex_match(f, regex("[a-z0-9][a-z0-9-]*")) && keys.insert(f).second,
            "invalid or duplicate feature");
    keys.clear();
    for (auto o : opts)
      check(regex_match(o, regex("[A-Za-z0-9_]+=[A-Za-z0-9_.+-]+")) &&
                keys.insert(o.substr(0, o.find('='))).second,
            "invalid or conflicting Conan option");
  }
}
}  // namespace
void packages(Build& b, Request& r) try {
  auto cfg = b.w.root["packages"];
  auto original = parse_manifest(r.original);
  bool existing = false;
  map<string, string> names;
  set<string> incomplete;
  map<string, string> mapped;
  for (auto& [alias, d] : b.w.deps)
    if (d.contains("package")) {
      auto identity = d.get(r.provider);
      if (!identity.empty()) {
        auto [it, added] = mapped.emplace(identity, d.get("package"));
        check(added || it->second == d.get("package"), "conflicting requirements for " + identity);
      }
      auto [p, new_name] = names.emplace(d.get("package"), d.get("version"));
      check(new_name || p->second == d.get("version"), "conflicting versions for " +
                                                           d.get("package") + ": " + p->second +
                                                           " and " + d.get("version"));
    }
  // Reject incompatible declarations before probing any installed CMake code.
  names.clear();
  for (auto& [alias, d] : b.w.deps)
    if (d.contains("package")) {
      auto [p, fresh] = names.emplace(d.get("package"), json(d));
      check(fresh || p->second == json(d), "ambiguous package " + d.get("package"));
      if (!installed_package(b, d, alias)) incomplete.insert(d.get("package"));
    }
  // A package must supply every requested target from a single installation.
  for (auto& [alias, d] : b.w.deps)
    if (d.contains("package")) {
      auto& record = r.record.fields["dependencies"].fields[alias];
      put(record, "platform", host);
      put(record, "package", d.get("package"));
      put(record, "version", d.get("version"));
      for (auto& tool : systems)
        if (d.contains(tool.name))
          put(record.fields["system_mappings"], tool.name, d.get(tool.name));
      if (!incomplete.contains(d.get("package"))) {
        put(record, "source", "installed");
        continue;
      }
      existing |= d.get("_base") != fs::current_path() ||
                  original["dependencies"][d.get("_key")].contains("package");
      r.missing.emplace(alias, d);
      put(record, "source", r.provider);
    }
  if (r.locked)
    for (auto& [alias, d] : b.w.deps)
      if (d.contains("package"))
        check(r.record["dependencies"][alias].get("source") ==
                  r.previous["dependencies"][alias].get("source"),
              "locked package source changed for " + alias);
  if (r.missing.empty()) {
    if (r.plan || r.approve) cerr << "No system packages required.\n";
    return;
  }
  for (auto& tool : systems)
    if (r.provider == tool.name) return system_packages(b, r, tool);
  validate(r);
  if (cfg.get("provider", "vcpkg") != r.provider) {
    check(!r.locked && r.allow_build, "locked provider migration");
    if (existing) {
      cerr << "Migrate all external packages to " << r.provider << "? [y/N] " << flush;
      string answer;
      check(getline(cin, answer) && (answer == "yes" || answer == "y"), "migration cancelled");
    }
    r.document = set_provider(r.document, r.provider);
    check(parse_manifest(r.document)["packages"].get("provider") == r.provider,
          "cannot edit provider");
  }
  auto name = r.provider;
  auto tool = available(name) ? compiler_path(name) : managed(name, "", r.allow_build);
  auto version = trim(capture({tool, name == "conan" ? "--version" : "version"}));
  check(provider_version(name, version), "incompatible " + name + " version");
  auto& provider = r.record.fields["provider"];
  put(provider, "name", name);
  put(provider, "version", version);
  put(provider, "sha256", sha(tool));
  if (name == "conan" && cfg.contains("conan_profile"))
    put(provider, "profile", sha(local(fs::current_path(), cfg.get("conan_profile"))));
  provider_inputs(provider, name);
  put(provider, "target", trim(capture({b.cxx, "-dumpmachine"})));
  put(provider, "compiler", b.cxx);
  if (b.w.uses_c) put(provider, "cc", b.cc);
  put(provider, "configuration", b.w.config);
  put(provider, "inputs", fingerprint_text(json(provider)));
  if (r.locked)
    for (auto& [field, value] : provider.fields)
      check(json(value) == json(r.previous["provider"][field]),
            "locked provider input mismatch: " + field);
  auto key =
      fingerprint_text(array_json({r.record.get("request"), b.identity, b.profile, b.w.config,
                                   json(provider), json(r.record["dependencies"])}));
  Path folder = local(fs::current_path(), state_dir() + "/packages/" + key);
  auto prefix = registry(b, r, tool, folder, version);
  for (auto [alias, d] : r.missing) {
    put(d, "cmake", d.get("package"));
    put(d, "prefix", prefix);
    put(d, "_strict", "true");
    put(d, "_provider", name);
    d.fields.erase("version");
    b.w.external[alias] = probe(
        b, b.out / "imports" / key / id(d.get("_key")) / fingerprint_text(alias), d, alias, false);
  }
} catch (...) {
  if (!r.locked && r.allow_build && !r.plan && !r.approve) suggest(r);
  throw;
}
}  // namespace native
