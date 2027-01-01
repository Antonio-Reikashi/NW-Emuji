// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct NWAresPS1 NWAresPS1;
NWAresPS1 *NWPS1Create(const char *disc, const char *bios);
void NWPS1Destroy(NWAresPS1 *session);
void NWPS1Frame(NWAresPS1 *session, void (*sample)(void *, int16_t, int16_t), void *context);
void NWPS1Keys(NWAresPS1 *session, uint16_t keys);
void NWPS1Sticks(NWAresPS1 *session, int right, int16_t x, int16_t y);
int NWPS1SetAnalog(NWAresPS1 *session, int analog);
int NWPS1Analog(NWAresPS1 *session);
unsigned NWPS1Width(NWAresPS1 *session);
unsigned NWPS1Height(NWAresPS1 *session);
double NWPS1Rate(NWAresPS1 *session);
const uint32_t *NWPS1Pixels(NWAresPS1 *session);
int NWPS1Save(NWAresPS1 *session, const char *path, int state);
int NWPS1Load(NWAresPS1 *session, const char *path, int state);
int NWPS1OpenTray(NWAresPS1 *session);
int NWPS1CloseTray(NWAresPS1 *session, const char *layout);
int NWPS1TrayOpen(NWAresPS1 *session);
#ifdef __cplusplus
}
#endif
