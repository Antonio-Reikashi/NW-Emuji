// Copyright (c) 2026- PPSSPP Project.

// This program is free software: you can redistribute it and/or modify
// it under the terms of the GNU General Public License as published by
// the Free Software Foundation, version 2.0 or later versions.

// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License 2.0 for more details.

// A copy of the GPL 2.0 should have been included with the program.
// If not, see http://www.gnu.org/licenses/

// Official git repository and contact information can be found at
// https://github.com/hrydgard/ppsspp and http://www.ppsspp.org/.

#include <algorithm>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string_view>
#include <thread>

#include "zlib.h"

#include "Common/Data/Text/I18n.h"
#include "Common/File/DirListing.h"
#include "Common/File/FileUtil.h"
#include "Common/File/Path.h"
#include "Common/Log.h"
#include "Common/StringUtils.h"
#include "Common/System/OSD.h"
#include "Common/Thread/ThreadUtil.h"
#include "Core/Config.h"
#include "Core/ELF/ParamSFO.h"
#include "Core/ELF/PBPReader.h"
#include "Core/ELF/PrxDecrypter.h"
#include "Core/FileSystems/BlockDevices.h"
#include "Core/FileSystems/ISOFileSystem.h"
#include "Core/FileSystems/MetaFileSystem.h"
#include "Core/Loaders.h"
#include "Core/System.h"
#include "Core/Util/PSARUnpack.h"

#include "ext/libkirk/kirk_engine.h"

// A PSAR record is [header][entry], where the header is 0x150 bytes of PRX-style encryption
// metadata and the entry is 0x110 bytes describing one file. Pre-decrypted archives (rare, and
// only produced by other tools) have no header at all.
static const u32 PSAR_MAGIC = 0x52415350;  // "PSAR"
static const u32 PSAR_DECRYPTED_MARKER = 0x2C333333;
static const u32 PSAR_ENTRY_SIZE = 0x110;
static const u32 PSAR_HEADER_SIZE = 0x150;
// The KIRK CMD7 key the "demangle" step below uses. Same for every firmware.
static const int PSAR_DEMANGLE_KEYSEED = 0x55;
// Sanity bound on the sizes we take from the archive, so a corrupt one can't ask for a huge
// allocation. No file inside an updater comes close.
static const u32 PSAR_MAX_ENTRY_BYTES = 64 * 1024 * 1024;
// Same idea for the archive itself. The biggest official updater is a few tens of MB.
static const s64 PSAR_MAX_DISC_FILE_BYTES = 256 * 1024 * 1024;

const char *PSARCompressionToString(PSARCompression c) {
	switch (c) {
	case PSARCompression::None: return "none";
	case PSARCompression::Zlib: return "zlib";
	case PSARCompression::KL4E: return "KL4E";
	case PSARCompression::KL3E: return "KL3E";
	case PSARCompression::LZR: return "LZR";
	default: return "unknown";
	}
}

static u32 ReadU32(const u8 *p) {
	u32 value;
	memcpy(&value, p, sizeof(value));
	return value;
}

static u16 ReadU16(const u8 *p) {
	u16 value;
	memcpy(&value, p, sizeof(value));
	return value;
}

static PSARCompression DetectCompression(const u8 *data, size_t size) {
	if (size < 4) {
		return PSARCompression::Unknown;
	}
	// Standard zlib stream: CM=8, CINFO=7, then the check byte.
	if (data[0] == 0x78 && data[1] == 0x9C) {
		return PSARCompression::Zlib;
	}
	if (!memcmp(data, "KL4E", 4)) {
		return PSARCompression::KL4E;
	}
	if (!memcmp(data, "KL3E", 4)) {
		return PSARCompression::KL3E;
	}
	if (!memcmp(data, "2RLZ", 4)) {
		return PSARCompression::LZR;
	}
	return PSARCompression::Unknown;
}

