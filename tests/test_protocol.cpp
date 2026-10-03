// SPDX-License-Identifier: GPL-3.0-or-later
#define main singledpi_program_main
#include "../source/main.cpp"
#undef main
#include <cassert>

static std::uint32_t test_firmware = 0x05500000;
static int direct_calls;
static int helper_calls;
static int test_helper_result;
extern "C" std::uint32_t kernel_get_fw_version() { return test_firmware; }
extern "C" int sceAppInstUtilInstallByPackage(MetaInfo* metadata, SceAppInstallPkgInfo* info, PlayGoInfo*) {
    ++direct_calls; assert(std::strcmp(metadata->uri, "http://nas/pkg") == 0);
    std::strcpy(info->content_id, "TEST"); return 0;
}
extern "C" int sceKernelSendNotificationRequest(int, NotificationRequest*, std::size_t, int) { return 0; }
bool helper_is_busy() { return false; }
int helper_install(const MetaInfo& metadata, SceAppInstallPkgInfo& info, std::uint64_t) {
    ++helper_calls; assert(std::strcmp(metadata.uri, "http://nas/pkg") == 0);
    assert(std::strcmp(metadata.ex_uri, "extended") == 0);
    std::strcpy(info.content_id, "TEST"); return test_helper_result;
}
void helper_forget_status(const char*) {}
bool helper_status(const char*, SceAppInstallStatusInstalled&, int&) { return false; }
extern "C" int sceAppInstUtilGetInstallStatus(const char*, SceAppInstallStatusInstalled*) { return 0; }
CacheInfo cache_info() { return {}; }
bool cache_clear(std::uint64_t*) { return true; }
std::string cache_download_icon(const char*, const char*) { return {}; }

static std::string submit(const std::string& json, RuntimeState& runtime) {
    std::string input = json;
    json_t tokens[128]{};
    const json_t* object = json_create(input.data(), tokens, 128);
    assert(object);
    return install_package(object, runtime);
}
int main() {
    // A second process must not distribute requests with the first listener.
    const int first = create_server(0);
    assert(first >= 0);
    sockaddr_in endpoint{}; socklen_t length = sizeof(endpoint);
    assert(getsockname(first, reinterpret_cast<sockaddr*>(&endpoint), &length) == 0);
    const int port = ntohs(endpoint.sin_port);
    assert(create_server(port) < 0);
    close(first);
    const int replacement = create_server(port);
    assert(replacement >= 0);
    close(replacement);
    RuntimeState runtime;
    runtime.kstuff_available = runtime.authid_available = runtime.appinst_available = true;
    const auto json = R"({"url":"http://nas/pkg","ex_uri":"extended"})";
    assert(submit(json, runtime).find("\"res\":0") != std::string::npos);
    assert(direct_calls == 1 && helper_calls == 0);
    assert(capabilities_response(runtime).find("\"install_backend\":\"direct\"") != std::string::npos);
    assert(submit(R"({"url":"http://nas/pkg","ex_uri":"extended","install_backend":"helper"})", runtime).find("\"install_backend\":\"helper\"") != std::string::npos);
    assert(helper_calls == 1 && direct_calls == 1); // Explicit helper on 5.50.
    test_firmware = 0x13600000;
    assert(submit(json, runtime).find("\"install_backend\":\"helper\"") != std::string::npos);
    assert(helper_calls == 2);
    assert(submit(R"({"url":"http://nas/pkg","ex_uri":"extended","install_backend":"direct"})", runtime).find("\"res\":0") != std::string::npos);
    assert(direct_calls == 2);
    auto fields = parse_json_fields(R"({"url":"http://nas/pkg","ex_uri":"extended","install_backend":"direct"})");
    assert(fields["install_backend"] == "direct");
    assert(submit(single_dpi_install_json_from_fields(fields), runtime).find("\"res\":0") != std::string::npos);
    assert(direct_calls == 3);
    const std::string form = "POST / HTTP/1.1\r\nContent-Type: application/x-www-form-urlencoded\r\n\r\nurl=http%3A%2F%2Fnas%2Fpkg&ex_uri=extended&install_backend=direct";
    assert(handle_dpi_v2_http_request(form, runtime).find("SUCCESS:") != std::string::npos);
    assert(direct_calls == 4);
    test_helper_result = kHelperUnavailable;
    assert(submit(json, runtime).find("elfldr port 9021") != std::string::npos);
    assert(direct_calls == 4); // No hidden fallback or duplicate submission.
    assert(submit(R"({"url":"http://nas/pkg","install_backend":"bad"})", runtime).find("-2006") != std::string::npos);
    assert(diagnostics_response().find("\"filesystem\":\"PS5\"") != std::string::npos);
    assert(diagnostics_response().find("\"debug_log_enabled\":false") != std::string::npos);
    assert(handle_dpi_v2_http_request("GET /diagnostics HTTP/1.1\r\n\r\n", runtime).find("application/json") != std::string::npos);
    assert(handle_dpi_v2_http_request("GET /logs?log=../../passwd HTTP/1.1\r\n\r\n", runtime).find("unknown log name") != std::string::npos);
    assert(handle_dpi_v2_http_request("GET /logs?max_bytes=999999 HTTP/1.1\r\n\r\n", runtime).find("max_bytes must be") != std::string::npos);
    puts("PASS: exclusive listeners, low-firmware direct, high-firmware helper, explicit override, v2 JSON/form forwarding, loader error without fallback");
}
