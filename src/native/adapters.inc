// Included in providers.cpp. Only build trusted checkouts: staging is not a sandbox.
static string detect_adapter(Path src, string requested) {
  Args choices;
  auto present = [&](string name) { return fs::is_regular_file(src / name); };
  // A native manifest remains authoritative for existing dual-export projects.
  if (fs::exists(manifest_path(src))) {
    if (requested == "auto") return "native";
    choices.push_back("native");
  }
  if (present("CMakeLists.txt")) choices.push_back("cmake");
  if (present("meson.build")) choices.push_back("meson");
  if (present("configure") || present("configure.ac") || present("configure.in"))
    choices.push_back("autotools");
  if (present("Makefile") || present("makefile") || present("GNUmakefile"))
    choices.push_back("make");
  if (requested != "auto") {
    check(has(choices, requested), "missing metadata for adapter " + requested);
    return requested;
  }
  check(!choices.empty(), "missing dependency manifest");
  check(choices.size() == 1,
        "ambiguous build metadata: " + join(choices) + ", set adapter explicitly");
  return choices.front();
}
static Settings build_archive(Build& b, Path folder, const Value& d, string adapter) {
  auto src = folder / "source", build = folder / "build", prefix = folder / "prefix";
  fs::create_directory(build);
  fs::create_directory(prefix);
  auto flags = trim(env("CXXFLAGS") + " " + join(b.flags));
  auto ldflags = trim(env("LDFLAGS") + " " + join(b.link_flags));
  Args environment = {"env",
                      "-u",
                      "DESTDIR",
                      "-u",
                      "MAKEFLAGS",
                      "-u",
                      "MFLAGS",
                      "AR=" + compiler_path(b.archiver),
                      "CXXFLAGS=" + flags,
                      "LDFLAGS=" + ldflags};
  Args drivers;
  if (b.w.uses_c) append(drivers, {"CC=" + b.cc, "CFLAGS=" + trim(env("CFLAGS") + " " + join(b.flags))});
  if (b.w.uses_cpp) drivers.push_back("CXX=" + b.cxx);
  append(environment, drivers);
  auto run = [&](Path cwd, Args args) {
    check(available(args.front()), "missing dependency tool " + args.front());
    auto cmd = environment;
    append(cmd, args);
    struct Restore {
      Path old = fs::current_path();
      ~Restore() {
        error_code ec;
        fs::current_path(old, ec);
      }
    } restore;
    fs::current_path(cwd);
    capture(cmd);
  };
  if (adapter == "meson") {
    run(folder, {"meson", "setup", build, src, "--prefix=" + prefix.string(), "--libdir=lib",
                 "--default-library=static", "--wrap-mode=nodownload",
                 b.w.config == "Debug" ? "--buildtype=debug" : "--buildtype=release"});
    run(folder, {"meson", "compile", "-C", build, "-j1"});
    run(folder, {"meson", "install", "-C", build, "--no-rebuild"});
  } else {
    Path cwd = src;
    Args make = {"make", "-j1"};
    if (adapter == "autotools") {
      if (!fs::is_regular_file(src / "configure")) run(src, {"autoreconf", "-fi"});
      cwd = build;
      run(cwd, {"sh", src / "configure", "--prefix=" + prefix.string(),
                "--libdir=" + (prefix / "lib").string()});
    } else {
      append(make, drivers);
      append(make,
             {"AR=" + compiler_path(b.archiver), "CXXFLAGS=" + flags,
              "LDFLAGS=" + ldflags, "PREFIX=" + prefix.string(), "prefix=" + prefix.string()});
    }
    run(cwd, make);
    auto stage = folder / "destdir";
    make.push_back("DESTDIR=" + stage.string());
    make.push_back("install");
    run(cwd, make);
    // Support both PREFIX-only projects and GNU-style DESTDIR + prefix.
    auto staged = stage / prefix.relative_path();
    if (fs::is_directory(staged)) {
      check(fs::is_empty(prefix), "ambiguous staged installation");
      fs::rename(staged, prefix);
    }
  }
  for (auto& item : fs::recursive_directory_iterator(prefix))
    check(!item.is_symlink(), "unsupported installed symlink " + item.path().string());
  auto archive = prefix / "lib" / ("lib" + id(d.get("library", d.get("_key"))) + ".a");
  check(fs::is_regular_file(archive), "missing installed static library " + archive.string());
  Settings usage;
  usage["libraries"] = {archive};
  if (fs::is_directory(prefix / "include")) usage["includes"] = {prefix / "include"};
  return usage;
}
