#include <algorithm>
#include <array>
#include <cctype>
#include <charconv>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <regex>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>
#include "common.h"

using Strings = std::vector<std::string>;
extern void verify_edit();
extern std::string capture(Strings);

namespace {
namespace fs = std::filesystem;
using std::runtime_error;
using std::string;
using std::to_string;
constexpr auto root = "CMakeLists.txt";
constexpr auto deps = "cmake/dependencies.cmake";

void require(bool ok, const string& message) {
  if (!ok) throw runtime_error(message);
}
string lower(string s) {
  for (char& c : s) c = std::tolower(static_cast<unsigned char>(c));
  return s;
}
bool literal(const string& s) {
  static const std::regex pattern("[a-zA-Z0-9_+.-]+");
  return std::regex_match(s, pattern) && !s.starts_with('-');
}
void safe_path(const string& s) {
  static const std::regex pattern("[a-zA-Z0-9_+./-]+");
  require(std::regex_match(s, pattern) && !s.starts_with('-') && fs::path(s).is_relative(),
          "Expected a literal project-relative path: " + s);
  fs::path path;
  for (auto& part : fs::path(s)) {
    path /= part;
    require(part != ".." && part != ".git" && !fs::is_symlink(path),
            "Refusing unsafe project path: " + s);
  }
}
string read_file(const string& path) {
  safe_path(path);
  require(fs::is_regular_file(path), "Missing project file: " + path);
  std::ifstream in(path, std::ios::binary);
  in.exceptions(std::ios::badbit);
  require(in.good(), "Cannot read " + path);
  return {std::istreambuf_iterator<char>(in), {}};
}
void write_file(const string& path, const string& data) {
  safe_path(path);
  require(!fs::exists(path) || (fs::is_regular_file(path) && fs::hard_link_count(path) == 1),
          "Refusing to overwrite shared or nonregular file: " + path);
  std::ofstream out;
  out.exceptions(std::ios::failbit | std::ios::badbit);
  out.open(path, std::ios::binary);
  out << data;
  out.close();
}

struct Command {
  string name;
  Strings args;
  size_t start, end;
  bool nested;
  string first() const { return args.empty() ? "" : args.front(); }
  bool target() const { return name == "add_library" || name == "add_executable"; }
};

// Keep byte offsets. Bracket arguments, quoted strings and comments may all contain
// parentheses or text resembling commands. Only edit whole, literal commands.
std::vector<Command> parse(const string& text) {
  std::vector<Command> commands;
  size_t pos = 0;
  int depth = 0;
  auto bracket = [&] {
    if (text[pos] != '[') return false;
    auto last = text.find_first_not_of('=', pos + 1);
    if (last == string::npos || text[last] != '[') return false;
    string delim = "]" + text.substr(pos + 1, last - pos - 1) + "]";
    auto end = text.find(delim, last + 1);
    require(end != string::npos, "Unclosed CMake bracket");
    pos = end + delim.size();
    return true;
  };
  auto skip = [&] {
    while (pos < text.size()) {
      if (std::isspace(static_cast<unsigned char>(text[pos])))
        ++pos;
      else if (text[pos] == '#') {
        ++pos;
        if (!bracket()) pos = std::min(text.size(), text.find('\n', pos));
      } else
        break;
    }
  };
  while (true) {
    skip();
    if (pos == text.size()) return commands;
    const size_t start = pos;
    while (std::isalnum(static_cast<unsigned char>(text[pos])) || text[pos] == '_') ++pos;
    string name = lower(text.substr(start, pos - start));
    skip();
    require(!name.empty() && text[pos] == '(',
            "Unsupported CMake syntax near byte " + to_string(start));
    ++pos;
    Strings args;
    int parens = 1;
    while (parens) {
      skip();
      require(pos < text.size(), "Unclosed " + name + " command");
      if (text[pos] == ')') {
        --parens;
        ++pos;
        continue;
      }
      if (text[pos] == '(') {
        ++parens;
        ++pos;
        continue;
      }
      size_t begin = pos;
      if (text[pos] == '"') {
        begin = ++pos;
        while (pos < text.size() && text[pos] != '"') {
          if (text[pos] == '\\') ++pos;
          ++pos;
        }
        require(pos < text.size(), "Unclosed CMake quote");
        args.push_back(text.substr(begin, pos - begin));
        ++pos;
      } else {
        if (!bracket()) {
          while (pos < text.size() && !std::isspace(static_cast<unsigned char>(text[pos])) &&
                 text[pos] != '(' && text[pos] != ')' && text[pos] != '#') {
            if (text[pos] == '\\' && pos + 1 < text.size()) ++pos;
            ++pos;
          }
        }
        args.push_back(text.substr(begin, pos - begin));
      }
    }
    if (name == "endif" || name == "endforeach" || name == "endwhile" || name == "endfunction" ||
        name == "endmacro" || name == "endblock")
      --depth;
    commands.push_back({name, args, start, pos, depth != 0});
    if (name == "if" || name == "foreach" || name == "while" || name == "function" ||
        name == "macro" || name == "block")
      ++depth;
  }
}

struct Target {
  string path;
  Command cmd;
};
string marker = "cdev";

struct Project {
  std::map<string, string> original, files;
  std::map<string, Target> targets;
  std::set<string> ambiguous, editable_files;
  bool new_deps = !fs::exists(deps);

