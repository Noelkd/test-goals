#include "core/util.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;

namespace util {

std::string trim(std::string_view s) {
  size_t a = 0, b = s.size();
  while (a < b && std::isspace((unsigned char)s[a])) ++a;
  while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
  return std::string(s.substr(a, b - a));
}

std::string lower(std::string_view s) {
  std::string r(s);
  for (auto& c : r) c = (char)std::tolower((unsigned char)c);
  return r;
}

std::vector<std::string> split(std::string_view s, char sep) {
  std::vector<std::string> out;
  size_t start = 0;
  for (size_t i = 0; i <= s.size(); ++i) {
    if (i == s.size() || s[i] == sep) {
      out.emplace_back(s.substr(start, i - start));
      start = i + 1;
    }
  }
  return out;
}

std::string join(const std::vector<std::string>& v, std::string_view sep) {
  std::string out;
  for (size_t i = 0; i < v.size(); ++i) {
    if (i) out += sep;
    out += v[i];
  }
  return out;
}

bool startsWith(std::string_view s, std::string_view p) { return s.size() >= p.size() && s.substr(0, p.size()) == p; }

std::string fmt(const char* f, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, f);
  vsnprintf(buf, sizeof(buf), f, ap);
  va_end(ap);
  return std::string(buf);
}

std::string price(double coins) { return fmt(coins > 0.0 && coins < 0.995 ? "%.2f" : "%.0f", coins > 0.0 ? std::max(coins, 0.01) : coins); }

std::string formatSi(double v) {
  if (v >= 1e9) return fmt("%.2fG", v / 1e9);
  if (v >= 1e6) return fmt("%.2fM", v / 1e6);
  if (v >= 1e3) return fmt("%.1fk", v / 1e3);
  return fmt("%.0f", v);
}

bool fileExists(const std::string& path) {
  std::error_code ec;
  return fs::is_regular_file(fs::path(path), ec);
}
bool dirExists(const std::string& path) {
  std::error_code ec;
  return fs::is_directory(fs::path(path), ec);
}
int64_t fileMTime(const std::string& path) {
  std::error_code ec;
  auto t = fs::last_write_time(fs::path(path), ec);
  if (ec) return kNoMTime;
  return (int64_t)std::chrono::duration_cast<std::chrono::milliseconds>(t.time_since_epoch()).count();
}
bool readTextFile(const std::string& path, std::string& out) {
  std::ifstream f(fs::path(path), std::ios::binary);
  if (!f) return false;
  std::ostringstream ss;
  ss << f.rdbuf();
  out = ss.str();
  return true;
}
bool writeTextFile(const std::string& path, const std::string& data) {
  std::error_code ec;
  fs::create_directories(fs::path(path).parent_path(), ec);
  std::ofstream f(fs::path(path), std::ios::binary | std::ios::trunc);
  if (!f) return false;
  f.write(data.data(), (std::streamsize)data.size());
  return (bool)f;
}
std::vector<std::string> listDir(const std::string& dir, const std::string& ext) {
  std::vector<std::string> out;
  std::error_code ec;
  for (auto& e : fs::directory_iterator(fs::path(dir), ec)) {
    if (!e.is_regular_file()) continue;
    std::string p = e.path().string();
    if (!ext.empty() && !(p.size() >= ext.size() && p.compare(p.size() - ext.size(), ext.size(), ext) == 0)) continue;
    out.push_back(p);
  }
  std::sort(out.begin(), out.end());
  return out;
}
std::string pathJoin(const std::string& a, const std::string& b) {
  if (a.empty()) return b;
  if (b.empty()) return a;
  char last = a.back();
  if (last == '/' || last == '\\') return a + b;
  return a + "/" + b;
}
std::string dirName(const std::string& p) { return fs::path(p).parent_path().string(); }

std::string exeDir() {
  std::error_code ec;
#ifdef _WIN32
  std::wstring name(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = GetModuleFileNameW(nullptr, name.data(), (DWORD)name.size());
    if (n > 0 && n < name.size()) {
      name.resize(n);
      try {
        return fs::path(name).parent_path().string();
      } catch (const std::exception&) {  // letters that the code page of this Windows does not have
        break;
      }
    }
    if (n == 0 || name.size() > 32768) break;
    name.resize(name.size() * 2);  // a longer path than fits
  }
#else
  auto p = fs::read_symlink("/proc/self/exe", ec);
  if (!ec) return p.parent_path().string();
#endif
  return fs::current_path(ec).string();
}

std::string findAssetsDir(const std::string& explicitDir) {
  std::vector<std::string> candidates;
  if (!explicitDir.empty()) candidates.push_back(explicitDir);
  if (const char* env = std::getenv("TEST_GOALS_ASSETS")) candidates.push_back(env);
  std::error_code ec;
  std::string cwd = fs::current_path(ec).string();
  std::string exe = exeDir();
  candidates.push_back(cwd);
  for (std::string d = exe; !d.empty(); d = fs::path(d).parent_path().string()) {
    candidates.push_back(d);
    candidates.push_back(pathJoin(d, ".."));
    candidates.push_back(pathJoin(d, "../.."));
    if (fs::path(d).parent_path() == fs::path(d)) break;
  }
  for (auto& c : candidates) {
    if (dirExists(pathJoin(c, "assets/jobs"))) return pathJoin(c, "assets");
    if (dirExists(pathJoin(c, "jobs")) && dirExists(pathJoin(c, "agents"))) return c;
  }
  return {};
}

double nowSeconds() {
  using namespace std::chrono;
  return duration_cast<duration<double>>(steady_clock::now().time_since_epoch()).count();
}

void Log::add(int level, std::string msg) {
  std::lock_guard<std::mutex> lk(mu_);
  entries_.push_back({nowSeconds(), level, std::move(msg)});
  if (entries_.size() > kMax) entries_.erase(entries_.begin(), entries_.begin() + (entries_.size() - kMax));
}
std::vector<LogEntry> Log::snapshot() const {
  std::lock_guard<std::mutex> lk(mu_);
  return entries_;
}

}  // namespace util
