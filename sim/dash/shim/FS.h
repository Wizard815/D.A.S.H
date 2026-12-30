// Files on a folder of this computer (the pretend microSD card).
#pragma once
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <memory>

#include "Arduino.h"

#define FILE_READ "r"
#define FILE_WRITE "w"
#define FILE_APPEND "a"

namespace fs {

enum SeekMode { SeekSet = 0, SeekCur = 1, SeekEnd = 2 };

class File : public Stream {
  struct H {
    FILE* f = nullptr;
    DIR* d = nullptr;
    std::string path, host, name;
    ~H() {
      if (f) fclose(f);
      if (d) closedir(d);
    }
  };
  std::shared_ptr<H> h;

 public:
  File() {}
  static File open(const std::string& host, const std::string& path, const char* mode);
  explicit operator bool() const { return h && (h->f || h->d); }
  size_t write(uint8_t c) override { return write(&c, 1); }
  size_t write(const uint8_t* b, size_t n) override { return h && h->f ? fwrite(b, 1, n, h->f) : 0; }
  using Print::write;
  int available() override { return h && h->f ? (int)(size() - position()) : 0; }
  int read() override {
    if (!h || !h->f) return -1;
    int c = fgetc(h->f);
    return c == EOF ? -1 : c;
  }
  size_t read(uint8_t* b, size_t n) { return h && h->f ? fread(b, 1, n, h->f) : 0; }
  int peek() override {
    int c = read();
    if (c >= 0) ungetc(c, h->f);
    return c;
  }
  void flush() override { if (h && h->f) fflush(h->f); }
  size_t size() const {
    struct stat st;
    if (!h) return 0;
    if (h->f) fflush(h->f);
    return stat(h->host.c_str(), &st) ? 0 : st.st_size;
  }
  size_t position() const { return h && h->f ? ftell(h->f) : 0; }
  bool seek(uint32_t p, SeekMode m = SeekSet) { return h && h->f && fseek(h->f, p, m) == 0; }
  void close() { h.reset(); }
  bool isDirectory() const { return h && h->d; }
  const char* name() const { return h ? h->name.c_str() : ""; }
  const char* path() const { return h ? h->path.c_str() : ""; }
  time_t getLastWrite() {
    struct stat st;
    return h && !stat(h->host.c_str(), &st) ? st.st_mtime : 0;
  }
  File openNextFile(const char* mode = "r") {
    if (!h || !h->d) return File();
    while (dirent* e = readdir(h->d)) {
      if (e->d_name[0] == '.') continue;
      std::string p = h->path == "/" ? "/" : h->path + "/";
      return open(h->host + "/" + e->d_name, p + e->d_name, mode);
    }
    return File();
  }
  void rewindDirectory() { if (h && h->d) rewinddir(h->d); }
};

class FS {
 public:
  File open(const char* path, const char* mode = "r", bool = false) { return File::open(host(path), path, mode); }
  File open(const String& path, const char* mode = "r") { return open(path.c_str(), mode); }
  bool exists(const char* p) { struct stat st; return stat(host(p).c_str(), &st) == 0; }
  bool exists(const String& p) { return exists(p.c_str()); }
  bool remove(const char* p) { return ::unlink(host(p).c_str()) == 0; }
  bool remove(const String& p) { return remove(p.c_str()); }
  bool rename(const char* a, const char* b) { return ::rename(host(a).c_str(), host(b).c_str()) == 0; }
  bool mkdir(const char* p) { return ::mkdir(host(p).c_str(), 0755) == 0; }
  bool rmdir(const char* p) { return ::rmdir(host(p).c_str()) == 0; }

 protected:
  // Never outside the card's folder.
  static std::string host(const char* p) {
    std::string s = p ? p : "/";
    if (s.find("..") != std::string::npos) s = "/__refused__";
    const char* root = getenv("DASH_SIM_SD");
    return std::string(root ? root : "/nonexistent") + (s.empty() || s[0] != '/' ? "/" : "") + s;
  }
};

inline File File::open(const std::string& host, const std::string& path, const char* mode) {
  File out;
  auto h = std::make_shared<H>();
  h->path = path;
  h->host = host;
  size_t cut = path.find_last_of('/');
  h->name = cut == std::string::npos ? path : path.substr(cut + 1);
  struct stat st;
  if (!stat(host.c_str(), &st) && S_ISDIR(st.st_mode)) h->d = opendir(host.c_str());
  else h->f = fopen(host.c_str(), mode[0] == 'w' ? "w+b" : mode[0] == 'a' ? "a+b" : "rb");
  if (h->f || h->d) out.h = h;
  return out;
}

}  // namespace fs
using fs::File;
using fs::SeekCur;
using fs::SeekEnd;
using fs::SeekSet;
