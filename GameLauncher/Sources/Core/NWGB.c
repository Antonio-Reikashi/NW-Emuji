#include "NWGB.h"
#include "gb.h"
#include "NWSkyGBA.h"
#include "NWAresSNES.h"
#include "NWAresClassic.h"
#include "NWSkyNDS.h"
#if NW_COLLECTION_PS1
#include "NWAresPS1.h"
#endif
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>

#define AUDIO_CAPACITY 16384u
static char *nwMemoryPath;
static uint8_t *nwMemoryData;
static size_t nwMemorySize;
void NWSetMemoryROM(const char *path, uint8_t *data, size_t size) {
    NWClearMemoryROM();
    nwMemoryPath = strdup(path);
    nwMemoryData = data;
    nwMemorySize = size;
}
void NWClearMemoryROM(void) {
    free(nwMemoryPath);
    free(nwMemoryData);
    nwMemoryPath = NULL;
    nwMemoryData = NULL;
    nwMemorySize = 0;
}
bool NWTakeMemoryROM(const char *path, uint8_t **data, size_t *size, bool take) {
    if (!nwMemoryPath || !nwMemoryData || strcmp(path, nwMemoryPath) != 0) return false;
    *data = nwMemoryData;
    *size = nwMemorySize;
    if (take) nwMemoryData = NULL;
    return true;
}
struct NWGB {
    GB_gameboy_t *gb;
    NWSkyGBA *gba;
    NWSkyNDS *nds;
    NWAresSNES *snes;
    NWAresClassic *classic;
#if NW_COLLECTION_PS1
    NWAresPS1 *ps1;
#endif
    uint32_t pixels[160 * 144];
    GB_sample_t samples[AUDIO_CAPACITY];
    _Atomic uint32_t write_position, read_position;
    atomic_bool drop;
    _Atomic bool muted;
    uint64_t frames;
};
static uint32_t rgb(GB_gameboy_t *gb, uint8_t r, uint8_t g, uint8_t b) {
    (void)gb;
    return 0xff000000u | (uint32_t)b << 16 | (uint32_t)g << 8 | r;
}
static void push_audio(void *context,int16_t left,int16_t right) {
    NWGB *s=context;
    uint32_t w = atomic_load_explicit(&s->write_position, memory_order_relaxed);
    uint32_t r = atomic_load_explicit(&s->read_position, memory_order_acquire);
    if (w - r >= AUDIO_CAPACITY) return;
    s->samples[w % AUDIO_CAPACITY] = (GB_sample_t){left,right};
    atomic_store_explicit(&s->write_position, w + 1, memory_order_release);
}
static void audio(GB_gameboy_t *gb, GB_sample_t *sample) {push_audio(GB_get_user_data(gb),sample->left,sample->right);}
NWGB *NWGBCreate(const char *rom, const char *boot, bool color) {
    NWGB *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    atomic_init(&s->write_position, 0);
    atomic_init(&s->read_position, 0);
    atomic_init(&s->muted, true);
    s->gb = GB_init(GB_alloc(), color ? GB_MODEL_CGB_E : GB_MODEL_DMG_B);
    if (!s->gb) { free(s); return NULL; }
    GB_set_user_data(s->gb, s);
    GB_set_border_mode(s->gb, GB_BORDER_NEVER);
    GB_set_rgb_encode_callback(s->gb, rgb);
    GB_set_pixels_output(s->gb, s->pixels);
    GB_set_sample_rate(s->gb, 48000);
    GB_apu_set_sample_callback(s->gb, audio);
    GB_set_turbo_mode(s->gb, true, true);
    uint8_t *memory; size_t memory_size;
    if (NWTakeMemoryROM(rom, &memory, &memory_size, false)) GB_load_rom_from_buffer(s->gb, memory, memory_size);
    else if (GB_load_rom(s->gb, rom)) { NWGBDestroy(s); return NULL; }
    if (GB_load_boot_rom(s->gb, boot)) {
        NWGBDestroy(s); return NULL;
    }
    return s;
}
NWGB *NWGBCreateGBA(const char *rom) {
    NWGB *s=calloc(1,sizeof(*s));if(!s)return NULL;
    atomic_init(&s->write_position,0);atomic_init(&s->read_position,0);atomic_init(&s->muted,true);
    s->gba=NWSkyGBACreate(rom);if(!s->gba){free(s);return NULL;}return s;
}
NWGB *NWGBCreateSNES(const char *rom,const char *boards) {
    NWGB *s=calloc(1,sizeof(*s));if(!s)return NULL;
    atomic_init(&s->write_position,0);atomic_init(&s->read_position,0);atomic_init(&s->muted,true);
    s->snes=NWSNESCreate(rom,boards);if(!s->snes){free(s);return NULL;}return s;
}
NWGB *NWGBCreateClassic(const char *rom,int system) {
    NWGB *s=calloc(1,sizeof(*s));if(!s)return NULL;
    atomic_init(&s->write_position,0);atomic_init(&s->read_position,0);atomic_init(&s->muted,true);
    s->classic=NWClassicCreate(rom,system);if(!s->classic){free(s);return NULL;}return s;
}
NWGB *NWGBCreateRetro(const char *rom,int system,const char *firmware) {
    NWGB *s=calloc(1,sizeof(*s));if(!s)return NULL;
    atomic_init(&s->write_position,0);atomic_init(&s->read_position,0);atomic_init(&s->muted,true);
    if(system==13)s->nds=NWSkyNDSCreate(rom);else s->classic=NWClassicCreateWithFirmware(rom,system,firmware);
    if(!s->nds&&!s->classic){free(s);return NULL;}return s;
}
#if NW_COLLECTION_PS1
NWGB *NWGBCreatePS1(const char *layout, const char *bios) {
    NWGB *s = calloc(1, sizeof(*s));
    if (!s) return NULL;
    atomic_init(&s->write_position, 0);
    atomic_init(&s->read_position, 0);
    atomic_init(&s->muted, true);
    s->ps1 = NWPS1Create(layout, bios);
    if (!s->ps1) { free(s); return NULL; }
    return s;
}
int NWGBOpenTray(NWGB *s) { return s->ps1 ? NWPS1OpenTray(s->ps1) : -1; }
int NWGBCloseTray(NWGB *s, const char *layout) { return s->ps1 ? NWPS1CloseTray(s->ps1, layout) : -1; }
bool NWGBTrayOpen(NWGB *s) { return s->ps1 && NWPS1TrayOpen(s->ps1) == 1; }
#endif
void NWGBTouch(NWGB *s,float x,float y,bool down){if(s->nds)NWSkyNDSTouch(s->nds,x,y,down);}
void NWGBNDSLayout(NWGB *s,bool horizontal,bool swapped){if(s->nds)NWSkyNDSLayout(s->nds,horizontal,swapped);}
void NWGBKeyboard(NWGB *s,const char *key,bool down){if(s->classic)NWClassicKeyboard(s->classic,key,down);}
double NWGBFrameRate(NWGB *s){
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Rate(s->ps1); }
#endif
return s->nds?33513982.0/560190.0:s->classic?NWClassicFrameRate(s->classic):s->snes?NWSNESFrameRate(s->snes):4194304.0/70224.0;}
unsigned NWGBWidth(NWGB *s){
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Width(s->ps1); }
#endif
return s->nds?NWSkyNDSWidth(s->nds):s->classic?NWClassicWidth(s->classic):s->snes?NWSNESWidth(s->snes):s->gba?240:160;}
unsigned NWGBHeight(NWGB *s){
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Height(s->ps1); }
#endif
return s->nds?NWSkyNDSHeight(s->nds):s->classic?NWClassicHeight(s->classic):s->snes?NWSNESHeight(s->snes):s->gba?160:144;}
void NWGBDestroy(NWGB *s) {
    if (!s) return;
#if NW_COLLECTION_PS1
    if (s->ps1) { NWPS1Destroy(s->ps1); }
#endif

    if (s->gb) GB_dealloc(s->gb);
    if (s->gba) NWSkyGBADestroy(s->gba);
    if (s->nds) NWSkyNDSDestroy(s->nds);
    if (s->snes) NWSNESDestroy(s->snes);
    if (s->classic) NWClassicDestroy(s->classic);
    free(s);
}
void NWGBFrame(NWGB *s) {
#if NW_COLLECTION_PS1
    if (s->ps1) { NWPS1Frame(s->ps1,push_audio,s); s->frames++; return; }
#endif
 if(s->nds){NWSkyNDSFrame(s->nds);NWSkyNDSAudio(s->nds,push_audio,s);}else if(s->classic){NWClassicFrame(s->classic);NWClassicAudio(s->classic,push_audio,s);}else if(s->snes){NWSNESFrame(s->snes);NWSNESAudio(s->snes,push_audio,s);}else if(s->gba){NWSkyGBAFrame(s->gba);NWSkyGBAAudio(s->gba,push_audio,s);}else{GB_run_frame(s->gb);} s->frames++; }
