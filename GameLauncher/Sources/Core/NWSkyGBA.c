#include "NWGB.h"
#include "NWSkyGBA.h"
#include <stddef.h>
#include <errno.h>
#include <zlib.h>
#include <math.h>
#include <time.h>
#include "../../Vendor/SkyEmu/src/sb_types.h"
#include "../../Vendor/SkyEmu/src/shared.h"
#include "../../Vendor/SkyEmu/src/gb.h"
#include "../../Vendor/SkyEmu/src/gba.h"

bool se_load_bios_file(const char *name,const char *base,const char *file,uint8_t *data,size_t size) {
    (void)name;(void)base;(void)file;(void)data;(void)size;return false;
}
struct NWSkyGBA {
    sb_emu_state_t emu;
    gba_t gba;
    gba_scratch_t scratch;
    uint32_t rom_crc;
};
static void NWDropPackSuffix(char *path) {
    size_t n=strlen(path);
    if(n>4 && path[n-4]=='.' && (path[n-3]|32)=='z' && (path[n-2]|32)=='i' && (path[n-1]|32)=='p')path[n-4]=0;
}
NWSkyGBA *NWSkyGBACreate(const char *rom) {
    NWSkyGBA *s=calloc(1,sizeof(*s));
    if(!s)return NULL;
    uint8_t *memory;size_t memory_size;long length;
    if(NWTakeMemoryROM(rom,&memory,&memory_size,false)) {
        length=(long)memory_size;
        if(length<192 || length>32*1024*1024){free(s);return NULL;}
        s->emu.rom_data=calloc(1,(size_t)length+4);
        if(!s->emu.rom_data){free(s);return NULL;}
        memcpy(s->emu.rom_data,memory,(size_t)length);
    } else {
    FILE *f=fopen(rom,"rb");
    if(!f){free(s);return NULL;}
    if(fseek(f,0,SEEK_END)){fclose(f);free(s);return NULL;}
    length=ftell(f);rewind(f);
    if(length<192 || length>32*1024*1024){fclose(f);free(s);return NULL;}
    s->emu.rom_data=calloc(1,(size_t)length+4);
    if(!s->emu.rom_data){fclose(f);free(s);return NULL;}
    size_t read=fread(s->emu.rom_data,1,(size_t)length,f);fclose(f);
    if(read!=(size_t)length){NWSkyGBADestroy(s);return NULL;}
    }
    s->emu.rom_size=(size_t)length;s->emu.system=SYSTEM_GBA;
    s->emu.run_mode=SB_MODE_RUN;s->emu.render_frame=true;s->emu.master_volume=1;
    snprintf(s->emu.rom_path,sizeof(s->emu.rom_path),"%s",rom);
    NWDropPackSuffix(s->emu.rom_path);
    s->rom_crc=(uint32_t)crc32(0,s->emu.rom_data,(uInt)length);
    if(!gba_load_rom(&s->emu,&s->gba,&s->scratch)){NWSkyGBADestroy(s);return NULL;}
    gba_io_store32(&s->gba,GBA_DMA3CNT_L,0);
    return s;
}
void NWSkyGBADestroy(NWSkyGBA *s) {
    if(!s)return;
    gba_unload(&s->gba,&s->scratch);
    free(s->emu.rom_data);free(s);
}
void NWSkyGBAFrame(NWSkyGBA *s) {
#if NW_COLLECTION_PS1
    nw_gba_sqrt_fix=true;
#endif
    gba_tick(&s->emu,&s->gba,&s->scratch);s->emu.frame++;
#if NW_COLLECTION_PS1
    nw_gba_sqrt_fix=false;
#endif
    for(size_t i=3;i<sizeof(s->scratch.framebuffer);i+=4)s->scratch.framebuffer[i]=255;
}
const uint32_t *NWSkyGBAPixels(NWSkyGBA *s){return (const uint32_t *)s->scratch.framebuffer;}
void NWSkyGBAKeys(NWSkyGBA *s,uint16_t keys) {
    const unsigned map[10]={SE_KEY_RIGHT,SE_KEY_LEFT,SE_KEY_UP,SE_KEY_DOWN,SE_KEY_A,SE_KEY_B,SE_KEY_SELECT,SE_KEY_START,SE_KEY_L,SE_KEY_R};
    for(unsigned i=0;i<10;i++)s->emu.joy.inputs[map[i]]=(keys>>i)&1;
}
void NWSkyGBAAudio(NWSkyGBA *s,NWSkyAudioSink sink,void *context) {
    sb_ring_buffer_t *b=&s->emu.audio_ring_buff;
    while(sb_ring_buffer_size(b)>=2) {
        int16_t l=b->data[b->read_ptr++ % SB_AUDIO_RING_BUFFER_SIZE];
        int16_t r=b->data[b->read_ptr++ % SB_AUDIO_RING_BUFFER_SIZE];
        sink(context,l,r);
    }
}
static size_t battery_size(NWSkyGBA *s) {
    switch(s->gba.cart.backup_type) {
        case GBA_BACKUP_SRAM:return 32768;
        case GBA_BACKUP_FLASH_64K:return 65536;
        case GBA_BACKUP_FLASH_128K:return 131072;
        case GBA_BACKUP_EEPROM_512B:return 512;
        case GBA_BACKUP_EEPROM:case GBA_BACKUP_EEPROM_8KB:return 8192;
        default:return 0;
    }
}
int NWSkyGBABatteryLoad(NWSkyGBA *s,const char *path) {
    FILE *f=fopen(path,"rb");if(!f)return -1;
    if(fseek(f,0,SEEK_END)){fclose(f);return -1;}
    long size=ftell(f);rewind(f);
    if(size!=512&&size!=8192&&size!=32768&&size!=65536&&size!=131072){fclose(f);return -1;}
    size_t count=fread(s->gba.mem.cart_backup,1,(size_t)size,f);
    fclose(f);return count==(size_t)size?0:-1;
}
int NWSkyGBABatterySave(NWSkyGBA *s,const char *path) {
    size_t size=battery_size(s);if(!size)return 0;
    FILE *f=fopen(path,"wb");if(!f)return -1;
    bool ok=fwrite(s->gba.mem.cart_backup,1,size,f)==size;
    if(fclose(f))ok=false;return ok?0:-1;
}
typedef struct {
    char magic[8];uint32_t version,bytes,rom_crc,payload_crc;
    char core_revision[41];
} NWGBAStateHeader;
static void clear_host_pointers(gba_t *gba) {
    gba->mem.bios=NULL;gba->mem.cart_rom=NULL;gba->framebuffer=NULL;
    gba->cpu.user_data=NULL;gba->cpu.log_cmp_file=NULL;
    gba->cpu.read32=NULL;gba->cpu.read16=NULL;gba->cpu.read32_seq=NULL;gba->cpu.read16_seq=NULL;gba->cpu.read8=NULL;
    gba->cpu.write32=NULL;gba->cpu.write16=NULL;gba->cpu.write8=NULL;
    gba->cpu.coprocessor_read=NULL;gba->cpu.coprocessor_write=NULL;gba->cpu.trigger_breakpoint=NULL;
}
int NWSkyGBAStateSave(NWSkyGBA *s,const char *path) {
    gba_t *copy=malloc(sizeof(*copy));if(!copy)return -1;
    memcpy(copy,&s->gba,sizeof(*copy));clear_host_pointers(copy);
    NWGBAStateHeader header={.magic="NWGBA01",.version=1,.bytes=sizeof(*copy),.rom_crc=s->rom_crc,
        .payload_crc=(uint32_t)crc32(0,(const Bytef *)copy,sizeof(*copy)),
        .core_revision="f4d3238bf42da483ed1b7cc35649398b2110e4b4"};
    FILE *f=fopen(path,"wb");if(!f){free(copy);return -1;}
    bool ok=fwrite(&header,1,sizeof(header),f)==sizeof(header)&&fwrite(copy,1,sizeof(*copy),f)==sizeof(*copy);
    if(fclose(f))ok=false;free(copy);return ok?0:-1;
}
static uint32_t crc_rest(FILE *f,size_t *count) {
    uint8_t buffer[65536];uLong crc=0;size_t n;*count=0;
    while((n=fread(buffer,1,sizeof(buffer),f))){crc=crc32(crc,buffer,(uInt)n);*count+=n;}
    return (uint32_t)crc;
}
int NWSkyGBAStateCheck(NWSkyGBA *s,const char *path) {
    FILE *f=fopen(path,"rb");if(!f)return NWGB_STATE_MISSING;
    NWGBAStateHeader header={0};int result=NWGB_STATE_DAMAGED;size_t count;
    if(fread(&header,1,sizeof(header),f)==sizeof(header)&&!memcmp(header.magic,"NWGBA01",8)) {
        if(header.version!=1||header.bytes!=sizeof(gba_t)||memcmp(header.core_revision,"f4d3238bf42da483ed1b7cc35649398b2110e4b4",41))result=NWGB_STATE_OTHER_VERSION;
        else if(header.rom_crc!=s->rom_crc)result=NWGB_STATE_OTHER_GAME;
        else if(crc_rest(f,&count)==header.payload_crc&&count==sizeof(gba_t))result=NWGB_STATE_OK;
    }
    fclose(f);return result;
}
int NWSkyGBAStateLoad(NWSkyGBA *s,const char *path) {
    FILE *f=fopen(path,"rb");if(!f)return -1;
    NWGBAStateHeader header={0};
    bool ok=fread(&header,1,sizeof(header),f)==sizeof(header)&&!memcmp(header.magic,"NWGBA01",8)&&
        header.version==1&&header.bytes==sizeof(gba_t)&&header.rom_crc==s->rom_crc&&
        !memcmp(header.core_revision,"f4d3238bf42da483ed1b7cc35649398b2110e4b4",41);
    gba_t *copy=ok?malloc(sizeof(*copy)):NULL;
    if(!copy){fclose(f);return -1;}
    ok=fread(copy,1,sizeof(*copy),f)==sizeof(*copy)&&fgetc(f)==EOF&&
        (uint32_t)crc32(0,(const Bytef *)copy,sizeof(*copy))==header.payload_crc;
    fclose(f);
    if(ok) {
        arm7_t callbacks=arm7_init(&s->gba);
        memcpy(&s->gba,copy,sizeof(*copy));
        gba_ptrs_init(&s->gba,&s->scratch,s->emu.rom_data);
        s->gba.cpu.coprocessor_read=callbacks.coprocessor_read;
        s->gba.cpu.coprocessor_write=callbacks.coprocessor_write;
        s->gba.cpu.trigger_breakpoint=gba_cpu_trigger_breakpoint;
        s->emu.audio_ring_buff.read_ptr=s->emu.audio_ring_buff.write_ptr=0;
    }
    free(copy);return ok?0:-1;
}

#include "NWSkyNDS.inc"
