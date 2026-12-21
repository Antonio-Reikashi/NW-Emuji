#include "Common/precompiled.h"
#include "Cafe/Filesystem/fsc.h"
#include "Cafe/OS/RPL/COSModule.h"
#include "Cafe/IOSU/iosu_types_common.h"
#include "Cafe/OS/libs/h264_avc/H264DecInternal.h"
#include "Cemu/napi/napi.h"
#include "Cemu/ncrypto/ncrypto.h"
#include "Cemu/nex/nex.h"
#include "Cemu/nex/nexFriends.h"
#include "config/CemuConfig.h"

void PPCRecompiler_init() {}
void PPCRecompiler_Shutdown() {}
void PPCRecompiler_Enable() {}
void PPCRecompiler_Disable() {}
void PPCRecompiler_allocateRange(uint32, uint32) {}
void NWCachedInterp_InvalidateRange(uint32 startAddr, uint32 endAddr);
void PPCRecompiler_invalidateRange(uint32 startAddr, uint32 endAddr) { NWCachedInterp_InvalidateRange(startAddr, endAddr); }
void PPCRecompiler_recompileIfUnvisited(uint32) {}
void PPCRecompiler_attemptEnter(struct PPCInterpreter_t*, uint32) {}
void PPCRecompiler_attemptEnterWithoutRecompile(struct PPCInterpreter_t*, uint32) {}

namespace H264
{
	H264DecoderBackend* CreateAVCDecoder() { return nullptr; }
}

void LatteOverlay_pushNotification(const std::string&, sint32) {}
void LatteOverlay_render(bool) {}
void LatteOverlay_updateStats(double, sint32, sint32) {}

namespace NAPI
{
	bool NAPI_MakeAuthInfoFromCurrentAccount(AuthInfo&) { return false; }
	ACTGetNexTokenResult ACT_GetNexToken_WithCache(AuthInfo&, uint64, uint16, uint32) { return {}; }
	ACTGetIndependentTokenResult ACT_GetIndependentToken_WithCache(AuthInfo&, uint64, uint16, std::string_view) { return {}; }
	ACTConvertNnidToPrincipalIdResult ACT_ACTConvertNnidToPrincipalId(AuthInfo&, std::string_view) { return {}; }
	std::optional<IDBEIconDataV0> IDBE_Request(NetworkService, uint64) { return std::nullopt; }
	NAPI_VersionListVersion_Result TAG_GetVersionListVersion(AuthInfo&) { return {}; }
	NAPI_VersionList_Result TAG_GetVersionList(AuthInfo&, std::string_view, uint32) { return {}; }
}

namespace NCrypto
{
	bool ETicketParser::parse(const uint8*, size_t) { return false; }
	CafeConsoleRegion SEEPROM_GetRegion() { return CafeConsoleRegion::EUR; }
	const char* GetCountryAsString(sint32) { return "NN"; }
}

void iosuCrypto_init() {}
sint32 iosuCrypt_checkRequirementsForOnlineMode(std::string& additionalErrorInfo) { additionalErrorInfo = "not available"; return -1; }
std::vector<const wchar_t*> iosuCrypt_getCertificateKeys() { return {}; }
std::vector<const wchar_t*> iosuCrypt_getCertificateNames() { return {}; }
uint8* iosuCrypto_getCertificateDataById(sint32, sint32* certificateSize) { if (certificateSize) *certificateSize = 0; return nullptr; }
uint8* iosuCrypto_getCertificatePrivateKeyById(sint32, sint32* certificateSize) { if (certificateSize) *certificateSize = 0; return nullptr; }