const uint32_t *NWGBPixels(NWGB *s) {
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Pixels(s->ps1); }
#endif
 return s->nds?NWSkyNDSPixels(s->nds):s->classic?NWClassicPixels(s->classic):s->snes?NWSNESPixels(s->snes):s->gba?NWSkyGBAPixels(s->gba):s->pixels; }
void NWGBKeys(NWGB *s, uint16_t keys) {
#if NW_COLLECTION_PS1
    if (s->ps1) { NWPS1Keys(s->ps1,keys); return; }
#endif
 if(s->nds)NWSkyNDSKeys(s->nds,keys);else if(s->classic)NWClassicKeys(s->classic,keys);else if(s->snes)NWSNESKeys(s->snes,keys);else if(s->gba)NWSkyGBAKeys(s->gba,keys);else GB_set_key_mask(s->gb,(uint8_t)keys); }
#if NW_COLLECTION_N64
void NWGBAnalog(NWGB *s, int16_t x, int16_t y) { if(s->classic)NWClassicAnalog(s->classic,x,y); }
#endif
int NWGBBatteryLoad(NWGB *s, const char *path) {
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Load(s->ps1,path,0); }
#endif
 return s->nds?NWSkyNDSBatteryLoad(s->nds,path):s->classic?NWClassicBatteryLoad(s->classic,path):s->snes?NWSNESBatteryLoad(s->snes,path):s->gba?NWSkyGBABatteryLoad(s->gba,path):GB_load_battery(s->gb, path); }
