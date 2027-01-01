#include "packages.h"
namespace native {
namespace {
using Inputs = map<string, Value>;
string arch(Build& b) {
  auto target = trim(capture({b.cxx, "-dumpmachine"}));
  check((b.w.coff     ? target.contains("mingw")
         : b.w.darwin ? target.contains("apple-darwin")
                      : target.contains("-linux")) &&
            (target.starts_with("x86_64-") || target.starts_with("aarch64-") ||
             (b.w.darwin && target.starts_with("arm64-"))),
        "unsupported provider target");
  return target.starts_with("x86_64-") ? "x64" : "arm64";
}
string baseline(const Value& cfg, string tool, const Request& r) {
  string base = cfg.get("baseline", r.previous["provider"].get("baseline"));
  if (base.empty()) {
    Path root = env("VCPKG_ROOT", Path(tool).parent_path());
    check(fs::exists(root / ".git"), "set packages.baseline to a vcpkg registry commit");
    base = trim(capture({"git", "-C", root, "rev-parse", "HEAD"}));
  }
  check(regex_match(base, regex("[a-f0-9]{40}")), "invalid vcpkg baseline");
  return base;
}
Path ports(Build& b, Request& r, string tool, Path folder, const Inputs& inputs, bool install) {
  auto cfg = b.w.root["packages"];
  auto& meta = r.record.fields["provider"];
  auto platform = arch(b) + (b.w.coff ? "-mingw-static" : b.w.darwin ? "-osx" : "-linux");
  auto triplet = cfg.get("triplet", platform);
  check(triplet == platform, "unsupported vcpkg triplet");
  put(meta, "triplet", triplet);
  Value manifest;
  put(manifest, "builtin-baseline", meta.get("baseline"));
  for (auto& [name, d] : inputs) {
    Value dep, override_item;
    put(dep, "name", name);
    dep.fields["features"] = strings(d.list("features"));
    put(override_item, "name", name);
    put(override_item, "version", d.get("version"));
    for (auto [field, item] : {pair{"dependencies", dep}, pair{"overrides", override_item}}) {
      auto& arr = manifest.fields[field];
      arr.kind = 'a';
      arr.items.push_back(item);
    }
  }
  auto root = folder / "installed";
  auto content = json(manifest);
  if (install) {
    write_file(folder / "vcpkg.json", content);
    check((b.cc + b.cxx).find_first_of(";$\"\n\\") == string::npos, "unsupported compiler path");
    write_file(
        folder / (triplet + ".cmake"),
        "set(VCPKG_TARGET_ARCHITECTURE " + arch(b) +
            ")\n"
            "set(VCPKG_CRT_LINKAGE dynamic)\nset(VCPKG_LIBRARY_LINKAGE "
            "static)\nset(VCPKG_CMAKE_SYSTEM_NAME " +
            (b.w.coff     ? "MinGW"
             : b.w.darwin ? "Darwin"
                          : "Linux") +
            ")\n"
            "set(VCPKG_CHAINLOAD_TOOLCHAIN_FILE \"${CMAKE_CURRENT_LIST_DIR}/compiler.cmake\")\n");
    string compilers;
    Args tools = {"env"};
    if (b.w.uses_c) {
      compilers += "set(CMAKE_C_COMPILER \"" + b.cc + "\")\n";
      tools.push_back("CC=" + b.cc);
    }
    if (b.w.uses_cpp) {
      compilers += "set(CMAKE_CXX_COMPILER \"" + b.cxx + "\")\n";
      tools.push_back("CXX=" + b.cxx);
    }
    write_file(folder / "compiler.cmake",
               compilers + "include(\"${VCPKG_ROOT_DIR}/scripts/toolchains/" +
                   (b.w.coff     ? "mingw"
                    : b.w.darwin ? "osx"
                                 : "linux") +
                   ".cmake\" OPTIONAL)\n");
    append(tools, {"VCPKG_MAX_CONCURRENCY=1", "VCPKG_DISABLE_METRICS=1", tool,
             "install", "--x-manifest-root=" + folder.string(), "--x-install-root=" + root.string(),
             "--overlay-triplets=" + folder.string(), "--triplet=" + triplet});
    capture(tools);
  }
  check(read_file(folder / "vcpkg.json") == content, "changed vcpkg manifest");
  auto status = read_file(root / "vcpkg/status");
  put(meta, "status", status);
  map<string, set<string>> found;
  istringstream in(status + "\n\n");
  Value stanza;
  for (string line; getline(in, line);) {
    if (line.ends_with('\r')) line.pop_back();
    if (line.empty()) {
      auto name = stanza.get("Package");
      if (!name.empty() && stanza.get("Architecture") != triplet &&
          stanza.get("Status") == "install ok installed")
        meta.fields["host"].fields[stanza.get("Architecture")].fields[name].fields[stanza.get(
            "Feature", "core")] = stanza;
      if (!name.empty() && stanza.get("Architecture") == triplet &&
          stanza.get("Status") == "install ok installed") {
        auto feature = stanza.get("Feature", "core");
        check(found[name].insert(feature).second, "ambiguous port " + name);
        if (inputs.contains(name) && feature == "core")
          check(inputs.at(name).get("version") == stanza.get("Version"),
                "vcpkg version mismatch " + name);
        meta.fields["graph"].fields[name].fields[feature] = stanza;
      }
      stanza = Value{};
    } else if (auto pos = line.find(": "); pos != string::npos && !line.starts_with(" "))
      put(stanza, line.substr(0, pos), line.substr(pos + 2));
  }
  for (auto& [name, features] : meta["graph"].fields) {
    check(features.contains("core") && !features["core"].get("Version").empty(),
          "incomplete vcpkg identity " + name);
    for (auto& [_, record] : features.fields) {
      istringstream dependencies(record.get("Depends"));
      for (string dep; getline(dependencies, dep, ',');) {
        dep = trim(dep);
        auto split = dep.find(':');
        auto target = dep.substr(0, split);
        check((split == string::npos || dep.substr(split + 1) == triplet)
                  ? found.contains(target) && found.at(target).contains("core")
                  : meta["host"][dep.substr(split + 1)][target].contains("core"),
              "incomplete vcpkg edge " + dep);
      }
    }
  }
  for (auto& [name, d] : inputs) {
    check(found[name].contains("core"), "missing port " + name);
    for (auto f : d.list("features")) check(found[name].contains(f), "missing feature " + f);
  }
  return root / triplet;
}
Path recipes(Build& b, Request& r, string tool, Path folder, const Inputs& inputs, bool install) {
  auto cfg = b.w.root["packages"];
  auto& meta = r.record.fields["provider"];
  string requirements = "[requires]\n", options = "[options]\n";
  for (auto& [name, d] : inputs) {
    requirements += name + "/" + d.get("version") + "\n";
    for (auto opt : d.list("conan_options")) options += name + "/*:" + opt + "\n";
  }
  auto content = requirements + "\n" + options + "\n[generators]\nCMakeDeps\n";
  auto profile = folder / "profile";
  if (cfg.contains("conan_profile"))
    profile = local(fs::current_path(), cfg.get("conan_profile"));
  else {
    check(!b.w.darwin && !b.w.coff, "set packages.conan_profile outside Linux");
    auto clang = capture({b.cxx, "--version"}).contains("clang");
    auto major = trim(capture({b.cxx, "-dumpversion"}));
    major.resize(major.find('.') == string::npos ? major.size() : major.find('.'));
    Args tools;
    if (b.w.uses_c) tools.push_back("\"c\":" + quote(b.cc));
    if (b.w.uses_cpp) tools.push_back("\"cpp\":" + quote(b.cxx));
    string settings =
        "[settings]\nos=Linux\narch=" + string(arch(b) == "x64" ? "x86_64" : "armv8") +
        "\ncompiler=" + (clang ? "clang" : "gcc") + "\ncompiler.version=" + major +
        (b.w.uses_cpp ? "\ncompiler.libcxx=libstdc++11\ncompiler.cppstd=" +
        b.w.root["project"].get("standard", "26") : "") + "\nbuild_type=" + b.w.config +
        "\n[conf]\ntools.build:jobs=1\ntools.build:compiler_executables={" + join(tools, ",") +
        "}\n";
    if (install) write_file(profile, settings);
    check(read_file(profile) == settings, "changed Conan profile");
  }
  put(meta, "profile", sha(profile));
  auto lock = folder / "resolved.lock";
  if (install) {
    write_file(folder / "conanfile.txt", content);
    Args cmd = {tool,
                "install",
                folder,
                "--output-folder=" + folder.string(),
                "--format=json",
                "--build=missing",
                "--lockfile-out=" + lock.string(),
                "-pr:h",
                profile,
                "-pr:b",
                profile,
                "-s:h",
                "build_type=" + b.w.config};
    auto previous = r.previous["provider"].get("lock");
    if (!previous.empty()) {
      write_file(folder / "input.lock", previous);
      cmd.push_back("--lockfile=" + (folder / "input.lock").string());
    } else
      cmd.push_back("--lockfile=");
    write_file(folder / "result.json", capture(cmd));
  }
  check(read_file(folder / "conanfile.txt") == content, "changed Conan manifest");
  auto native_lock = read_file(lock);
  auto pins = parse_json(native_lock);
  check(pins["requires"].kind == 'a', "invalid Conan lock");
  set<string> locked_refs;
  for (auto field : {"requires", "build_requires", "python_requires", "config_requires"})
    for (auto& pin : pins.list(field)) locked_refs.insert(pin.substr(0, pin.find('%')));
  put(meta, "lock", native_lock);
  auto result = parse_json(read_file(folder / "result.json"));
  map<pair<string, string>, string> resolved;
  set<string> found;
  auto& nodes = result["graph"]["nodes"];
  check(nodes.contains("0"), "missing Conan root");
  set<string> reached = {"0"};
  Args pending = {"0"};
  while (!pending.empty()) {
    string current = pending.back();
    pending.pop_back();
    auto& edges = nodes[current]["dependencies"];
    check(edges.kind == 't', "invalid Conan edges");
    for (auto& [to, edge] : edges.fields) {
      auto ref = edge.get("ref");
      check(nodes.contains(to) && !ref.empty() &&
                (nodes[to].get("ref") == ref || nodes[to].get("ref").starts_with(ref + "#")),
            "invalid Conan dependency edge");
      if (reached.insert(to).second) pending.push_back(to);
    }
  }
  check(reached.size() == nodes.fields.size(), "unreachable Conan package");
  for (auto& [number, n] : nodes.fields) {
    auto ref = n.get("ref");
    if (number != "0") {
      auto name = ref.substr(0, ref.find('/'));
      check(ref.find('/') < ref.find('#') && ref.contains('#') && !ref.ends_with('#'),
            "unversioned Conan recipe");
      auto [prior, unique] = resolved.emplace(pair{n.get("context", "host"), name}, ref);
      check(unique || prior->second == ref, "conflicting Conan revisions for " + name);
      check(locked_refs.contains(ref), "missing Conan revision in provider lock " + ref);
      check(!n.get("package_id").empty() && (!n.get("prev").empty() || n.get("binary") == "Skip"),
            "missing Conan binary identity");
      if (inputs.contains(name) && n.get("context", "host") == "host") {
        check(found.insert(name).second &&
                  ref.starts_with(name + "/" + inputs.at(name).get("version") + "#"),
              "Conan version mismatch " + name);
        for (auto opt : inputs.at(name).list("conan_options")) {
          auto pos = opt.find('=');
          check(n["options"].get(opt.substr(0, pos)) == opt.substr(pos + 1),
                "Conan option mismatch");
        }
      }
    }
    // Conan stores packages outside the generator directory. Verify these
    // artifacts before re-evaluating generated CMake imports on cache hits.
    auto& node = meta.fields["graph"].fields[number];
    if (number != "0" && !n.get("package_folder").empty() && n.get("binary") != "Skip") {
      Path root = n.get("package_folder");
      check(root.is_absolute() && fs::is_directory(root), "missing Conan package folder");
      for (auto& item : fs::recursive_directory_iterator(root))
        if (item.is_regular_file())
          put(node.fields["files"], item.path().lexically_relative(root), sha(item.path()));
    }
    for (string k : {"ref", "package_id", "prev", "options", "settings", "context", "rrev"})
      if (n.contains(k)) node.fields[k] = n[k];
    for (auto& [to, edge] : n["dependencies"].fields)
      put(node.fields["edges"], to, edge.get("ref"));
  }
  check(found.size() == inputs.size(), "incomplete Conan graph");
  return folder;
}
}  // namespace
Path registry(Build& b, Request& r, string tool, Path folder, string) {
  Inputs inputs;
  for (auto [_, d] : r.missing) {
    put(d, "version", d.get(r.provider + "_version", d.get("version")));
    inputs.emplace(d.get(r.provider), d);
  }
  auto& meta = r.record.fields["provider"];
  if (r.provider == "vcpkg") {
    auto base = baseline(b.w.root["packages"], tool, r);
    put(meta, "baseline", base);
    folder = local(folder, base);
  }
  auto receipt = folder / "receipt";
  bool install = r.update || !fs::exists(receipt);
  check(!install || r.allow_build, "sync packages first");
  if (install && fs::exists(folder)) {
    auto saved = folder.string() + ".previous.XXXXXX";
    check(mkdtemp(saved.data()), "cannot preserve previous package cache");
    fs::rename(folder, Path(saved) / "cache");
    r.backup = Path(saved) / "cache";
  }
  if (install) r.pending = folder;
  fs::create_directories(folder);
  auto prefix = r.provider == "vcpkg" ? ports(b, r, tool, folder, inputs, install)
                                      : recipes(b, r, tool, folder, inputs, install);
  check(fs::is_directory(prefix), "missing package prefix");
  // Verify generated package configuration before executing it on reuse.
  for (auto& item : fs::recursive_directory_iterator(folder)) {
    auto file = item.path();
    check(!item.is_symlink() || fs::is_regular_file(file),
          "unsupported package symlink " + file.string());
    // Generated SPDX reports carry fresh timestamps and document namespaces.
    if (r.provider == "vcpkg" && file.filename() != "vcpkg.spdx.json" && item.is_regular_file() &&
        file.string().starts_with(prefix.string() + "/"))
      put(meta.fields["artifacts"], file.lexically_relative(prefix), sha(file));
    if (item.is_regular_file() && file.extension() == ".cmake")
      put(meta.fields["cmake"], file.lexically_relative(folder), sha(file));
  }
  auto digest = fingerprint_text(json(meta));
  if (r.locked) check(json(meta) == json(r.previous["provider"]), "locked provider cache mismatch");
  if (!install) check(read_file(receipt) == digest, "provider cache mismatch, run update");
  return prefix;
}
}  // namespace native