  void load(const string& path, bool conditional = false) {
    if (files.contains(path)) {
      editable_files.erase(path);
      return;
    }
    if (!conditional) editable_files.insert(path);
    auto& text = files[path] = read_file(path);
    for (auto& c : parse(text)) {
      auto key = c.first();
      if (c.target()) {
        if (!literal(key) || conditional || c.nested ||
            std::ranges::find(c.args, string("ALIAS")) != c.args.end() ||
            std::ranges::find(c.args, string("IMPORTED")) != c.args.end() || targets.contains(key)) {
          ambiguous.insert(key);
          targets.erase(key);
        } else if (!ambiguous.contains(key))
          targets.emplace(key, Target{path, c});
      }
      if (c.name == "add_subdirectory" && !key.empty() && key.find('$') == string::npos) {
        auto sub = (fs::path(path).parent_path() / key / root).lexically_normal().generic_string();
        safe_path(sub);
        if (fs::exists(sub)) load(sub, conditional || c.nested);
      }
      if (c.name == "include" && key.ends_with(".cmake") && key.find('$') == string::npos &&
          fs::path(key).is_relative()) {
        auto included = (fs::path(path).parent_path() / key).lexically_normal().generic_string();
        safe_path(included);
        if (fs::exists(included)) load(included, true);
      }
    }
  }

  Project() {
    load(root);
    if (!new_deps) load(deps, true);
    bool legacy = false, current = false;
    for (const auto& [path, data] : files) {
      legacy |= data.contains("# cpp-init ");
      current |= data.contains("# cdev ");
    }
    require(!(legacy && current), "Mixed cpp-init and cdev edit markers");
    marker = legacy ? "cpp-init" : "cdev";
    original = files;
    files.try_emplace(deps);
  }

  string select(string key, const Strings& choices) const {
    if (!key.empty()) {
      require(std::ranges::find(choices, key) != choices.end(), "No unique editable target " + key);
      return key;
    }
    require(!choices.empty(), "No eligible literal CMake target");
    if (choices.size() == 1) return choices.front();
    for (size_t i = 0; i < choices.size(); ++i) std::cerr << i + 1 << ") " << choices[i] << '\n';
    std::cerr << "Select target (or pass --target): ";
    require(bool(std::getline(std::cin, key)), "Specify --target NAME");
    for (size_t i = 0; i < choices.size(); ++i)
      if (key == choices[i] || key == to_string(i + 1)) return choices[i];
    throw runtime_error("Invalid target choice");
  }

  Target choose(string& key) const {
    Strings choices;
    for (auto& [name, t] : targets) choices.push_back(name);
    key = select(key, choices);
    require(editable_files.contains(targets.at(key).path), "Ambiguous CMake file owner");
    return targets.at(key);
  }

