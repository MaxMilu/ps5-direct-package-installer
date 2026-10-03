// SPDX-License-Identifier: GPL-3.0-or-later
// One AppInst submission per process, following PS5 PKG Manager's issue #11 fix.
#include "install_helper.hpp"
#include "diagnostics.hpp"
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <unistd.h>

extern "C" int sceNetCtlInit();
extern "C" int sceUserServiceInitialize(int*);
extern "C" int sceNetInit();
extern "C" unsigned long kernel_get_ucred_authid(int);
extern "C" int kernel_set_ucred_authid(int, unsigned long);
extern "C" int sceAppInstUtilTerminate();

struct ParentWatch { int fd; std::atomic<bool> done{false}; };
static volatile sig_atomic_t phase = 0;
#ifdef SINGLEDPI_DEBUG_LOG
static int panic_fd = -1;
static void panic_handler(int number, siginfo_t* info, void*) {
    // Async-signal-safe: no formatting library, allocation, mutex or flock.
    char line[160]; std::size_t length = 0;
    auto text = [&](const char* value) { while (*value && length < sizeof(line)) line[length++] = *value++; };
    auto integer = [&](std::uintptr_t value, unsigned base) {
        char digits[32]; int count = 0;
        do { const auto digit = value % base; digits[count++] = static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10); value /= base; } while (value && count < 32);
        while (count && length < sizeof(line)) line[length++] = digits[--count];
    };
    text("PANIC pid="); integer(getpid(), 10); text(" signal="); integer(number, 10);
    text(" phase="); integer(phase, 10); text(" address=0x"); integer(reinterpret_cast<std::uintptr_t>(info ? info->si_addr : nullptr), 16);
    text("\n");
    if (panic_fd >= 0) { const auto n = write(panic_fd, line, length); (void)n; }
    _exit(128 + number);
}
#endif
static void* watch_parent(void* context) {
    auto& watch = *static_cast<ParentWatch*>(context);
    while (!watch.done.load()) {
        pollfd pfd{watch.fd, POLLIN, 0};
        if (poll(&pfd, 1, 100) > 0) {
            char byte;
            const auto n = recv(watch.fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
            if (n == 0 || (pfd.revents & (POLLHUP | POLLNVAL)) ||
                (n < 0 && errno != EINTR && errno != EAGAIN && errno != EWOULDBLOCK)) _exit(0);
            usleep(10000);
        }
    }
    return nullptr;
}

int main() {
    signal(SIGPIPE, SIG_IGN);
    diagnostic_log("event=helper_process_start version=%s build_id=%s build_time=%s ppid=%d", kDiagnosticVersion, SINGLEDPI_BUILD_ID, __DATE__ " " __TIME__, getppid());
#ifdef SINGLEDPI_DEBUG_LOG
    // Panic records are tiny, but retain a bounded previous file on restart.
    struct stat panic_info{};
    if (stat(SINGLEDPI_LOG_DIR "/install-helper-panic.log", &panic_info) == 0 && panic_info.st_size >= 64 * 1024)
        rename(SINGLEDPI_LOG_DIR "/install-helper-panic.log", SINGLEDPI_LOG_DIR "/install-helper-panic.log.1");
    panic_fd = open(SINGLEDPI_LOG_DIR "/install-helper-panic.log", O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (panic_fd < 0) diagnostic_log("event=helper_panic_log_open_failed errno=%d", errno);
    struct sigaction action{}; sigemptyset(&action.sa_mask); action.sa_sigaction = panic_handler; action.sa_flags = SA_SIGINFO | SA_RESETHAND;
    for (int number : {SIGSEGV, SIGBUS, SIGILL, SIGABRT, SIGFPE, SIGSYS, SIGTRAP}) sigaction(number, &action, nullptr);
#endif
    phase = 1;
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(kHelperIpcPort);
    const int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0 || connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0) {
        diagnostic_log("event=helper_ipc_connect_failed port=%d errno=%d", kHelperIpcPort, errno); return 1;
    }
    ParentWatch watch{fd};
    pthread_t watcher;
    if (pthread_create(&watcher, nullptr, watch_parent, &watch) != 0) { close(fd); return 1; }

    // Preserve singleDPI's AuthID preparation in the newly loaded process.
    phase = 2;
    const auto authid = kernel_get_ucred_authid(getpid());
    int result = authid ? 0 : kHelperUnavailable;
    if (result == 0 && authid != kInstallDebugAuthId)
        result = kernel_set_ucred_authid(getpid(), kInstallDebugAuthId);
    if (result == 0 && kernel_get_ucred_authid(getpid()) != kInstallDebugAuthId)
        result = kHelperUnavailable;
    diagnostic_log("event=helper_authid original=0x%016lx current=0x%016lx result=%d hex=0x%08X", authid,
        kernel_get_ucred_authid(getpid()), result, static_cast<unsigned>(result));
    phase = 3;
    auto initialize = [](const char* name, auto call) {
        diagnostic_log("event=service_initialize_begin service=%s", name);
        const auto began = diagnostic_now_ms(); errno = 0;
        const int result = call();
        diagnostic_log("event=service_initialize_result service=%s result=%d hex=0x%08X errno=%d elapsed_ms=%lld",
            name, result, static_cast<unsigned>(result), errno, diagnostic_now_ms() - began);
    };
    initialize("NetCtl", [] { return sceNetCtlInit(); });
    int priority = 256;
    initialize("UserService", [&] { return sceUserServiceInitialize(&priority); });
    initialize("Net", [] { return sceNetInit(); });
    if (result == 0) {
        phase = 4;
        const auto began = diagnostic_now_ms();
        diagnostic_log("event=helper_appinst_initialize_begin");
        errno = 0; result = sceAppInstUtilInitialize();
        diagnostic_log("event=helper_appinst_initialize_result result=%d hex=0x%08X name=%s errno=%d elapsed_ms=%lld",
            result, static_cast<unsigned>(result), diagnostic_error_name(result), errno, diagnostic_now_ms() - began);
    }
    const bool initialized = result == 0;
    helper_log("[helper %d] ready rc=0x%08x\n", getpid(), static_cast<unsigned>(result));
    HelperReply reply;
    reply.pid = getpid();
    reply.result = result;
    bool terminated = false;
    bool used = false;
    bool installed = false;
    // Keep native pointers and their target storage alive throughout polling.
    HelperRequest install_request;
    MetaInfo metadata{};
    SceAppInstallPkgInfo info{};
    PlayGoInfo playgo{};
    if (helper_transfer(fd, &reply, sizeof(reply), true, 10000) == 0 && initialized) {
        for (;;) {
            HelperRequest request;
            if (helper_transfer(fd, &request, sizeof(request), false, 120000) != 0) break;
            if (request.magic != kHelperMagic || request.version != kHelperProtocolVersion ||
                !std::memchr(request.uri, 0, sizeof(request.uri)) ||
                !std::memchr(request.ex_uri, 0, sizeof(request.ex_uri)) ||
                !std::memchr(request.scenario, 0, sizeof(request.scenario)) ||
                !std::memchr(request.content_id, 0, sizeof(request.content_id)) ||
                !std::memchr(request.name, 0, sizeof(request.name)) ||
                !std::memchr(request.icon, 0, sizeof(request.icon))) break;
            reply = HelperReply{};
            reply.op = request.op;
            reply.pid = getpid();
            reply.request_id = request.request_id;
            reply.result = kHelperUnavailable;
            if (request.op == HelperOp::Install && !used) {
                used = true;
                install_request = request;
                metadata = {install_request.uri, install_request.ex_uri, install_request.scenario,
                            install_request.content_id, install_request.name, install_request.icon};
                phase = 5;
                const auto began = diagnostic_now_ms();
                diagnostic_log("event=native_install_begin request_id=%llu %s",
                    static_cast<unsigned long long>(request.request_id), diagnostic_url_summary(metadata.uri).c_str());
                errno = 0;
                reply.result = sceAppInstUtilInstallByPackage(&metadata, &info, &playgo);
                const int native_errno = errno;
                info.content_id[sizeof(info.content_id) - 1] = 0;
                reply.info = info;
                installed = reply.result == 0;
                diagnostic_log("event=native_install_result request_id=%llu result=%d hex=0x%08X name=%s errno=%d elapsed_ms=%lld content_id=%.47s",
                    static_cast<unsigned long long>(request.request_id), reply.result, static_cast<unsigned>(reply.result),
                    diagnostic_error_name(reply.result), native_errno, diagnostic_now_ms() - began, info.content_id);
            } else if (request.op == HelperOp::Status && installed) {
                phase = 6;
                reply.result = sceAppInstUtilGetInstallStatus(info.content_id, &reply.status);
            } else if (request.op == HelperOp::Close) {
                phase = 7;
                diagnostic_log("event=helper_terminate_begin request_id=%llu", static_cast<unsigned long long>(request.request_id));
                reply.result = sceAppInstUtilTerminate();
                diagnostic_log("event=helper_terminate_result result=%d hex=0x%08X", reply.result, static_cast<unsigned>(reply.result));
                terminated = true;
            }
            if (helper_transfer(fd, &reply, sizeof(reply), true, 10000) != 0 || terminated) break;
        }
    }
    if (initialized && !terminated) sceAppInstUtilTerminate();
    watch.done.store(true);
    pthread_join(watcher, nullptr);
    close(fd);
    helper_log("[helper %d] exit\n", getpid());
    return 0;
}
