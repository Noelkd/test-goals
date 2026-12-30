// The rules and texts of the game. In an APK they are not files that can be opened, so they are copied out of it first.
#include "mobile/mobile.h"

#ifdef __ANDROID__
#include <android/asset_manager.h>
#include <android/log.h>
#include <android_native_app_glue.h>
#include <dlfcn.h>
#include <signal.h>
#include <unistd.h>
#include <unwind.h>

#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <sstream>

#include "core/util.h"

extern "C" struct android_app* GetAndroidApp(void);  // raylib's

namespace mobile {
namespace {
bool readAsset(AAssetManager* from, const std::string& name, std::string& out) {
  AAsset* a = AAssetManager_open(from, name.c_str(), AASSET_MODE_BUFFER);
  if (!a) return false;
  const off_t size = AAsset_getLength(a);
  out.resize((size_t)size);
  const bool ok = size == 0 || AAsset_read(a, out.data(), (size_t)size) == size;
  AAsset_close(a);
  return ok;
}

// Where a crash happened, as offsets that llvm-addr2line turns into lines (android/README.md). The system's own handler
// goes on from here.
struct sigaction before[NSIG];

void crashed(int sig, siginfo_t* info, void* context) {
  char s[256];
  auto put = [&](int n) { if (n > 0) (void)!write(STDERR_FILENO, s, std::min((size_t)n, sizeof s - 1)); };
  put(std::snprintf(s, sizeof s, "signal %d, code %d, address %p\n", sig, info->si_code, info->si_addr));
  _Unwind_Backtrace(
      [](_Unwind_Context* c, void*) {
        const uintptr_t at = _Unwind_GetIP(c);
        Dl_info lib;
        char line[256];
        if (at && dladdr((void*)at, &lib) && lib.dli_fname) {
          const int n = std::snprintf(line, sizeof line, "  %#zx %s\n", (size_t)(at - (uintptr_t)lib.dli_fbase), lib.dli_fname);
          if (n > 0) (void)!write(STDERR_FILENO, line, std::min((size_t)n, sizeof line - 1));
        }
        return _URC_NO_REASON;
      },
      nullptr);
  sigaction(sig, &before[sig], nullptr);
  if (before[sig].sa_flags & SA_SIGINFO && before[sig].sa_sigaction) before[sig].sa_sigaction(sig, info, context);
}
}  // namespace

void startLog() {
  const std::string to = util::pathJoin(GetAndroidApp()->activity->internalDataPath, "log.txt");
  if (!std::freopen(to.c_str(), "w", stderr)) return;
  std::setvbuf(stderr, nullptr, _IOLBF, 0);
  if (fileno(stderr) != STDERR_FILENO) dup2(fileno(stderr), STDERR_FILENO);
  SetTraceLogCallback([](int level, const char* text, va_list args) {
    std::fprintf(stderr, "[%d] ", level);
    std::vfprintf(stderr, text, args);
    std::fputc('\n', stderr);
  });
  struct sigaction a = {};
  a.sa_sigaction = crashed;
  a.sa_flags = SA_SIGINFO | SA_ONSTACK;
  for (int sig : {SIGSEGV, SIGABRT, SIGBUS, SIGFPE, SIGILL}) sigaction(sig, &a, &before[sig]);
}

std::string unpackAssets() {
  ANativeActivity* act = GetAndroidApp()->activity;
  const std::string to = util::pathJoin(act->internalDataPath, "assets");
  std::string list, data;
  if (!readAsset(act->assetManager, "files.txt", list)) return {};  // written by android/app/build.gradle
  std::istringstream names(list);
  for (std::string name; std::getline(names, name);) {
    if (name.empty()) continue;
    if (readAsset(act->assetManager, "game/" + name, data) && util::writeTextFile(util::pathJoin(to, name), data)) continue;
    __android_log_print(ANDROID_LOG_ERROR, "goalisland", "cannot unpack %s", name.c_str());
    return {};
  }
  return to;
}
}  // namespace mobile

#else
namespace mobile {
void startLog() {}
std::string unpackAssets() { return {}; }  // found as on any computer
}  // namespace mobile
#endif