  void ensure_include() {
    auto& text = files.at(root);
    size_t after = string::npos, before = text.size();
    bool found = false;
    for (auto& c : parse(text)) {
      if (c.name == "project" && !c.nested) {
        require(after == string::npos, "Multiple project commands");
        after = c.end;
      }
      if (c.name == "add_subdirectory" || c.name == "target_link_libraries")
        before = std::min(before, c.start);
      if (c.name == "include" && c.first().ends_with(deps)) {
        require(
            !found && !c.nested && c.start < before &&
                (c.first() == deps || c.first() == string("${CMAKE_CURRENT_SOURCE_DIR}/") + deps ||
                 c.first() == string("${CMAKE_SOURCE_DIR}/") + deps),
            "Include cmake/dependencies.cmake once before target links and subdirectories");
        found = true;
      }
    }
    if (!found) {
      require(after != string::npos && after <= before,
              "Cannot locate safe include position after project()");
      auto newline = text.find('\n', after);
      text.insert(newline == string::npos ? text.size() : newline,
                  "\ninclude(cmake/dependencies.cmake)");
    }
  }

  void commit(bool verify = false) {
    Strings changed;
    bool created = false;
    try {
      for (auto& [path, data] : files) {
        if (!original.contains(path) && data.empty()) continue;
        if (original.contains(path) && data == original.at(path)) continue;
        if (path == deps && new_deps) {
          safe_path(path);
          require(!fs::exists(path), "Dependency file already exists");
          created = fs::create_directory("cmake");
        } else {
          require(read_file(path) == original.at(path), "Concurrent change to " + path);
          require(fs::hard_link_count(path) == 1, "Refusing hard-linked file " + path);
        }
        changed.push_back(path);
        write_file(path, data);
      }
      if (verify || !changed.empty()) verify_edit();
    } catch (const std::exception& e) {
      string errors;
      for (auto& path : changed) {
        try {
          safe_path(path);
          if (original.contains(path))
            write_file(path, original.at(path));
          else
            fs::remove(path);
        } catch (const std::exception& ex) {
          errors += " " + path + ": " + ex.what();
        }
      }
      if (created) {
        std::error_code ec;
        fs::remove("cmake", ec);
      }
      throw runtime_error(
          string(e.what()) +
          (errors.empty() ? " (project edits rolled back; build cache and downloads may remain)"
                          : "; rollback failed:" + errors));
    }
  }
};

struct Options {
  string target, lib, visibility = "PRIVATE", url, tag, min, max, subdir, directory, kind;
  bool exclusive = false, exact = false, force = false, shallow = false, library = false;
  Strings components, sources;

