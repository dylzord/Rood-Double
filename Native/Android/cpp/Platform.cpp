#include <android/log.h>
#include <dlfcn.h>

#include "Platform/CrashHandler.hpp"

namespace VS::Platform {
void LogAddress(const void* address) {
  Dl_info info{};
  if (dladdr(address, &info))
    __android_log_print(ANDROID_LOG_ERROR, "RoodDouble", "%s: %p",
                        info.dli_fname, address);
}
void LogCallStack(const char* reason) {
  __android_log_write(ANDROID_LOG_ERROR, "RoodDouble", reason);
}
}  // namespace VS::Platform
extern "C" void Platform_LogCallStack(const char* reason) {
  VS::Platform::LogCallStack(reason);
}
extern "C" void Platform_WatchWrites(const void*, int) {}
