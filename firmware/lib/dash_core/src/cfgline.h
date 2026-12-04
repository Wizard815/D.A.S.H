// Device settings from a plain text file on the SD card (/dash.cfg), so a
// prebuilt firmware can join your Wi-Fi without rebuilding. One "key=value"
// per line; "#" starts a comment. Values set here win over secrets.h.
#pragma once
#include <stddef.h>

namespace dash {

// Splits one line into key and value, trimmed. False for blank lines,
// comments, lines without "=", and keys or values too long for the buffers.
bool parseCfgLine(const char* line, char* key, size_t keyLen, char* val, size_t valLen);

}  // namespace dash