// Turns a name out of the archive into a path relative to the output directory:
// "flash0:/font/ltn0.pgf" becomes "flash0/font/ltn0.pgf". Returns false for anything that could
// escape the output directory - these names come from a file we didn't write.
static bool RelativePathFromEntryName(std::string_view name, std::string *out) {
	std::string path(name);
	if (path.empty()) {
		return false;
	}
	for (size_t i = 0; i < path.size(); i++) {
		if (path[i] == ':' || path[i] == '\\') {
			path[i] = '/';
		}
	}
	// Collapse the "flash0:/" -> "flash0//" the above just produced, and any other doubles.
	std::string cleaned;
	cleaned.reserve(path.size());
	for (size_t i = 0; i < path.size(); i++) {
		if (path[i] == '/' && (cleaned.empty() || cleaned.back() == '/')) {
			continue;
		}
		cleaned.push_back(path[i]);
	}
	if (cleaned.empty()) {
		return false;
	}
	// No traversal, no absolute paths, no drive letters - all of which would land outside outputDir.
	if (cleaned.find("..") != std::string::npos) {
		return false;
	}
	*out = cleaned;
	return true;
}

// An entry name is either a real path or a short token that only the archive's own file lists can
// resolve. 1.x and 2.x archives skip the lists and name entries outright: "flash0:/...", but also
// "flash1:/..." and "ipl:/psp_nandipl.bin", so rather than keep a list of devices, take the "<dev>:/"
// shape as the tell. 3.x's grouped short names ("com:00123") have a colon but no slash after it,
// which is what keeps them out.
static bool EntryNameIsRealPath(std::string_view name) {
	return name.find(":/") != std::string_view::npos;
}

// 6.x file lists write "flash0:/font/x.pgf", 3.x writes "flash0/font/x.pgf" for the same thing.
// Settle on the first, so callers only have to know one form - a prefix filter of "flash0:/font/"
// has to work whatever the firmware.
static std::string CanonicalFlashPath(std::string_view name) {
	if (name.size() > 6 && startsWithNoCase(name, "flash") && name[5] >= '0' && name[5] <= '9' && name[6] == '/') {
		return std::string(name.substr(0, 6)) + ":" + std::string(name.substr(6));
	}
	return std::string(name);
}


const char *PSPModelGenerationToString(PSPModelGeneration generation) {
	switch (generation) {
	case PSPModelGeneration::Any: return "any";
	case PSPModelGeneration::PSP_1000: return "01g";
	case PSPModelGeneration::PSP_2000: return "02g";
	case PSPModelGeneration::PSP_3000: return "03g";
	case PSPModelGeneration::PSP_4000: return "04g";
	case PSPModelGeneration::PSP_N1000: return "05g";
	case PSPModelGeneration::PSP_6000: return "06g";
	case PSPModelGeneration::PSP_7000: return "07g";
	case PSPModelGeneration::PSP_9000: return "09g";
	case PSPModelGeneration::PSP_11000: return "11g";
	default: return "unknown";
	}
}

PSPModelGeneration EmulatedModelGeneration() {
	return g_Config.iPSPModel == PSP_MODEL_FAT ? PSPModelGeneration::PSP_1000 : PSPModelGeneration::PSP_2000;
}

bool PSPModelGenerationFromString(std::string_view name, PSPModelGeneration *generation) {
	if (equalsNoCase(name, "any")) {
		*generation = PSPModelGeneration::Any;
		return true;
	}
	// "03g" and a bare "3" both work.
	std::string_view digits = name;
	if (digits.size() > 1 && (digits.back() == 'g' || digits.back() == 'G')) {
		digits.remove_suffix(1);
	}
	if (digits.empty() || digits.size() > 2) {
		return false;
	}
	int value = 0;
	for (char c : digits) {
		if (c < '0' || c > '9') {
			return false;
		}
		value = value * 10 + (c - '0');
	}
	if (value < 0 || value > (int)PSPModelGeneration::MAX) {
		return false;
	}
	*generation = (PSPModelGeneration)value;
	return true;
}


