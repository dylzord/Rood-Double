#pragma once
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif
enum { RoodPanelDamageSerial = 36, RoodPanelCanChangeGear = 37,
       RoodPanelValues = 38, RoodPanelNameUnits = 25 };

typedef struct RoodPanelState {
  int values[RoodPanelValues];
  uint16_t targetName[RoodPanelNameUnits];
  uint16_t limbName[RoodPanelNameUnits];
} RoodPanelState;

void Rood_ReadStatusPanel(RoodPanelState* panel);
void Rood_DecodePanelName(uint16_t name[RoodPanelNameUnits], const char* encoded,
                          size_t length);
int Rood_HudMoved(void);
#ifdef __cplusplus
}
#endif
