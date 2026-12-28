#include "core/xml.h"

#include <cctype>
#include <fstream>
#include <sstream>

namespace xml {

bool Node::has(std::string_view key) const {
  for (auto& kv : attrs)
    if (kv.first == key) return true;
  return false;
}

bool Node::hasAttr(std::string_view key) const {
  for (auto& kv : attrs)
    if (kv.first == key) return true;
  return false;
}

std::string Node::attr(std::string_view key, std::string def) const {
  for (auto& kv : attrs)
    if (kv.first == key) return kv.second;
  return def;
}

const Node* Node::child(std::string_view t) const {
  for (auto& c : children)
    if (c.tag == t) return &c;
  return nullptr;
}

std::vector<const Node*> Node::childrenOf(std::string_view t) const {
  std::vector<const Node*> out;
  for (auto& c : children)
    if (c.tag == t) out.push_back(&c);
  return out;
}

static std::string trimCopy(std::string_view s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  return std::string(s.substr(a, b - a));
}

std::string Node::textTrim() const { return trimCopy(text); }

namespace {

struct Parser {
  std::string_view s;
  size_t i = 0;
  int line = 1;
  std::string err;

  bool eof() const { return i >= s.size(); }
  char peek() const { return i < s.size() ? s[i] : '\0'; }
  bool startsWith(std::string_view t) const { return s.substr(i, t.size()) == t; }
  void adv(size_t n = 1) {
    for (size_t k = 0; k < n && i < s.size(); ++k) {
      if (s[i] == '\n') ++line;
      ++i;
    }
  }
  bool fail(const std::string& msg) {
    if (err.empty()) err = "line " + std::to_string(line) + ": " + msg;
    return false;
  }
  void skipWs() {
    while (!eof() && std::isspace((unsigned char)peek())) adv();
  }
  bool skipMisc() {  // whitespace, comments, xml decl, doctype
    for (;;) {
      skipWs();
      if (startsWith("<!--")) {
        size_t e = s.find("-->", i + 4);
        if (e == std::string_view::npos) return fail("unterminated comment");
        adv(e + 3 - i);
      } else if (startsWith("<?")) {
        size_t e = s.find("?>", i + 2);
        if (e == std::string_view::npos) return fail("unterminated processing instruction");
        adv(e + 2 - i);
      } else if (startsWith("<!DOCTYPE")) {
        size_t e = s.find('>', i);
        if (e == std::string_view::npos) return fail("unterminated doctype");
        adv(e + 1 - i);
      } else {
        return true;
      }
    }
  }
  static void appendEntity(std::string& out, std::string_view ent) {
    if (ent == "lt") out += '<';
    else if (ent == "gt") out += '>';
    else if (ent == "amp") out += '&';
    else if (ent == "quot") out += '"';
    else if (ent == "apos") out += '\'';
    else if (!ent.empty() && ent[0] == '#') {
      unsigned cp = 0;
      if (ent.size() > 1 && (ent[1] == 'x' || ent[1] == 'X')) cp = (unsigned)strtoul(std::string(ent.substr(2)).c_str(), nullptr, 16);
      else cp = (unsigned)strtoul(std::string(ent.substr(1)).c_str(), nullptr, 10);
      if (cp < 128) out += (char)cp;
    } else {
      out += '&';
      out += ent;
      out += ';';
    }
  }
  bool readName(std::string& out) {
    out.clear();
    while (!eof()) {
      char c = peek();
      if (std::isalnum((unsigned char)c) || c == '_' || c == '-' || c == ':' || c == '.') {
        out += c;
        adv();
      } else break;
    }
    return !out.empty();
  }
  bool parseElement(Node& node) {
    if (peek() != '<') return fail("expected '<'");
    node.line = line;
    adv();
    if (!readName(node.tag)) return fail("expected element name");
    // attributes
    for (;;) {
      skipWs();
      if (eof()) return fail("unexpected end inside tag <" + node.tag + ">");
      if (startsWith("/>")) {
        adv(2);
        return true;
      }
      if (peek() == '>') {
        adv();
        break;
      }
      std::string key;
      if (!readName(key)) return fail("expected attribute name in <" + node.tag + ">");
      skipWs();
      if (peek() != '=') return fail("expected '=' after attribute " + key);
      adv();
      skipWs();
      char q = peek();
      if (q != '"' && q != '\'') return fail("expected quoted value for attribute " + key);
      adv();
      std::string val;
      while (!eof() && peek() != q) {
        char c = peek();
        if (c == '&') {
          size_t e = s.find(';', i);
          if (e == std::string_view::npos) return fail("unterminated entity");
          appendEntity(val, s.substr(i + 1, e - i - 1));
          adv(e + 1 - i);
        } else {
          val += c;
          adv();
        }
      }
      if (eof()) return fail("unterminated attribute value");
      adv();
      node.attrs.emplace_back(std::move(key), std::move(val));
    }
    // content
    for (;;) {
      if (eof()) return fail("unexpected end of document, missing </" + node.tag + ">");
      if (startsWith("</")) {
        adv(2);
        std::string close;
        if (!readName(close)) return fail("expected closing tag name");
        skipWs();
        if (peek() != '>') return fail("expected '>' in closing tag");
        adv();
        if (close != node.tag) return fail("mismatched closing tag </" + close + "> for <" + node.tag + ">");
        return true;
      }
      if (startsWith("<!--")) {
        size_t e = s.find("-->", i + 4);
        if (e == std::string_view::npos) return fail("unterminated comment");
        adv(e + 3 - i);
      } else if (startsWith("<![CDATA[")) {
        size_t e = s.find("]]>", i + 9);
        if (e == std::string_view::npos) return fail("unterminated CDATA");
        node.text.append(s.substr(i + 9, e - i - 9));
        adv(e + 3 - i);
      } else if (startsWith("<?")) {
        size_t e = s.find("?>", i + 2);
        if (e == std::string_view::npos) return fail("unterminated processing instruction");
        adv(e + 2 - i);
      } else if (peek() == '<') {
        Node ch;
        if (!parseElement(ch)) return false;
        node.children.push_back(std::move(ch));
      } else if (peek() == '&') {
        size_t e = s.find(';', i);
        if (e == std::string_view::npos) return fail("unterminated entity");
        appendEntity(node.text, s.substr(i + 1, e - i - 1));
        adv(e + 1 - i);
      } else {
        node.text += peek();
        adv();
      }
    }
  }
};

}  // namespace

bool parse(std::string_view src, Node& root, std::string& err) {
  Parser p;
  p.s = src;
  // strip UTF-8 BOM
  if (src.size() >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB && (unsigned char)src[2] == 0xBF) p.i = 3;
  if (!p.skipMisc()) {
    err = p.err;
    return false;
  }
  if (p.eof() || p.peek() != '<') {
    err = "no root element";
    return false;
  }
  if (!p.parseElement(root)) {
    err = p.err;
    return false;
  }
  if (!p.skipMisc() || !p.eof()) {
    err = "trailing content after root element";
    return false;
  }
  return true;
}

bool parseFile(const std::string& path, Node& root, std::string& err) {
  std::ifstream f(path, std::ios::binary);
  if (!f) {
    err = "cannot open " + path;
    return false;
  }
  std::ostringstream ss;
  ss << f.rdbuf();
  std::string src = ss.str();
  std::string e;
  if (!parse(src, root, e)) {
    err = path + ": " + e;
    return false;
  }
  return true;
}

}  // namespace xml