// Where a disc keeps its updater, relative to the root. Both files are unwrapped: DATA.BIN is the
// bare archive, with no PBP around it, and EBOOT.BIN next to it is the updater executable we have
// no use for. Reachable either by opening the image ourselves or, while a game is running, as
// disc0: - hence the prefixes rather than whole paths.
static const char *UPDATE_DIR_SUFFIX = "PSP_GAME/SYSDIR/UPDATE";
static const char *UPDATE_PSAR_SUFFIX = "PSP_GAME/SYSDIR/UPDATE/DATA.BIN";
static const char *UPDATE_SFO_SUFFIX = "PSP_GAME/SYSDIR/UPDATE/PARAM.SFO";

// A disc updater's PARAM.SFO titles itself "PSP(tm) Update ver 3.95"; we want the number.
std::string VersionFromUpdaterTitle(std::string_view title) {
	const size_t space = title.rfind(' ');
	if (space != std::string_view::npos) {
		return std::string(title.substr(space + 1));
	}
	return std::string(title);
}

static std::string TitleFromSFO(const std::vector<u8> &sfo) {
	ParamSFOData paramSFO;
	if (sfo.empty() || !paramSFO.ReadSFO(sfo)) {
		return std::string();
	}
	return paramSFO.GetValueString("TITLE");
}

static std::string VersionFromSFO(const std::vector<u8> &sfo) {
	const std::string title = TitleFromSFO(sfo);
	if (title.empty()) {
		return std::string();
	}
	return VersionFromUpdaterTitle(title);
}

// Opens filename as a disc image, if it is one. Returns null otherwise, which is the normal
// outcome for a PBP or a loose DATA.BIN.
static ISOFileSystem *OpenDisc(const Path &filename, FileLoader *loader, IHandleAllocator *hAlloc) {
	std::string blockError;
	std::shared_ptr<BlockDevice> device(ConstructBlockDevice(loader, &blockError));
	if (!device) {
		return nullptr;
	}
	ISOFileSystem *iso = new ISOFileSystem(hAlloc, device);
	if (!iso->GetFileInfo("/" + std::string(UPDATE_DIR_SUFFIX)).exists) {
		delete iso;
		return nullptr;
	}
	return iso;
}

static bool ReadWholeFile(IFileSystem *fs, const char *path, std::vector<u8> *out) {
	const PSPFileInfo info = fs->GetFileInfo(path);
	if (!info.exists || info.size == 0 || info.size > PSAR_MAX_DISC_FILE_BYTES) {
		return false;
	}
	const int handle = fs->OpenFile(path, FILEACCESS_READ);
	if (handle < 0) {
		return false;
	}
	out->resize((size_t)info.size);
	const size_t read = fs->ReadFile(handle, out->data(), info.size);
	fs->CloseFile(handle);
	if (read != (size_t)info.size) {
		out->clear();
		return false;
	}
	return true;
}

// Just the first few bytes, for a magic check. ReadWholeFile isn't an option when the file we're
// sniffing can be a hundred megabytes.
static bool ReadFileMagic(IFileSystem *fs, const std::string &path, u8 *out, size_t size) {
	const int handle = fs->OpenFile(path, FILEACCESS_READ);
	if (handle < 0) {
		return false;
	}
	const size_t read = fs->ReadFile(handle, out, size);
	fs->CloseFile(handle);
	return read == size;
}

