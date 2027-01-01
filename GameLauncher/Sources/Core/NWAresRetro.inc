std::set<std::string> keyboard;
int retroKind=0;
std::string firmwareRoot;
std::string romIdentity,stateIdentity;
u8 wsHeaderFlags=0;
bool loadFirmware(const char *name,const char *pakName,size_t expected) {
    auto bytes=readFile((firmwareRoot+"/"+name).c_str());
    if(bytes.size()!=expected){nwClassicError=std::string("Firmware mancante o dimensione errata: ")+name;return false;}
    systemPak->append(pakName,std::span<const u8>{bytes});
    std::vector<u8> fingerprint(stateIdentity.begin(),stateIdentity.end());fingerprint.insert(fingerprint.end(),bytes.begin(),bytes.end());
    stateIdentity=Hash::SHA256(fingerprint).digest().data();return true;
}
#if NW_COLLECTION_N64
static constexpr size_t controllerPakBytes=32*1024;
ares::Node::Port controllerPakPort() {
    auto controller=root->find<ares::Node::Port>("Controller Port 1");
    auto gamepad=controller ? controller->connected():ares::Node::Peripheral{};
    return gamepad ? gamepad->find<ares::Node::Port>("Pak"):ares::Node::Port{};
}
void connectControllerPak() {
    if(auto port=controllerPakPort()){port->allocate("Controller Pak");port->connect();}
}
#endif
bool startRetro() {
    ares::platform=this;bool loaded=false;
    switch(retroKind) {
        case 3:{
            ares::MegaDrive::option("TMSS","false");
            auto region=cartPak->attribute("region");
            bool pal=!region.find("NTSC-J") && !region.find("NTSC-U") && region.find("PAL");
            const char *model=region.find("NTSC-J") ? "[Sega] Mega Drive (NTSC-J)":region.find("NTSC-U") ? "[Sega] Mega Drive (NTSC-U)":pal ? "[Sega] Mega Drive (PAL)":"[Sega] Mega Drive (NTSC-J)";
            rate=pal ? 50.0:60.0;loaded=ares::MegaDrive::load(root,model);break;
        }
        case 4:ares::PCEngine::option("Pixel Accuracy","true");loaded=ares::PCEngine::load(root,"[NEC] PC Engine (NTSC-J)");break;
        case 5:ares::PCEngine::option("Pixel Accuracy","true");loaded=ares::PCEngine::load(root,"[NEC] SuperGrafx (NTSC-J)");break;
        case 6:loaded=ares::WonderSwan::load(root,"[Bandai] WonderSwan");break;
        case 7:loaded=ares::WonderSwan::load(root,"[Bandai] WonderSwan Color");break;
        case 10:loaded=ares::MSX::load(root,"[Microsoft] MSX (NTSC)");break;
        case 11:loaded=ares::MSX::load(root,"[Microsoft] MSX2 (NTSC)");break;
        case 12:loaded=ares::Atari2600::load(root,"[Atari] Atari 2600 (NTSC)");break;
        case 14:loaded=ares::SG1000::load(root,"[Sega] SG-1000 (NTSC)");break;
#if NW_COLLECTION_N64
        case 15:{
            const bool pal=cartPak->attribute("region")=="PAL";
            rate=pal ? 50.0:60.0;
            ares::Nintendo64::option("Enable GPU acceleration","true");
            const unsigned fine=requestedScale();
            ares::Nintendo64::option("Quality",fine>=4 ? "UHD":fine>=2 ? "HD":"SD");
            loaded=ares::Nintendo64::load(root,pal ? "[Nintendo] Nintendo 64 (PAL)":"[Nintendo] Nintendo 64 (NTSC)");
            break;
        }
#endif
    }
    if(!loaded){nwClassicError="Il motore non riesce a inizializzare questa console.";return false;}
    auto slot=root->find<ares::Node::Port>("Cartridge Slot");
    if(!slot){nwClassicError="Lo slot cartuccia non è disponibile.";return false;}
    slot->allocate();slot->connect();
    if(retroKind==3 || retroKind==4 || retroKind==5 || retroKind>=10){
        auto port=root->find<ares::Node::Port>(retroKind==4 || retroKind==5 ? "Controller Port":"Controller Port 1");
        if(port){port->allocate(retroKind==3 ? "Fighting Pad":"Gamepad");port->connect();}
    }
#if NW_COLLECTION_N64
    if(retroKind==15)connectControllerPak();
#endif
    if(retroKind==10 || retroKind==11){
        if(auto port=root->find<ares::Node::Port>("Keyboard")){port->allocate("Japanese");port->connect();}
    }
    if(retroKind==6 || retroKind==7){for(auto setting:root->find<ares::Node::Setting::Boolean>()){if(setting->name()=="Interframe Blending" || setting->name()=="Show Icons")setting->setValue(false);}}
    root->power();
#if NW_COLLECTION_N64
    if(retroKind==15 && !ares::Nintendo64::rendererAvailable()){
        nwClassicError="La GPU non supporta il renderer Nintendo 64 di questa build.";
        return false;
    }
#endif
#if NW_COLLECTION_PS1
    if((retroKind==6 || retroKind==7) && !systemPak->read("boot.rom")) {
        ares::WonderSwan::cpu.writeIO(0x00a0,1|(wsHeaderFlags&0x0c));
    }
#endif
    return true;
}
#if NW_COLLECTION_N64
unsigned askedScale=0;
unsigned requestedScale() {
    askedScale=NWGBResolution();
    unsigned fine=askedScale;
#if __has_include(<os/proc.h>) && TARGET_OS_IPHONE
    if(const size_t room=os_proc_available_memory()){
        if(fine>=4 && room<size_t(1100)<<20)fine=2;
        if(fine>=2 && room<size_t(600)<<20)fine=1;
    }
#endif
    return fine;
}
void followScale() {
    if(retroKind!=15 || askedScale==NWGBResolution())return;
    if(!ares::Nintendo64::rendererScale(requestedScale()))askedScale=0;
}
#endif
bool loadRetro(std::vector<u8>& rom,int kind,const char *firmware) {
    retroKind=kind;firmwareRoot=firmware ? firmware:"";romIdentity=Hash::SHA256(rom).digest().data();stateIdentity=romIdentity;
    systemPak=std::make_shared<vfs::directory>();cartPak=std::make_shared<vfs::directory>();
    string manifest;
    if(kind==3){NWClassicAnalyze::MegaDrive c;c.location="Cartridge.md";manifest=c.analyze(rom);}
    if(kind==4 || kind==5){NWClassicAnalyze::PCEngine c;c.location="Cartridge.pce";manifest=c.analyze(rom);}
    if(kind==6 || kind==7){NWClassicAnalyze::WonderSwan c;c.location="Cartridge.ws";manifest=c.analyze(rom);}
    if(kind==10 || kind==11){NWClassicAnalyze::MSX c;c.location="Cartridge.msx";manifest=c.analyze(rom);}
    if(kind==12){NWClassicAnalyze::Atari2600 c;c.location="Cartridge.a26";c.sha256=romIdentity.c_str();manifest=c.analyze(rom);}
    if(kind==14){NWClassicAnalyze::SG1000 c;c.location="Cartridge.sg";manifest=c.analyze(rom);}
#if NW_COLLECTION_N64
    if(kind==15){
        if(rom[0]==0x37){
            for(size_t offset=0;offset<rom.size();offset+=2)std::swap(rom[offset],rom[offset+1]);
        }else if(rom[0]==0x40){
            for(size_t offset=0;offset<rom.size();offset+=4)std::reverse(rom.begin()+offset,rom.begin()+offset+4);
        }
        NWClassicAnalyze::Nintendo64 analyzer;
        manifest=analyzer.analyze(rom);
        if(!manifest){
            nwClassicError="Il codice di avvio di questa cartuccia non supera il controllo IPL2.";
            return false;
        }
    }
#endif
    auto doc=BML::unserialize(manifest);if(!doc){nwClassicError="La cartuccia non produce un manifest valido.";return false;}
#if NW_COLLECTION_N64
    if(kind==15){
        auto cic=doc["game/board/cic"].string();
        if(cic=="CIC-NUS-6105" || cic=="CIC-NUS-7105"){
            nwClassicError="Questa cartuccia richiede il CIC 6105 o 7105. NW-Emuji non supporta questi modelli.";
            return false;
        }
        const auto category=rom[0x3b];
        if(category=='D' || category=='E' || cic=="CIC-NUS-5101" || cic=="CIC-NUS-5167" || cic=="CIC-NUS-8303"
           || cic=="CIC-NUS-8401" || cic=="CIC-NUS-DDUS"){
            nwClassicError="Questa cartuccia richiede una procedura di avvio N64 non ancora supportata.";
            return false;
        }
        cartPak->setAttribute("cic",cic);
        cartPak->setAttribute("flash/model",doc["game/board/memory(type=Flash)/model"].string());
    }
#endif
    for(const char *attr:{"title","serial","region","board","orientation"})cartPak->setAttribute(attr,doc[string{"game/",attr}].string());
    cartPak->setAttribute("bootable",true);cartPak->setAttribute("width",doc["game/board/memory(content=Program)/width"].string());
    if(kind==14)cartPak->setAttribute("expansionRam",doc["game/board/memory(type=RAM,content=Expansion)/size"].integer());
    cartPak->append("manifest.bml",manifest);
    if(kind==3 && doc["game/board/memory(content=SVP)"]){nwClassicError="Il coprocessore SVP di questa cartuccia non è abilitato in questa versione.";return false;}
    if(kind==3 && doc["game/device"].string().find("Mega CD")){nwClassicError="Importa una cartuccia Mega Drive; le espansioni CD non sono abilitate.";return false;}
    bool program=false;
    for(auto memory:doc.find("game/board/memory")) {
        auto type=memory["type"].string().downcase(),content=memory["content"].string().downcase();
        string name={content,".",type};size_t bytes=memory["size"].natural();
        if(bytes>(kind==15 && content=="program" ? 64:32)*1024*1024){nwClassicError="Memoria della cartuccia troppo grande.";return false;}
        if(content=="program"){
            cartPak->append(name,std::span<const u8>{rom});program=true;
        }else if((type=="ram" || type=="eeprom" || type=="rtc" || type=="flash") && !(kind==14 && content=="expansion")) {
            cartPak->append(name,bytes);
            if(auto file=cartPak->write(name)) {
                for(const char *attribute:{"mode"})file->setAttribute(attribute,memory[attribute].string());
                for(const char *attribute:{"address","rsda","wsda","wscl"})file->setAttribute(attribute,memory[attribute].natural());
                file->setAttribute("enable",memory["enable"].boolean());
            }
        }
    }
#if NW_COLLECTION_N64
    if(kind==15)cartPak->append("save.pak",controllerPakBytes);
#endif
    if(!program)cartPak->append(kind==8 || kind==9 ? "program.flash":"program.rom",std::span<const u8>{rom});
    if(kind==3 && doc["game/board(peripheral=J-Cart)"])cartPak->setAttribute("jcart",true);
#if NW_COLLECTION_PS1
    if(kind==6 || kind==7)wsHeaderFlags=rom[rom.size()-4];
#endif
    if(kind==6 || kind==7){
        systemPak->append("save.eeprom",kind==6?128:2048);
        systemPak->write("save.eeprom")->setAttribute("loaded",false);
        rate=3072000.0/(256*159);
    }
#if NW_COLLECTION_PS1
    if(kind==6 && std::ifstream(firmwareRoot+"/ws-boot.bin").good() && !loadFirmware("ws-boot.bin","boot.rom",4096))return false;
    if(kind==7 && std::ifstream(firmwareRoot+"/wsc-boot.bin").good() && !loadFirmware("wsc-boot.bin","boot.rom",8192))return false;
#else
    if(kind==6 && !loadFirmware("ws-boot.bin","boot.rom",4096))return false;
    if(kind==7 && !loadFirmware("wsc-boot.bin","boot.rom",8192))return false;
#endif
    if((kind==10 || kind==11) && !loadFirmware(kind==10?"msx-bios.bin":"msx2-bios.bin","bios.rom",32768))return false;
    if(kind==11 && !loadFirmware("msx2-sub.bin","sub.rom",16384))return false;
    return startRetro();
}
std::vector<std::pair<unsigned,std::string>> batteryFiles() {
    std::vector<std::pair<unsigned,std::string>> result;
    for(unsigned pakIndex=0;pakIndex<2;pakIndex++) {
        auto pak=pakIndex==0?systemPak:cartPak;
        for(const char *name:{"save.ram","save.eeprom","time.rtc","save.rtc","save.flash","program.flash","save.pak"})
            if(pak->read(name))result.push_back({pakIndex,name});
    }
    return result;
}
int saveRetroBattery(const char *path) {
    root->save();auto files=batteryFiles();if(files.empty())return 0;
    std::vector<u8> out={'N','W','R','E','T','R','O','1'};
    out.insert(out.end(),romIdentity.begin(),romIdentity.end());
    auto append32=[&](u32 value){for(unsigned i=0;i<4;i++)out.push_back(value>>(i*8));};
    append32(files.size());
    for(auto [index,name]:files) {
        auto file=(index==0?systemPak:cartPak)->read(name.c_str());
        append32(index);append32(name.size());append32(file->size());out.insert(out.end(),name.begin(),name.end());
        size_t start=out.size();out.resize(start+file->size());file->read(out.data()+start,file->size());
    }
    auto digest=Hash::SHA256(out).digest();out.insert(out.end(),digest.data(),digest.data()+digest.size());
    return writeFile(path,out.data(),out.size());
}
int loadRetroBattery(const char *path) {
    auto bytes=readFile(path);if(bytes.size()<140 || bytes.size()>64*1024*1024 || memcmp(bytes.data(),"NWRETRO1",8) || memcmp(bytes.data()+8,romIdentity.data(),64))return -1;
    size_t end=bytes.size()-64;auto digest=Hash::SHA256(std::span<const u8>{bytes.data(),end}).digest();
    if(memcmp(bytes.data()+end,digest.data(),64))return -1;
    size_t offset=72;auto next32=[&]()->u32{if(offset+4>end){offset=end+1;return 0;}u32 n=0;for(unsigned i=0;i<4;i++)n|=u32(bytes[offset++])<<(i*8);return n;};
    u32 count=next32();auto expected=batteryFiles();
    if(count+1==expected.size() && expected.back().second=="save.pak")expected.pop_back();
    if(count!=expected.size() || count>16)return -1;
    struct Item{unsigned index;std::string name;std::vector<u8> data;};std::vector<Item> pending;
    for(unsigned i=0;i<count;i++) {
        u32 index=next32(),length=next32(),size=next32();if(index>1 || length>64 || offset>end || length>end-offset)return -1;
        std::string name((char*)bytes.data()+offset,length);offset+=length;
        if(std::pair<unsigned,std::string>{index,name}!=expected[i] || size>end-offset)return -1;
        auto file=(index==0?systemPak:cartPak)->read(name.c_str());if(!file || file->size()!=size)return -1;
        pending.push_back({index,name,{bytes.begin()+offset,bytes.begin()+offset+size}});offset+=size;
    }
    if(offset!=end)return -1;
    root->unload();root.reset();
    for(auto& item:pending){auto file=(item.index==0?systemPak:cartPak)->write(item.name.c_str());file->write(item.data.data(),item.data.size());if((item.index==0 && item.name=="save.eeprom") || item.name=="save.pak")file->setAttribute("loaded",true);}
    keyboard.clear();keys=0;return startRetro()?0:-1;
}
int saveRetroState(const char *path) {
    auto state=root->serialize(true);auto screens=root->find<ares::Node::Video::Screen>();
    std::vector<u8> out={'N','W','A','R','E','S','0','2'};
    auto put=[&](u32 n){for(unsigned i=0;i<4;i++)out.push_back(n>>(8*i));};
    auto append=[&](const void *p,size_t n){auto bytes=(const u8*)p;out.insert(out.end(),bytes,bytes+n);};
    put(retroKind);append(stateIdentity.data(),64);append("0b928930af4cc59ed99e942996f0d3c815379388",40);
    put(state.size());append(state.data(),state.size());
#if NW_COLLECTION_N64
    if(retroKind==15){
        const unsigned step=std::max(1u,width/640),w=width/step,h=height/step,canvas=640*576;
        std::vector<uint32_t> small(size_t(w)*h);
        for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++)small[size_t(y)*w+x]=pixels[size_t(y)*step*width+x*step];
        put(w);put(h);append(small.data(),small.size()*4);put(screens.size());
        const std::vector<u32> blank(canvas);
        for(size_t n=0;n<screens.size();n++){put(640);put(576);for(unsigned index=0;index<2;index++){put(canvas);append(blank.data(),blank.size()*4);}}
        auto digest=Hash::SHA256(out).digest();append(digest.data(),64);return writeFile(path,out.data(),out.size());
    }
