#pragma once
#ifdef ROOD_ANDROID
#include <stdio.h>
#include <sys/stat.h>
#define pc_mkdir(path) mkdir(path, 0700)
#define pc_replace_file(from, to) rename(from, to)
#else
#include <Windows.h>
#include <direct.h>
#include <stdio.h>
#define pc_mkdir(path) _mkdir(path)
static inline int pc_replace_file(const char* from, const char* to) {
  return MoveFileExA(from, to, MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) ? 0 : -1;
}
#endif
