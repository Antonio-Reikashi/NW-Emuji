#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct NWAresClassic NWAresClassic;
int NWClassicValidate(const uint8_t *,size_t,int system);
NWAresClassic *NWClassicCreate(const char *rom,int system);
const char *NWClassicLastError(void);
NWAresClassic *NWClassicCreateWithFirmware(const char *,int,const char *);
int NWClassicInputValue(NWAresClassic *,const char *);
void NWClassicKeyboard(NWAresClassic *,const char *,bool);
void NWClassicDestroy(NWAresClassic *);
void NWClassicFrame(NWAresClassic *);
void NWClassicKeys(NWAresClassic *,uint16_t);
void NWClassicAnalog(NWAresClassic *,int16_t,int16_t);
uint64_t NWClassicVideoCount(NWAresClassic *);
unsigned NWClassicWidth(NWAresClassic *);
unsigned NWClassicHeight(NWAresClassic *);
double NWClassicFrameRate(NWAresClassic *);
const uint32_t *NWClassicPixels(NWAresClassic *);
void NWClassicAudio(NWAresClassic *,void (*)(void *,int16_t,int16_t),void *);
int NWClassicBatteryLoad(NWAresClassic *,const char *);
int NWClassicBatterySave(NWAresClassic *,const char *);
int NWClassicStateLoad(NWAresClassic *,const char *);
int NWClassicSystem(NWAresClassic *);
int NWClassicStateCheck(NWAresClassic *,const char *);
int NWClassicStateSave(NWAresClassic *,const char *);
#ifdef __cplusplus
}
#endif