// Pulls the archive out of whatever this is - see the header for the shapes we accept.
static bool ReadUpdaterPSAR(const Path &filename, std::vector<u8> *psar, std::string *sfoVersion, std::string *error) {
	FileLoader *loader = ConstructFileLoader(filename);
	if (!loader || !loader->Exists()) {
		*error = "Couldn't open " + filename.ToString();
		delete loader;
		return false;
	}

	SequentialHandleAllocator hAlloc;
	if (ISOFileSystem *disc = OpenDisc(filename, loader, &hAlloc)) {
		// A game disc with an updater on it.
		std::vector<u8> sfo;
		if (sfoVersion && ReadWholeFile(disc, ("/" + std::string(UPDATE_SFO_SUFFIX)).c_str(), &sfo)) {
			*sfoVersion = VersionFromSFO(sfo);
		}
		const bool ok = ReadWholeFile(disc, ("/" + std::string(UPDATE_PSAR_SUFFIX)).c_str(), psar);
		delete disc;
		delete loader;
		if (!ok) {
			*error = "No updater on the disc " + filename.ToString();
			return false;
		}
		INFO_LOG(Log::Loader, "Found a %d byte updater on the disc %s", (int)psar->size(), filename.c_str());
		return true;
	}

	u8 magic[4]{};
	loader->ReadAt(0, sizeof(magic), magic);

	if (!memcmp(magic, "\0PBP", 4)) {
		// A downloaded updater.
		PBPReader pbp(loader);
		std::vector<u8> sfo;
		if (sfoVersion && pbp.IsValid() && pbp.GetSubFile(PBP_PARAM_SFO, &sfo)) {
			*sfoVersion = VersionFromSFO(sfo);
		}
		const bool ok = pbp.IsValid() && pbp.GetSubFile(PBP_UNKNOWN_PSAR, psar);
		delete loader;
		if (!ok || psar->size() < 0x40) {
			*error = "No DATA.PSAR in " + filename.ToString();
			return false;
		}
		INFO_LOG(Log::Loader, "Found a %d byte DATA.PSAR in %s", (int)psar->size(), filename.c_str());
		return true;
	}

	if (ReadU32(magic) == PSAR_MAGIC) {
		// A disc updater's DATA.BIN, or an archive someone already pulled out.
		const s64 size = loader->FileSize();
		if (size < 0x40 || size > PSAR_MAX_DISC_FILE_BYTES) {
			*error = "Bad PSAR size in " + filename.ToString();
			delete loader;
			return false;
		}
		psar->resize((size_t)size);
		const size_t read = loader->ReadAt(0, psar->size(), psar->data());
		delete loader;
		if (read != psar->size()) {
			*error = "Couldn't read " + filename.ToString();
			return false;
		}
		INFO_LOG(Log::Loader, "Found a %d byte bare PSAR: %s", (int)psar->size(), filename.c_str());
		return true;
	}

	delete loader;
	*error = filename.ToString() + " isn't an updater, a PSAR or a disc with one on it";
	return false;
}

// Adds up everything under a directory. Returns false if the directory isn't there at all, which
// is how the caller tells "no firmware" from "an empty one".
static bool ScanDirRecursive(const Path &dir, int *fileCount, u64 *totalSize) {
	std::vector<File::FileInfo> files;
	if (!File::GetFilesInDir(dir, &files)) {
		return false;
	}
	for (const File::FileInfo &file : files) {
		if (file.isDirectory) {
			ScanDirRecursive(file.fullName, fileCount, totalSize);
		} else {
			(*fileCount)++;
			*totalSize += file.size;
		}
	}
	return true;
}

// Whether a directory holds anything at all, without walking into it. flash0's contents are always
// in subdirectories (font/, kd/, vsh/, ...), so one listing settles "is anything installed".
static bool DirHasEntries(const Path &dir) {
	std::vector<File::FileInfo> files;
	return File::GetFilesInDir(dir, &files) && !files.empty();
}

static int CountFilesInDir(const Path &dir) {
	std::vector<File::FileInfo> files;
	if (!File::GetFilesInDir(dir, &files)) {
		return 0;
	}
	int count = 0;
	for (const File::FileInfo &file : files) {
		if (!file.isDirectory) {
			count++;
		}
	}
	return count;
}

