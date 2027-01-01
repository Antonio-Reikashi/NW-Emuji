#pragma once
#include <string>

namespace metal_compile {
inline void CompactIndentation(std::string& text) {
  if (text.find("\\\n") != std::string::npos ||
      text.find("\\\r") != std::string::npos ||
      text.find("R\"") != std::string::npos) {
    return;
  }
  size_t dst = 0;
  bool leading = true;
  for (char c : text) {
    if (leading && (c == ' ' || c == '\t')) continue;
    text[dst++] = c;
    leading = c == '\n';
  }
  text.resize(dst);
}
}
