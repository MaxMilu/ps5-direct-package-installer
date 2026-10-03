// SPDX-License-Identifier: GPL-3.0-or-later
// Host-only native service simulation; does not claim firmware compatibility.
#include "install_helper.hpp"
#include <cassert>
#include <cstdlib>
#include <cstring>
#include <signal.h>
#include <unistd.h>

static const MetaInfo* saved_metadata;
static PlayGoInfo* saved_playgo;
static int submissions;
static int polls;
static const char* mode() { const char* value = std::getenv("TEST_HELPER_MODE"); return value ? value : "ok"; }
extern "C" unsigned long kernel_get_ucred_authid(int) { return kInstallDebugAuthId; }
extern "C" int kernel_set_ucred_authid(int, unsigned long) { return 0; }
extern "C" int sceNetCtlInit() { return 0; }
extern "C" int sceUserServiceInitialize(int*) { return 0; }
extern "C" int sceNetInit() { return 0; }
extern "C" int sceAppInstUtilInitialize() { return 0; }
extern "C" int sceAppInstUtilTerminate() { return 0; }
extern "C" int sceAppInstUtilInstallByPackage(MetaInfo* metadata, SceAppInstallPkgInfo* info, PlayGoInfo* playgo) {
    assert(++submissions == 1);
    saved_metadata = metadata;
    saved_playgo = playgo;
    assert(std::strcmp(metadata->uri, "http://nas/pkg") == 0);
    assert(std::strcmp(metadata->ex_uri, "extended") == 0);
    assert(std::strcmp(metadata->playgo_scenario_id, "01") == 0);
    assert(std::strcmp(metadata->content_id, "TEST-CONTENT") == 0);
    assert(std::strcmp(metadata->content_name, "Test title") == 0);
    assert(std::strcmp(metadata->icon_url, "http://nas/icon") == 0);
    if (std::strcmp(mode(), "fail") == 0) return static_cast<int>(0x80B2116Fu);
    if (std::strcmp(mode(), "panic") == 0) raise(SIGSEGV);
    std::strcpy(info->content_id, "TEST-CONTENT");
    return 0;
}
extern "C" int sceAppInstUtilGetInstallStatus(const char*, SceAppInstallStatusInstalled* status) {
    assert(std::strcmp(saved_metadata->uri, "http://nas/pkg") == 0);
    assert(std::strcmp(saved_metadata->content_name, "Test title") == 0);
    assert(saved_playgo->unknown[0] == 0);
    ++polls;
    status->total_size = 100;
    if (std::strcmp(mode(), "partial") == 0 || polls == 1) {
        std::strcpy(status->status, "playable");
        status->downloaded_size = 10;
        return 0;
    }
    std::strcpy(status->status, "playable");
    status->downloaded_size = 100;
    status->promote_progress = 100;
    return 0;
}
