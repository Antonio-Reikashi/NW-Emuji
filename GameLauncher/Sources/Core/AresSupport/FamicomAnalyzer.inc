// Copyright (c) 2004-2025 ares team, Near et al (ISC, see Ares-LICENSE.txt)
namespace NWClassicAnalyze {
struct Famicom {string location; auto analyzeINES(std::vector<u8>&)->string;};
static u32 calculateNes2RomSize(u8 lsb, u8 msb, u32 multiplier) {
  if(msb == 0xf) {
    u32 e = lsb >> 2;
    u32 m = (lsb & 3) * 2 + 1;
    return (1 << e) * m;
  } else {
    return ((msb << 8) | lsb) * multiplier;
  }
}

auto Famicom::analyzeINES(std::vector<u8>& data) -> string {
  string hash = Hash::SHA256(data).digest();
  u32 mapper = ((data[7] >> 4) << 4) | (data[6] >> 4);
  u32 mirror = ((data[6] & 0x08) >> 2) | (data[6] & 0x01);
  u32 prgrom = data[4] * 0x4000;
  u32 chrrom = data[5] * 0x2000;
  u32 prgram = 0u;
  u32 prgnvram = 0u;
  u32 chrram = chrrom == 0u ? 8192u : 0u;
  u32 chrnvram = 0u;
  u32 submapper = 0u;
  string system = "Regular";
  bool battery = (data[6] & 0x02) != 0;
  bool eepromMapper = false;
  bool externalEEPROM = false;
  bool prgromFlash = false;

  string region = "NTSC-J, NTSC-U, PAL"; //iNES 1.0 requires database to detect region

  bool iNes2 = (data[7] & 0xc) == 0x8;
  if(iNes2) {
    mapper |= ((data[8] & 0xf) << 8);
    submapper = data[8] >> 4;
    u32 consoleType = data[7] & 0x3;
    if(consoleType == 3) {
      consoleType = data[13]& 0xf;
    }

    string types[16] = {
      "Regular", "Vs. System", "PlayChoice-10", "BCD", "EPSM", "VT01", "VT02", "VT03",
      "VT09", "VT32", "VT360", "UMC UM6578", "Network System", "Reserved", "Reserved", "Reserved"
    };
    system = types[consoleType];

    prgrom = calculateNes2RomSize(data[4], data[9] & 0xf, 0x4000);
    chrrom = calculateNes2RomSize(data[5], data[9] >> 4,  0x2000);

    u8 prgramShift =   (data[10] & 0xf);
    u8 prgnvramShift = (data[10] >> 4);
    u8 chrramShift =   (data[11] & 0xf);
    u8 chrnvramShift = (data[11] >> 4);
    prgram   = prgramShift   == 0 ? 0 : 64 << prgramShift;
    prgnvram = prgnvramShift == 0 ? 0 : 64 << prgnvramShift;
    chrram   = chrramShift   == 0 ? 0 : 64 << chrramShift;
    chrnvram = chrnvramShift == 0 ? 0 : 64 << chrnvramShift;

    u32 timing = data[12] & 3;

    // TODO: add DENDY (pirate famiclone) timing
    if(timing == 0) region = "NTSC-J, NTSC-U";
    if(timing == 1) region = "PAL";
    if(timing == 2) region = "NTSC-J, NTSC-U, PAL";
  }

  string s;
  s.append("game\n");
  s.append("  sha256: ", hash, "\n");
  s.append("  name:   ", Medium::name(location), "\n");
  s.append("  title:  ", Medium::name(location), "\n");
  s.append("  region: ", region, "\n");
  s.append("  system: ", system, "\n");

  switch(mapper) {

  default:
    debug(unimplemented, "[famicom] unknown iNES mapper number ", mapper);
    [[fallthrough]];
  case   0:
    s.append("  board:  HVC-NROM-256\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case   1:
    s.append("  board:  HVC-SXROM\n");
    s.append("    chip type=MMC1B2\n");
    if(!iNes2) prgram = 8192;
    break;

  case   2:
    s.append("  board:  HVC-UOROM\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case   3:
    s.append("  board:  HVC-CNROM\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case   4:
    if (submapper == 1) {
      s.append("  board:  HVC-HKROM\n");
      s.append("    chip type=MMC6\n");
      prgram = 1024;
    } else if (submapper == 3) {
      s.append("  board:  MC-ACC\n");
      s.append("    chip type=ACCLAIM-MC-ACC\n");
    } else {
      s.append("  board:  HVC-TLROM\n");
      s.append("    chip type=MMC3B\n");
      if(!iNes2) prgram = 8192;
    }
    break;

  case   5:
    if(!iNes2) prgram = 32768;
    if      (prgram == 0)     s.append("  board:  HVC-ELROM\n");
    else if (prgram == 8192)  s.append("  board:  HVC-EKROM\n");
    else if (prgram == 16384) s.append("  board:  HVC-ETROM\n");
    else                      s.append("  board:  HVC-EWROM\n");
    s.append("    chip type=MMC5\n");
    break;

  case   7:
    s.append("  board:  HVC-AOROM\n");
    break;

  case   9:
    s.append("  board:  HVC-PNROM\n");
    s.append("    chip type=MMC2\n");
    if(!iNes2) prgram = 8192;
    break;

  case  10:
    s.append("  board:  HVC-FKROM\n");
    s.append("    chip type=MMC4\n");
    if(!iNes2) prgram = 8192;
    break;

  case  11:
    s.append("  board:  COLORDREAMS-74*377\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  13:
    s.append("  board:  HVC-CPROM\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    if(!iNes2) chrram = 16384;
    break;

  case  16:
    s.append("  board:  BANDAI-LZ93D50\n");
    s.append("    chip type=LZ93D50\n");
    if(!iNes2) prgnvram = 256;
    eepromMapper = true;
    break;

  case  18:
    s.append("  board:  JALECO-JF-23A\n");
    s.append("    chip type=SS88006\n");
    break;

  case  19:
    s.append("  board:  NAMCO-163\n");
    s.append("    chip type=163\n");
    if(!iNes2) prgram = 8192;
    break;

  case  21:
    switch(submapper) {
      case 0: case 1:
        s.append("  board:  KONAMI-VRC-4\n");
        s.append("    chip type=VRC4\n");
        s.append("      pinout a0=1 a1=2\n");
        break;
      case 2:
        s.append("  board:  KONAMI-VRC-4\n");
        s.append("    chip type=VRC4\n");
        s.append("      pinout a0=6 a1=7\n");
        break;
    }
    if(!iNes2) prgram = 8192;
    break;

  case  22:
    s.append("  board:  KONAMI-VRC-2A\n");
    s.append("    chip type=VRC2\n");
    s.append("      pinout a0=1 a1=0\n");
    break;

  case  23:
    switch(submapper) {
      case 0: case 1:
        s.append("  board:  KONAMI-VRC-4\n");
        s.append("    chip type=VRC2\n");
        s.append("      pinout a0=0 a1=1\n");
        break;
      case 2:
        s.append("  board:  KONAMI-VRC-4\n");
        s.append("    chip type=VRC2\n");
        s.append("      pinout a0=2 a1=3\n");
        break;
      case 3:
        s.append("  board:  KONAMI-VRC-2\n");
        s.append("    chip type=VRC2\n");
        s.append("      pinout a0=0 a1=1\n");
        break;
    }
    if(!iNes2) prgram = 8192;
    break;

  case  24:
    s.append("  board:  KONAMI-VRC-6\n");
    s.append("    chip type=VRC6\n");
    s.append("      pinout a0=0 a1=1\n");
    break;

  case  25:
    switch(submapper) {
      case 0: case 1:
        s.append("  board:  KONAMI-VRC-4\n");
        s.append("    chip type=VRC4\n");
        s.append("      pinout a0=1 a1=0\n");
        break;
      case 2:
        s.append("  board:  KONAMI-VRC-4\n");
        s.append("    chip type=VRC4\n");
        s.append("      pinout a0=3 a1=2\n");
        break;
      case 3:
        s.append("  board:  KONAMI-VRC-2\n");
        s.append("    chip type=VRC2\n");
        s.append("      pinout a0=1 a1=0\n");
        break;
    }
    if(!iNes2) prgram = 8192;
    break;

  case  26:
    s.append("  board:  KONAMI-VRC-6\n");
    s.append("    chip type=VRC6\n");
    s.append("      pinout a0=1 a1=0\n");
    if(!iNes2) prgram = 8192;
    break;

  case  28:
    s.append("  board:  ACTION53\n");
    break;

  case  30:
    s.append("  board:  UNROM-512\n");
    s.append("    mirror mode=", mirror == 0 ? "horizontal" : (mirror == 1 ? "vertical" : (mirror == 2 ? "pcb" : "external")), "\n");
    prgromFlash = battery;
    break;

  case  31:
    s.append("  board:  INL-NSF\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  32:
    s.append("  board:  IREM-G101\n");
    s.append("    chip type=G101\n");
    if(!iNes2) prgram = 8192;
    break;

  case  33:
    s.append("  board:  TAITO-TC0190\n");
    s.append("    chip type=TC0190\n");
    break;

  case  34:
    if(submapper == 0 && chrrom != 0 || submapper == 1) {
      s.append("  board:  AVE-NINA-001\n");
      if(!iNes2) prgram = 8192;
    } else {
      s.append("  board:  HVC-BNROM\n");
      s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    }
    break;

  case  35:
    s.append("  board:  UNL-SC-127\n");
    if(!iNes2) prgram = 8192;
    break;

  case  37:
    s.append("  board:  PAL-ZZ\n");
    s.append("    chip type=MMC3B\n");
    break;

  case  47:
    s.append("  board:  NES-QJ\n");
    s.append("    chip type=MMC3B\n");
    break;

  case  48:
    s.append("  board:  TAITO-TC0690\n");
    s.append("    chip type=TC0690\n");
    break;

  case  64:
    s.append("  board:  TENGEN-800032\n");
    s.append("    chip type=RAMBO-1\n");
    break;

  case  65:
    s.append("  board:  IREM-H3001\n");
    s.append("    chip type=H3001\n");
    break;

  case  66:
    s.append("  board:  HVC-GNROM\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  67:
    s.append("  board:  SUNSOFT-3\n");
    break;

  case  68:
    s.append("  board:  SUNSOFT-4\n");
    if(!iNes2) prgram = 8192;
    break;

  case  69:
    s.append("  board:  SUNSOFT-5B\n");
    s.append("    chip type=5B\n");
    if(!iNes2) prgram = 8192;
    break;

  case  70:
    s.append("  board:  BANDAI-74161\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  71:
    if(submapper == 1) {
      s.append("  board:  CAMERICA-BF9097\n");
    } else {
      s.append("  board:  CAMERICA-BF9093\n");
      s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    }
    break;

  case  72:
    s.append("  board:  JALECO-JF-17\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  73:
    s.append("  board:  KONAMI-VRC-3\n");
    s.append("    chip type=VRC3\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    if(!iNes2) prgram = 8192;
    break;

  case  75:
    s.append("  board:  KONAMI-VRC-1\n");
    s.append("    chip type=VRC1\n");
    break;

  case  76:
    s.append("  board:  NAMCO-3446\n");
    s.append("    chip type=118\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  77:
    s.append("  board:  IREM-LROG017\n");
    if(!iNes2) chrram = 8192;
    break;

  case  78:
    s.append("  board:  JALECO-JF-16\n");
    break;

  case  79:
    s.append("  board:  AVE-NINA-06\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  80:
    s.append("  board:  TAITO-X1-005\n");
    s.append("    chip type=X1-005\n");
    if (!iNes2) prgram = 128;
    break;

  case  82:
    s.append("  board:  TAITO-X1-017\n");
    s.append("    chip type=X1-017\n");
    if (!iNes2) prgram = 5120;
    break;

  case  85:
    s.append("  board:  KONAMI-VRC-7\n");
    s.append("    chip type=VRC7\n");
    switch(submapper) {
      case 0: case 2:
        s.append("      pinout a0=4\n");
        break;
      case 1:
        s.append("      pinout a0=3\n");
        break;
    }
    if(!iNes2) prgram = 8192;
    break;

  case  86:
    s.append("  board:  JALECO-JF-13\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  87:
    s.append("  board:  JALECO-JF-05\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  88:
    s.append("  board:  NAMCO-3433\n");
    s.append("    chip type=118\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  89:
    s.append("  board:  SUNSOFT-2\n");
    break;

  case  90:
    s.append("  board:  UNL-JY-COMPANY-A\n");
    break;

  case  92:
    s.append("  board:  JALECO-JF-19\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  93:
    s.append("  board:  SUNSOFT-2\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  94:
    s.append("  board:  HVC-UN1ROM\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case  95:
    s.append("  board:  NAMCO-3425\n");
    s.append("    chip type=118\n");
    break;

  case  96:
    s.append("  board:  BANDAI-OEKA\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    if(!iNes2) chrram = 32768;
    break;

  case  97:
    s.append("  board:  IREM-TAM-S1\n");
    s.append("    chip type=TAM-S1\n");
    break;

  case 111:
    s.append("  board:  GTROM\n");
    prgromFlash = true;
    if(!iNes2) chrram = 16384;
    break;

  case 118:
    s.append("  board:  HVC-TKSROM\n");
    s.append("    chip type=MMC3B\n");
    if(!iNes2) prgram = 8192;
    break;

  case 119:
    s.append("  board:  HVC-TQROM\n");
    s.append("    chip type=MMC3B\n");
    if(!iNes2) chrram = 8192;
    break;

  case  132:
    s.append("  board:  TXC-22211A\n");
    break;

  case  140:
    s.append("  board:  JALECO-JF-11\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case 148:
    s.append("  board:  UNL-SA-0037\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case 150:
    s.append("  board:  UNL-Sachen-74LS374N\n");
    break;

  case 152:
    s.append("  board:  BANDAI-74161A\n");
    break;

  case 153:
    s.append("  board:  BANDAI-LZ93D50\n");
    s.append("    chip type=LZ93D50\n");
    if(!iNes2) prgram = 8192;
    break;

  case 154:
    s.append("  board:  NAMCO-3453\n");
    s.append("    chip type=118\n");
    break;

  case 155:
    s.append("  board:  HVC-SXROM\n");
    s.append("    chip type=MMC1A\n");
    if(!iNes2) prgram = 8192;
    break;

  case 157:
    s.append("  board:  BANDAI-DATACH\n");
    s.append("    chip type=LZ93D50\n");
    //NES 2.0 describes the cartridge EEPROM, not Datach's internal 256 bytes.
    externalEEPROM = iNes2 ? prgnvram == 128 : battery;
    prgnvram = 256;
    eepromMapper = true;
    break;

  case 158:
    s.append("  board:  TENGEN-800037\n");
    s.append("    chip type=RAMBO-1\n");
    break;

  case 159:
    s.append("  board:  BANDAI-LZ93D50\n");
    s.append("    chip type=LZ93D50\n");
    if(!iNes2) prgnvram = 128;
    eepromMapper = true;
    break;

  case 172:
    s.append("  board:  TXC-22211B\n");
    break;

  case 173:
    s.append("  board:  TXC-22211C\n");
    break;

  case 180:
    s.append("  board:  HVC-UNROMA\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case 184:
    s.append("  board:  SUNSOFT-1\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case 185:
    s.append("  board:  HVC-CNROM-SEC\n");
    s.append("    chip type=SECURITY key=0x11\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case 188:
    s.append("  board:  BANDAI-KARAOKE\n");
    break;

  case 206:
    s.append("  board:  NAMCO-118\n");
    s.append("    chip type=118\n");
    s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    break;

  case 207:
    s.append("  board:  TAITO-X1-005A\n");
    s.append("    chip type=X1-005\n");
    if (!iNes2) prgram = 128;
    break;

  case 209:
    s.append("  board:  UNL-JY-COMPANY-C\n");
    break;

  case 210:
    s.append("  board:  NAMCO-340\n");
    s.append("    chip type=340\n");
    break;

  case 211:
    s.append("  board:  UNL-JY-COMPANY-B\n");
    break;

  case 218:
    s.append("  board:  MAGICFLOOR\n");
    s.append("    pinout va10=", 10 + (mirror < 2 ? mirror ^ 1 : mirror), "\n");
    break;

  case 228:
    s.append("  board:  MLT-ACTION52\n");
    break;

  case 225:
  case 255:
    s.append("  board:  UNL-BMC-128\n");
    break;

  case 229:
    s.append("  board:  UNL-BMC-32\n");
    break;

  case 232:
    if(submapper == 1) {
      s.append("  board:  CAMERICA-BF9096A\n");
      s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    } else {
      s.append("  board:  CAMERICA-BF9096\n");
      s.append("    mirror mode=", !mirror ? "horizontal" : "vertical", "\n");
    }
    break;

  case 243:
    s.append("  board:  UNL-Sachen-74LS374NA\n");
    break;
  }

  u32 eeprom = 0u;
  if(eepromMapper) {
    eeprom = prgnvram;
  } else {
    prgram += prgnvram;
  }
  prgnvram = 0u;
  chrram += chrnvram;
  chrnvram = 0u;

  s.append("    memory\n");
  s.append("      type: ROM\n");
  s.append("      size: 0x10\n");
  s.append("      content: iNES\n");
  s.append("      data: ", string{}, "\n");

  if(prgrom) {
    s.append("    memory\n");
    if(prgromFlash) s.append("      type: Flash\n");
    else                s.append("      type: ROM\n");
    s.append("      size: 0x", hex(prgrom), "\n");
    s.append("      content: Program\n");
  }

  if(prgram) {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x", hex(prgram), "\n");
    s.append("      content: Save\n");
  }

  if(chrrom) {
    s.append("    memory\n");
    s.append("      type: ROM\n");
    s.append("      size: 0x", hex(chrrom), "\n");
    s.append("      content: Character\n");
  }

  if(chrram) {
    s.append("    memory\n");
    s.append("      type: RAM\n");
    s.append("      size: 0x", hex(chrram), "\n");
    s.append("      content: Character\n");
    s.append("      volatile\n");
  }

  if(eeprom) {
    s.append("    memory\n");
    s.append("      type: EEPROM\n");
    s.append("      size: 0x", hex(eeprom), "\n");
    s.append("      content: Save\n");
  }

  if(externalEEPROM) {
    s.append("    memory\n");
    s.append("      type: EEPROM\n");
    s.append("      size: 0x80\n");
    s.append("      content: External\n");
  }

  return s;
}


}
