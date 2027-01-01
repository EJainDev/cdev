// Strict subset for the manifest schema. No expression evaluation or interpolation.
struct Reader {
  string s;
  size_t pos = 0;
  char peek() const { return pos < s.size() ? s[pos] : 0; }
  bool take(char c) {
    if (peek() != c) return false;
    ++pos;
    return true;
  }
  void expect(char c) { check(take(c), string("expected '") + c + "'"); }
  void skip(bool multi = false) {
    do {
      while (take(' ') || take('\t') || take('\r')) {
      }
      if (multi && take('#'))
        while (peek() && peek() != '\n') ++pos;
    } while (multi && take('\n'));
  }
  string token() {
    skip();
    size_t i = pos;
    if (peek() == '"' || peek() == '\'') {
      char c = s[pos++];
      bool decode = false;
      while (!take(c)) {
        if (!peek() || peek() == '\n') fail("unterminated string");
        // Keep escape decoding and control-character handling with json-c.
        if (peek() == '\\' || (unsigned char)peek() < 32) decode = true;
        if (c == '"' && take('\\')) check(peek(), "invalid escape");
        ++pos;
      }
      if (!decode || c == '\'') return s.substr(i + 1, pos - i - 2);
      return parse_json(s.substr(i, pos - i)).text;
    }
    while (isalnum((unsigned char)peek()) || peek() == '_' || peek() == '-') ++pos;
    check(pos > i, "expected key or value");
    return s.substr(i, pos - i);
  }
  Value value() {
    skip();
    Value v;
    if (take('[')) {
      v.kind = 'a';
      skip(true);
      while (!take(']')) {
        v.items.push_back(value());
        skip(true);
        if (take(']')) break;
        expect(',');
        skip(true);
      }
    } else if (take('{')) {
      skip();
      if (!take('}'))
        for (;;) {
          auto k = token();
          skip();
          expect('=');
          check(v.fields.emplace(k, value()).second, "duplicate key " + k);
          skip();
          if (take('}')) break;
          expect(',');
        }
    } else {
      bool literal = peek() == '"' || peek() == '\'';
      v.text = token();
      v.kind = literal ? 's' : (v.text == "true" || v.text == "false") ? 'b' : 'i';
      if (v.kind == 'i') {
        static const regex integer("0|[1-9][0-9]*");
        check(regex_match(v.text, integer), "invalid scalar " + v.text);
      }
      check(v.text.find_first_of("\n\r") == string::npos, "multiline values unsupported");
    }
    return v;
  }
  Value read() {
    check(!s.contains(char(0)), "embedded NUL in manifest");
    Value root;
    Value* section = &root;
    set<Value*> seen;
    skip(true);
    while (peek()) {
      if (take('[')) {
        section = &root;
        do {
          auto k = token();
          section = &section->fields[k];
          skip();
          check(section->kind == 't', "conflicting table " + k);
        } while (take('.'));
        expect(']');
        check(seen.insert(section).second, "duplicate table");
      } else {
        auto k = token();
        skip();
        expect('=');
        check(section->fields.emplace(k, value()).second, "duplicate key " + k);
      }
      skip();
      if (take('#'))
        while (peek() && peek() != '\n') ++pos;
      check(!peek() || take('\n'), "unexpected trailing input");
      skip(true);
    }
    return root;
  }
};
Value manifest(Path p) {
  Reader r{read_file(p)};
  try {
    return r.read();
  } catch (exception& e) {
    fail(p.string() + ":" + to_string(1 + count(r.s.begin(), r.s.begin() + r.pos, '\n')) + ": " +
         e.what());
  }
}
