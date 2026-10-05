// SPDX-License-Identifier: GPL-3.0-or-later
// Fresh-process installation adapted from the design of itsPLK/ps5-pkg-manager
// commit 078cdabf (Mateusz Najdek and contributors); see NOTICE.
#include "install_helper.hpp"
#include "diagnostics.hpp"
#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <map>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <string>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

extern "C" const unsigned char install_helper_elf[];
extern "C" const unsigned char install_helper_elf_end[];

namespace {
struct Session { int fd = -1; int pid = -1; std::uint64_t request_id = 0; };
struct Snapshot { SceAppInstallStatusInstalled status{}; int result = 0; };
pthread_mutex_t mutex = PTHREAD_MUTEX_INITIALIZER;
bool busy = false;
// Allocate only when the first install succeeds, under mutex. A process-lifetime
// pointer avoids global constructors and exit-time destructor registration in
// the payload CRT. The existing 32-entry limit still bounds retained snapshots;
// the OS reclaims this storage when the daemon exits.
std::map<std::string, Snapshot>* snapshots = nullptr;

int exchange(Session& session, HelperRequest& request, HelperReply& reply, int timeout = 10000) {
    request.request_id = session.request_id;
    const auto began = diagnostic_now_ms();
    int rc = helper_transfer(session.fd, &request, sizeof(request), true, 10000);
    if (rc == 0) rc = helper_transfer(session.fd, &reply, sizeof(reply), false, timeout);
    if (rc != 0) {
        diagnostic_log("event=ipc_failure request_id=%llu helper_pid=%d op=%u result=%d name=%s elapsed_ms=%lld timeout_ms=%d errno=%d",
            static_cast<unsigned long long>(session.request_id), session.pid, static_cast<unsigned>(request.op),
            rc, diagnostic_error_name(rc), diagnostic_now_ms() - began, timeout, errno);
        return rc;
    }
    if (reply.magic != kHelperMagic || reply.version != kHelperProtocolVersion || reply.op != request.op ||
        reply.pid != session.pid || reply.request_id != request.request_id) {
        diagnostic_log("event=ipc_invalid_reply request_id=%llu helper_pid=%d op=%u reply_pid=%d protocol=%u",
            static_cast<unsigned long long>(session.request_id), session.pid, static_cast<unsigned>(request.op), reply.pid, reply.version);
        return kHelperDisconnected;
    }
    return reply.result;
}

void close_session(Session& session) {
    if (session.fd >= 0) {
        HelperRequest request;
        request.op = HelperOp::Close;
        HelperReply reply;
        const int rc = exchange(session, request, reply, 1000);
        diagnostic_log("event=helper_close request_id=%llu helper_pid=%d result=%d hex=0x%08X name=%s",
            static_cast<unsigned long long>(session.request_id), session.pid, rc, static_cast<unsigned>(rc), diagnostic_error_name(rc));
        shutdown(session.fd, SHUT_RDWR);
        close(session.fd);
        session.fd = -1;
    }
    if (session.pid > 0) {
        // elfldr, rather than this daemon, may own the helper's wait status.
        bool gone = false;
        for (int attempt = 0; attempt < 100; ++attempt) {
            int status;
            const int rc = waitpid(session.pid, &status, WNOHANG);
            if (rc == session.pid) {
                diagnostic_log("event=helper_reaped helper_pid=%d wait_status=%d exit_code=%d signal=%d",
                    session.pid, status, WIFEXITED(status) ? WEXITSTATUS(status) : -1, WIFSIGNALED(status) ? WTERMSIG(status) : 0);
                gone = true; break;
            }
            if (kill(session.pid, 0) < 0 && errno == ESRCH) { gone = true; break; }
            usleep(10000);
        }
        if (!gone) {
            helper_log("[parent] helper exit timeout pid=%d; terminating\n", session.pid);
            const int kill_result = kill(session.pid, SIGKILL);
            diagnostic_log("event=helper_force_kill helper_pid=%d result=%d errno=%d", session.pid, kill_result, kill_result ? errno : 0);
            int status;
            while (waitpid(session.pid, &status, 0) < 0 && errno == EINTR) {}
        }
        session.pid = -1;
    }
}

int start_session(Session& session) {
    const auto began = diagnostic_now_ms();
    diagnostic_log("event=helper_launch_begin request_id=%llu loader_port=9021 ipc_port=%d",
        static_cast<unsigned long long>(session.request_id), kHelperIpcPort);
    int listener = socket(AF_INET, SOCK_STREAM, 0);
    if (listener < 0) { diagnostic_log("event=ipc_socket_failed errno=%d", errno); return kHelperUnavailable; }
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(kHelperIpcPort);
    int reuse = 1;
    setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));
    if (bind(listener, reinterpret_cast<sockaddr*>(&address), sizeof(address)) != 0 || listen(listener, 1) != 0) {
        diagnostic_log("event=ipc_listen_failed port=%d errno=%d", kHelperIpcPort, errno);
        close(listener); return kHelperUnavailable;
    }
    const int loader = socket(AF_INET, SOCK_STREAM, 0);
    if (loader < 0) { diagnostic_log("event=loader_socket_failed errno=%d", errno); close(listener); return kHelperUnavailable; }
    fcntl(loader, F_SETFL, O_NONBLOCK);
    address.sin_port = htons(9021);
    int rc = connect(loader, reinterpret_cast<sockaddr*>(&address), sizeof(address));
    if (rc < 0 && errno == EINPROGRESS) {
        pollfd pfd{loader, POLLOUT, 0};
        int error = 0;
        socklen_t length = sizeof(error);
        const int ready = poll(&pfd, 1, 5000);
        rc = ready > 0 && getsockopt(loader, SOL_SOCKET, SO_ERROR, &error, &length) == 0 && error == 0 ? 0 : -1;
        if (rc != 0) errno = error ? error : ready == 0 ? ETIMEDOUT : errno;
    }
    if (rc != 0) {
        helper_log("[parent] elfldr 127.0.0.1:9021 unavailable errno=%d\n", errno);
        close(loader); close(listener); return kHelperUnavailable;
    }
    const auto size = static_cast<std::size_t>(install_helper_elf_end - install_helper_elf);
    diagnostic_log("event=loader_connected request_id=%llu elf_bytes=%zu elapsed_ms=%lld",
        static_cast<unsigned long long>(session.request_id), size, diagnostic_now_ms() - began);
    rc = helper_transfer(loader, const_cast<unsigned char*>(install_helper_elf), size, true, 15000);
    diagnostic_log("event=helper_elf_sent request_id=%llu result=%d name=%s elapsed_ms=%lld",
        static_cast<unsigned long long>(session.request_id), rc, diagnostic_error_name(rc), diagnostic_now_ms() - began);
    if (rc == 0 && shutdown(loader, SHUT_WR) != 0) rc = kHelperUnavailable;
    // Drain loader stdio while waiting for the helper's IPC connection.
    // The helper initializes AppInst after connecting, so native failures
    // are returned as READY instead of a generic loader timeout.
    for (int attempt = 0; rc == 0 && attempt < 250; ++attempt) {
        pollfd pfds[] = {{listener, POLLIN, 0}, {loader, POLLIN, 0}};
        const int ready = poll(pfds, 2, 100);
        if (ready < 0 && errno == EINTR) continue;
        if (ready < 0) { rc = kHelperUnavailable; break; }
        if (pfds[1].revents & POLLIN) { char discard[2048]; recv(loader, discard, sizeof(discard), MSG_DONTWAIT); }
        if (pfds[0].revents & POLLIN) {
            session.fd = accept(listener, nullptr, nullptr);
            break;
        }
        // A closed loader descriptor is no longer polled (prevents busy loops).
        if (pfds[1].revents & (POLLHUP | POLLERR)) {
            usleep(100000);
        }
    }
    close(loader);
    close(listener);
    if (rc != 0) return rc;
    if (session.fd < 0) { diagnostic_log("event=helper_connect_timeout request_id=%llu elapsed_ms=%lld", static_cast<unsigned long long>(session.request_id), diagnostic_now_ms() - began); return kHelperTimeout; }
    HelperReply reply;
    rc = helper_transfer(session.fd, &reply, sizeof(reply), false, 30000);
    if (rc != 0) return rc;
    if (reply.magic != kHelperMagic || reply.version != kHelperProtocolVersion || reply.op != HelperOp::Ready || reply.pid <= 0)
        return kHelperDisconnected;
    session.pid = reply.pid;
    diagnostic_log("event=helper_ready request_id=%llu helper_pid=%d result=%d hex=0x%08X name=%s elapsed_ms=%lld",
        static_cast<unsigned long long>(session.request_id), session.pid, reply.result, static_cast<unsigned>(reply.result), diagnostic_error_name(reply.result), diagnostic_now_ms() - began);
    return reply.result;
}

