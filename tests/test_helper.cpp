// SPDX-License-Identifier: GPL-3.0-or-later
#include "install_helper.hpp"
#include "diagnostics.hpp"
#include <arpa/inet.h>
#include <atomic>
#include <cassert>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <netinet/in.h>
#include <pthread.h>
#include <signal.h>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" const unsigned char install_helper_elf[] = {1, 2, 3};
asm(".global install_helper_elf_end\n.set install_helper_elf_end, install_helper_elf + 3");
static int loader_fd;
static const char* helper_path;
static std::atomic<int> child_pid{-1};
static void* loader(void*) {
    for (;;) {
        const int fd = accept(loader_fd, nullptr, nullptr);
        if (fd < 0) return nullptr;
        char bytes[256];
        while (recv(fd, bytes, sizeof(bytes), 0) > 0) {}
        const int pid = fork();
        if (pid == 0) {
            close(fd); close(loader_fd);
            execl(helper_path, helper_path, static_cast<char*>(nullptr));
            _exit(1);
        }
        child_pid.store(pid);
        close(fd);
        int status;
        while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    }
}
static void wait_idle() {
    for (int i = 0; i < 100 && helper_is_busy(); ++i) usleep(100000);
    assert(!helper_is_busy());
}
int main(int argc, char** argv) {
    assert(argc == 2); helper_path = argv[1];
    signal(SIGPIPE, SIG_IGN);
    assert(!helper_default_for_firmware(0));
    assert(!helper_default_for_firmware(0xffffffff));
    assert(!helper_default_for_firmware(0x05500000));
    assert(!helper_default_for_firmware(0x09500000));
    assert(helper_default_for_firmware(0x09600000));
    assert(helper_default_for_firmware(0x13600000));

    int pair[2]; assert(socketpair(AF_UNIX, SOCK_STREAM, 0, pair) == 0);
    char byte;
    assert(helper_transfer(pair[0], &byte, 1, false, 30) == kHelperTimeout);
    close(pair[1]);
    assert(helper_transfer(pair[0], &byte, 1, false, 100) == kHelperDisconnected);
    close(pair[0]);

    loader_fd = socket(AF_INET, SOCK_STREAM, 0); assert(loader_fd >= 0);
    int reuse = 1; setsockopt(loader_fd, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    sockaddr_in address{}; address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK); address.sin_port = htons(9021);
    assert(bind(loader_fd, reinterpret_cast<sockaddr*>(&address), sizeof(address)) == 0);
    assert(listen(loader_fd, 4) == 0);
    pthread_t loader_thread; assert(pthread_create(&loader_thread, nullptr, loader, nullptr) == 0);

    MetaInfo metadata{"http://nas/pkg", "extended", "01", "TEST-CONTENT", "Test title", "http://nas/icon"};
    SceAppInstallPkgInfo info{};
    int previous_pid = -1;
    for (int i = 0; i < 2; ++i) {
        assert(helper_install(metadata, info) == 0);
        assert(helper_is_busy());
        assert(helper_install(metadata, info) == kHelperBusy);
        const int pid = child_pid.load(); assert(pid != previous_pid); previous_pid = pid;
        wait_idle();
        SceAppInstallStatusInstalled status{}; int result;
        assert(helper_status("TEST-CONTENT", status, result));
        assert(result == 0 && status.downloaded_size == 100);
    }
    setenv("TEST_HELPER_MODE", "fail", 1);
    assert(helper_install(metadata, info) == static_cast<int>(0x80B2116Fu));
    assert(!helper_is_busy());
    setenv("TEST_HELPER_MODE", "panic", 1);
    assert(helper_install(metadata, info) == kHelperDisconnected);
    assert(!helper_is_busy());
    std::string panic; int panic_error;
    assert(diagnostic_tail(SINGLEDPI_LOG_DIR "/install-helper-panic.log", 4096, panic, panic_error));
    assert(panic.find("phase=5") != std::string::npos && panic.find("signal=11") != std::string::npos);
    setenv("TEST_HELPER_MODE", "partial", 1);
    assert(helper_install(metadata, info) == 0);
    sleep(2);
    assert(helper_is_busy()); // Initial PlayGo chunk must not retire the helper.
    kill(child_pid.load(), SIGKILL);
    wait_idle();
    SceAppInstallStatusInstalled status{}; int result;
    assert(helper_status("TEST-CONTENT", status, result) && result == kHelperDisconnected);
    helper_forget_status("TEST-CONTENT");
    assert(!helper_status("TEST-CONTENT", status, result));
    unsetenv("TEST_HELPER_MODE");
    std::string long_uri(8192, 'x'); metadata.uri = long_uri.c_str();
    assert(helper_install(metadata, info) == kHelperInvalidMetadata);
    assert(!helper_is_busy());
    puts("PASS: firmware policy, IPC deadlines, fresh processes, metadata lifetime, busy, native errors, partial PlayGo and helper death");
    return 0;
}