// flash0:/vsh/etc/version.txt, as the firmware itself writes it:
//   release:6.60:
//   build:5455,0,3,1,0:builder@vsh-build6
//   system:57716@release_660,0x06060010:
//   vsh:p6616@release_660,v58533@release_660,20110727:
//   target:1:WorldWide
// The date at the end of the vsh line is the only date in there, and the target line's last
// field is the region the firmware was built for.
static void ParseVersionTxt(std::string_view contents, InstalledFirmwareInfo *info) {
	std::vector<std::string_view> lines;
	SplitString(contents, '\n', lines);
	for (std::string_view line : lines) {
		line = StripSpaces(line);
		if (startsWith(line, "release:")) {
			std::string_view rest = line.substr(strlen("release:"));
			const size_t colon = rest.find(':');
			info->version = std::string(colon == std::string_view::npos ? rest : rest.substr(0, colon));
		} else if (startsWith(line, "vsh:")) {
			// The build date is the last comma-separated field, e.g. "...,20110727:".
			std::string_view rest = line.substr(strlen("vsh:"));
			if (!rest.empty() && rest.back() == ':') {
				rest = rest.substr(0, rest.size() - 1);
			}
			const size_t comma = rest.rfind(',');
			if (comma != std::string_view::npos) {
				const std::string_view date = rest.substr(comma + 1);
				if (date.size() == 8 && std::all_of(date.begin(), date.end(), [](char c) { return c >= '0' && c <= '9'; })) {
					info->buildDate = StringFromFormat("%.*s-%.*s-%.*s",
						4, date.data(), 2, date.data() + 4, 2, date.data() + 6);
				}
			}
		} else if (startsWith(line, "target:")) {
			const size_t colon = line.rfind(':');
			if (colon != std::string_view::npos && colon + 1 < line.size()) {
				info->target = std::string(line.substr(colon + 1));
			}
		}
	}
}

void ReadInstalledFirmwareInfo(const Path &nandRoot, InstalledFirmwareInfo *info, bool countFiles) {
	*info = InstalledFirmwareInfo{};

	const Path flash0 = nandRoot / "flash0";
	if (countFiles) {
		for (const char *dir : { "flash0", "flash1", "ipl" }) {
			ScanDirRecursive(nandRoot / dir, &info->fileCount, &info->totalSize);
		}
		info->anythingInstalled = info->fileCount > 0;
	} else {
		// Cheap equivalent: an install always has files under flash0, so one listing settles it.
		info->anythingInstalled = DirHasEntries(flash0);
	}
	if (!info->anythingInstalled) {
		return;
	}

	info->fontCount = CountFilesInDir(flash0 / "font");
	info->kernelModuleCount = CountFilesInDir(flash0 / "kd");
	info->hasVsh = File::Exists(flash0 / "vsh/module/vshmain.prx");

	std::string versionTxt;
	if (File::ReadTextFileToString(flash0 / "vsh/etc/version.txt", &versionTxt)) {
		ParseVersionTxt(versionTxt, info);
	}

	// 3.x names them nandipl_psp1000.bin and nandipl_psp2000.ipl (psp02h in 4.x), 5.x on nandipl_01g.bin
	// and so on. Older firmwares have one psp_ipl.bin or psp_nandipl.bin for every model.
	std::vector<File::FileInfo> ipls;
	File::GetFilesInDir(nandRoot / "ipl", &ipls);
	bool anyModelTagged = false;
	for (const File::FileInfo &ipl : ipls) {
		const std::string name = ipl.name;
		const bool for1000 = name.find("psp1000") != std::string::npos || name.find("_01g") != std::string::npos;
		const bool for2000 = name.find("psp2000") != std::string::npos || name.find("psp02h") != std::string::npos || name.find("_02g") != std::string::npos;
		info->forPSP1000 |= for1000;
		info->forPSP2000 |= for2000;
		anyModelTagged |= for1000 || for2000 || name.find("g.") != std::string::npos;
	}
	if (!anyModelTagged) {
		info->forPSP1000 = true;
		info->forPSP2000 = true;
	}
}

bool InstalledFirmwareFitsModel(const InstalledFirmwareInfo &info, int pspModel) {
	if (!info.hasVsh) {
		return true;
	}
	return pspModel == PSP_MODEL_FAT ? info.forPSP1000 : info.forPSP2000;
}

