// SPDX-License-Identifier: GPL-3.0-or-later
// IPC deadline/draining behavior follows itsPLK/ps5-pkg-manager (078cdabf).
#include "install_helper.hpp"
#include "diagnostics.hpp"
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static long long now_ms() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<long long>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}

int helper_transfer(int fd, void* data, std::size_t size, bool sending, int timeout_ms) {
    const auto deadline = now_ms() + timeout_ms;
    auto* cursor = static_cast<unsigned char*>(data);
    while (size) {
        const auto remaining = deadline - now_ms();
        if (remaining <= 0) return kHelperTimeout;
        pollfd pfd{fd, static_cast<short>(sending ? POLLOUT : POLLIN), 0};
        const int ready = poll(&pfd, 1, remaining > 100 ? 100 : static_cast<int>(remaining));
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) return kHelperDisconnected;
        if (!ready) continue;
        if (!(pfd.revents & pfd.events)) return kHelperDisconnected;
        const auto count = sending ? send(fd, cursor, size, MSG_DONTWAIT | MSG_NOSIGNAL)
                                   : recv(fd, cursor, size, MSG_DONTWAIT);
        if (count < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)) continue;
        if (count <= 0) return kHelperDisconnected;
        cursor += count;
        size -= static_cast<std::size_t>(count);
    }
    return 0;
}

void helper_log(const char* format, ...) {
    char message[1024];
    va_list args;
    va_start(args, format);
    const int count = std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (count <= 0) return;
    diagnostic_log("%s", message);
}
