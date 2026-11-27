#pragma once

#ifdef __cplusplus
extern "C" {
#endif

void Menu_QuitGameOption(char* strings[2], int* row_type);
// Same return convention as the original Options choice menus.
int Menu_UpdateQuitGameChoice(int init);

#ifdef __cplusplus
}
#endif
