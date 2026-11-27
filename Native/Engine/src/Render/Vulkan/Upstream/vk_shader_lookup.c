// Host adapter; shader overrides are owned by the renderer build.
#include "vk_shader_lookup.h"
const uint32_t* vk_shader_code(const char* name, const uint32_t* code, size_t* bytes) {
  (void)name; (void)bytes; return code;
}
const uint32_t* vk_shader_builtin(const char* name, size_t* bytes) {
  (void)name; *bytes = 0; return 0;
}
