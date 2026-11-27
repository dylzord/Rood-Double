#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Launcher preferences live outside copied game/module state.
void Field_SetConvenienceOptions(int save_anywhere, int workshop_anywhere);
int Field_CanSaveAtLocation(int save_point, int saving_disabled);
int Field_WorkshopForLocation(int workshop);

#ifdef __cplusplus
}
#endif