  explicit Options(const Strings& args) {
    const auto& op = args.front();
    std::set<string> seen;
    for (size_t i = 2; i < args.size(); ++i) {
      string k = args[i];
      if (k == "--git-tag") k = "--tag";
      if (k == "-c") k = "--components";
      if (k == "-e") k = "--exact";
      if (k == "--lib") k = "--library";
      auto value = [&] {
        require(++i < args.size() && !args[i].empty() && !args[i].starts_with('-'),
                "Missing value for " + k);
        return args[i];
      };
      if (k.starts_with('-')) require(seen.insert(k).second, "Duplicate option " + k);
      if ((op == "add" || op == "remove") && k == "--target")
        target = value();
      else if ((op == "link" || op == "add" || op == "add-source") &&
               (k == "--public" || k == "--interface" || k == "--private")) {
        require(seen.insert("visibility").second, "Specify only one link visibility");
        visibility = k == "--public" ? "PUBLIC" : k == "--interface" ? "INTERFACE" : "PRIVATE";
      } else if (op == "link" && lib.empty() && !k.starts_with('-'))
        lib = k;
      else if (op == "add-target" && k == "--in") {
        directory = value();
        safe_path(directory);
      } else if (op == "add-target" && (k == "--library" || k == "--executable" ||
                                         k == "--shared" || k == "--static" || k == "--header-only")) {
        require(seen.insert("type").second, "Specify only one target type");
        library = k != "--executable";
        if (k == "--shared") kind = " SHARED";
        if (k == "--static") kind = " STATIC";
        if (k == "--header-only") kind = " INTERFACE";
      } else if ((op == "add-source" || op == "add-target") && !k.starts_with('-')) {
        safe_path(k);
        sources.push_back(k);
      } else if (op == "add") {
        if (k == "--range") {
          auto range = value();
          auto split = range.find("...");
          require(split != string::npos && split > 0 && seen.insert("--min-version").second &&
                  seen.insert("--max-version").second && seen.insert("--max-exclusive").second,
                  "Use --range MIN...MAX or MIN...<MAX alone");
          min = range.substr(0, split);
          max = range.substr(split + 3);
          exclusive = max.starts_with('<');
          if (exclusive) max.erase(0, 1);
          require(!max.empty(), "Expected upper version bound");
        } else if (k == "--url")
          url = value();
        else if (k == "--tag")
          tag = value();
        else if (k == "--link")
          lib = value();
        else if (k == "--source-subdir")
          subdir = value();
        else if (k == "--min-version")
          min = value();
        else if (k == "--max-version")
          max = value();
        else if (k == "--max-exclusive")
          exclusive = true;
        else if (k == "--exact")
          exact = true;
        else if (k == "--force-fetch")
          force = true;
        else if (k == "--git-shallow")
          shallow = true;
        else if (k == "--components") {
          do {
            components.push_back(value());
            require(literal(components.back()), "Invalid component");
          } while (i + 1 < args.size() && !args[i + 1].starts_with('-'));
        } else
          throw runtime_error("Unknown add option " + k);
      } else
        throw runtime_error("Unexpected argument " + k);
    }
    if (op == "add" && lib.empty()) lib = args[1] + "::" + args[1];
    if (op == "add" || op == "link") {
      static const std::regex valid("[a-zA-Z0-9_+.][a-zA-Z0-9_+.:/-]*");
      require(std::regex_match(lib, valid), "Expected literal link target");
    }
    require(!url.empty() || (!force && !shallow && tag.empty() && subdir.empty()),
            "FetchContent options require --url");
    static const std::regex git("[a-zA-Z0-9_+./:@%~-]+");
    for (auto& s : {url, tag, subdir})
      require(s.empty() || std::regex_match(s, git), "Unsupported Git argument: " + s);
    if (!subdir.empty()) safe_path(subdir);
    require(!exclusive || !max.empty(), "--max-exclusive needs --max-version");
    require(!exact || (!min.empty() && max.empty()),
            "--exact needs --min-version and excludes --max-version");
    if (!max.empty() && min.empty()) min = "0";
    auto version = [](const string& s) {
      std::array<unsigned, 4> parts{};
      static const std::regex valid("[0-9]+(\\.[0-9]+){0,3}");
      require(std::regex_match(s, valid), "Invalid package version " + s);
      auto p = s.data(), end = p + s.size();
      for (auto& part : parts) {
        auto [next, ec] = std::from_chars(p, end, part);
        require(ec == std::errc{}, "Version component too large");
        if (next == end) break;
        p = next + 1;
      }
      return parts;
    };
    if (!min.empty()) {
      auto lo = version(min);
      if (!max.empty()) {
        auto hi = version(max);
        require(exclusive ? lo < hi : lo <= hi, "Empty version range");
      }
    }
  }

