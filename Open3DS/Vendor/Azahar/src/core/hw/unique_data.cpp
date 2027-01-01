// Copyright 2025-2026 Citra Emulator Project / Azahar Emulator Project
// Licensed under GPLv2 or any later version
// Refer to the misc/licenses/gplv2.txt file included.

#include <cryptopp/sha.h>
#include "common/common_paths.h"
#include "common/file_derived.h"
#include "common/logging/log.h"
#include "core/file_sys/archive_systemsavedata.h"
#include "core/file_sys/certificate.h"
#include "core/file_sys/otp.h"
#include "core/hw/aes/key.h"
#include "core/hw/ecc.h"
#include "core/hw/rsa/rsa.h"
#include "core/hw/unique_data.h"
#include "core/loader/loader.h"

namespace HW::UniqueData {

static SecureInfoA secure_info_a;
static bool secure_info_a_signature_valid = false;
static bool secure_info_a_region_changed = false;
static LocalFriendCodeSeedB local_friend_code_seed_b;
static bool local_friend_code_seed_b_signature_valid = false;
static FileSys::OTP otp;
static FileSys::Certificate ct_cert;
static MovableSedFull movable;
static bool movable_signature_valid = false;

bool SecureInfoA::VerifySignature() const {
    auto sec_info_slot = HW::RSA::GetSecureInfoSlot();
    return sec_info_slot &&
           sec_info_slot.Verify(
               std::span<const u8>(reinterpret_cast<const u8*>(&body), sizeof(body)), signature);
}

bool LocalFriendCodeSeedB::VerifySignature() const {
    auto lfcs_slot = HW::RSA::GetLocalFriendCodeSeedSlot();
    return lfcs_slot &&
           HW::RSA::GetLocalFriendCodeSeedSlot().Verify(
               std::span<const u8>(reinterpret_cast<const u8*>(&body), sizeof(body)), signature);
}

bool MovableSed::VerifySignature() const {
    return lfcs.VerifySignature();
}

SecureDataLoadStatus LoadSecureInfoA() {
    if (secure_info_a.IsValid()) {
        if (!HW::RSA::GetSecureInfoSlot()) {
            return SecureDataLoadStatus::CannotValidateSignature;
        }
        return secure_info_a_signature_valid
                   ? SecureDataLoadStatus::Loaded
                   : (secure_info_a_region_changed ? SecureDataLoadStatus::RegionChanged
                                                   : SecureDataLoadStatus::InvalidSignature);
    }
    std::string file_path = GetSecureInfoAPath();
    if (!FileUtil::Exists(file_path)) {
        return SecureDataLoadStatus::NotFound;
    }
    FileUtil::IOFile file(file_path, "rb");
    if (!file.IsOpen()) {
        return SecureDataLoadStatus::IOError;
    }
    if (file.GetSize() != sizeof(SecureInfoA)) {
        return SecureDataLoadStatus::Invalid;
    }
    if (file.ReadBytes(&secure_info_a, sizeof(SecureInfoA)) != sizeof(SecureInfoA)) {
        secure_info_a.Invalidate();
        return SecureDataLoadStatus::IOError;
    }

    secure_info_a_region_changed = false;
    HW::AES::InitKeys();
    if (!HW::RSA::GetSecureInfoSlot()) {
        return SecureDataLoadStatus::CannotValidateSignature;
    }
    secure_info_a_signature_valid = secure_info_a.VerifySignature();
    if (!secure_info_a_signature_valid) {
        // Check if the file has been region changed
        SecureInfoA copy = secure_info_a;
        for (u8 orig_reg = 0; orig_reg < Region::COUNT; orig_reg++) {
            if (orig_reg == secure_info_a.body.region) {
                continue;
            }
            copy.body.region = orig_reg;
            if (copy.VerifySignature()) {
                secure_info_a_region_changed = true;
                LOG_WARNING(HW, "SecureInfo_A is region changed and its signature invalid");
                break;
            }
        }
        if (!secure_info_a_region_changed) {
            LOG_WARNING(HW, "SecureInfo_A signature check failed");
        }
    }

    return secure_info_a_signature_valid
               ? SecureDataLoadStatus::Loaded
               : (secure_info_a_region_changed ? SecureDataLoadStatus::RegionChanged
                                               : SecureDataLoadStatus::InvalidSignature);
}

SecureDataLoadStatus LoadLocalFriendCodeSeedB() {
    if (local_friend_code_seed_b.IsValid()) {
        if (!HW::RSA::GetLocalFriendCodeSeedSlot()) {
            return SecureDataLoadStatus::CannotValidateSignature;
        }
        return local_friend_code_seed_b_signature_valid ? SecureDataLoadStatus::Loaded
                                                        : SecureDataLoadStatus::InvalidSignature;
    }
    std::string file_path = GetLocalFriendCodeSeedBPath();
    if (!FileUtil::Exists(file_path)) {
        return SecureDataLoadStatus::NotFound;
    }
    FileUtil::IOFile file(file_path, "rb");
    if (!file.IsOpen()) {
        return SecureDataLoadStatus::IOError;
    }
    if (file.GetSize() != sizeof(LocalFriendCodeSeedB)) {
        return SecureDataLoadStatus::Invalid;
    }
    if (file.ReadBytes(&local_friend_code_seed_b, sizeof(LocalFriendCodeSeedB)) !=
        sizeof(LocalFriendCodeSeedB)) {
        local_friend_code_seed_b.Invalidate();
        return SecureDataLoadStatus::IOError;
    }

    HW::AES::InitKeys();
    if (!HW::RSA::GetLocalFriendCodeSeedSlot()) {
        return SecureDataLoadStatus::CannotValidateSignature;
    }
    local_friend_code_seed_b_signature_valid = local_friend_code_seed_b.VerifySignature();
    if (!local_friend_code_seed_b_signature_valid) {
        LOG_WARNING(HW, "LocalFriendCodeSeed_B signature check failed");
    }

    return local_friend_code_seed_b_signature_valid ? SecureDataLoadStatus::Loaded
                                                    : SecureDataLoadStatus::InvalidSignature;
}

SecureDataLoadStatus LoadOTP() {
    if (otp.Valid()) {
        return SecureDataLoadStatus::Loaded;
    }

    auto is_all_zero = [](const auto& arr) {
        return std::all_of(arr.begin(), arr.end(), [](auto x) { return x == 0; });
    };

    return SecureDataLoadStatus::NoCryptoKeys;
}

SecureDataLoadStatus LoadMovable() {
    if (movable.IsValid()) {
        if (!HW::RSA::GetLocalFriendCodeSeedSlot()) {
            return SecureDataLoadStatus::CannotValidateSignature;
        }
        return movable_signature_valid ? SecureDataLoadStatus::Loaded
                                       : SecureDataLoadStatus::InvalidSignature;
    }
    return SecureDataLoadStatus::NotFound;
}

std::string GetSecureInfoAPath() {
    return FileUtil::GetUserPath(FileUtil::UserPath::NANDDir) + "rw/sys/SecureInfo_A";
}

std::string GetLocalFriendCodeSeedBPath() {
    return FileUtil::GetUserPath(FileUtil::UserPath::NANDDir) + "rw/sys/LocalFriendCodeSeed_B";
}

std::string GetOTPPath() {
    return {};
}

std::string GetMovablePath() {
    return {};
}

SecureInfoA& GetSecureInfoA() {
    LoadSecureInfoA();

    return secure_info_a;
}

LocalFriendCodeSeedB& GetLocalFriendCodeSeedB() {
    LoadLocalFriendCodeSeedB();

    return local_friend_code_seed_b;
}

FileSys::Certificate& GetCTCert() {
    LoadOTP();

    return ct_cert;
}

FileSys::OTP& GetOTP() {
    LoadOTP();

    return otp;
}
MovableSedFull& GetMovableSed() {
    LoadMovable();

    return movable;
}
void InvalidateSecureData() {
    secure_info_a.Invalidate();
    local_friend_code_seed_b.Invalidate();
    otp.Invalidate();
    ct_cert.Invalidate();
    movable.Invalidate();
}

static bool GetUniqueCryptoFileKeyIV(std::vector<u8>& out_key, std::vector<u8>& out_iv,
                                     UniqueCryptoFileID id) {
    return false;
}

bool IsUniqueCryptoFile(FileUtil::IOFileBase* file, UniqueCryptoFileID id) {

    std::vector<u8> key(0x10);
    std::vector<u8> ctr(0x10);
    if (!GetUniqueCryptoFileKeyIV(key, ctr, id)) {
        return false;
    }

    return FileUtil::CryptoIOFile::IsCryptoIOFile(file, key, ctr);
}

std::unique_ptr<FileUtil::IOFileBase> OpenUniqueCryptoFile(
    std::unique_ptr<FileUtil::IOFileBase>&& underlying_file, const char openmode[],
    UniqueCryptoFileID id) {
    std::vector<u8> key(0x10);
    std::vector<u8> ctr(0x10);
    if (!GetUniqueCryptoFileKeyIV(key, ctr, id)) {
        return std::make_unique<FileUtil::NullIOFile>();
    }

    return std::make_unique<FileUtil::CryptoIOFile>(std::move(underlying_file), openmode, key, ctr);
}

std::unique_ptr<FileUtil::IOFileBase> OpenUniqueCryptoFile(const std::string& filename,
                                                           const char openmode[],
                                                           UniqueCryptoFileID id, int flags) {

    std::vector<u8> key(0x10);
    std::vector<u8> ctr(0x10);
    if (!GetUniqueCryptoFileKeyIV(key, ctr, id)) {
        return std::make_unique<FileUtil::NullIOFile>();
    }

    return std::make_unique<FileUtil::CryptoIOFile>(filename, openmode, key, ctr, flags);
}

bool IsFullConsoleLinked() {
    return GetOTP().Valid() && GetSecureInfoA().IsValid() && GetLocalFriendCodeSeedB().IsValid();
}

void UnlinkConsole() {
    // Remove all console unique data, as well as the act, nim and frd savefiles
    const std::string system_save_data_path =
        FileSys::GetSystemSaveDataContainerPath(FileUtil::GetUserPath(FileUtil::UserPath::NANDDir));
    constexpr std::array<std::array<u8, 8>, 3> save_data_ids{{
        {0x00, 0x00, 0x00, 0x00, 0x2C, 0x00, 0x01, 0x00},
        {0x00, 0x00, 0x00, 0x00, 0x32, 0x00, 0x01, 0x00},
        {0x00, 0x00, 0x00, 0x00, 0x38, 0x00, 0x01, 0x00},
    }};

    for (auto& id : save_data_ids) {
        const std::string final_path = FileSys::GetSystemSaveDataPath(system_save_data_path, id);
        FileUtil::DeleteDirRecursively(final_path, 2);
    }

    FileUtil::Delete(GetOTPPath());
    FileUtil::Delete(GetSecureInfoAPath());
    FileUtil::Delete(GetLocalFriendCodeSeedBPath());

    InvalidateSecureData();
}

} // namespace HW::UniqueData
