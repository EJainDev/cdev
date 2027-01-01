#include <functional>

#include "native.h"
namespace native {
// Keep the declaration grammar authoritative, but avoid running the regex
// engine over every byte of ordinary translation units.
static bool uses_modules(const string& src) {
  if (src.ends_with(".cppm") || src.ends_with(".ixx")) return true;
  auto text = read_file(src);
  if (!text.contains("import") && !text.contains("module")) return false;
  static const regex decl(R"((^|[\n;])\s*(export\s+)?(import|module)\s+)");
  return regex_search(text, decl);
}

Workspace::Workspace(string cfg, const Value* replacement) : config(id(cfg)) {
  read(fs::current_path(), replacement);
  for (auto& [alias, d] : deps)
    for (auto& name : d.list("consumers")) {
      check(targets.contains(name), "missing consumer " + name);
      auto& links = targets.at(name).settings["links"];
      if (!has(links, alias)) links.push_back(alias);
    }
  set<string> active;
  function<void(string)> visit = [&](string n) {
    if (has(order, n)) return;
    check(active.insert(n).second, "target cycle involving " + n);
    auto& t = targets.at(n);
    for (auto& d : t.depends) {
      check(targets.contains(d), "unknown target " + d);
      visit(d);
    }
    for (auto& p : scopes)
      for (auto& d : t.settings[p + "links"]) {
        if (deps.contains(d)) continue;
        check(targets.contains(d), "unknown target " + d);
        check(targets.at(d).kind != "executable", "cannot link executable " + d);
        visit(d);
      }
    active.erase(n);
    order.push_back(n);
  };
  for (auto& [n, t] : targets) visit(n);
  set<string> selected;
  for (auto& n : root["install"].list("targets")) {
    check(targets.contains(n), "unknown install target " + n);
    check(selected.insert(n).second, "duplicate install target " + n);
  }
  for (auto& [n, t] : tests) {
    auto a = t.get("target");
    if (t.contains("target"))
      check(targets.contains(a) && targets.at(a).kind == "executable", "unknown executable " + a);
  }
}
Settings Workspace::usage(const string& n, bool exported) const {
  if (external.contains(n)) return external.at(n);
  if (deps.contains(n)) return {};
  auto& t = targets.at(n);
  Settings result;
  for (auto& k : props) {
    for (auto& p : exported ? Args{"public_", "interface_"} : Args{"", "public_"})
      append(result[k], t.settings.at(p + k));
  }
  auto direct = result["links"];
  // An archive has no link step. Forward its link inputs without exposing compile usage.
  if (exported && t.kind == "static")
    for (auto k : {"links", "link_libraries", "link_options"})
      append(result[k], t.settings.at(k));
  auto links = result["links"];
  for (auto& d : links) {
    auto inherited = usage(d, true);
    for (auto& k : props)
      if (has(direct, d) || k == "links" || k == "link_options" || k == "link_libraries")
        append(result[k], inherited[k]);
  }
  return result;
}
string Workspace::artifact(const string& n) const {
  auto& kind = targets.at(n).kind;
  if (kind == "header-only") return n;
  if (kind == "executable") return "bin/" + n + (windows || coff ? ".exe" : "");
  if (windows) return "lib/" + n + ".lib";
  return "lib/lib" + n + (kind == "static" ? ".a" : darwin ? ".dylib" : ".so");
}
string shell(Args a) {
  for (auto& s : a) {
    check(!s.contains('\n'), "newline in command");
    s = "'" + replace_all(replace_all(s, "'", "'\\''"), "$", "$$") + "'";
  }
  return join(a);
}
struct Unit {
  string owner, src;
  Args flags, imports, inputs, provides;
};
using Units = map<string, Unit>;
void scan(Build& b, Units& units) {
  auto ver = capture({b.cxx, "--version"});
  bool clang = ver.contains("clang");
  map<string, string> providers, bmis;
  auto inspect = [&](string obj, Unit& u) {
    auto& [n, src, flags, imports, inputs, provides] = u;
    check(Path(src).is_absolute(), "generated sources in module builds unsupported");
    bool interface = b.w.external.contains(n) || has(b.w.targets.at(n).modules, src);
    append(flags, {"-x", clang && (interface || src.ends_with(".cppm") || src.ends_with(".ixx"))
                             ? "c++-module"
                             : "c++"});
    Args cmd;
    if (clang) {
      smatch match;
      check(regex_search(ver, match, regex("version ([0-9]+)")), "unknown clang version");
      string scanner = "clang-scan-deps-" + match[1].str();
      if (!available(scanner)) scanner = "clang-scan-deps";
      check(available(scanner), "missing clang-scan-deps");
      cmd = {scanner, "-format=p1689", "--"};
      append(cmd, flags);
      append(cmd, {"-c", src, "-o", obj});
    } else {
      append(flags, {"-fmodules", "-Mno-modules"});
      cmd = flags;
      append(cmd, {"-E", "-MD", "-MF", "/dev/null", "-fdeps-format=p1689r5", "-fdeps-file=-",
                   "-fdeps-target=" + obj, src, "-o", "/dev/null"});
    }
    auto rule = parse_json(capture(cmd))["rules"].items.at(0);
    if (interface && obj != "obj/std.o")
      check(!rule["provides"].items.empty(), "expected module interface " + src);
    for (auto& item : rule["requires"].items) imports.push_back(item.get("logical-name"));
    for (auto& item : rule["provides"].items) {
      auto name = item.get("logical-name");
      check(regex_match(name, regex(R"([\w.]+(:[\w.]+)?)")), "unsupported module " + name);
      check(providers.emplace(name, obj).second, "duplicate module " + name);
      auto bmi = clang ? obj + ".pcm" : "gcm.cache/" + replace_all(name, ":", "-") + ".gcm";
      bmis[name] = bmi;
      provides.push_back(bmi);
      if (clang) flags.push_back("-fmodule-output=" + bmi);
    }
  };
  Args stdflags;
  string owner;
  bool reflection = false;
  for (auto& [obj, u] : units) {
    if (u.src.ends_with(".c")) continue;
    inspect(obj, u);
    reflection |= has(u.flags, "-freflection");
    if (has(u.imports, "std")) {
      check(!clang, "import std requires GCC with libstdc++.modules.json");
      check(has({"-std=c++23", "-std=c++26"}, u.flags[1]) &&
                (stdflags.empty() || stdflags[1] == u.flags[1]),
            "import std requires consistent C++23 or newer mode");
      stdflags = {u.flags[0], u.flags[1], u.flags[2]};
      append(stdflags, b.flags);
      owner = u.owner;
    }
  }
  if (!stdflags.empty()) {
    Path index = trim(capture({b.cxx, "-print-file-name=libstdc++.modules.json"}));
    check(fs::is_regular_file(index), "import std unavailable: missing libstdc++.modules.json");
    auto data = parse_json(read_file(index));
    for (auto& m : data["modules"].items)
      if (m.get("logical-name") == "std") {
        auto& unit = units["obj/std.o"];
        if (reflection && !has(stdflags, "-freflection")) stdflags.push_back("-freflection");
        unit = {owner, fs::canonical(index.parent_path() / m.get("source-path")), stdflags};
        inspect("obj/std.o", unit);
      }
  }
  set<string> active, done;
  function<void(string)> visit = [&](string obj) {
    if (done.contains(obj)) return;
    check(active.insert(obj).second, "module cycle involving " + obj);
    auto& u = units.at(obj);
    for (auto& name : u.imports) {
      check(providers.contains(name), "missing module provider " + name);
      auto dep = providers.at(name);
      auto& source = units.at(dep);
      auto links = b.w.usage(u.owner)["links"];
      bool visible = name == "std" || u.owner == source.owner || has(links, source.owner);
      for (auto& alias : links)
        if (b.w.external.contains(alias) && has(b.w.external.at(alias)["modules"], source.src))
          visible = true;
      if (b.w.external.contains(u.owner) && has(b.w.external.at(u.owner)["modules"], source.src))
        visible = true;
      check(visible, u.owner + " must link module provider " + source.owner);
      visit(dep);
      u.inputs.push_back(bmis.at(name));
      for (auto& path : source.inputs)
        if (!has(u.inputs, path)) u.inputs.push_back(path);
    }
    if (clang)
      for (auto& [name, path] : bmis)
        if (has(u.inputs, path)) u.flags.push_back("-fmodule-file=" + name + "=" + path);
    active.erase(obj);
    done.insert(obj);
  };
  for (auto& [obj, u] : units) visit(obj);
}
void Build::generate(bool build_deps) {
  if (!resolved) resolve(build_deps);
  Args db, generated;
  Executor edge(out, executor, msvc);
  for (auto& [dst, step] : w.steps) {
    Args cmd = step.command;
    for (auto& s : cmd) s = replace_all(s, "{output}", (out / dst).string());
    edge({dst}, step.inputs, shell(cmd));
    generated.push_back(dst);
  }
  Units units;
  map<string, string> imported;
  bool modules = false;
  for (auto& n : w.order) {
    auto& t = w.targets.at(n);
    auto u = w.usage(n);
    Args flags;
    if (msvc) {
      check(t.kind != "shared", "MSVC shared library exports unsupported");
      flags = {cxx, "/nologo", "/EHsc",
               "/std:c++" + (stoi(t.standard) > 20 ? string("latest") : t.standard)};
      if (w.config == "Debug")
        append(flags, {"/Od", "/Z7", "/MDd"});
      else if (w.config == "RelWithDebInfo")
        append(flags, {"/O2", "/Z7", "/MD", "/DNDEBUG"});
      else
        append(flags, {"/O2", "/MD", "/DNDEBUG"});
    } else {
      check(!w.coff || t.kind != "shared", "COFF shared libraries need explicit DLL exports");
      flags = {cxx, "-std=c++" + t.standard};
      if (!w.coff) flags.push_back("-fPIC");
      if (w.config == "Release") append(flags, {"-O3", "-DNDEBUG"});
      if (w.config == "Debug") flags.push_back("-g");
      if (w.config == "RelWithDebInfo") append(flags, {"-g", "-O2", "-DNDEBUG"});
    }
    append(flags, this->flags);
    for (auto& alias : u["links"]) {
      if (!w.external.contains(alias)) continue;
      auto& dep = w.external.at(alias);
      for (auto& src : dep["modules"]) {
        check(t.uses_cpp, "C++ module dependency requires C++ sources");
        modules = true;
        auto [it, fresh] = imported.emplace(src, t.standard);
        check(it->second == t.standard, "inconsistent module consumer standards");
        if (!fresh) continue;
        Args opts = flags;
        append(opts, t.cpp_options);
        for (auto& s : dep["includes"]) opts.push_back("-I" + s);
        for (auto& s : dep["definitions"]) opts.push_back("-D" + s);
        append(opts, dep["options"]);
        units["imports/" + to_string(imported.size()) + ".o"] = {alias, src, opts};
      }
    }
    modules |= !t.modules.empty();
    for (auto& s : u["includes"]) flags.push_back("-I" + s);
    for (auto& s : u["definitions"]) flags.push_back("-D" + s);
    append(flags, u["options"]);
    size_t i = 0;
    for (auto& src : t.files) {
      auto opts = flags;
      if (src.ends_with(".c")) {
        opts[0] = cc;
        opts[1] = "-std=c" + t.c_standard;
        append(opts, t.c_options);
      } else {
        if (!modules && Path(src).is_absolute()) modules = uses_modules(src);
        append(opts, t.cpp_options);
      }
      units["obj/" + n + "/" + to_string(i++) + ".o"] = {n, src, move(opts)};
    }
  }
  check(!modules || (!msvc && cache.empty()), "modules require GCC or Clang and --cache none");
  if (modules) scan(*this, units);
  for (auto& [obj, u] : units) {
    Args cmd = u.flags, order = generated, outputs = {obj};
    string dep = obj + ".d";
    if (w.targets.contains(u.owner)) append(order, w.targets.at(u.owner).depends);
    append(outputs, u.provides);
    if (msvc)
      append(cmd, {"/showIncludes", "/c", u.src, "/Fo" + obj});
    else
      append(cmd, {"-MMD", "-MF", dep, "-MT", obj, "-c", u.src, "-o", obj});
    db.push_back("{\"directory\":" + quote(out) + ",\"file\":" + quote(u.src) +
                 ",\"arguments\":" + array_json(cmd) + ",\"output\":" + quote(obj) + "}");
    if (!cache.empty()) cmd.insert(cmd.begin(), cache);
    edge(outputs, {u.src}, shell(cmd), dep, order, u.inputs);
  }
  Args runtime;
  if (w.uses_cpp && !w.coff && !w.darwin && !msvc && !cross && flags.empty() && link_flags.empty()) {
    Path lib = trim(capture({cxx, "-print-file-name=libstdc++.so.6"}));
    if (lib.is_absolute() && fs::is_regular_file(lib)) {
      auto dir = fs::canonical(lib).parent_path().string();
      if (!dir.starts_with("/usr/lib/") && dir != "/usr/lib" && dir != "/usr/lib64") {
        check(!dir.contains(':'), "unsafe runtime search path");
        runtime = {"-Xlinker", "-rpath", "-Xlinker", dir};
      }
    }
  }
  for (auto& n : w.order) {
    auto& t = w.targets.at(n);
    auto u = w.usage(n);
    string dst = w.artifact(n);
    Args objs, libs, inputs;
    for (auto& [obj, unit] : units)
      if (unit.owner == n && obj != "obj/std.o") objs.push_back(obj);
    for (auto& d : u["links"]) {
      if (w.external.contains(d)) {
        for (auto& s : w.external.at(d)["libraries"]) {
          libs.push_back(s);
          if (Path(s).is_absolute()) inputs.push_back(s);
        }
      } else if (w.targets.at(d).kind != "header-only") {
        libs.push_back(w.artifact(d));
        inputs.push_back(w.artifact(d));
      }
    }
    if (t.kind == "header-only") {
      append(inputs, t.depends);
      edge({n}, inputs);
      continue;
    }
    if (t.kind == "static") {
      Args cmd = msvc ? Args{archiver, "/NOLOGO", "/OUT:" + dst} : Args{archiver, "rcs", dst};
      append(cmd, objs);
      edge({dst}, objs, shell({"rm", "-f", dst}) + " && " + shell(cmd), "", inputs);
    } else {
      bool cpp = t.uses_cpp;
      for (auto& d : u["links"])
        cpp |= w.targets.contains(d) ? w.targets.at(d).uses_cpp : has(w.external.at(d)["languages"], "CXX");
      if (cpp && units.contains("obj/std.o")) objs.push_back("obj/std.o");
      Args cmd = {cpp ? cxx : cc};
      append(cmd, link_flags);
      append(cmd, objs);
      if (t.kind == "shared") {
        auto file = Path(dst).filename().string();
        if (w.darwin)
          append(cmd, {"-dynamiclib", "-Wl,-install_name,@rpath/" + file});
        else
          append(cmd, {"-shared", "-Wl,-soname," + file});
      }
      if (!msvc && !w.coff) {
        string origin = w.darwin ? "@loader_path" : "$ORIGIN";
        auto rpath = [&](string path) {
          append(cmd, {"-Xlinker", "-rpath", "-Xlinker", origin + path});
        };
        // All local DSOs are siblings in both layouts.
        if (t.kind == "shared") rpath("");
        else {
          auto lib = w.root["install"].get("libdir", "lib");
          rpath("/../lib");
          if (lib != "lib") rpath("/../" + lib);
        }
      }
      if (cpp) append(cmd, runtime);
      append(cmd, u["link_options"]);
      append(cmd, libs);
      for (auto& lib : u["link_libraries"]) cmd.push_back(Path(lib).is_absolute() ? lib : msvc ? lib + ".lib" : "-l" + lib);
      if (msvc)
        cmd.push_back("/Fe" + dst);
      else
        append(cmd, {"-o", dst});
      append(objs, inputs);
      edge({dst}, objs, shell(cmd));
    }
    edge({n}, {dst});
  }
  Args defaults;
  for (auto& n : w.order) if (!w.targets.at(n).excluded) defaults.push_back(n);
  edge({"all"}, defaults);

  write_file(out / "compile_commands.json", "[" + join(db, ",\n") + "]\n");
  edge.save();
}
}  // namespace native
