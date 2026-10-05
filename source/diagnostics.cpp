// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostics.hpp"
#include <atomic>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#ifndef SINGLEDPI_LOG_DIR
#define SINGLEDPI_LOG_DIR "/data/singleDPI"
#endif
static std::atomic<int> last_write_error{0};
long long diagnostic_now_ms() {
    timespec now{};
    clock_gettime(CLOCK_MONOTONIC, &now);
    return static_cast<long long>(now.tv_sec) * 1000 + now.tv_nsec / 1000000;
}
int diagnostic_write_errno() { return last_write_error.load(); }

#ifdef SINGLEDPI_DEBUG_LOG
static bool write_all(int fd, const char* data, std::size_t size) {
    while (size) {
        const auto n = write(fd, data, size);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        data += n; size -= static_cast<std::size_t>(n);
    }
    return true;
}
#endif

void diagnostic_log(const char* format, ...) {
#ifndef SINGLEDPI_DEBUG_LOG
    (void)format;
#else
    const int saved_errno = errno;
    char message[1536];
    va_list args; va_start(args, format);
    const int count = std::vsnprintf(message, sizeof(message), format, args);
    va_end(args);
    if (count < 0) { errno = saved_errno; return; }
    // Each event occupies one physical line, including untrusted input.
    for (char* p = message; *p; ++p) if (static_cast<unsigned char>(*p) < 32) *p = ' ';
    timespec now{}; tm utc{};
    clock_gettime(CLOCK_REALTIME, &now); gmtime_r(&now.tv_sec, &utc);
    char line[1792];
    const int line_count = std::snprintf(line, sizeof(line),
        "%04d-%02d-%02dT%02d:%02d:%02d.%03ldZ mono_ms=%lld pid=%d %s%s\n",
        utc.tm_year + 1900, utc.tm_mon + 1, utc.tm_mday, utc.tm_hour, utc.tm_min, utc.tm_sec,
        now.tv_nsec / 1000000, diagnostic_now_ms(), getpid(), message,
        count >= static_cast<int>(sizeof(message)) ? " truncated=true" : "");
    if (line_count <= 0) { errno = saved_errno; return; }
    const auto size = static_cast<std::size_t>(line_count) < sizeof(line) ? static_cast<std::size_t>(line_count) : sizeof(line) - 1;
    int error = 0;
    if (mkdir(SINGLEDPI_LOG_DIR, 0755) != 0 && errno != EEXIST) error = errno;
    const char* path = SINGLEDPI_LOG_DIR "/install-helper.log";
    const int lock = error ? -1 : open(SINGLEDPI_LOG_DIR "/install-log.lock", O_WRONLY | O_CREAT, 0644);
    if (!error && lock < 0) error = errno;
    if (lock >= 0) {
        if (flock(lock, LOCK_EX) != 0) error = errno;
        if (!error) {
            struct stat info{};
            if (stat(path, &info) == 0 && info.st_size + static_cast<off_t>(size) > 1024 * 1024) {
                if (rename(path, SINGLEDPI_LOG_DIR "/install-helper.log.1") != 0) error = errno;
            }
            const int fd = error ? -1 : open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
            if (!error && fd < 0) error = errno;
            if (fd >= 0) {
                if (!write_all(fd, line, size)) error = errno ? errno : EIO;
                // Ordinary progress writes use the kernel cache. Checkpoint
                // at most once per five seconds; flush failure/submission
                // boundaries immediately so the decisive result survives.
                static long long last_sync = 0;
                const auto mono = diagnostic_now_ms();
                const bool critical = std::strstr(message, "failed") ||
                    std::strstr(message, "event=install_result") ||
                    std::strstr(message, "event=native_install_result");
                if (critical || mono - last_sync >= 5000) {
                    if (fsync(fd) != 0 && !error) error = errno;
                    last_sync = mono;
                }
                close(fd);
            }
        }
        flock(lock, LOCK_UN); close(lock);
    }
    last_write_error.store(error);
    if (error) {
        char warning[96];
        const int length = std::snprintf(warning, sizeof(warning),
            "[singleDPI] diagnostic_write_failed errno=%d\n", error);
        if (length > 0) write_all(STDERR_FILENO, warning,
            static_cast<std::size_t>(length) < sizeof(warning) ? static_cast<std::size_t>(length) : sizeof(warning) - 1);
    }
    // Payload loaders expose file descriptors; do not depend on libc's stdout
    // data symbol or buffered FILE initialization for early diagnostics.
    write_all(STDOUT_FILENO, line, size);
    errno = saved_errno;
#endif
}

