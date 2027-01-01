#pragma once
#include <cstdarg>
#include <cstdint>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace util {

std::string trim(std::string_view s);
std::string lower(std::string_view s);
std::vector<std::string> split(std::string_view s, char sep);
std::string join(const std::vector<std::string>& v, std::string_view sep);
bool startsWith(std::string_view s, std::string_view p);
std::string fmt(const char* f, ...);
std::string formatSi(double v);
std::string price(double coins);  // "12"; below one coin "0.25", so that nothing cheap looks free

bool fileExists(const std::string& path);
bool dirExists(const std::string& path);
constexpr int64_t kNoMTime = INT64_MIN;  // no such file. Real times can be negative: on Linux the epoch is in 2174
int64_t fileMTime(const std::string& path);  // milliseconds, or kNoMTime
bool readTextFile(const std::string& path, std::string& out);
bool writeTextFile(const std::string& path, const std::string& data);
std::vector<std::string> listDir(const std::string& dir, const std::string& ext);  // sorted names, optional extension filter
std::string pathJoin(const std::string& a, const std::string& b);
std::string dirName(const std::string& p);
std::string exeDir();
// Walk upward from the executable / cwd looking for a directory containing assets/jobs.
std::string findAssetsDir(const std::string& explicitDir = {});
double nowSeconds();

// Thread-safe log ring buffer shared by sim + UI.
struct LogEntry {
  double t;
  int level;  // 0 info, 1 warn, 2 error
  std::string msg;
};
class Log {
 public:
  void add(int level, std::string msg);
  void info(const std::string& m) { add(0, m); }
  void warn(const std::string& m) { add(1, m); }
  void error(const std::string& m) { add(2, m); }
  std::vector<LogEntry> snapshot() const;

 private:
  mutable std::mutex mu_;
  std::vector<LogEntry> entries_;
  static constexpr size_t kMax = 400;
};

}  // namespace util