  string declaration(const string& name) const {
    string s;
    if (!force) {
      s = "find_package(" + name;
      if (!min.empty()) s += " " + min;
      if (!max.empty()) s += (exclusive ? "...<" : "...") + max;
      if (exact) s += " EXACT";
      s += url.empty() ? " REQUIRED" : " QUIET";
      if (!components.empty()) s += " COMPONENTS";
      for (auto& comp : components) s += " " + comp;
      s += ")\n";
    }
    if (!url.empty()) {
      if (!force) s += "if(NOT " + name + "_FOUND)\n";
      string pad = force ? "" : "  ";
      s += pad + "include(FetchContent)\n" + pad + "FetchContent_Declare(" + name + "\n";
      s += pad + "  GIT_REPOSITORY \"" + url + "\"\n";
      if (!tag.empty()) s += pad + "  GIT_TAG \"" + tag + "\"\n";
      if (shallow) s += pad + "  GIT_SHALLOW TRUE\n";
      if (!subdir.empty()) s += pad + "  SOURCE_SUBDIR \"" + subdir + "\"\n";
      s += pad + ")\n" + pad + "FetchContent_MakeAvailable(" + name + ")\n";
      if (!force) s += "endif()\n";
    } else
      s += "message(STATUS \"" + name + " version: ${" + name + "_VERSION}\")\n";
    s += "if(NOT TARGET " + lib + ")\n  message(FATAL_ERROR \"" + name + " does not provide " +
         lib + ". Specify --link with the exported target.\")\nendif()\n";
    return s;
  }
};

// A checksum detects hand edits inside a generated region (including comments).
// The declarations themselves are the only source of package settings.
string region(const string& label, const string& body) {
  unsigned long long sum = 14695981039346656037ULL;
  for (unsigned char c : body) sum = (sum ^ c) * 1099511628211ULL;
  return "# " + marker + " " + label + " " + to_string(sum) + "\n" + body + "# end " + marker + " " + label +
         "\n";
}
struct Block {
  string path, label, body, full;
  void erase(Project& p) const {
    auto& data = p.files.at(path);
    auto at = data.find(full);
    require(at != string::npos && at == data.rfind(full), "Ambiguous " + label);
    data.erase(at, full.size());
  }
};
std::vector<Block> blocks(const Project& p, const string& prefix) {
  std::vector<Block> result;
  for (auto& [path, data] : p.files) {
    size_t at = 0;
    while ((at = data.find("# " + marker + " " + prefix, at)) != string::npos) {
      size_t line = data.find('\n', at);
      require((at == 0 || data[at - 1] == '\n') && line != string::npos,
              "Ambiguous cdev marker");
      auto begin = at + marker.size() + 3;
      auto label = data.substr(begin, data.rfind(' ', line) - begin);
      auto end = data.find("# end " + marker + " " + label + "\n", line);
      auto body = data.substr(line + 1, end - line - 1);
      auto full = region(label, body);
      require(end != string::npos && data.compare(at, full.size(), full) == 0,
              "Modified cdev block in " + path + "; refusing to overwrite it");
      result.push_back({path, label, body, full});
      at += full.size();
    }
  }
  return result;
}
void append(string& data, const string& body) {
  if (!data.empty() && data.back() != '\n') data += '\n';
  data += body;
}
void link_target(Project& p, string name, const Options& o, const string& package) {
  auto t = p.choose(name);
  for (auto& [path, data] : p.files)
    for (auto& c : parse(data))
      if (c.name == "target_link_libraries" && c.first() == name &&
          std::ranges::find(c.args.begin() + 1, c.args.end(), o.lib) != c.args.end()) {
        require(path == t.path && !c.nested && c.args == Strings{name, o.visibility, o.lib},
                "Conflicting or ambiguous link " + o.lib);
        if (!package.empty())
          require(data.find(region("link " + package + " " + name,
                                   data.substr(c.start, c.end - c.start) + "\n")) != string::npos,
                  "Link is manually owned");
        return;
      }
  string body = "target_link_libraries(" + name + " " + o.visibility + " " + o.lib + ")\n";
  append(
      p.files.at(t.path),
      region(package.empty() ? "target " + name + " link" : "link " + package + " " + name, body));
}

void add(Project& p, const string& name, const Options& o) {
  auto existing = blocks(p, "dependency ");
  string body = o.declaration(name);
  string label = "dependency " + name;
  bool found = false;
  for (auto& b : existing)
    if (lower(b.label) == lower(label)) {
      require(!found && b.label == label && b.path == deps && b.body == body,
              "Dependency already declared with different options or ambiguous ownership: " + name);
      found = true;
    }
  for (auto& [path, data] : p.files) {
    auto manual = data;
    if (found && path == deps)
      manual.erase(manual.find(region(label, body)), region(label, body).size());
    for (auto& c : parse(manual))
      if (c.name == "find_package" || c.name == "fetchcontent_declare")
        require(lower(c.first()) != lower(name), "Manual declaration of " + name + " in " + path);
  }
  p.ensure_include();
  if (!found) append(p.files.at(deps), region(label, body));
  link_target(p, o.target, o, name);
}

void no_consumers(const Project& p, const string& name) {
  for (auto& [path, data] : p.files)
    for (auto& c : parse(data))
      if (c.name != "project")
        for (auto& arg : c.args) {
          size_t at = arg.find(name);
          while (at != string::npos) {
            auto word = [](unsigned char ch) {
              return std::isalnum(ch) || ch == '_' || ch == '-' || ch == '.';
            };
            require((at && word(arg[at - 1])) || word(arg[at + name.size()]),
                    "Manual reference to " + name + " in " + path + " (" + c.name +
                        "); remove it first");
            at = arg.find(name, at + 1);
          }
        }
}

void remove_package(Project& p, const string& name, const Options& o) {
  auto declarations = blocks(p, "dependency ");
  std::erase_if(declarations, [&](auto& b) { return b.label != "dependency " + name; });
  require(declarations.size() == 1 && declarations.front().path == deps,
          "Expected one managed dependency " + name);
  auto links = blocks(p, "link " + name + " ");
  Strings choices;
  for (auto& link : links) {
    auto c = parse(link.body);
    require(c.size() == 1 && c.front().name == "target_link_libraries" &&
                c.front().args.size() == 3 &&
                link.label == "link " + name + " " + c.front().first(),
            "Ambiguous dependency link");
    auto target = c.front().first();
    require(
        p.choose(target).path == link.path && std::ranges::find(choices, target) == choices.end(),
        "Ambiguous link owner " + target);
    choices.push_back(target);
  }
  string chosen = p.select(o.target, choices);
  auto& link = links[std::ranges::find(choices, chosen) - choices.begin()];
  link.erase(p);
  if (links.size() == 1) {
    auto lib = parse(link.body).front().args.back();
    declarations.front().erase(p);
    no_consumers(p, lib);
    for (auto& [path, data] : p.files)
      for (auto& c : parse(data))
        for (auto& arg : c.args)
          require(
              arg.find(name + "::") == string::npos && arg.find("${" + name + "_") == string::npos,
              "Manual consumer of " + name + " in " + path);
  }
}

void update(Project& p, const string& name) {
  bool found = false;
  std::set<string> names;
  for (auto& b : blocks(p, "dependency ")) {
    string package = b.label.substr(string("dependency ").size());
    if (!name.empty() && name != package) continue;
    require(b.path == deps && names.insert(lower(package)).second,
            "Ambiguous declaration " + package);
    found = true;
    for (auto& c : parse(b.body)) {
      if (c.name != "fetchcontent_declare") continue;
      auto git = std::ranges::find(c.args, string("GIT_REPOSITORY"));
      require(git != c.args.end() && git + 1 != c.args.end(), "Missing Git URL for " + package);
      string result = capture({"git", "ls-remote", "--exit-code", "--", git[1], "HEAD"});
      auto sha = result.substr(0, result.find_first_of(" \t\n"));
      static const std::regex revision("[0-9a-fA-F]{40}([0-9a-fA-F]{24})?");
      require(std::regex_match(sha, revision), "Cannot resolve default branch for " + package);
      string body = b.body;
      auto start = body.find("GIT_TAG \"", c.start);
      if (start < c.end) {
        start += 9;
        body.replace(start, body.find('"', start) - start, sha);
      } else {
        auto newline = body.find('\n', body.find("GIT_REPOSITORY", c.start));
        auto indent = body.rfind('\n', body.find("GIT_REPOSITORY", c.start)) + 1;
        body.insert(newline,
                    "\n" + body.substr(indent, body.find("GIT_REPOSITORY", c.start) - indent) +
                        "GIT_TAG \"" + sha + "\"");
      }
      auto& data = p.files.at(deps);
      data.replace(data.find(b.full), b.full.size(), region(b.label, body));
      std::cout << package << " HEAD " << sha << '\n';
    }
  }
  require(found, "No matching managed dependencies");
}

#include "workspace.inc"

void edit_target(Project& p, const string& op, string name, const Options& o) {
  if (op == "link") return link_target(p, name, o, "");
  if (op == "remove-target") {
    auto t = p.choose(name);
    auto& data = p.files.at(t.path);
    require(data.substr(t.cmd.start, t.cmd.end - t.cmd.start).find('#') == string::npos,
            "Target contains comments; remove it manually");
    data.erase(t.cmd.start, t.cmd.end - t.cmd.start);
    for (auto& b : blocks(p, "target " + name + " ")) {
      require(b.path == t.path, "Ambiguous target command owner");
      b.erase(p);
    }
    no_consumers(p, name);
    return;
  }
  require(op == "add-source" || op == "add-target", "Unknown edit " + op);
  require(o.kind == " INTERFACE" || !o.sources.empty(), op + " needs at least one source file");
  string sources;
  for (auto& src : o.sources) sources += " " + src;
  if (op == "add-target") {
    require(!p.targets.contains(name) && !p.ambiguous.contains(name),
            "Target already exists: " + name);
    auto path = (fs::path(o.directory) / root).lexically_normal().generic_string();
    require(p.editable_files.contains(path), "Expected an unconditional project subdirectory");
    for (auto& src : o.sources) safe_path((fs::path(path).parent_path() / src).generic_string());
    append(p.files.at(path), string(o.library ? "add_library(" : "add_executable(") + name +
                                 o.kind + sources + ")\n");
  } else {
    auto t = p.choose(name);
    for (auto& src : o.sources) safe_path((fs::path(t.path).parent_path() / src).generic_string());
    for (auto& c : parse(p.files.at(t.path)))
      if ((c.target() || c.name == "target_sources") && c.first() == name)
        for (auto& src : o.sources)
          require(std::ranges::find(c.args, src) == c.args.end(), "Already a source: " + src);
    append(p.files.at(t.path),
           region("target " + name + " source",
                  "target_sources(" + name + " " + o.visibility + sources + ")\n"));
  }
}
}  // namespace