#endif
    put(width);put(height);append(pixels.data(),width*height*4);
    put(screens.size());
    for(auto screen:screens){put(screen->canvasWidth());put(screen->canvasHeight());for(unsigned index=0;index<2;index++){auto data=screen->pixels(index);put(data.size());append(data.data(),data.size()*4);}}
    auto digest=Hash::SHA256(out).digest();append(digest.data(),64);return writeFile(path,out.data(),out.size());
}
int checkRetroState(const char *path) {
    auto bytes=readFile(path);if(bytes.size()<204 || bytes.size()>64*1024*1024 || memcmp(bytes.data(),"NWARES02",8))return 2;
    size_t end=bytes.size()-64;
    auto digest=Hash::SHA256(std::span<const u8>{bytes.data(),end}).digest();if(memcmp(bytes.data()+end,digest.data(),64))return 2;
    u32 kind=0;for(unsigned i=0;i<4;i++)kind|=u32(bytes[8+i])<<(8*i);
    if(memcmp(bytes.data()+76,"0b928930af4cc59ed99e942996f0d3c815379388",40))return 4;
    return kind!=u32(retroKind) || memcmp(bytes.data()+12,stateIdentity.data(),64) ? 3:0;
}
int loadRetroState(const char *path) {
    auto bytes=readFile(path);if(bytes.size()<204 || bytes.size()>64*1024*1024 || memcmp(bytes.data(),"NWARES02",8))return -1;
    size_t end=bytes.size()-64,offset=8;bool valid=true;
    auto digest=Hash::SHA256(std::span<const u8>{bytes.data(),end}).digest();if(memcmp(bytes.data()+end,digest.data(),64))return -1;
    auto get=[&]()->u32{if(offset>end || end-offset<4){valid=false;return 0;}u32 n=0;for(unsigned i=0;i<4;i++)n|=u32(bytes[offset++])<<(8*i);return n;};
    auto take=[&](size_t count)->const u8*{if(offset>end || count>end-offset){valid=false;return nullptr;}auto p=bytes.data()+offset;offset+=count;return p;};
    if(get()!=retroKind)return -1;auto identity=take(64),revision=take(40);
    if(!identity||!revision||memcmp(identity,stateIdentity.data(),64)||memcmp(revision,"0b928930af4cc59ed99e942996f0d3c815379388",40))return -1;
    u32 stateSize=get();auto stateBytes=take(stateSize);u32 w=get(),h=get();if(!valid || !w||!h||w>1024||h>576)return -1;
    auto picture=take(size_t(w)*h*4);if(!picture)return -1;
    auto screens=root->find<ares::Node::Video::Screen>();if(get()!=screens.size() || screens.size()>4)return -1;
    struct Buffer{ares::Node::Video::Screen screen;unsigned index;const u8 *bytes;size_t count;};std::vector<Buffer> buffers;
    for(auto screen:screens){
        u32 cw=get(),ch=get();
#if NW_COLLECTION_N64
        if(retroKind==15){
            for(unsigned index=0;index<2;index++){u32 count=get();if(count>8*1024*1024||!take(size_t(count)*4))return -1;}
            continue;
        }
#endif
        if(cw!=screen->canvasWidth()||ch!=screen->canvasHeight())return -1;
        for(unsigned index=0;index<2;index++){
            u32 count=get();if(count!=screen->pixels(index).size()||count>2*1024*1024)return -1;
            auto p=take(size_t(count)*4);if(!p)return -1;buffers.push_back({screen,index,p,count});
        }
    }
    if(!valid || offset!=end || !stateBytes || stateSize<16)return -1;
#if NW_COLLECTION_N64
    if(retroKind==15 && stateSize+controllerPakBytes==root->serialize(true).size()){
        auto port=controllerPakPort();
        if(!port)return -1;
        port->disconnect();
        cartPak->write("save.pak")->setAttribute("loaded",true);
        serializer state(stateBytes,stateSize);const bool restored=root->unserialize(state);
        connectControllerPak();
        if(!restored)return -1;
    }else
#endif
    {serializer state(stateBytes,stateSize);if(!root->unserialize(state))return -1;}
    for(auto& buffer:buffers)memcpy(buffer.screen->pixels(buffer.index).data(),buffer.bytes,buffer.count*4);
    if(pixels.size()<size_t(w)*h)pixels.resize(size_t(w)*h);
    width=w;height=h;memcpy(pixels.data(),picture,size_t(w)*h*4);
    if(retroKind==6 || retroKind==7){
        auto& ppu=ares::WonderSwan::ppu;
        ppu.dac.output=ppu.screen->pixels().data()+std::min(143u,(unsigned)ppu.io.vcounter)*ppu.screen->width();
        ppu.updateOrientation();ppu.updateIcons();
    }
    videoHoldFrames=retroKind==12 ? 1:0;
    keyboard.clear();keys=0;audioStreams.clear();samples.clear();return 0;
}
