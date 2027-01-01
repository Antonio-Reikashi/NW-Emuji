#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct NWAresSNES NWAresSNES;
int NWSNESValidate(const uint8_t *,size_t);
NWAresSNES *NWSNESCreate(const char *rom,const char *boards);
void NWSNESDestroy(NWAresSNES *);
void NWSNESFrame(NWAresSNES *);
void NWSNESKeys(NWAresSNES *,uint16_t);
unsigned NWSNESWidth(NWAresSNES *);
unsigned NWSNESHeight(NWAresSNES *);
double NWSNESFrameRate(NWAresSNES *);
const uint32_t *NWSNESPixels(NWAresSNES *);
void NWSNESAudio(NWAresSNES *,void (*)(void *,int16_t,int16_t),void *);
int NWSNESBatteryLoad(NWAresSNES *,const char *);
int NWSNESBatterySave(NWAresSNES *,const char *);
int NWSNESStateLoad(NWAresSNES *,const char *);
int NWSNESStateSave(NWAresSNES *,const char *);
#ifdef __cplusplus
}
#endif
