#include "NWSkyNDS.h"
#if NW_COLLECTION_PS1
#include <sys/mman.h>
#endif
#include "../../Vendor/SkyEmu/src/nds.h"
struct NWSkyNDS {
    sb_emu_state_t emu;nds_t nds;nds_scratch_t scratch;
    uint32_t pixels[256*384],rom_crc;
    uint32_t *fine;size_t fine_size;
    bool horizontal,swapped;
    bool rom_in_memory;
};
static uint32_t nwNDSRead32(const uint8_t *p){return p[0]|(uint32_t)p[1]<<8|(uint32_t)p[2]<<16|(uint32_t)p[3]<<24;}
int NWNDSValidate(const uint8_t *d,size_t n) {
    if(!d || n<1024 || n>512u*1024*1024)return -1;
    for(unsigned field=0x20;field<=0x30;field+=0x10) {
        uint32_t start=nwNDSRead32(d+field),size=nwNDSRead32(d+field+12),ram=nwNDSRead32(d+field+8);
        if(start<0x200 || size<4 || start>n || size>n-start || size>4*1024*1024)return -1;
        if(ram<0x02000000 || ram>=0x03810000 || size>0x03810000-ram)return -1;
    }
    if(d[0x12]>2)return -2;
    return 0;
}
static NWSkyNDS *NWSkyNDSStart(NWSkyNDS *s,const char *rom);
NWSkyNDS *NWSkyNDSCreate(const char *rom) {
    uint8_t *memory;size_t memory_size;
    if(NWTakeMemoryROM(rom,&memory,&memory_size,false)) {
        if(memory_size<1024 || memory_size>512u*1024*1024)return NULL;
        NWSkyNDS *s=calloc(1,sizeof(*s));if(!s)return NULL;
        NWTakeMemoryROM(rom,&memory,&memory_size,true);
        s->emu.rom_data=memory;s->emu.rom_size=memory_size;s->rom_in_memory=true;
        if(NWNDSValidate(s->emu.rom_data,memory_size)!=0){NWSkyNDSDestroy(s);return NULL;}
        return NWSkyNDSStart(s,rom);
    }
    FILE *f=fopen(rom,"rb");if(!f)return NULL;
    if(fseek(f,0,SEEK_END)){fclose(f);return NULL;}long bytes=ftell(f);rewind(f);
    if(bytes<1024 || bytes>512ll*1024*1024){fclose(f);return NULL;}
    NWSkyNDS *s=calloc(1,sizeof(*s));if(!s){fclose(f);return NULL;}
    s->emu.rom_size=bytes;
#if NW_COLLECTION_PS1
    void *mapping=mmap(NULL,bytes,PROT_READ,MAP_PRIVATE,fileno(f),0);
    fclose(f);
    if(mapping==MAP_FAILED){free(s);return NULL;}
    s->emu.rom_data=mapping;
    bool ok=true;
#else
    s->emu.rom_data=calloc(1,(size_t)bytes+4);if(!s->emu.rom_data){fclose(f);free(s);return NULL;}
    bool ok=fread(s->emu.rom_data,1,bytes,f)==(size_t)bytes;fclose(f);
#endif
    if(!ok || NWNDSValidate(s->emu.rom_data,bytes)!=0){NWSkyNDSDestroy(s);return NULL;}
    s->emu.rom_size=bytes;
    return NWSkyNDSStart(s,rom);
}
static NWSkyNDS *NWSkyNDSStart(NWSkyNDS *s,const char *rom) {
    const size_t bytes=s->emu.rom_size;
    s->emu.system=SYSTEM_NDS;s->emu.run_mode=SB_MODE_RUN;
    s->emu.render_frame=true;s->emu.master_volume=1;
    snprintf(s->emu.rom_path,sizeof(s->emu.rom_path),"%s",rom);
    NWDropPackSuffix(s->emu.rom_path);
    s->rom_crc=crc32(0,s->emu.rom_data,(uInt)bytes);
    if(!nds_load_rom(&s->emu,&s->nds,&s->scratch) || nds_get_save_size(&s->nds)>sizeof(s->scratch.save_data)){NWSkyNDSDestroy(s);return NULL;}
    nds_ptrs_init(&s->nds,&s->scratch,s->emu.rom_data,s->emu.rom_size);
    nw_models_forget(&s->nds);
    s->nds.ghosting_strength=0;return s;
}
void NWSkyNDSDestroy(NWSkyNDS *s) {
    if (!s) return;
    nw_models_forget(&s->nds);nw_fine_release();
    nds_unload(&s->nds,&s->scratch);
    free(s->fine);
#if NW_COLLECTION_PS1
    if (s->rom_in_memory) free(s->emu.rom_data);
    else if (s->emu.rom_data) munmap(s->emu.rom_data,s->emu.rom_size);
#else
    free(s->emu.rom_data);
#endif
    free(s);
}
static void nwNDSCompose(NWSkyNDS *s) {
    if(nw_fine) {
        const size_t w=nw_fine->width,h=nw_fine->height;
        if(s->fine_size!=w*h*2){free(s->fine);s->fine=malloc(w*h*8);s->fine_size=s->fine?w*h*2:0;}
        if(s->fine)for(unsigned screen=0;screen<2;screen++) {
            const uint32_t *from=nw_fine->screen[screen^(s->swapped?1u:0u)];
            for(size_t y=0;y<h;y++)memcpy(s->fine+(s->horizontal ? y*w*2+screen*w:(y+screen*h)*w),from+y*w,w*4);
        }
    }
    const uint8_t *a=s->swapped?s->scratch.framebuffer_bottom:s->scratch.framebuffer_top;
    const uint8_t *b=s->swapped?s->scratch.framebuffer_top:s->scratch.framebuffer_bottom;
    for(unsigned y=0;y<192;y++)for(unsigned x=0;x<256;x++)for(unsigned screen=0;screen<2;screen++) {
        unsigned source=(y*256+x)*4;
        unsigned target=s->horizontal ? y*512+x+screen*256 : (y+screen*192)*256+x;
        const uint8_t *data=screen?b:a;
        s->pixels[target]=0xff000000u|(uint32_t)data[source+2]<<16|(uint32_t)data[source+1]<<8|data[source];
    }
}
void NWSkyNDSFrame(NWSkyNDS *s){nw_fine_apply(&s->nds,NWGBResolution());nds_tick(&s->emu,&s->nds,&s->scratch);s->emu.frame++;nwNDSCompose(s);}
void NWSkyNDSLayout(NWSkyNDS *s,bool horizontal,bool swapped){s->horizontal=horizontal;s->swapped=swapped;nwNDSCompose(s);}
unsigned NWSkyNDSWidth(NWSkyNDS *s){return (s->horizontal?512:256)*(nw_fine&&s->fine?nw_fine->scale:1);}
unsigned NWSkyNDSHeight(NWSkyNDS *s){return (s->horizontal?192:384)*(nw_fine&&s->fine?nw_fine->scale:1);}
const uint32_t *NWSkyNDSPixels(NWSkyNDS *s){return nw_fine&&s->fine?s->fine:s->pixels;}
void NWSkyNDSKeys(NWSkyNDS *s,uint16_t keys){
    const unsigned map[]={SE_KEY_RIGHT,SE_KEY_LEFT,SE_KEY_UP,SE_KEY_DOWN,SE_KEY_A,SE_KEY_B,SE_KEY_SELECT,SE_KEY_START,SE_KEY_L,SE_KEY_R,SE_KEY_X,SE_KEY_Y};
    for(unsigned i=0;i<12;i++)s->emu.joy.inputs[map[i]]=(keys>>i)&1;
}
void NWSkyNDSTouch(NWSkyNDS *s,float x,float y,bool down){
    s->emu.joy.inputs[SE_KEY_PEN_DOWN]=down;s->emu.joy.touch_pos[0]=fminf(0.9999f,fmaxf(0,x));s->emu.joy.touch_pos[1]=fminf(0.9999f,fmaxf(0,y));
}
void NWSkyNDSAudio(NWSkyNDS *s,void (*sink)(void*,int16_t,int16_t),void *context){
    sb_ring_buffer_t *b=&s->emu.audio_ring_buff;while(sb_ring_buffer_size(b)>=2){int16_t l=b->data[b->read_ptr++%SB_AUDIO_RING_BUFFER_SIZE],r=b->data[b->read_ptr++%SB_AUDIO_RING_BUFFER_SIZE];sink(context,l,r);}
}
int NWSkyNDSBatterySave(NWSkyNDS *s,const char *path){
    size_t bytes=nds_get_save_size(&s->nds);if(!bytes)return 0;if(bytes>sizeof(s->scratch.save_data))return -1;
    FILE *f=fopen(path,"wb");if(!f)return -1;bool ok=fwrite(s->scratch.save_data,1,bytes,f)==bytes;return fclose(f)==0&&ok?0:-1;
}
int NWSkyNDSBatteryLoad(NWSkyNDS *s,const char *path){
    size_t bytes=nds_get_save_size(&s->nds);if(!bytes)return 0;if(bytes>sizeof(s->scratch.save_data))return -1;
    FILE *f=fopen(path,"rb");if(!f)return -1;if(fseek(f,0,SEEK_END)){fclose(f);return -1;}long length=ftell(f);rewind(f);
    if(length!=(long)bytes){fclose(f);return -1;}uint8_t *copy=malloc(bytes);if(!copy){fclose(f);return -1;}
    bool ok=fread(copy,1,bytes,f)==bytes;fclose(f);if(ok)memcpy(s->scratch.save_data,copy,bytes);free(copy);return ok?0:-1;
}
typedef struct{char magic[8];uint32_t version,core_size,scratch_size,rom_crc,payload_crc;uint64_t frame;char revision[41];} NWNDSState;
static void nwNDSClearCPU(arm7_t *cpu){
    cpu->user_data=NULL;cpu->log_cmp_file=NULL;cpu->read32=NULL;cpu->read16=NULL;cpu->read8=NULL;cpu->read32_seq=NULL;cpu->read16_seq=NULL;
    cpu->write32=NULL;cpu->write16=NULL;cpu->write8=NULL;cpu->coprocessor_read=NULL;cpu->coprocessor_write=NULL;cpu->trigger_breakpoint=NULL;
}
static void nwNDSClearPointers(nds_t *n,nds_scratch_t *s){
    nwNDSClearCPU(&n->arm7);nwNDSClearCPU(&n->arm9);
    n->mem.nds7_bios=n->mem.nds9_bios=n->mem.firmware=n->mem.save_data=n->mem.card_data=NULL;
    n->framebuffer_top=n->framebuffer_bottom=n->framebuffer_3d=n->framebuffer_3d_disp=NULL;n->framebuffer_3d_depth=NULL;n->gpu.vert_buffer=NULL;
    n->gx_log=n->io9_log=n->io7_log=n->gc_log=n->dma_log=n->vert_log=NULL;
    s->gx_log=s->io9_log=s->io7_log=s->gc_log=s->dma_log=s->vert_log=s->arm9_log=s->arm7_log=NULL;
}
int NWSkyNDSStateSave(NWSkyNDS *s,const char *path){
    nw_models_join();
    nds_t *copy=malloc(sizeof(*copy));nds_scratch_t *scratch=malloc(sizeof(*scratch));if(!copy||!scratch){free(copy);free(scratch);return -1;}
    memcpy(copy,&s->nds,sizeof(*copy));memcpy(scratch,&s->scratch,sizeof(*scratch));nwNDSClearPointers(copy,scratch);
    uLong crc=crc32(0,(const Bytef*)copy,sizeof(*copy));crc=crc32(crc,(const Bytef*)scratch,sizeof(*scratch));
    NWNDSState header={.magic="NWNDS01",.version=1,.core_size=sizeof(*copy),.scratch_size=sizeof(*scratch),.rom_crc=s->rom_crc,.payload_crc=crc,.frame=s->emu.frame,.revision="f4d3238bf42da483ed1b7cc35649398b2110e4b4"};
    FILE *f=fopen(path,"wb");bool ok=f&&fwrite(&header,1,sizeof(header),f)==sizeof(header)&&fwrite(copy,1,sizeof(*copy),f)==sizeof(*copy)&&fwrite(scratch,1,sizeof(*scratch),f)==sizeof(*scratch);
    if(f&&fclose(f))ok=false;free(copy);free(scratch);return ok?0:-1;
}
int NWSkyNDSStateCheck(NWSkyNDS *s,const char *path){
    FILE *f=fopen(path,"rb");if(!f)return NWGB_STATE_MISSING;NWNDSState h={0};int result=NWGB_STATE_DAMAGED;size_t count;
    if(fread(&h,1,sizeof(h),f)==sizeof(h)&&!memcmp(h.magic,"NWNDS01",8)){
        if(h.version!=1||h.core_size!=sizeof(nds_t)||h.scratch_size!=sizeof(nds_scratch_t)||memcmp(h.revision,"f4d3238bf42da483ed1b7cc35649398b2110e4b4",41))result=NWGB_STATE_OTHER_VERSION;
        else if(h.rom_crc!=s->rom_crc)result=NWGB_STATE_OTHER_GAME;
        else if(crc_rest(f,&count)==h.payload_crc&&count==sizeof(nds_t)+sizeof(nds_scratch_t))result=NWGB_STATE_OK;
    }
    fclose(f);return result;
}
int NWSkyNDSStateLoad(NWSkyNDS *s,const char *path){
    FILE *f=fopen(path,"rb");if(!f)return -1;NWNDSState h={0};
    bool ok=fread(&h,1,sizeof(h),f)==sizeof(h)&&!memcmp(h.magic,"NWNDS01",8)&&h.version==1&&h.rom_crc==s->rom_crc&&h.core_size==sizeof(nds_t)&&h.scratch_size==sizeof(nds_scratch_t)&&!memcmp(h.revision,"f4d3238bf42da483ed1b7cc35649398b2110e4b4",41);
    nds_t *copy=ok?malloc(sizeof(*copy)):NULL;nds_scratch_t *scratch=ok?malloc(sizeof(*scratch)):NULL;
    if(!copy||!scratch){fclose(f);free(copy);free(scratch);return -1;}
    ok=fread(copy,1,sizeof(*copy),f)==sizeof(*copy)&&fread(scratch,1,sizeof(*scratch),f)==sizeof(*scratch)&&fgetc(f)==EOF;fclose(f);
    uLong crc=crc32(0,(const Bytef*)copy,sizeof(*copy));crc=crc32(crc,(const Bytef*)scratch,sizeof(*scratch));ok=ok&&crc==h.payload_crc;
    if(ok){nw_models_join();memcpy(&s->nds,copy,sizeof(*copy));memcpy(&s->scratch,scratch,sizeof(*scratch));nwNDSClearPointers(&s->nds,&s->scratch);nds_ptrs_init(&s->nds,&s->scratch,s->emu.rom_data,s->emu.rom_size);s->emu.frame=h.frame;nw_models_forget(&s->nds);nw_fine_reload(&s->nds);NWSkyNDSTouch(s,0,0,false);s->emu.audio_ring_buff.read_ptr=s->emu.audio_ring_buff.write_ptr=0;nwNDSCompose(s);}
    free(copy);free(scratch);return ok?0:-1;
}