bool terminal(const SceAppInstallStatusInstalled& status) {
    if (status.error_info.error_code || std::strcmp(status.status, "error") == 0) return true;
    // Playable alone may mean only the initial PlayGo chunk is available.
    const bool full = status.total_size > 0 && status.downloaded_size >= status.total_size;
    return full && (std::strcmp(status.status, "completed") == 0 ||
        (std::strcmp(status.status, "playable") == 0 && status.promote_progress >= 100));
}
struct Monitor { Session session; std::string content_id; };
void* monitor(void* context) {
    auto* job = static_cast<Monitor*>(context);
    int failures = 0;
    int empty_polls = 0;
    Snapshot last{}; bool have_last = false; long long last_log = 0;
    for (;;) {
        HelperRequest request;
        request.op = HelperOp::Status;
        HelperReply reply;
        int rc = exchange(job->session, request, reply);
        reply.status.status[sizeof(reply.status.status) - 1] = 0;
        reply.status.src_type[sizeof(reply.status.src_type) - 1] = 0;
        reply.status.error_info.type[sizeof(reply.status.error_info.type) - 1] = 0;
        reply.status.error_info.description[sizeof(reply.status.error_info.description) - 1] = 0;
        // A canceled/removed task must not keep the daemon permanently busy.
        if (rc == 0 && std::strcmp(reply.status.status, "none") == 0) {
            if (++empty_polls >= 5) rc = kHelperDisconnected;
        } else empty_polls = 0;
        const auto now = diagnostic_now_ms();
        if (!have_last || last.result != rc ||
            std::strncmp(last.status.status, reply.status.status, sizeof(reply.status.status)) != 0 ||
            last.status.error_info.error_code != reply.status.error_info.error_code ||
            last.status.promote_progress / 10 != reply.status.promote_progress / 10 ||
            last.status.local_copy_percent / 10 != reply.status.local_copy_percent / 10 ||
            (last.status.total_size ? last.status.downloaded_size * 10 / last.status.total_size : 0) !=
            (reply.status.total_size ? reply.status.downloaded_size * 10 / reply.status.total_size : 0) || now - last_log >= 30000) {
            diagnostic_status("helper", job->content_id.c_str(), rc, reply.status, job->session.request_id);
            last = {reply.status, rc}; have_last = true; last_log = now;
        }
        pthread_mutex_lock(&mutex);
        auto& snapshot = (*snapshots)[job->content_id];
        snapshot.result = rc;
        if (rc == 0) snapshot.status = reply.status;
        pthread_mutex_unlock(&mutex);
        if (rc == kHelperDisconnected || rc == kHelperTimeout || (rc != 0 && ++failures >= 5) ||
            (rc == 0 && terminal(reply.status))) break;
        if (rc == 0) failures = 0;
        sleep(1);
    }
    diagnostic_log("event=helper_monitor_end request_id=%llu helper_pid=%d result=%d state=%.16s native_error=%d",
        static_cast<unsigned long long>(job->session.request_id), job->session.pid, last.result, last.status.status, last.status.error_info.error_code);
    close_session(job->session);
    pthread_mutex_lock(&mutex);
    busy = false;
    pthread_mutex_unlock(&mutex);
    delete job;
    return nullptr;
}
template<std::size_t N> bool copy(char (&dest)[N], const char* value) {
    if (!value) value = "";
    if (std::strlen(value) >= N) return false;
    std::strcpy(dest, value);
    return true;
}
} // namespace

