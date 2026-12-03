#include "cfgline.h"

#include <string.h>

namespace dash {

namespace {
bool space(char c) { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

// Copies [b, e) trimmed into out; false if it doesn't fit.
bool copyTrim(const char* b, const char* e, char* out, size_t n) {
  while (b < e && space(*b)) b++;
  while (e > b && space(e[-1])) e--;
  size_t len = (size_t)(e - b);
  if (len >= n) return false;
  memcpy(out, b, len);
  out[len] = 0;
  return true;
}
}  // namespace

bool parseCfgLine(const char* line, char* key, size_t keyLen, char* val, size_t valLen) {
  if (!line) return false;
  while (space(*line)) line++;
  if (!*line || *line == '#') return false;
  const char* eq = strchr(line, '=');
  if (!eq) return false;
  if (!copyTrim(line, eq, key, keyLen) || !*key) return false;
  // Values keep a "#" (Wi-Fi passwords may have one); only whole-line comments.
  return copyTrim(eq + 1, eq + strlen(eq), val, valLen);
}

}  // namespace dash
