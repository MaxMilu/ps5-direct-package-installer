// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "appinst.hpp"
#include <cstdint>

constexpr int kHelperUnavailable = -2001;
constexpr int kHelperDisconnected = -2002;
constexpr int kHelperTimeout = -2004;
constexpr int kHelperBusy = -2005;
constexpr int kHelperInvalidMetadata = -2006;
constexpr bool helper_default_for_firmware(std::uint32_t fw) {
    const auto major = (fw >> 24) & 0xffu;
    const auto minor = (fw >> 16) & 0xffu;
    const bool valid = major != 0 && (major >> 4) <= 9 && (major & 15) <= 9 &&
        (minor >> 4) <= 9 && (minor & 15) <= 9;
    return valid && fw >= 0x09600000u;
}
constexpr unsigned long kInstallDebugAuthId = 0x4800000000000006UL;
constexpr std::uint32_t kHelperMagic = 0x53445049;
constexpr std::uint32_t kHelperProtocolVersion = 2;
constexpr int kHelperIpcPort = 18843;
enum class HelperOp : std::uint32_t { Ready, Install, Status, Close };

// Fixed-size values only; pointers never cross the process boundary.
struct HelperRequest {
    std::uint32_t magic = kHelperMagic;
    std::uint32_t version = kHelperProtocolVersion;
    HelperOp op = HelperOp::Install;
    std::uint64_t request_id = 0;
    char uri[8192]{};
    char ex_uri[4096]{};
    char scenario[64]{};
    char content_id[48]{};
    char name[1024]{};
    char icon[4096]{};
};
struct HelperReply {
    std::uint32_t magic = kHelperMagic;
    std::uint32_t version = kHelperProtocolVersion;
    HelperOp op = HelperOp::Ready;
    int result = 0;
    int pid = -1;
    std::uint64_t request_id = 0;
    SceAppInstallPkgInfo info{};
    SceAppInstallStatusInstalled status{};
};

int helper_transfer(int fd, void* data, std::size_t size, bool sending, int timeout_ms);
void helper_log(const char* format, ...);
int helper_install(const MetaInfo& metadata, SceAppInstallPkgInfo& info, std::uint64_t request_id = 0);
bool helper_status(const char* content_id, SceAppInstallStatusInstalled& status, int& result);
bool helper_is_busy();
void helper_forget_status(const char* content_id);