bool EraseInstalledFirmware(const Path &nandRoot, std::string *error) {
	bool success = true;
	for (const char *dir : { "flash0", "flash1", "ipl" }) {
		const Path path = nandRoot / dir;
		if (File::Exists(path) && !File::DeleteDirRecursively(path)) {
			ERROR_LOG(Log::Loader, "Failed to erase %s", path.c_str());
			if (error) {
				*error = "Couldn't erase " + path.ToString();
			}
			success = false;
		}
	}

	// Also reset the category version.
	g_Config.iSceRegCategoryVersion = 1;
	return success;
}

int SceRegCategoryVersionForFirmware(std::string_view version) {
	// The default of /REGISTRY/category_version in each firmware's registry schema, a table of
	// { name, type, size, default } entries in vsh/module/vshmain.prx (common_util.prx before 2.00).
	// When the stored version is below this, the shell writes the default of every key added since
	// that version (from 1, that includes umd_autoboot). One above it means a corrupt registry.
	static const struct {
		int firmware;  // The first firmware with this version, as FirmwareVersionToInt() gives it.
		int categoryVersion;
	} versions[] = {
		{ 100, 0x00 }, { 150, 0x01 }, { 200, 0x06 }, { 250, 0x13 }, { 260, 0x14 }, { 270, 0x1b },
		{ 280, 0x20 }, { 300, 0x26 }, { 310, 0x2c }, { 330, 0x31 }, { 350, 0x35 }, { 360, 0x36 },
		{ 370, 0x3b }, { 380, 0x3e }, { 395, 0x40 }, { 405, 0x43 }, { 420, 0x46 }, { 500, 0x4c },
		{ 550, 0x58 }, { 570, 0x61 }, { 600, 0x63 }, { 620, 0x64 }, { 630, 0x66 },
	};
	const int fw = FirmwareVersionToInt(version);
	if (fw < versions[0].firmware) {
		return 1;
	}
	int categoryVersion = versions[0].categoryVersion;
	for (const auto &v : versions) {
		if (fw >= v.firmware) {
			categoryVersion = v.categoryVersion;
		}
	}
	return categoryVersion;
}

int SceRegCategoryVersionAfterInstall(int storedVersion, int schemaVersion) {
	// A shell upgrades the registry itself at its first boot: it writes the default of every key added
	// since the stored version and stores its own (seen booting 3.71 and 6.61 on older versions). So an
	// upgrade leaves the stored version alone. A PSP can't be downgraded, and an older shell takes a newer
	// version for a corrupt registry, so a downgrade goes back to 1. Its first boot then rewrites every
	// key added since 1.50, which includes the theme, colour, wallpaper and UMD autoboot settings; the
	// language, nickname, button assignment, date and time keys are older and stay. Keeping a newer
	// shell's values across a downgrade and back broke the theme settings and then 6.61's boot (#22909).
	if (storedVersion > schemaVersion) {
		return 1;
	}
	return storedVersion;
}

int FirmwareVersionToInt(std::string_view version) {
	const size_t dot = version.find('.');
	if (dot == std::string_view::npos || dot == 0 || dot + 1 >= version.size()) {
		return 0;
	}
	int numeric = 0;
	for (size_t i = 0; i < version.size(); i++) {
		if (i == dot) {
			continue;
		}
		if (version[i] < '0' || version[i] > '9') {
			return 0;
		}
		numeric = numeric * 10 + (version[i] - '0');
	}
	if (version.size() - dot == 2) {  // One digit after the dot.
		numeric *= 10;
	} else if (version.size() - dot != 3) {
		return 0;
	}
	return numeric;
}

bool FirmwareVersionSupportsVSH(std::string_view version) {
	// Every firmware boots to an interactive XMB, checked one release at a time against all 39
	// versions that ship on a disc - 1.50 through 6.60 - plus the download-only 6.61. So the
	// only question left is whether this is a firmware at all: a fonts-only NAND has no version
	// and nothing to boot.
	//
	// The lower bound is a sanity check rather than a real limit. 1.50 is the oldest firmware
	// there is, so anything below it isn't a version string we wrote.
	return FirmwareVersionToInt(version) >= 150;
}