NexFriends::NexFriends(uint32, uint16, const char*, uint32, const char*, const char*, const char*, uint8*, const uint16*, uint8, nexPresenceV2&) { cemu_assert(false); }
NexFriends::~NexFriends() {}
std::string NexFriends::getAccountNameByPid(uint32) { return {}; }
int NexFriends::getPendingFriendRequestCount() { return 0; }
void NexFriends::getFriendPIDs(uint32*, uint32* pidCount, sint32, sint32, bool) { if (pidCount) *pidCount = 0; }
void NexFriends::getFriendRequestPIDs(uint32*, uint32* pidCount, sint32, sint32, bool, bool) { if (pidCount) *pidCount = 0; }
bool NexFriends::getFriendByPID(nexFriend&, uint32) { return false; }
bool NexFriends::getFriendRequestByPID(nexFriendRequest&, bool*, uint32) { return false; }
bool NexFriends::getFriendRequestByMessageId(nexFriendRequest&, bool*, uint64) { return false; }
bool NexFriends::isOnline() { return false; }
void NexFriends::getMyPreference(nexPrincipalPreference&) {}
void NexFriends::getMyComment(nexComment&) {}
void NexFriends::addFriendRequest(uint32, const char*, std::function<void(RpcErrorCode)>) {}
void NexFriends::requestPrincipleBaseInfoByPID(uint32*, sint32, const std::function<void(RpcErrorCode, std::span<nexPrincipalBasicInfo>)>&) {}
void NexFriends::removeFriend(uint32, std::function<void(RpcErrorCode)>) {}
void NexFriends::markFriendRequestsAsReceived(uint64*, sint32, std::function<void(RpcErrorCode)>) {}
void NexFriends::acceptFriendRequest(uint64, std::function<void(RpcErrorCode)>) {}
void NexFriends::deleteFriendRequest(uint64, std::function<void(RpcErrorCode)>) {}
bool NexFriends::updatePreferencesAsync(const nexPrincipalPreference, std::function<void(RpcErrorCode)>) { return false; }
bool NexFriends::updateCommentAsync(const nexComment, std::function<void(RpcErrorCode)>) { return false; }
void NexFriends::updateMyPresence(nexPresenceV2&) {}
void NexFriends::setNotificationHandler(void (*)(NOTIFICATION_TYPE, uint32)) {}
void NexFriends::update() {}

namespace
{
	class RemovedCOSModule : public COSModule
	{
	public:
		explicit RemovedCOSModule(std::string_view name) : m_name(name) {}
		std::string_view GetName() override { return m_name; }
	private:
		std::string_view m_name;
	};
	class RemovedIOSUModule : public IOSUModule {};
}

namespace nlibcurl { COSModule* GetModule() { static RemovedCOSModule m("nlibcurl"); return &m; } }
namespace nlibnss { COSModule* GetModule() { static RemovedCOSModule m("nlibnss"); return &m; } }
namespace nn::idbe { COSModule* GetModule() { static RemovedCOSModule m("nn_idbe"); return &m; } }
namespace nn::olv { COSModule* GetModule() { static RemovedCOSModule m("nn_olv"); return &m; } }
namespace nn::nfp
{
	COSModule* GetModule() { static RemovedCOSModule m("nn_nfp"); return &m; }
	uint32 NFCGetTagInfo(uint32, uint32, MPTR, void*) { return 0; }
}
namespace iosu::boss { IOSUModule* GetModule() { static RemovedIOSUModule m; return &m; } }
namespace iosu::ccr_nfc { IOSUModule* GetModule() { static RemovedIOSUModule m; return &m; } }

bool nnNfp_isInitialized() { return false; }
void nnNfp_update() {}
bool nnNfp_touchNfcTagFromFile(const fs::path&, uint32* nfcError) { if (nfcError) *nfcError = 0; return false; }

#include "Cafe/OS/libs/nsyshid/BackendEmulated.h"
namespace nsyshid::backend::emulated
{
	BackendEmulated::BackendEmulated() {}
	BackendEmulated::~BackendEmulated() {}
	bool BackendEmulated::IsInitialisedOk() { return false; }
	void BackendEmulated::AttachVisibleDevices() {}
}

std::atomic_int g_compiling_pipelines;
std::atomic_int g_compiling_pipelines_async;
std::atomic_uint64_t g_compiling_pipelines_syncTimeSum;
