#include "sim/goal.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <mutex>
#include <unordered_map>

#include "core/util.h"

namespace goal {

namespace {
std::mutex gMu;
std::vector<std::string>* gNames = nullptr;
std::unordered_map<std::string, uint16_t>* gIds = nullptr;

void ensureTables() {
  if (!gNames) {
    gNames = new std::vector<std::string>();
    gIds = new std::unordered_map<std::string, uint16_t>();
  }
}
}  // namespace

std::string normalizeAtom(std::string_view s) {
  std::string out;
  out.reserve(s.size());
  for (char c : s)
    if (!std::isspace((unsigned char)c)) out += c;
  return out;
}

uint16_t intern(std::string_view atom) {
  std::string a = normalizeAtom(atom);
  std::lock_guard<std::mutex> lk(gMu);
  ensureTables();
  auto it = gIds->find(a);
  if (it != gIds->end()) return it->second;
  if (gNames->size() >= MAX_ATOMS) return kNoAtom;
  uint16_t id = (uint16_t)gNames->size();
  gNames->push_back(a);
  (*gIds)[a] = id;
  return id;
}

uint16_t find(std::string_view atom) {
  std::string a = normalizeAtom(atom);
  std::lock_guard<std::mutex> lk(gMu);
  ensureTables();
  auto it = gIds->find(a);
  return it == gIds->end() ? kNoAtom : it->second;
}

const std::string& name(uint16_t id) {
  std::lock_guard<std::mutex> lk(gMu);
  ensureTables();
  static const std::string empty;
  if (id >= gNames->size()) return empty;
  return (*gNames)[id];
}

size_t atomCount() {
  std::lock_guard<std::mutex> lk(gMu);
  ensureTables();
  return gNames->size();
}

static const char* kNumNames[N_Count] = {"hunger", "thirst", "fatigue", "health", "warmth", "coin", "larder",
                                         "skill", "standing", "rank", "maxrank", "hour", "day", "townfood", "foodprice", "drunk", "flask"};
int numSlot(std::string_view n) {
  for (int i = 0; i < N_Count; ++i)
    if (n == kNumNames[i]) return i;
  return -1;
}
const char* numName(int slot) { return (slot >= 0 && slot < N_Count) ? kNumNames[slot] : "?"; }

static bool compare(uint8_t cmp, float a, float b) {
  switch (cmp) {
    case 0: return a < b;
    case 1: return a <= b;
    case 2: return a > b;
    case 3: return a >= b;
    case 4: return std::fabs(a - b) < 1e-4f;
    default: return std::fabs(a - b) >= 1e-4f;
  }
}

bool Cond::eval(const Bits& B, const Bits& G, const Bits& K, const Percept* P, bool useP) const {
  switch (op) {
    case Op::True: return true;
    case Op::False: return false;
    case Op::Atom: return useP ? (P && holds(P->bits, atom)) : holds(B, atom);
    case Op::Goal: return holds(G, atom);
    case Op::Know: return holds(K, atom);
    case Op::Percept: return kids[0].eval(B, G, K, P, true);
    case Op::Not: return !kids[0].eval(B, G, K, P, useP);
    case Op::And: return kids[0].eval(B, G, K, P, useP) && kids[1].eval(B, G, K, P, useP);
    case Op::Or: return kids[0].eval(B, G, K, P, useP) || kids[1].eval(B, G, K, P, useP);
    case Op::Cmp: {
      if (!useP || !P) return false;
      float a = lhsNum ? lhs : P->num[lhsSlot];
      float b = rhsNum ? rhs : P->num[rhsSlot];
      return compare(cmp, a, b);
    }
  }
  return false;
}

void CondCode::compile(const Cond& c) {
  steps_.clear();
  start_ = emit(c, false, kTrue, kFalse);
}

uint16_t CondCode::emit(const Cond& c, bool useP, uint16_t onTrue, uint16_t onFalse) {
  Step s;
  switch (c.op) {
    case Cond::Op::True: return onTrue;
    case Cond::Op::False: return onFalse;
    case Cond::Op::Percept: return emit(c.kids[0], true, onTrue, onFalse);
    case Cond::Op::Not: return emit(c.kids[0], useP, onFalse, onTrue);
    case Cond::Op::And: return emit(c.kids[0], useP, emit(c.kids[1], useP, onTrue, onFalse), onFalse);
    case Cond::Op::Or: return emit(c.kids[0], useP, onTrue, emit(c.kids[1], useP, onTrue, onFalse));
    case Cond::Op::Atom: s.test = useP ? T_percept : T_belief; break;
    case Cond::Op::Goal: s.test = T_goal; break;
    case Cond::Op::Know: s.test = T_know; break;
    case Cond::Op::Cmp:
      if (!useP) return onFalse;
      s.test = T_cmp;
      s.cmp = c.cmp;
      s.lhsNum = c.lhsNum, s.rhsNum = c.rhsNum;
      s.lhs = c.lhs, s.rhs = c.rhs;
      s.lhsSlot = c.lhsSlot, s.rhsSlot = c.rhsSlot;
      break;
  }
  if (s.test != T_cmp && c.atom >= MAX_ATOMS) return onFalse;  // as goal::holds
  s.atom = c.atom;
  s.onTrue = onTrue;
  s.onFalse = onFalse;
  steps_.push_back(s);
  return (uint16_t)(steps_.size() - 1);
}

bool CondCode::eval(const Bits& B, const Bits& G, const Bits& K, const Percept& P) const {
  const Bits* sets[4] = {&B, &G, &K, &P.bits};
  uint16_t at = start_;
  while (at < kTrue) {
    const Step& s = steps_[at];
    const bool yes = s.test == T_cmp ? compare(s.cmp, s.lhsNum ? s.lhs : P.num[s.lhsSlot], s.rhsNum ? s.rhs : P.num[s.rhsSlot])
                                     : (*sets[s.test])[s.atom];
    at = yes ? s.onTrue : s.onFalse;
  }
  return at == kTrue;
}

namespace {

bool isIdentChar(char c) { return std::isalnum((unsigned char)c) || c == '_'; }

struct Cursor {
  std::string_view s;
  size_t i = 0;
  std::string err;
  size_t depth = 0;
  bool fail(const std::string& m) {
    if (err.empty()) err = m + " at: '" + std::string(s.substr(std::min(i, s.size()))) + "'";
    return false;
  }
  void ws() {
    while (i < s.size() && std::isspace((unsigned char)s[i])) ++i;
  }
  bool eof() {
    ws();
    return i >= s.size();
  }
  char peek() {
    ws();
    return i < s.size() ? s[i] : '\0';
  }
  bool peekWord(std::string_view w) {
    ws();
    if (s.substr(i, w.size()) != w) return false;
    size_t j = i + w.size();
    return j >= s.size() || !isIdentChar(s[j]);
  }
  bool eatWord(std::string_view w) {
    if (!peekWord(w)) return false;
    i += w.size();
    return true;
  }
  bool eatChar(char c) {
    ws();
    if (i < s.size() && s[i] == c) {
      ++i;
      return true;
    }
    return false;
  }
  std::string readIdent() {
    ws();
    std::string out;
    while (i < s.size() && isIdentChar(s[i])) out += s[i++];
    return out;
  }
  // Reads a parenthesised raw group; cursor sits on '('.
  bool readGroup(std::string& inner) {
    ws();
    if (i >= s.size() || s[i] != '(') return fail("expected '('");
    ++i;
    int d = 1;
    size_t start = i;
    while (i < s.size() && d > 0) {
      if (s[i] == '(') ++d;
      else if (s[i] == ')') --d;
      if (d == 0) break;
      ++i;
    }
    if (d != 0) return fail("unbalanced '('");
    inner = std::string(s.substr(start, i - start));
    ++i;  // consume ')'
    return true;
  }
};

bool parseOr(Cursor& c, Cond& out, bool inP);

bool parseValue(Cursor& c, bool inP, bool& isNum, float& num, uint8_t& slot) {
  c.ws();
  if (c.i >= c.s.size()) return c.fail("expected value");
  char ch = c.s[c.i];
  if (std::isdigit((unsigned char)ch) || ((ch == '-' || ch == '+') && c.i + 1 < c.s.size() && std::isdigit((unsigned char)c.s[c.i + 1]))) {
    size_t start = c.i;
    ++c.i;
    while (c.i < c.s.size() && (std::isdigit((unsigned char)c.s[c.i]) || c.s[c.i] == '.')) ++c.i;
    isNum = true;
    num = std::strtof(std::string(c.s.substr(start, c.i - start)).c_str(), nullptr);
    return true;
  }
  std::string id = c.readIdent();
  if (id.empty()) return c.fail("expected identifier or number");
  if (!inP) return c.fail("numeric slot '" + id + "' is only readable inside P(...)");
  int sl = numSlot(id);
  if (sl < 0) return c.fail("unknown numeric slot '" + id + "'");
  slot = (uint8_t)sl;
  isNum = false;
  num = 0;
  return true;
}

// Parses "lt(a,b)" etc. c is positioned after reading the function name and '(', inner holds args.
bool parseCmpFn(const std::string& fn, const std::string& inner, bool inP, Cond& out, std::string& err) {
  if (!inP) {
    err = fn + "(...) numeric comparison must be inside P(...)";
    return false;
  }
  Cursor ac;
  ac.s = inner;
  Cond cd;
  cd.op = Cond::Op::Cmp;
  if (fn == "lt") cd.cmp = 0;
  else if (fn == "le") cd.cmp = 1;
  else if (fn == "gt") cd.cmp = 2;
  else if (fn == "ge") cd.cmp = 3;
  else if (fn == "eq") cd.cmp = 4;
  else cd.cmp = 5;
  if (!parseValue(ac, inP, cd.lhsNum, cd.lhs, cd.lhsSlot)) {
    err = ac.err;
    return false;
  }
  if (!ac.eatChar(',')) {
    err = fn + " expects two arguments: " + inner;
    return false;
  }
  if (!parseValue(ac, inP, cd.rhsNum, cd.rhs, cd.rhsSlot)) {
    err = ac.err;
    return false;
  }
  if (!ac.eof()) {
    err = fn + " expects exactly two arguments: " + inner;
    return false;
  }
  out = std::move(cd);
  return true;
}

bool isCmpFn(const std::string& id) {
  return id == "lt" || id == "le" || id == "gt" || id == "ge" || id == "eq" || id == "ne";
}

bool parsePrimary(Cursor& c, Cond& out, bool inP) {
  c.ws();
  if (c.i >= c.s.size()) return c.fail("unexpected end of condition");
  if (c.s[c.i] == '(') {
    ++c.i;
    if (!parseOr(c, out, inP)) return false;
    if (!c.eatChar(')')) return c.fail("expected ')'");
    return true;
  }
  if (c.eatWord("true")) {
    out.op = Cond::Op::True;
    return true;
  }
  if (c.eatWord("false")) {
    out.op = Cond::Op::False;
    return true;
  }
  std::string id = c.readIdent();
  if (id.empty()) return c.fail("expected atom");
  c.ws();
  if (id == "P" || id == "p") {
    if (c.i >= c.s.size() || c.s[c.i] != '(') return c.fail("P must be followed by '('");
    if (inP) return c.fail("nested P(...) is not allowed");
    ++c.i;
    Cond inner;
    if (!parseOr(c, inner, true)) return false;
    if (!c.eatChar(')')) return c.fail("expected ')' closing P(");
    out.op = Cond::Op::Percept;
    out.kids.clear();
    out.kids.push_back(std::move(inner));
    return true;
  }
  std::string args;
  bool hasArgs = false;
  if (c.i < c.s.size() && c.s[c.i] == '(') {
    if (!c.readGroup(args)) return false;
    hasArgs = true;
  }
  if (isCmpFn(id)) {
    if (!hasArgs) return c.fail(id + " must be called with two arguments");
    return parseCmpFn(id, args, inP, out, c.err);
  }
  std::string atom = normalizeAtom(hasArgs ? id + "(" + args + ")" : id);
  if (id == "G" || id == "g" || id == "K" || id == "k") {
    std::string inner = normalizeAtom(args);
    if (!hasArgs || inner.empty() || inner.find(',') != std::string::npos || inner.find('(') != std::string::npos)
      return c.fail(id + "(...) must wrap exactly one atom");
    uint16_t a = intern(inner);
    if (a == kNoAtom) return c.fail("atom table full");
    out.op = (id == "G" || id == "g") ? Cond::Op::Goal : Cond::Op::Know;
    out.atom = a;
    return true;
  }
  if (atom.find(',') != std::string::npos) {
    // allow comma only inside parentheses (already true) - plain check for unbalanced
  }
  uint16_t a = intern(atom);
  if (a == kNoAtom) return c.fail("atom table full");
  out.op = Cond::Op::Atom;
  out.atom = a;
  return true;
}

bool parseNot(Cursor& c, Cond& out, bool inP) {
  c.ws();
  bool neg = false;
  if (c.eatWord("not")) {
    neg = true;
  } else if (c.i < c.s.size() && c.s[c.i] == '!') {
    ++c.i;
    neg = true;
  }
  if (neg) {
    Cond kid;
    if (!parseNot(c, kid, inP)) return false;
    out = Cond{};
    out.op = Cond::Op::Not;
    out.kids.push_back(std::move(kid));
    return true;
  }
  return parsePrimary(c, out, inP);
}

bool parseAnd(Cursor& c, Cond& out, bool inP) {
  Cond left;
  if (!parseNot(c, left, inP)) return false;
  while (c.eatWord("and")) {
    Cond right;
    if (!parseNot(c, right, inP)) return false;
    Cond n;
    n.op = Cond::Op::And;
    n.kids.push_back(std::move(left));
    n.kids.push_back(std::move(right));
    left = std::move(n);
  }
  out = std::move(left);
  return true;
}

bool parseOr(Cursor& c, Cond& out, bool inP) {
  Cond left;
  if (!parseAnd(c, left, inP)) return false;
  while (c.eatWord("or")) {
    Cond right;
    if (!parseAnd(c, right, inP)) return false;
    Cond n;
    n.op = Cond::Op::Or;
    n.kids.push_back(std::move(left));
    n.kids.push_back(std::move(right));
    left = std::move(n);
  }
  out = std::move(left);
  return true;
}

// Splits a top-level (paren depth 0) comma list.
std::vector<std::string> splitTop(std::string_view s, char sep) {
  std::vector<std::string> out;
  int d = 0;
  size_t start = 0;
  for (size_t i = 0; i < s.size(); ++i) {
    char c = s[i];
    if (c == '(') ++d;
    else if (c == ')') --d;
    else if (c == sep && d == 0) {
      out.emplace_back(s.substr(start, i - start));
      start = i + 1;
    }
  }
  out.emplace_back(s.substr(start));
  return out;
}

// Finds a top-level keyword ("then"/"else") as a whole word, returns npos if not found.
size_t findTopWord(std::string_view s, std::string_view word) {
  int d = 0;
  for (size_t i = 0; i + word.size() <= s.size(); ++i) {
    char c = s[i];
    if (c == '(') ++d;
    else if (c == ')') --d;
    else if (d == 0 && s.substr(i, word.size()) == word) {
      bool beforeOk = (i == 0) || !isIdentChar(s[i - 1]);
      bool afterOk = (i + word.size() >= s.size()) || !isIdentChar(s[i + word.size()]);
      if (beforeOk && afterOk) return i;
    }
  }
  return std::string_view::npos;
}

bool parseSingleAction(std::string_view text, Action& out, std::string& err) {
  std::string t = util::trim(text);
  if (t.empty()) {
    err = "empty action";
    return false;
  }
  Cursor c;
  c.s = t;
  std::string id = c.readIdent();
  if (id.empty()) {
    err = "bad action: " + t;
    return false;
  }
  c.ws();
  std::string args;
  bool hasArgs = false;
  if (c.i < c.s.size() && c.s[c.i] == '(') {
    if (!c.readGroup(args)) {
      err = c.err;
      return false;
    }
    hasArgs = true;
  }
  if (!c.eof()) {
    err = "trailing text in action: " + t;
    return false;
  }
  std::string atom = normalizeAtom(hasArgs ? id + "(" + args + ")" : id);
  if (id == "insert" || id == "delete" || id == "adopt" || id == "drop") {
    std::string inner = hasArgs ? normalizeAtom(args) : std::string();
    if (!hasArgs || inner.empty() || inner.find(',') != std::string::npos) {
      err = id + " expects one atom argument: " + t;
      return false;
    }
    uint16_t a = intern(inner);  // the belief/goal atom itself, e.g. insert(hungry) -> hungry
    if (a == kNoAtom) {
      err = "atom table full";
      return false;
    }
    out.kind = id == "insert" ? ActKind::Insert : id == "delete" ? ActKind::Delete : id == "adopt" ? ActKind::Adopt : ActKind::Drop;
    out.atom = a;
    return true;
  }
  // external action: a(go(home)) / action(work) / do(work) / bare atom
  if ((id == "a" || id == "action" || id == "do") && hasArgs) atom = normalizeAtom(args);
  if (atom.empty() || atom.find(',') != std::string::npos) {
    err = "bad external action: " + t;
    return false;
  }
  uint16_t a = intern(atom);
  if (a == kNoAtom) {
    err = "atom table full";
    return false;
  }
  out.kind = ActKind::External;
  out.atom = a;
  return true;
}

}  // namespace

bool parseCondition(std::string_view text, Cond& out, std::string& err) {
  Cursor c;
  c.s = text;
  Cond cd;
  if (!parseOr(c, cd, false)) {
    err = c.err;
    return false;
  }
  if (!c.eof()) {
    err = "trailing text in condition: '" + std::string(text.substr(c.i)) + "'";
    return false;
  }
  out = std::move(cd);
  return true;
}

bool parseActionList(std::string_view text, std::vector<Action>& out, std::string& err) {
  out.clear();
  for (auto& part : splitTop(text, ',')) {
    if (util::trim(part).empty()) continue;
    Action a;
    if (!parseSingleAction(part, a, err)) return false;
    out.push_back(a);
  }
  if (out.empty()) {
    err = "action list is empty";
    return false;
  }
  return true;
}

bool parseRule(std::string_view text, Rule& out, bool allowElse, std::string& err) {
  std::string t = util::trim(text);
  if (t.empty()) {
    err = "empty rule";
    return false;
  }
  if (!(t.rfind("if", 0) == 0 && (t.size() > 2 && std::isspace((unsigned char)t[2])))) {
    err = "rule must start with 'if': " + t.substr(0, 60);
    return false;
  }
  std::string_view body = std::string_view(t).substr(2);
  size_t thenPos = findTopWord(body, "then");
  if (thenPos == std::string_view::npos) {
    err = "rule is missing 'then': " + t.substr(0, 60);
    return false;
  }
  std::string_view condText = body.substr(0, thenPos);
  std::string_view rest = body.substr(thenPos + 4);
  std::string_view thenText = rest, elseText;
  size_t elsePos = findTopWord(rest, "else");
  if (elsePos != std::string_view::npos) {
    if (!allowElse) {
      err = "'else' is not allowed here: " + t.substr(0, 60);
      return false;
    }
    thenText = rest.substr(0, elsePos);
    elseText = rest.substr(elsePos + 4);
  }
  Rule r;
  if (!parseCondition(condText, r.cond, err)) return false;
  r.code.compile(r.cond);
  if (!parseActionList(thenText, r.thenA, err)) return false;
  if (!elseText.empty()) {
    if (!parseActionList(elseText, r.elseA, err)) return false;
  }
  out = std::move(r);
  return true;
}

static bool compileSection(const xml::Node& section, const char* itemTag, bool allowElse, const char* what,
                           std::vector<Rule>& out, std::string& err, const std::string& src) {
  for (auto& c : section.children) {
    if (c.tag == "include") continue;  // expanded by loader
    if (c.tag != itemTag) {
      err = src + ": unexpected <" + c.tag + "> inside <" + section.tag + "> (expected <" + itemTag + ">)";
      return false;
    }
    Rule r;
    std::string e;
    if (!parseRule(c.textTrim(), r, allowElse, e)) {
      err = src + " line " + std::to_string(c.line) + " in <" + section.tag + ">: " + e;
      return false;
    }
    out.push_back(std::move(r));
  }
  (void)what;
  return true;
}

bool compileAgentXml(const xml::Node& n, Program& out, std::string& err) {
  out = Program{};
  out.id = n.attr("id");
  out.label = n.attr("label", out.id);
  out.source = n.attr("src", out.id + ".xml");
  for (auto& c : n.children) {
    if (c.tag == "knowledge") {
      for (auto* f : c.childrenOf("fact")) {
        uint16_t a = intern(f->textTrim());
        if (a == kNoAtom) {
          err = out.source + ": atom table full";
          return false;
        }
        out.knowledge.set(a);
      }
    } else if (c.tag == "beliefs") {
      for (auto* f : c.childrenOf("belief")) {
        uint16_t a = intern(f->textTrim());
        if (a == kNoAtom) {
          err = out.source + ": atom table full";
          return false;
        }
        out.beliefs.set(a);
      }
    } else if (c.tag == "goals") {
      for (auto* f : c.childrenOf("goal")) {
        uint16_t a = intern(f->textTrim());
        if (a == kNoAtom) {
          err = out.source + ": atom table full";
          return false;
        }
        out.goals.set(a);
        out.initialGoals.push_back(a);
      }
    } else if (c.tag == "percept-rules") {
      if (!compileSection(c, "rule", false, "percept-rules", out.perceptRules, err, out.source)) return false;
    } else if (c.tag == "rules") {
      if (!compileSection(c, "rule", true, "rules", out.rules, err, out.source)) return false;
    } else if (c.tag == "program") {
      if (!compileSection(c, "line", true, "program", out.program, err, out.source)) return false;
    } else if (c.tag == "include") {
      err = out.source + ": unexpanded <include> (loader bug)";
      return false;
    } else {
      err = out.source + ": unknown element <" + c.tag + ">";
      return false;
    }
  }
  return true;
}

namespace {
bool checkCondAtoms(const Cond& c, std::string& err) {
  if ((c.op == Cond::Op::Atom || c.op == Cond::Op::Goal || c.op == Cond::Op::Know) && c.atom >= MAX_ATOMS) {
    err = "condition atom out of range";
    return false;
  }
  for (const auto& k : c.kids)
    if (!checkCondAtoms(k, err)) return false;
  return true;
}
bool checkRuleAtoms(const Rule& r, std::string& err) {
  if (!checkCondAtoms(r.cond, err)) return false;
  for (const auto* list : {&r.thenA, &r.elseA})
    for (const auto& a : *list)
      if (a.atom >= MAX_ATOMS) {
        err = "action atom out of range";
        return false;
      }
  return true;
}
}  // namespace

bool validateAtoms(const Program& p, std::string& err) {
  for (const auto* sec : {&p.perceptRules, &p.rules, &p.program})
    for (const auto& r : *sec)
      if (!checkRuleAtoms(r, err)) {
        err = p.source + ": " + err;
        return false;
      }
  for (uint16_t g : p.initialGoals)
    if (g >= MAX_ATOMS) {
      err = p.source + ": initial goal atom out of range";
      return false;
    }
  return true;
}

}  // namespace goal