// Measured by booting Bourne Supremacy with auto-start on: 2.71 through 6.61 reach its disc menu.
// 1.50, 2.00 and 2.60 crash in video_plugin or paf as soon as the disc is in the drive, and 2.50
// says the system software (version ".") is too old for it.
const char *const UMD_VIDEO_MIN_FIRMWARE = "2.71";

bool FirmwareVersionPlaysUmdVideo(std::string_view version) {
	return FirmwareVersionSupportsVSH(version) && FirmwareVersionToInt(version) >= FirmwareVersionToInt(UMD_VIDEO_MIN_FIRMWARE);
}

Path InstalledFirmwareFile(std::string_view flash0Path) {
	if (g_Config.nandRootDirectory.empty()) {
		return Path();
	}
	return g_Config.nandRootDirectory / "flash0" / flash0Path;
}

bool InstalledFirmwareHasFile(std::string_view flash0Path) {
	const Path path = InstalledFirmwareFile(flash0Path);
	return !path.empty() && File::Exists(path);
}

bool InstalledFirmwareRunsPS1Discs() {
	// The POPS managers PopsBoot knows for converted EBOOTs: 3.95 to 6.61. A version in between that it
	// doesn't know fails the boot with a message saying so.
	InstalledFirmwareInfo info;
	ReadInstalledFirmwareInfo(g_Config.nandRootDirectory, &info, false);
	const int version = FirmwareVersionToInt(info.version);
	return version >= 395 && version <= 661 && InstalledFirmwareHasFile("kd/popsman.prx");
}

Path GetUmdVideoVSHPath() {
	InstalledFirmwareInfo info;
	ReadInstalledFirmwareInfo(g_Config.nandRootDirectory, &info, false);
	if (!info.hasVsh || !FirmwareVersionPlaysUmdVideo(info.version)) {
		return Path();
	}
	return InstalledFirmwareFile("vsh/module/vshmain.prx");
}

Path GetVSHBootPath() {
	InstalledFirmwareInfo info;
	ReadInstalledFirmwareInfo(g_Config.nandRootDirectory, &info, false);
	if (!info.hasVsh || !FirmwareVersionSupportsVSH(info.version)) {
		return Path();
	}
	return InstalledFirmwareFile("vsh/module/vshmain.prx");
}

const char *const VSH_DISC_ID = "VSHM00000";

std::string GetVSHTitle(const Path &path, std::string *version) {
	if (!equalsNoCase(path.GetFilename(), "vshmain.prx")) {
		return std::string();
	}
	// The firmware it's from: flash0:/vsh/module/vshmain.prx has flash0:/vsh/etc/version.txt.
	InstalledFirmwareInfo info;
	std::string versionTxt;
	if (File::ReadTextFileToString(path.NavigateUp().NavigateUp() / "etc/version.txt", &versionTxt)) {
		ParseVersionTxt(versionTxt, &info);
	}
	if (version) {
		*version = info.version;
	}
	return info.version.empty() ? std::string("XMB") : "XMB " + info.version;
}

