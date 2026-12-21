#pragma once
#include <stdint.h>
typedef struct NWSkyGBA NWSkyGBA;
NWSkyGBA *NWSkyGBACreate(const char *);
void NWSkyGBADestroy(NWSkyGBA *);
void NWSkyGBAFrame(NWSkyGBA *);
const uint32_t *NWSkyGBAPixels(NWSkyGBA *);
void NWSkyGBAKeys(NWSkyGBA *,uint16_t);
int NWSkyGBABatteryLoad(NWSkyGBA *,const char *);
int NWSkyGBABatterySave(NWSkyGBA *,const char *);
int NWSkyGBAStateLoad(NWSkyGBA *,const char *);
int NWSkyGBAStateCheck(NWSkyGBA *,const char *);
int NWSkyGBAStateSave(NWSkyGBA *,const char *);
typedef void (*NWSkyAudioSink)(void *,int16_t,int16_t);
void NWSkyGBAAudio(NWSkyGBA *,NWSkyAudioSink,void *);
