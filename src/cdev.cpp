#include <json-c/json.h>
#include <spawn.h>
#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif
#include <sys/wait.h>
#include <unistd.h>

#include <map>
#include <memory>

#include "common.h"
using namespace std;
// Avoid copying the CLI's page tables on every compiler query. Keep the
// execvp path for scripts without a shebang and for spawn setup failures.
static pid_t spawn_command(char** argv, const int* pipe_fds, bool merge) {
  pid_t pid;
  if (!pipe_fds)
    return posix_spawnp(&pid, argv[0], nullptr, nullptr, argv, environ) == 0 ? pid : -1;
  posix_spawn_file_actions_t actions;
  if (posix_spawn_file_actions_init(&actions)) return -1;
  bool ok = !posix_spawn_file_actions_addclose(&actions, pipe_fds[0]) &&
            !posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], STDOUT_FILENO) &&
            (!merge || !posix_spawn_file_actions_adddup2(&actions, pipe_fds[1], STDERR_FILENO)) &&
            !posix_spawn_file_actions_addclose(&actions, pipe_fds[1]) &&
            !posix_spawnp(&pid, argv[0], &actions, nullptr, argv, environ);
  posix_spawn_file_actions_destroy(&actions);
  return ok ? pid : -1;
}

static int process(Args args, string* output,bool merge) {
  vector<char*> argv;
  for (auto& s : args) argv.push_back(s.data());
  argv.push_back(nullptr);
  int fd[2];
  if (output && pipe(fd)) fail("pipe failed");
  auto pid = spawn_command(argv.data(), output ? fd : nullptr, merge);
  if (pid < 0) pid = fork();
  if (pid < 0) fail("fork failed");
  if (!pid) {
    if (output) {
      close(fd[0]);
      dup2(fd[1], 1);
      if(merge)dup2(fd[1],2);
      close(fd[1]);
    }
    execvp(argv[0], argv.data());
    perror(argv[0]);
    _exit(127);
  }
  if (output) {
    close(fd[1]);
    char buf[4096];
    while (true) {
      auto n = read(fd[0], buf, sizeof buf);
      if (n > 0)
        output->append(buf, n);
      else if (!n || errno != EINTR)
        break;
    }
    close(fd[0]);
  }
  int status;
  while (waitpid(pid, &status, 0) < 0)
    if (errno != EINTR) fail("wait failed");
  return WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
}
int execute(Args args,string* output){return process(move(args),output,false);}
int execute_probe(Args args,string* output){return process(move(args),output,true);}
string capture(Args args) {
  string out;
  if (execute(args, &out)) fail(args.front() + " failed");
  return out;
}
using Json = shared_ptr<json_object>;
Json json(fs::path path) {
  Json doc(json_object_from_file(path.c_str()), json_object_put);
  if (!doc) fail("invalid JSON: " + path.string());
  return doc;
}
auto field(json_object* j, const char* k) { return json_object_object_get(j, k); }
string str(json_object* j, const char* k) {
  auto v = field(j, k);
  return v ? json_object_get_string(v) : "";
}
vector<json_object*> array_items(json_object* j) {
  vector<json_object*> items;
  if (j && json_object_is_type(j, json_type_array))
    for (size_t i = 0; i < json_object_array_length(j); ++i)
      items.push_back(json_object_array_get_idx(j, i));
  return items;
}
static fs::path build;
static Args configure;
static string config;
static bool multi, explicit_config;
static void select_build(Args& a) {
  auto key = option(a, "--preset"), dir = option(a, "--build-dir"), gen = option(a, "--generator"),
       compiler = option(a, "--compiler"), cc = option(a, "--cc");
  bool automatic = key.empty();
  config = option(a, "--config");
  explicit_config = !config.empty();
  auto toolchain = option(a, "--toolchain");
  map<string, json_object*> presets;
  vector<Json> docs;
  auto root = fs::current_path();
  for (auto p : {"CMakePresets.json", "CMakeUserPresets.json"})
    if (fs::exists(p)) {
      docs.push_back(json(p));
      for (auto item : array_items(field(docs.back().get(), "configurePresets"))) {
        auto name = str(item, "name");
        presets[name] = item;
        if (key.empty() && !json_object_get_boolean(field(item, "hidden"))) key = name;
      }
    }
  if (automatic && presets.contains("debug") &&
      !json_object_get_boolean(field(presets.at("debug"), "hidden")))
    key = "debug";
  configure = {"cmake"};
  if (!key.empty()) {
    if (!presets.contains(key)) fail("unknown configure preset " + key);
    configure.insert(configure.end(), {"--preset", key});
    if (dir.empty()) {
      auto item = presets.at(key);
      for (size_t i = 0; item && i <= presets.size(); ++i) {
        dir = str(item, "binaryDir");
        if (!dir.empty()) break;
        item = presets[str(item, "inherits")];
      }
      for (auto [token, value] :
           map<string, string>{{"${sourceDir}", root.string()}, {"${presetName}", key}}) {
        auto pos = dir.find(token);
        if (pos != dir.npos) dir.replace(pos, token.size(), value);
      }
      if (dir.empty() || dir.contains('$')) fail("specify --build-dir for this preset");
    }
  } else {
    if (dir.empty()) dir = "build/debug";
    if (gen.empty() && !fs::exists(fs::path(dir) / "CMakeCache.txt"))
      gen = available("ninja") ? "Ninja" : "Unix Makefiles";
    if (config.empty()) config = "Debug";
  }
  build = fs::weakly_canonical(fs::absolute(dir));
  if (build != fs::absolute(dir).lexically_normal()) fail("refusing symlinked build directory");
  auto rel = build.lexically_relative(root);
  for (auto part : {"src", "include", "cmake", "tests", ".git"})
    if (*rel.begin() == part) fail("refusing project source directory");
  if (rel.empty() || rel == "." || *rel.begin() == ".." || fs::exists(build / "CMakeLists.txt"))
    fail("choose a dedicated build directory inside this project");
  configure.insert(configure.end(), {"-S", ".", "-B", build.string()});
  if (!gen.empty()) configure.insert(configure.end(), {"-G", gen});
  if (!toolchain.empty()) {
    if (!fs::is_regular_file(toolchain)) fail("missing toolchain file " + toolchain);
    configure.insert(configure.end(), {"--toolchain", fs::absolute(toolchain)});
  }
  if (!cc.empty()) configure.push_back("-DCMAKE_C_COMPILER=" + cc);
  if (!compiler.empty()) configure.push_back("-DCMAKE_CXX_COMPILER=" + compiler);
  if (!config.empty()) configure.push_back("-DCMAKE_BUILD_TYPE=" + config);
  for (auto it = a.begin(); it != a.end();)
    if (it->starts_with("-D") && it->contains('=')) {
      configure.push_back(*it);
      it = a.erase(it);
    } else
      ++it;
}
static void cache(bool required) {
  auto path = build / "CMakeCache.txt";
  if (!fs::exists(path)) {
    if (required) fail("run cdev configure first");
    return;
  }
  if (fs::is_symlink(path) || !fs::is_regular_file(path)) fail("unsafe CMake cache");
  auto data = read_file(path);
  if (!data.contains("\nCMAKE_HOME_DIRECTORY:INTERNAL=" + fs::current_path().string() + "\n") ||
      !data.contains("\nCMAKE_CACHEFILE_DIR:INTERNAL=" + build.string() + "\n"))
    fail("foreign or relocated build directory");
  multi = data.contains("\nCMAKE_CONFIGURATION_TYPES:");
  if (multi && config.empty()) config = "Debug";
  if (required && explicit_config) {
    string key = multi ? "CMAKE_CONFIGURATION_TYPES:" : "CMAKE_BUILD_TYPE:";
    auto pos = data.find("\n" + key);
    if (pos == string::npos) fail("configuration unavailable, run configure first");
    auto start = data.find('=', pos) + 1;
    auto types = ";" + data.substr(start, data.find('\n', start) - start) + ";";
    if (config.contains(';') || !types.contains(";" + config + ";"))
      fail("configuration unavailable, run configure with --config " + config);
  }
}
void verify_edit() {
  cache(false);
  auto q = build / ".cmake/api/v1/query";
  if (fs::weakly_canonical(q) != q) fail("unsafe File API query path");
  fs::create_directories(q);
  auto query = q / "codemodel-v2";
  if (fs::is_symlink(query)) fail("unsafe query");
  if (!fs::exists(query) && !ofstream(query, ios::noreplace)) fail("cannot create query");
  if (execute(configure)) fail("configure failed, check the selected preset and dependencies");
}
static fs::path executable(string target) {
  auto reply = build / ".cmake/api/v1/reply";
  fs::path index;
  if (fs::exists(reply))
    for (auto& e : fs::directory_iterator(reply))
      if (e.path().filename().string().starts_with("index-")) index = max(index, e.path());
  if (index.empty()) fail("run cdev configure to query executable targets");
  auto idx = json(index);
  auto model = json(reply / str(field(field(idx.get(), "reply"), "codemodel-v2"), "jsonFile"));
  map<string, fs::path> programs;
  for (auto cfg : array_items(field(model.get(), "configurations"))) {
    if (multi && str(cfg, "name") != config) continue;
    for (auto t : array_items(field(cfg, "targets"))) {
      auto name = str(t, "name");
      if (!target.empty() && name != target) continue;
      auto doc = json(reply / str(t, "jsonFile"));
      if (str(doc.get(), "type") != "EXECUTABLE") continue;
      for (auto artifact : array_items(field(doc.get(), "artifacts")))
        programs.try_emplace(name, build / str(artifact, "path"));
    }
  }
  if (target.empty() && programs.size() > 1) {
    auto project = fs::current_path().filename().string();
    if (programs.contains(project)) programs = {{project, programs.at(project)}};
  }
  if (programs.size() != 1) {
    string choices;
    for (auto& [name, _] : programs) choices += " " + name;
    fail("select an executable with --target. Candidates:" + choices);
  }
  auto path = programs.begin()->second;
  if (!fs::is_regular_file(path)) fail("run cdev build first");
  return path;
}
string self_executable();
static int dispatch(Args a) {
  Args extra;
  auto sep = find(a.begin(), a.end(), "--");
  if (sep != a.end()) {
    extra.assign(sep + 1, a.end());
    a.erase(sep, a.end());
  }
  if (a.empty() || flag(a, "--help") || flag(a, "-h")) {
    cout << "EJainDev/cdev C/C++ project manager " CDEV_VERSION
            "\n--version | --tools\nUsage: cdev [-d parent] [-p project] COMMAND [options]\n"
            "Native (cdev.toml): init --native [--lib] [--cpp 17|20|23|26 | --c [--std 11|17|23]]\n  configure/build [--compiler PATH] [--cc PATH] [--locked|--offline]\n  test [--list] [--import-ctest DIR|--ctest DIR]\n  validate | remove KEY | update [KEY] | list | graph [TARGET]\n"
            "sync [--locked|--offline] [--provider vcpkg|conan] | sync --provider apt|dnf|pacman|brew|winget [--plan|--install-system] | add KEY --package NAME --version V --link TARGET\n"
            "toolchain install|list|use|remove|show | cache stats|reset [ccache|sccache]\n"
            "  --executor ninja|make --profile NAME --cache ccache|sccache|none\n"
            "format [--check] | lint [--fix] [--target NAME] [--path PATH]\n"
            "Both workflows and conversion:\nmigrate [--literal | --trust-cmake --config NAME -DKEY=VALUE --fetch NAME=DIR --snapshot --test-adapter] [--no-tests] [--option NAME=ON|OFF] [--cmake-version 4.3|4.4] | configure | build | run | test | clean | install [--prefix DIR] | package\n"
            "  --build-dir DIR --config TYPE --compiler PATH --cc PATH\n"
            "  build/run [--target NAME]  run/test [-- ARGS...]  build/test [--jobs N]\n"
            "version [--set X.Y.Z|--major|--minor|--patch]\n"
            "CMake (--cmake): init [--lib] [--cpp N] [-c] [--no-install]\n  --preset NAME --generator NAME -DKEY=VALUE\nadd PACKAGE [--url URL --tag REF] [--link LIB] [--target NAME] | remove PACKAGE | "
            "update [PACKAGE] | list\n"
            "add-target NAME [--lib] FILE... | remove-target NAME | link NAME LIB | add-source "
            "NAME FILE... [--public|--interface]\n"
            "add-subdir DIR | remove-subdir DIR | graph [TARGET]\n"
            "  add-target options: --in DIR --static|--shared|--header-only\n"
            "include-dir|define|compile-option|link-option TARGET VALUE [--when CONFIG] "
            "[--public|--private|--interface]\n"
            "depends TARGET PREREQUISITE | generate TARGET STEP OUTPUT SCRIPT [INPUT ...]\n"
            "add-module TARGET FILE [--public] | import-std TARGET\n"
            "configure --toolchain FILE | build [--target NAME ...] [--jobs N]\n"
            "test [--list] [--filter REGEX] [--exclude REGEX] [--label REGEX] [--jobs N]\n"
            "add PACKAGE [--range MIN...MAX] [--components NAME ...]\n";
    return 0;
  }
  if (a == Args{"--tools"}) {
    for (auto name : {"cc", "gcc", "clang", "ar", "g++", "clang++", "clang-scan-deps", "cl", "ninja", "make", "cmake", "ctest", "cpack"})
      cout << name << " " << (available(name) ? "found" : "missing") << '\n';
    return 0;
  }
  if (a == Args{"--version"}) {
    cout << "EJainDev/cdev C/C++ project manager " CDEV_VERSION << '\n';
    return 0;
  }
  auto cwd = fs::current_path();
  auto parent = option(a, "--directory", option(a, "-d", cwd.parent_path()));
  auto name = option(a, "--project", option(a, "-p", cwd.filename()));
  if (name == "." || name == ".." || name.contains('/') || a.empty())
    fail("expected project name and command");
  fs::path root = fs::absolute(fs::path(parent) / name);
  if (fs::is_symlink(root)) fail("unsafe project symlink");
  string op = a.front();
  a.erase(a.begin());
  if (op != "run" && op != "test") done(extra);
  bool legacy = flag(a, "--cmake");
  if (op != "toolchain" && op != "cache") {
    auto manifest = manifest_path(root);
    auto lock = lock_path(root);
    if ((op == "init" || op == "migrate") && (fs::exists(manifest) || fs::exists(lock)))
      fail("Project manifest or lock already exists. Refusing to overwrite");
  }
  if (op=="toolchain" || op=="cache" || (op == "init" && flag(a, "--native")) ||
      (op != "init" && op != "migrate" && !legacy && fs::exists(manifest_path(root)))) {
    return native_command(root, op, a, extra);
  }
  if (op == "init") {
    init(a, root);
    return 0;
  }
  fs::current_path(root);
  if (op == "migrate") {
    bool trust = flag(a, "--trust-cmake");
    bool literal = flag(a, "--literal");
    if (trust && literal) fail("choose --trust-cmake or --literal");
    if (trust || (!literal && a.empty() && isatty(STDIN_FILENO))) {
      extern int evaluated(Args,bool,string);
      return evaluated(a,trust,self_executable());
    }
    try {
      migrate(a);
    } catch (...) {
      cerr << "For evaluated migration of trusted scripts, use migrate --trust-cmake.\n";
      throw;
    }
    return 0;
  }
  if (!fs::is_regular_file("CMakeLists.txt")) fail("no CMakeLists.txt in " + root.string());
  if (op == "version") {
    version(a);
    return 0;
  }
  if (op == "list" || op == "graph") {
    a.insert(a.begin(), op);
    return edits(a);
  }
  if (op == "configure") {
    auto prefix = option(a, "--prefix");
    if (!prefix.empty()) a.push_back("-DCMAKE_INSTALL_PREFIX=" + prefix);
  }
  select_build(a);
  if (op == "configure") {
    done(a);
    verify_edit();
    return 0;
  }
  if (op == "add-module" || op == "import-std" || op == "generate" || op == "add" ||
      op == "remove" || op == "update" || op == "add-source" || op == "link" ||
      op == "add-subdir" || op == "remove-subdir" || op == "define" || op == "include-dir" ||
      op == "compile-option" || op == "link-option" || op == "depends" || op == "add-target" ||
      op == "remove-target") {
    a.insert(a.begin(), op);
    return edits(a);
  }
  if (op != "build" && op != "clean" && op != "test" && op != "install" && op != "package" &&
      op != "run")
    fail("unknown command " + op);
  cache(true);
  Args cmd;
  auto jobs = option(a, "--jobs");
  if (!jobs.empty() &&
      ((op != "build" && op != "test") || !regex_match(jobs, regex("[1-9][0-9]{0,4}"))))
    fail("--jobs needs a positive count for build or test");
  if (op == "build" || op == "clean") {
    cmd = {"cmake", "--build", build};
    if (op == "clean")
      cmd.insert(cmd.end(), {"--target", "clean"});
    else {
      bool first = true;
      for (;;) {
        auto target = option(a, "--target");
        if (target.empty()) break;
        if (target.starts_with('-')) fail("invalid target");
        if (first) cmd.push_back("--target");
        first = false;
        cmd.push_back(target);
      }
    }
  } else if (op == "run")
    cmd = {executable(option(a, "--target"))};
  else if (op == "test") {
    cmd = {"ctest", "--test-dir", build, "--output-on-failure", "--no-tests=error"};
    if (flag(a, "--list")) cmd.push_back("-N");
    for (auto [key, opt] :
         {pair{"--filter", "-R"}, pair{"--label", "-L"}, pair{"--exclude", "-E"}}) {
      auto value = option(a, key);
      if (!value.empty()) cmd.insert(cmd.end(), {opt, value});
    }
  } else if (op == "install") {
    cmd = {"cmake", "--install", build};
    auto prefix = option(a, "--prefix");
    if (!prefix.empty()) cmd.insert(cmd.end(), {"--prefix", prefix});
  } else if (op == "package") {
    if (!fs::exists(build / "CPackConfig.cmake")) fail("configure with include(CPack) first");
    cmd = {"cpack", "--config", build / "CPackConfig.cmake", "-B", build};
  } else
    fail("unknown command " + op);
  done(a);
  if (!jobs.empty()) cmd.insert(cmd.end(), {"--parallel", jobs});
  if (multi && op != "run")
    cmd.insert(cmd.end(), {op == "package" || op == "test" ? "-C" : "--config", config});
  cmd.insert(cmd.end(), extra.begin(), extra.end());
  auto status = execute(cmd);
  if (status && (op == "install" || op == "package" || op == "test"))
    cerr << "cdev: " << op << " failed. Check that cdev build completed for this preset.\n";
  return status;
}
string self_executable() {
#ifdef __APPLE__
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  vector<char> path(size);
  if (_NSGetExecutablePath(path.data(), &size)) fail("cannot locate cdev");
  return fs::canonical(path.data());
#else
  return fs::canonical("/proc/self/exe");
#endif
}
int main(int argc, char** argv) {
  try {
    return dispatch(Args(argv + 1, argv + argc));
  } catch (const exception& e) {
    cerr << "cdev: " << e.what() << '\n';
    return 1;
  }
}
