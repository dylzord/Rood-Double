#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Exit through the host event loop, allowing normal game/device cleanup.
void Platform_RequestQuit(void);
int Platform_ConsumeQuitRequest(void);

#ifdef __cplusplus
}
#endif