std::string diagnostic_url_summary(const char* url) {
    const std::string value = url ? url : "";
    std::uint64_t hash = 14695981039346656037ull;
    for (unsigned char ch : value) { hash ^= ch; hash *= 1099511628211ull; }
    const auto scheme_end = value.find("://");
    std::string scheme = "unknown", host = "unknown";
    if (scheme_end != std::string::npos) {
        if (value.substr(0, scheme_end) == "http") scheme = "http";
        else if (value.substr(0, scheme_end) == "https") scheme = "https";
        const auto authority_end = value.find_first_of("/?#", scheme_end + 3);
        host = value.substr(scheme_end + 3, authority_end - (scheme_end + 3));
        const auto at = host.rfind('@');
        if (at != std::string::npos) host.erase(0, at + 1);
        for (char& ch : host) if (!((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
            (ch >= '0' && ch <= '9') || ch == '.' || ch == '-' || ch == ':' || ch == '[' || ch == ']')) ch = '_';
        host.resize(host.size() > 128 ? 128 : host.size());
    }
    char suffix[96];
    std::snprintf(suffix, sizeof(suffix), " url_bytes=%zu url_fingerprint=%016llx", value.size(), static_cast<unsigned long long>(hash));
    return "scheme=" + scheme + " host=" + host + suffix;
}

const char* diagnostic_error_name(int result) {
    switch (static_cast<std::uint32_t>(result)) {
    case 0: return "OK";
    case 0x80B2116F: return "SCE_PLAYGO_ERROR_CORE_INVALID_SLOT";
    case static_cast<std::uint32_t>(-2001): return "HELPER_UNAVAILABLE";
    case static_cast<std::uint32_t>(-2002): return "HELPER_DISCONNECTED";
    case static_cast<std::uint32_t>(-2004): return "HELPER_TIMEOUT";
    case static_cast<std::uint32_t>(-2005): return "HELPER_BUSY";
    case static_cast<std::uint32_t>(-2006): return "INVALID_HELPER_METADATA_OR_BACKEND";
    default: return "UNCLASSIFIED";
    }
}

void diagnostic_status(const char* backend, const char* content_id, int result,
                       const SceAppInstallStatusInstalled& status, std::uint64_t request_id) {
    diagnostic_log("event=status request_id=%llu backend=%s content_id=%.47s result=%d hex=0x%08X name=%s state=%.16s source=%.8s downloaded=%llu total=%llu initial=%llu promote=%u copy=%d copy_only=%d remain=%u native_error=%d native_hex=0x%08X native_name=%s error_version=%d error_type=%.9s description_bytes=%zu",
        static_cast<unsigned long long>(request_id), backend, content_id, result, static_cast<unsigned>(result), diagnostic_error_name(result),
        status.status, status.src_type, static_cast<unsigned long long>(status.downloaded_size),
        static_cast<unsigned long long>(status.total_size), static_cast<unsigned long long>(status.initial_chunk_size),
        status.promote_progress, status.local_copy_percent, status.is_copy_only, status.remain_time,
        status.error_info.error_code, static_cast<unsigned>(status.error_info.error_code), diagnostic_error_name(status.error_info.error_code),
        status.error_info.version, status.error_info.type, strnlen(status.error_info.description, sizeof(status.error_info.description)));
}
std::string diagnostic_file_info(const char* path) {
#ifndef SINGLEDPI_DEBUG_LOG
    (void)path;
    return "{\"enabled\":false}";
#else
    struct stat info{};
    const int rc = stat(path, &info);
    const int error = rc ? errno : 0;
    return std::string("{\"exists\":") + (rc == 0 ? "true" : "false") +
        ",\"bytes\":" + std::to_string(rc == 0 ? info.st_size : 0) + ",\"errno\":" + std::to_string(error) + "}";
#endif
}
bool diagnostic_tail(const char* path, std::size_t limit, std::string& output, int& error) {
#ifndef SINGLEDPI_DEBUG_LOG
    (void)path; (void)limit; output.clear(); error = ENOTSUP; return false;
#else
    output.clear(); error = 0;
    const int fd = open(path, O_RDONLY);
    if (fd < 0) { error = errno; return false; }
    struct stat info{};
    if (fstat(fd, &info) != 0) { error = errno; close(fd); return false; }
    const auto offset = info.st_size > static_cast<off_t>(limit) ? info.st_size - static_cast<off_t>(limit) : 0;
    output.resize(limit);
    ssize_t n;
    do { n = pread(fd, output.data(), limit, offset); } while (n < 0 && errno == EINTR);
    if (n < 0) { error = errno; output.clear(); close(fd); return false; }
    output.resize(static_cast<std::size_t>(n));
    close(fd); return true;
#endif
}