int NWGBBatterySave(NWGB *s, const char *path) {
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Save(s->ps1,path,0); }
#endif
 return s->nds?NWSkyNDSBatterySave(s->nds,path):s->classic?NWClassicBatterySave(s->classic,path):s->snes?NWSNESBatterySave(s->snes,path):s->gba?NWSkyGBABatterySave(s->gba,path):GB_save_battery(s->gb, path); }
int NWGBStateLoad(NWGB *s, const char *path) {
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Load(s->ps1,path,1); }
#endif
 return s->nds?NWSkyNDSStateLoad(s->nds,path):s->classic?NWClassicStateLoad(s->classic,path):s->snes?NWSNESStateLoad(s->snes,path):s->gba?NWSkyGBAStateLoad(s->gba,path):GB_load_state(s->gb, path); }
int NWGBStateSave(NWGB *s, const char *path) {
#if NW_COLLECTION_PS1
    if (s->ps1) { return NWPS1Save(s->ps1,path,1); }
#endif
 return s->nds?NWSkyNDSStateSave(s->nds,path):s->classic?NWClassicStateSave(s->classic,path):s->snes?NWSNESStateSave(s->snes,path):s->gba?NWSkyGBAStateSave(s->gba,path):GB_save_state(s->gb, path); }
static int check_ares(const char *path,const char *version) {
    uint8_t head[21];FILE *f=fopen(path,"rb");if(!f)return NWGB_STATE_MISSING;
    bool whole=fread(head,1,sizeof(head),f)==sizeof(head)&&!fseek(f,0,SEEK_END)&&ftell(f)>=550;fclose(f);
    if(!whole || memcmp(head,"BST1",4))return NWGB_STATE_DAMAGED;
    return strncmp((const char *)head+5,version,16) ? NWGB_STATE_OTHER_VERSION:NWGB_STATE_OK;
}
static int check_gb(GB_gameboy_t *gb,const char *path) {
    uint8_t mark[4]={0};FILE *f=fopen(path,"rb");if(!f)return NWGB_STATE_MISSING;
    fseek(f,0,SEEK_END);long size=ftell(f);
    if(size>=4&&!fseek(f,size-4,SEEK_SET))(void)!fread(mark,1,4,f);
    fclose(f);
    return memcmp(mark,"BESS",4)&&size<(long)GB_get_save_state_size_no_bess(gb) ? NWGB_STATE_DAMAGED:NWGB_STATE_OK;
}
int NWGBStateCheck(NWGB *s,const char *path) {
#if NW_COLLECTION_PS1
    if (s->ps1) { return check_ares(path,"v154"); }
#endif
    if(s->nds)return NWSkyNDSStateCheck(s->nds,path);
    if(s->gba)return NWSkyGBAStateCheck(s->gba,path);
    if(s->snes)return check_ares(path,"v147");
    if(s->classic) {
        int result=NWClassicStateCheck(s->classic,path);
        return result<100 ? result:check_ares(path,result==100 ? "v157":"v132");
    }
    return check_gb(s->gb,path);
}
uint64_t NWGBFrameCount(NWGB *s) { return s->frames; }
void NWGBAudioMute(NWGB *s, bool mute) { atomic_store(&s->muted, mute); }
void NWGBAudioDrop(NWGB *s) { atomic_store(&s->drop, true); }
void NWGBAudioRead(NWGB *s, float *left, float *right, uint32_t count) {
    uint32_t r = atomic_load_explicit(&s->read_position, memory_order_relaxed);
    uint32_t w = atomic_load_explicit(&s->write_position, memory_order_acquire);
    if (atomic_exchange(&s->drop, false)) { r = w; }
    if (atomic_load(&s->muted)) {
        memset(left, 0, count * sizeof(float)); memset(right, 0, count * sizeof(float));
        atomic_store_explicit(&s->read_position, w, memory_order_release);
        return;
    }
    for (uint32_t i = 0; i < count; i++) {
        if (r != w) {
            GB_sample_t sample = s->samples[r++ % AUDIO_CAPACITY];
            left[i] = sample.left / 32768.0f;
            right[i] = sample.right / 32768.0f;
        } else { left[i] = right[i] = 0; }
    }
    atomic_store_explicit(&s->read_position, r, memory_order_release);
}