std::string BundledUpdateInfo::Describe() const {
	if (!present) {
		return std::string();
	}
	std::string desc = version.empty() ? "?" : version;
	if (mtime != 0) {
		const time_t t = (time_t)mtime;
		tm local{};
		localtime_r(&t, &local);
		desc += StringFromFormat(" (%04d-%02d-%02d)", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
	}
	return desc;
}

bool ReadBundledUpdateInfo(IFileSystem *fs, std::string_view pathPrefix, BundledUpdateInfo *info) {
	*info = BundledUpdateInfo{};

	const std::string psarPath = std::string(pathPrefix) + UPDATE_PSAR_SUFFIX;
	const PSPFileInfo psarFileInfo = fs->GetFileInfo(psarPath);
	if (!psarFileInfo.exists || psarFileInfo.size == 0) {
		return false;
	}

	// Check that the file is actually an updater.
	u8 magic[4]{};
	if (!ReadFileMagic(fs, psarPath, magic, sizeof(magic)) || ReadU32(magic) != PSAR_MAGIC) {
		DEBUG_LOG(Log::Loader, "Disc has a %lld byte %s, but it isn't a PSAR - ignoring it",
			(long long)psarFileInfo.size, UPDATE_PSAR_SUFFIX);
		return false;
	}

	info->present = true;
	info->archiveSize = psarFileInfo.size;
	// PSPFileInfo reports local time, since that's what the PSP wants. Back to UTC seconds -
	// mktime is the exact inverse of the localtime_r the file system used. Not every kind of
	// "disc" we can mount records a date at all, hence the check.
	if (psarFileInfo.mtime.tm_mday != 0) {
		tm local = psarFileInfo.mtime;
		const time_t t = mktime(&local);
		info->mtime = t == (time_t)-1 ? 0 : (s64)t;
	}

	std::vector<u8> sfo;
	if (ReadWholeFile(fs, (std::string(pathPrefix) + UPDATE_SFO_SUFFIX).c_str(), &sfo)) {
		info->title = TitleFromSFO(sfo);
		if (!info->title.empty()) {
			info->version = VersionFromUpdaterTitle(info->title);
		}
	}
	return true;
}

std::string ReadUpdaterVersion(const Path &filename) {
	std::vector<u8> psar;
	std::string version;
	std::string error;
	if (!ReadUpdaterPSAR(filename, &psar, &version, &error)) {
		return std::string();
	}
	return version;
}

// The mounted disc, i.e. the game that's running. Everything here goes through pspFileSystem
// rather than opening the image again - it's already open, and for a folder-based or otherwise
// unusual "disc" there may be no image to open.
static bool ReadFromMountedDisc(const char *suffix, std::vector<u8> *out) {
	if (pspFileSystem.ReadEntireFile(std::string("disc0:/") + suffix, *out, true) < 0) {
		out->clear();
		return false;
	}
	return !out->empty();
}

// Just the front of a file on the mounted disc. DATA.BIN is around a hundred MB, and the version
// we're after lives in its first record.
static bool ReadHeadFromMountedDisc(const char *suffix, size_t bytes, std::vector<u8> *out) {
	const int fd = pspFileSystem.OpenFile(std::string("disc0:/") + suffix, FILEACCESS_READ);
	if (fd < 0) {
		return false;
	}
	out->resize(bytes);
	const size_t read = pspFileSystem.ReadFile(fd, out->data(), (s64)bytes);
	pspFileSystem.CloseFile(fd);
	out->resize(std::min(read, bytes));
	return !out->empty();
}

// The version the archive declares about itself, which is in its first record - so this needs the
// front of DATA.BIN and nothing else. Worth having as a fallback because the PARAM.SFO sitting
// next to the updater is zero bytes long on a fair number of discs.
static std::string ReadUpdaterVersionFromArchiveHeader() {
	return std::string();
}

bool MountedDiscHasUpdater() {
	// Plenty of discs keep the updater's files with nothing in them: UMD Video discs ship a 0-byte
	// DATA.BIN next to a real PARAM.SFO, PSN releases zero-fill it. Only an actual archive counts.
	std::vector<u8> head;
	return ReadHeadFromMountedDisc(UPDATE_PSAR_SUFFIX, 4, &head) && head.size() == 4 && ReadU32(head.data()) == PSAR_MAGIC;
}

std::string ReadMountedDiscUpdaterVersion() {
	std::vector<u8> sfo;
	if (ReadFromMountedDisc(UPDATE_SFO_SUFFIX, &sfo)) {
		const std::string version = VersionFromSFO(sfo);
		if (!version.empty()) {
			return version;
		}
	}
	// No SFO, or an empty one - ask the archive itself.
	return ReadUpdaterVersionFromArchiveHeader();
}

// Keeps Android's media scanner out of the firmware.
static void CreateNoMediaFile(const Path &dir) {
#if PPSSPP_PLATFORM(ANDROID)
	const Path noMedia = dir / ".nomedia";
	if (!File::Exists(noMedia) && !File::CreateEmptyFile(noMedia)) {
		WARN_LOG(Log::Loader, "Couldn't create %s", noMedia.c_str());
	}
#endif
}

