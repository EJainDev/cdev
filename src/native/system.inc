// Included in packages.cpp. System tools never participate in managed acquisition.
struct SystemTool {
  string name, platform;
  Args query, install;
  string label;
};
const SystemTool systems[] = {
    {"apt", "Linux", {"apt-cache", "policy"}, {"apt-get", "install"}, "Candidate:"},
    {"dnf",
     "Linux",
     {"dnf", "--cacheonly", "repoquery", "--available", "--latest-limit=1", "--qf", "%{version}"},
     {"dnf", "install"},
     ""},
    {"pacman", "Linux", {"pacman", "-Si"}, {"pacman", "-S", "--needed"}, "Version"},
    {"brew", "macOS", {"brew", "info", "--formula"}, {"brew", "install"}, "stable "},
    {"winget",
     "Windows",
     {"winget", "show", "--exact", "--id"},
     {"winget", "install", "--exact", "--id"},
     "Version:"}};
#if defined(__APPLE__)
const string host = "macOS";
#elif defined(_WIN32)
const string host = "Windows";
#elif defined(__linux__)
const string host = "Linux";
#else
const string host = "unknown";
#endif

bool valid_mapping(string s) { return regex_match(s, regex("[A-Za-z0-9][A-Za-z0-9.+_-]*")); }
bool compatible(const SystemTool& t, string name, string version, string* selected = nullptr) {
  if (t.platform != host || !valid_mapping(name) || !available(t.query.front()) ||
      !available(t.install.front()))
    return false;
  Args cmd{"env", "LC_ALL=C", "HOMEBREW_NO_AUTO_UPDATE=1"};
  append(cmd, t.query);
  cmd.push_back(name);
  string output;
  if (execute(cmd, &output)) return false;
  istringstream lines(output);
  for (string line; getline(lines, line);) {
    line = trim(line);
    auto pos = line.find(t.label);
    if (pos == string::npos || (pos && t.name != "brew")) continue;
    auto candidate = trim(line.substr(pos + t.label.size()));
    if (candidate.starts_with(":")) candidate = trim(candidate.substr(1));
    if (t.name == "brew") candidate = candidate.substr(0, candidate.find_first_of(" ,"));
    auto exact = candidate;
    candidate = regex_replace(candidate, regex("^[0-9]+:"), "");
    if (candidate == version || candidate.starts_with(version + "-") ||
        candidate.starts_with(version + "+")) {
      if (selected) *selected = exact;
      return true;
    }
  }
  return false;
}
void suggest(const Request& r) {
  for (auto& [alias, d] : r.missing) {
    if (!d.list("features").empty() || !d.list("conan_options").empty()) continue;
    for (auto& t : systems) {
      auto name = d.get(t.name);
      if (t.name != r.provider && compatible(t, name, d.get("version")))
        cerr << "Compatible candidate for " << alias << ": " << name
             << ". Review with cdev sync --provider " << t.name << " --plan\n";
    }
  }
}
void system_packages(Build& b, Request& r, const SystemTool& t) {
  check(host == t.platform, t.name + " unsupported on " + host + " (requires " + t.platform +
                                (t.name == "brew" || t.name == "winget" ? ", experimental)" : ")"));
  check(!b.cross && !r.locked && r.allow_build, "system installation unavailable in this mode");
  check(available(t.query.front()) && available(t.install.front()),
        "missing " + t.name + " system tools");
  Args cmd = t.install;
  map<string, string> names, candidates;
  for (auto& [alias, d] : r.missing) {
    auto name = d.get(t.name);
    check(valid_mapping(name), "missing or invalid " + t.name + " mapping for " + alias);
    check(d.list("features").empty() && d.list("conan_options").empty(),
          "unsupported system features or options");
    auto [it, added] = names.emplace(name, d.get("package"));
    check(added || it->second == d.get("package"), "conflicting system package " + name);
    if (!added) continue;
    check(compatible(t, name, d.get("version"), &candidates[name]),
          "no compatible " + t.name + " candidate for " + name);
    cerr << name << " candidate " << candidates.at(name) << "\n";
    cmd.push_back(name);
  }
  check(t.name != "winget" || names.size() == 1, "WinGet requires one package per invocation");
  cerr << "System install plan: " << join(cmd) << "\n";
  if (r.plan) return;
  check(r.approve, "no system changes made; use sync --provider " + t.name +
                       " --install-system to request approval");
  cerr << "Type 'install " << t.name << "' to approve this command: " << flush;
  string answer;
  check(getline(cin, answer) && answer == "install " + t.name, "system installation cancelled");
  for (auto& [alias, d] : r.missing) {
    auto name = d.get(t.name);
    string current;
    check(compatible(t, name, d.get("version"), &current) && current == candidates.at(name),
          "system candidate changed for " + alias + ", review a fresh plan");
  }
  check(execute(cmd) == 0, "system installation failed");
  for (auto& [alias, d] : r.missing) {
    check(installed_package(b, d, alias),
          "installed package does not supply compatible target " + alias);
    put(r.record.fields["dependencies"].fields[alias], "source", "installed");
  }
  r.missing.clear();
}
