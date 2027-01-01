#include "native.h"
namespace native {
namespace {
string paths(Args a, bool make) {
  for (auto& s : a) {
    check(s.find_first_of("\r\n|") == string::npos, "unsafe executor path " + s);
    if (make) {
      check(s.find_first_of("\\;*?[]%=\t") == string::npos, "unsupported Make path " + s);
      s = replace_all(replace_all(replace_all(replace_all(s, "$", "$$"), "#", "\\#"), " ", "\\ "),
                      ":", "\\:");
    } else {
      s = replace_all(replace_all(replace_all(s, "$", "$$"), " ", "$ "), ":", "$:");
    }
  }
  return join(a);
}
}  // namespace
Executor::Executor(Path directory, string backend, bool msvc)
    : out(directory), make(backend == "make") {
  if (make)
    lines = {".DEFAULT_GOAL := all", ".DELETE_ON_ERROR:", ".SUFFIXES:"};
  else {
    lines = {"rule run", "  command = $cmd", "rule compile", "  command = $cmd"};
    if (msvc)
      append(lines, {"  deps = msvc", "  msvc_deps_prefix = Note: including file:"});
    else
      append(lines, {"  deps = gcc", "  depfile = $dep"});
  }
}

void Executor::operator()(Args dst, Args inputs, string cmd, string dep, Args order,
                          Args implicit) {
  if (!make) {
    string rule = cmd.empty() ? "phony" : dep.empty() ? "run" : "compile";
    auto line = "build " + paths(dst, false) + ": " + rule + " " + paths(inputs, false);
    if (!implicit.empty()) line += " | " + paths(implicit, false);
    if (!order.empty()) line += " || " + paths(order, false);
    lines.push_back(line);
    if (!cmd.empty()) lines.push_back("  cmd = " + cmd);
    if (!dep.empty()) lines.push_back("  dep = " + paths({dep}, false));
    return;
  }
  append(inputs, implicit);
  if (cmd.empty())
    lines.push_back(".PHONY: " + paths(dst, true));
  else {
    for (auto& d : dst) {
      auto p = local(out, d);
      fs::create_directories(p.parent_path());
      artifacts.push_back(d);
    }
    // Make has no command log. Update this prerequisite only on rule changes.
    auto stamp = ".rules/" + to_string(serial++);
    write_file(out / stamp, array_json(dst) + array_json(inputs) + array_json(order) + cmd);
    inputs.push_back(stamp);
  }
  auto line = paths(dst, true) + (dst.size() > 1 ? " &: " : ": ") + paths(inputs, true);
  if (!order.empty()) line += " | " + paths(order, true);
  lines.push_back(line);
  if (!cmd.empty()) lines.push_back("\t" + cmd);
  if (!dep.empty()) {
    lines.push_back("-include " + paths({dep}, true));
    artifacts.push_back(dep);
  }
}
void Executor::save() {
  if (make) {
    append(lines, {".PHONY: .cdev-clean", ".cdev-clean:"});
    for (auto& f : artifacts) lines.push_back("\t@" + shell({"rm", "-f", "--", f}));
  } else
    lines.push_back("default all");
  write_file(out / (make ? "Makefile" : "build.ninja"), join(lines, "\n") + "\n");
}
int Build::invoke(Args names, string jobs, bool clean) {
  Args cmd = {executor, "-C", out};
  if (executor == "make") {
    append(cmd, {"-rR", "-f", "Makefile"});
    if (clean) cmd.push_back(".cdev-clean");
  } else if (clean)
    append(cmd, {"-t", "clean"});
  if (!clean) {
    append(cmd, {"-j", jobs});
    append(cmd, names);
  }
  return execute(cmd);
}
}  // namespace native
