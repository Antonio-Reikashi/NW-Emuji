#pragma once
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
typedef struct NWGB NWGB;
void NWSetMemoryROM(const char *path, uint8_t *data, size_t size);
void NWClearMemoryROM(void);
bool NWTakeMemoryROM(const char *path, uint8_t **data, size_t *size, bool take);
#if NW_COLLECTION_PS1
NWGB *NWGBCreatePS1(const char *layout, const char *bios);
int NWGBOpenTray(NWGB *);
int NWGBCloseTray(NWGB *, const char *layout);
bool NWGBTrayOpen(NWGB *);
#endif
#if NW_COMPUTERS
#include "NWComputerHost.h"
NWGB *NWGBCreateComputer(const NWComputerSetup *, int *error);
bool NWGBIsComputer(NWGB *);
void NWGBJoystick(NWGB *, unsigned port, uint32_t mask);
void NWGBMouse(NWGB *, int dx, int dy, uint32_t buttons);
int NWGBInsert(NWGB *, unsigned drive, const char *path);
bool NWGBBusy(NWGB *);
double NWGBAspect(NWGB *);
void NWGBReset(NWGB *, bool cold);
#endif
NWGB *NWGBCreate(const char *rom, const char *boot, bool color);
NWGB *NWGBCreateGBA(const char *rom);
NWGB *NWGBCreateSNES(const char *rom,const char *boards);
NWGB *NWGBCreateClassic(const char *rom,int system);
NWGB *NWGBCreateRetro(const char *,int,const char *);
void NWGBSetResolution(unsigned scale);
unsigned NWGBResolution(void);
void NWGBTouch(NWGB *,float,float,bool);
void NWGBNDSLayout(NWGB *,bool,bool);
void NWGBKeyboard(NWGB *,const char *,bool);
double NWGBFrameRate(NWGB *);
unsigned NWGBWidth(NWGB *);
unsigned NWGBHeight(NWGB *);
void NWGBDestroy(NWGB *);
void NWGBFrame(NWGB *);
void NWGBFrameDraw(NWGB *, bool draw);
const uint32_t *NWGBPixels(NWGB *);
void NWGBKeys(NWGB *, uint16_t);
void NWGBAnalog(NWGB *, int16_t, int16_t);
void NWGBSticks(NWGB *, int16_t, int16_t, int16_t, int16_t);
int NWGBSetAnalogMode(NWGB *, bool);
bool NWGBAnalogMode(NWGB *);
int NWGBBatteryLoad(NWGB *, const char *);
int NWGBBatterySave(NWGB *, const char *);
int NWGBStateLoad(NWGB *, const char *);
enum { NWGB_STATE_OK = 0, NWGB_STATE_MISSING = 1, NWGB_STATE_DAMAGED = 2, NWGB_STATE_OTHER_GAME = 3, NWGB_STATE_OTHER_VERSION = 4 };
int NWGBStateCheck(NWGB *, const char *);
int NWGBStateSave(NWGB *, const char *);
uint64_t NWGBFrameCount(NWGB *);
void NWGBAudioRead(NWGB *, float *left, float *right, uint32_t count);
void NWGBAudioMute(NWGB *, bool);
void NWGBAudioDrop(NWGB *session);
