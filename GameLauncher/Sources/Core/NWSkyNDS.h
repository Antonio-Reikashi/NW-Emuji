#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
typedef struct NWSkyNDS NWSkyNDS;
int NWNDSValidate(const uint8_t *,size_t);
NWSkyNDS *NWSkyNDSCreate(const char *);
void NWSkyNDSDestroy(NWSkyNDS *);
void NWSkyNDSFrame(NWSkyNDS *);
void NWSkyNDSKeys(NWSkyNDS *,uint16_t);
void NWSkyNDSTouch(NWSkyNDS *,float,float,bool);
void NWSkyNDSLayout(NWSkyNDS *,bool,bool);
unsigned NWSkyNDSWidth(NWSkyNDS *);
unsigned NWSkyNDSHeight(NWSkyNDS *);
const uint32_t *NWSkyNDSPixels(NWSkyNDS *);
void NWSkyNDSAudio(NWSkyNDS *,void (*)(void *,int16_t,int16_t),void *);
int NWSkyNDSBatteryLoad(NWSkyNDS *,const char *);
int NWSkyNDSBatterySave(NWSkyNDS *,const char *);
int NWSkyNDSStateLoad(NWSkyNDS *,const char *);
int NWSkyNDSStateCheck(NWSkyNDS *,const char *);
int NWSkyNDSStateSave(NWSkyNDS *,const char *);
