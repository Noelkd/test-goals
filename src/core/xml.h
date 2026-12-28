#pragma once
// Minimal, dependency-free XML reader (elements, attributes, text, CDATA, comments, entities).
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace xml {

struct Node {
  std::string tag;
  std::string text;
  std::vector<std::pair<std::string, std::string>> attrs;
  std::vector<Node> children;
  int line = 0;

  bool has(std::string_view key) const;
  std::string attr(std::string_view key, std::string def = {}) const;
  bool hasAttr(std::string_view key) const;  // also when it is empty
  const Node* child(std::string_view t) const;                        // first child with tag t
  std::vector<const Node*> childrenOf(std::string_view t) const;      // all children with tag t
  std::string textTrim() const;
};

bool parse(std::string_view src, Node& root, std::string& err);
bool parseFile(const std::string& path, Node& root, std::string& err);

}  // namespace xml