int edits(Strings args) {
  require(!args.empty(), "Missing command");
  auto op = args.front();
  Project p;
  if (op == "add-module" || op == "import-std") {
    module_edit(p, args);
    p.commit();
    return 0;
  }
  if (op == "graph") {
    graph(p, args);
    return 0;
  }
  if (op == "generate") {
    generate(p, args);
    p.commit();
    return 0;
  }
  if (op == "add-subdir" || op == "remove-subdir" || properties.contains(op)) {
    if (properties.contains(op))
      property_edit(p, args);
    else
      directory_edit(p, args);
    p.commit();
    return 0;
  }
  if (op == "list")
    require(args.size() == 1, "list takes no arguments");
  else if (op != "update" || args.size() > 1)
    require(args.size() >= 2 && literal(args[1]), op + " needs a literal package or target name");
  string name = args.size() > 1 ? args[1] : "";
  Options options(args);
  if (op == "list") {
    for (auto& [key, t] : p.targets) std::cout << t.path << ": target " << key << '\n';
    for (auto& [path, data] : p.files)
      for (auto& c : parse(data))
        if (c.name == "find_package" || c.name == "fetchcontent_declare" ||
            c.name == "target_link_libraries")
          std::cout << path << ": " << data.substr(c.start, c.end - c.start) << '\n';
    return 0;
  }
  if (op == "add")
    add(p, name, options);
  else if (op == "remove")
    remove_package(p, name, options);
  else if (op == "update")
    update(p, name);
  else
    edit_target(p, op, name, options);
  p.commit(op == "update");
  return 0;
}

#include "migration.inc"