bool helper_is_busy() {
    pthread_mutex_lock(&mutex);
    const bool result = busy;
    pthread_mutex_unlock(&mutex);
    return result;
}

int helper_install(const MetaInfo& metadata, SceAppInstallPkgInfo& info, std::uint64_t request_id) {
    HelperRequest request;
    if (!copy(request.uri, metadata.uri) || !copy(request.ex_uri, metadata.ex_uri) ||
        !copy(request.scenario, metadata.playgo_scenario_id) || !copy(request.content_id, metadata.content_id) ||
        !copy(request.name, metadata.content_name) || !copy(request.icon, metadata.icon_url)) return kHelperInvalidMetadata;
    pthread_mutex_lock(&mutex);
    if (busy) { pthread_mutex_unlock(&mutex); return kHelperBusy; }
    busy = true;
    pthread_mutex_unlock(&mutex);
    auto* job = new Monitor;
    job->session.request_id = request_id;
    HelperReply reply;
    int rc = start_session(job->session);
    if (rc == 0) rc = exchange(job->session, request, reply, 120000);
    if (rc == 0 && !reply.info.content_id[0]) rc = kHelperDisconnected;
    if (rc == 0) {
        info = reply.info;
        info.content_id[sizeof(info.content_id) - 1] = 0;
        job->content_id = info.content_id;
        pthread_mutex_lock(&mutex);
        if (!snapshots) snapshots = new std::map<std::string, Snapshot>;
        if (snapshots->size() >= 32) snapshots->erase(snapshots->begin());
        (*snapshots)[job->content_id] = Snapshot{};
        std::strcpy((*snapshots)[job->content_id].status.status, "starting");
        pthread_mutex_unlock(&mutex);
        pthread_t thread;
        if (pthread_create(&thread, nullptr, monitor, job) == 0) {
            pthread_detach(thread);
            return 0;
        }
        rc = kHelperUnavailable;
        pthread_mutex_lock(&mutex);
        snapshots->erase(job->content_id);
        pthread_mutex_unlock(&mutex);
    }
    close_session(job->session);
    delete job;
    pthread_mutex_lock(&mutex);
    busy = false;
    pthread_mutex_unlock(&mutex);
    return rc;
}

bool helper_status(const char* content_id, SceAppInstallStatusInstalled& status, int& result) {
    pthread_mutex_lock(&mutex);
    if (!snapshots) { pthread_mutex_unlock(&mutex); return false; }
    const auto it = snapshots->find(content_id);
    const bool found = it != snapshots->end();
    if (found) { status = it->second.status; result = it->second.result; }
    pthread_mutex_unlock(&mutex);
    return found;
}

void helper_forget_status(const char* content_id) {
    pthread_mutex_lock(&mutex);
    if (!busy && snapshots) snapshots->erase(content_id);
    pthread_mutex_unlock(&mutex);
}
