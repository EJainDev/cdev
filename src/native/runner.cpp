#include <sys/wait.h>
#include <poll.h>
#include <fcntl.h>
#include <signal.h>
#ifdef __linux__
#include <sys/syscall.h>
#endif

#include <chrono>
#include <optional>

#include "native.h"
namespace native {
// Discovery happens before scheduling, even with --list. Keep the leader
// unreaped while descendants can hold either pipe open, so its group id
// stays reserved for cancellation.
static string discover(const Args& command, int seconds) {
  using Clock = chrono::steady_clock;
  auto deadline = Clock::now() + chrono::seconds(seconds);
  struct Pipe {
    int fd[2] = {-1, -1};
    ~Pipe() {
      for (int f : fd) if (f >= 0) close(f);
    }
    void start() {
      check(pipe(fd) == 0, "discovery pipe failed");
      check(fcntl(fd[0], F_SETFL, O_NONBLOCK) == 0, "discovery pipe setup failed");
    }
  } output, errors;
  output.start();
  errors.start();
  vector<char*> argv;
  for (auto& arg : command) argv.push_back(const_cast<char*>(arg.c_str()));
  argv.push_back(nullptr);
  auto pid = fork();
  check(pid >= 0, "cannot start discovery");
  if (!pid) {
    if (setpgid(0, 0) || dup2(output.fd[1], 1) < 0 || dup2(errors.fd[1], 2) < 0) _exit(126);
    for (auto p : {&output, &errors})
      for (int f : p->fd) if (f > 2) close(f);
    execvp(argv[0], argv.data());
    _exit(127);
  }
  struct Child {
    pid_t pid;
    ~Child() {
      if (pid <= 0) return;
      kill(-pid, SIGKILL);
      kill(pid, SIGKILL);
      while (waitpid(pid, nullptr, 0) < 0 && errno == EINTR) {}
    }
  } child{pid};
  setpgid(pid, pid);
  close(output.fd[1]);
  close(errors.fd[1]);
  output.fd[1] = errors.fd[1] = -1;
  pollfd streams[] = {{output.fd[0], POLLIN, 0}, {errors.fd[0], POLLIN, 0}};
  string data[2];
  constexpr size_t limit = 8 * 1024 * 1024;
  for (;;) {
    auto left = chrono::ceil<chrono::milliseconds>(deadline - Clock::now()).count();
    check(left > 0, "test discovery timeout");
    bool eof = streams[0].fd < 0 && streams[1].fd < 0;
    if (eof) {
      int status;
      auto rc = waitpid(pid, &status, WNOHANG);
      if (rc < 0 && errno == EINTR) continue;
      check(rc >= 0, "discovery wait failed");
      if (rc == pid) {
        child.pid = -1;
        cerr << data[1];
        check(WIFEXITED(status) && !WEXITSTATUS(status), "test discovery failed");
        return move(data[0]);
      }
    }
    int ready = poll(streams, 2, min<long long>(left, eof ? 10 : 1000));
    if (ready < 0 && errno == EINTR) continue;
    check(ready >= 0, "discovery poll failed");
    for (int i = 0; i < 2; ++i) {
      if (!streams[i].revents) continue;
      char buf[16384];
      auto n = read(streams[i].fd, buf, sizeof buf);
      if (n < 0 && (errno == EAGAIN || errno == EINTR)) continue;
      check(n >= 0, "discovery read failed");
      if (!n) streams[i].fd = -1;
      else {
        check(data[0].size() + data[1].size() + n <= limit,
              "test discovery output exceeds 8 MiB");
        data[i].append(buf, n);
      }
    }
  }
}
struct Case {
  string name, cwd;
  Args command, labels, env;
  int timeout = 60;
  bool serial = false;
  bool will_fail = false;
  string pass_regex;
};
// CMake bracket arguments avoid interpolation of arbitrary test argv.
static string cmake_literal(const string& value) {
  string equals;
  while (value.contains("]" + equals + "]")) equals += "=";
  return "[" + equals + "[\n" + value + "]" + equals + "]";
}
int Build::test(Args args, Args extra) {
  auto filter = option(args, "--filter"), exclude = option(args, "--exclude"),
       label = option(args, "--label");
  auto legacy = option(args, "--ctest"), imported = option(args, "--import-ctest"),
       jobs = option(args, "--jobs", "1");
  bool list = flag(args, "--list");
  done(args);
  check(regex_match(jobs, regex("[1-9][0-9]*")), "invalid jobs");
  if (!legacy.empty()) {
    Args cmd = {"ctest", "--test-dir", legacy, "--output-on-failure", "-j", jobs};
    if (!filter.empty()) append(cmd, {"-R", filter});
    if (!exclude.empty()) append(cmd, {"-E", exclude});
    if (!label.empty()) append(cmd, {"-L", label});
    if (list) cmd.push_back("-N");
    append(cmd, extra);
    return execute(cmd);
  }
  vector<Case> selected;
  set<string> names;
  // Compile on first use so an unused invalid pattern still has no effect.
  optional<regex> include_re, exclude_re, label_re;
  auto matches = [](const string& value, const string& pattern, optional<regex>& re) {
    if (!re) re.emplace(pattern);
    return regex_search(value, *re);
  };
  auto add = [&](Case c) {
    if ((!filter.empty() && !matches(c.name, filter, include_re)) ||
        (!exclude.empty() && matches(c.name, exclude, exclude_re)))
      return;
    if (!label.empty() &&
        ranges::none_of(c.labels, [&](auto& l) { return matches(l, label, label_re); }))
      return;
    check(names.insert(c.name).second, "duplicate test " + c.name);
    check(!c.command.empty() && c.timeout > 0, "invalid test " + c.name);
    append(c.command, extra);
    selected.push_back(c);
  };
  if (!imported.empty()) {
    auto data = parse_json(capture({"ctest", "--test-dir", imported, "--show-only=json-v1"}));
    for (auto& t : data["tests"].items) {
      Case c{t.get("name"), imported, t.list("command")};
      for (auto& p : t["properties"].items) {
        auto key = p.get("name");
        if (key == "LABELS")
          c.labels = p.list("value");
        else if (key == "ENVIRONMENT")
          c.env = p.list("value");
        else if (key == "WORKING_DIRECTORY")
          c.cwd = p.get("value");
        else if (key == "TIMEOUT")
          c.timeout = stoi(p.get("value"));
        else
          fail("unsupported CTest property " + key);
      }
      add(c);
    }
  }
  for (auto& [n, t] : w.tests) {
    string exe =
        t.contains("target") ? (out / w.artifact(t.get("target"))).string() : t.get("command");
    Case c{n, t.get("cwd"), {exe}, t.list("labels"), {}, stoi(t.get("timeout", "60"))};
    for (auto& [k, v] : t["env"].fields) c.env.push_back(k + "=" + v.text);
    append(c.command, t.list("args"));
    c.serial = t.get("serial") == "true";
    c.will_fail = t.get("will_fail") == "true";
    c.pass_regex = t.get("pass_regex");
    if (w.root["project"].contains("snapshot_config")) {
      auto translate = [&](string& arg) {
        arg = replace_all(arg, "{build}", out.string());
        arg = replace_all(arg, "{source}", fs::current_path().string());
      };
      for (auto& arg : c.command) translate(arg);
      for (auto& arg : c.env) translate(arg);
    }
    auto mode = t.get("discover");
    if (mode.empty()) {
      add(c);
      continue;
    }
    check(mode == "annotest" || mode == "gtest", "unknown discovery mode " + mode);
    Args cmd = {"env", "-C", c.cwd};
    append(cmd, c.env);
    append(cmd, c.command);
    cmd.push_back(mode == "annotest" ? "--list-json" : "--gtest_list_tests");
    auto text = discover(cmd, c.timeout);
    if (mode == "annotest") {
      auto data = parse_json(text);
      check(data["suites"].kind == 'a', "invalid AnnoTest discovery output");
      for (auto& suite : data["suites"].items)
        for (auto& item : suite["tests"].items) {
          if (item.get("disabled") == "true") continue;
          auto test = c;
          auto name = item.get("full_name");
          check(!name.empty(), "missing AnnoTest test name");
          test.name = t.get("prefix", n + ".") + name;
          append(test.command, {"--test-name", name});
          append(test.labels, item.list("tags"));
          add(test);
        }
    } else {
      istringstream lines(text);
      string suite;
      for (string line; getline(lines, line);) {
        auto s = trim(line.substr(0, line.find('#')));
        if (s.ends_with("."))
          suite = s;
        else if (!suite.empty() && !s.empty() && line.starts_with(' ') &&
                 !(suite + s).contains("DISABLED_")) {
          auto test = c;
          test.name = t.get("prefix", n + ".") + suite + s;
          test.command.push_back("--gtest_filter=" + suite + s);
          add(test);
        }
      }
    }
  }
  if (list) {
    for (auto& c : selected) cout << c.name << '\n';
    return 0;
  }
  check(!selected.empty(), "no matching tests");
  // CTest owns its regex and expected-failure semantics. Generate test
  // registrations for actual native artifacts, never run the old build.
  struct Adapters {
    Path dir;
    ~Adapters() {
      if (!dir.empty()) {
        error_code ec;
        fs::remove_all(dir, ec);
      }
    }
  } adapters;
  for (size_t i = 0; i < selected.size(); ++i) {
    auto& c = selected[i];
    if (!c.will_fail && c.pass_regex.empty()) continue;
    if (adapters.dir.empty()) {
      check(available("ctest"), "CTest required for imported test properties");
      string folder = out / ".ctest.XXXXXX";
      check(mkdtemp(folder.data()), "cannot stage CTest registrations");
      adapters.dir = folder;
    }
    Path dir = adapters.dir / to_string(i);
    string script = "add_test(native_case";
    for (auto& arg : c.command) script += " " + cmake_literal(arg);
    script += ")\nset_tests_properties(native_case PROPERTIES WORKING_DIRECTORY " +
              cmake_literal(c.cwd) + " TIMEOUT " + to_string(c.timeout);
    if (c.will_fail) script += " WILL_FAIL TRUE";
    if (!c.pass_regex.empty())
      script += " PASS_REGULAR_EXPRESSION " + cmake_literal(c.pass_regex);
    script += ")\n";
    write_file(dir / "CTestTestfile.cmake", script);
    c.command = {"ctest", "--test-dir", dir.string(), "--verbose", "--no-tests=error"};
  }
  using Clock = chrono::steady_clock;
  struct Job {
    string name;
    Clock::time_point deadline;
#ifdef SYS_pidfd_open
    int fd = -1;
#endif
  };
#ifdef SYS_pidfd_open
  vector<pollfd> watched;
#endif
  map<pid_t, Job> running;
  size_t next = 0, limit = stoul(jobs);
  int result = 0;
  while (next < selected.size() || !running.empty()) {
    while (next < selected.size() && running.size() < limit) {
      if (!running.empty() && (selected[next].serial || selected[next - 1].serial)) break;
      auto& c = selected[next++];
      pid_t pid = fork();
      check(pid >= 0, "failed to start test");
      if (!pid) {
        setpgid(0, 0);
        if (chdir(c.cwd.c_str())) _exit(126);
        for (auto& s : c.env)
          if (putenv(s.data())) _exit(126);
        vector<char*> argv;
        for (auto& s : c.command) argv.push_back(s.data());
        argv.push_back(nullptr);
        execvp(argv.front(), argv.data());
        perror(argv.front());
        _exit(127);
      }
      setpgid(pid, pid);
      running[pid] = {c.name, Clock::now() + chrono::seconds(c.timeout)};
#ifdef SYS_pidfd_open
      running[pid].fd = syscall(SYS_pidfd_open, pid, 0);
#endif
    }
    for (auto it = running.begin(); it != running.end();) {
      auto& [pid, j] = *it;
      int status = 0;
      auto rc = waitpid(pid, &status, WNOHANG);
      if (rc < 0 && errno == EINTR) continue;
      check(rc >= 0, "test wait failed");
      if (!rc && Clock::now() < j.deadline) {
        ++it;
        continue;
      }
      if (!rc) {
        kill(-pid, SIGKILL);
        waitpid(pid, &status, 0);
        cerr << j.name << " timeout\n";
      }
      int code = !rc ? 124 : WIFEXITED(status) ? WEXITSTATUS(status) : 128 + WTERMSIG(status);
      cout << j.name << (code ? " failed " : " passed ") << code << endl;
      if (!result) result = code;
#ifdef SYS_pidfd_open
      if (j.fd >= 0) close(j.fd);
#endif
      it = running.erase(it);
    }
    if (running.empty() || (next < selected.size() && running.size() < limit)) continue;
#ifdef SYS_pidfd_open
    // A pidfd stays readable even if the child exits before poll starts.
    // Leave reaping, exit status and process-group timeouts to waitpid above.
    watched.clear();
    auto deadline = Clock::now() + chrono::seconds(1);
    for (auto& [pid, job] : running) {
      if (job.fd < 0) break;
      watched.push_back({job.fd, POLLIN, 0});
      deadline = min(deadline, job.deadline);
    }
    if (watched.size() == running.size()) {
      auto ms = chrono::ceil<chrono::milliseconds>(deadline - Clock::now()).count();
      if (ms <= 0 || poll(watched.data(), watched.size(), ms) >= 0 || errno == EINTR) continue;
    }
#endif
    // Older kernels, restricted syscalls or descriptor exhaustion.
    usleep(10000);
  }
  return result;
}
}  // namespace native
