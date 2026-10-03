// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostics.hpp"
#include <cassert>
#include <cerrno>
#include <cstring>
#include <sys/stat.h>
#include <unistd.h>

int main() {
    const auto summary = diagnostic_url_summary("http://user:password@192.168.0.143:5000/serve_pkg_token/secret-token?auth=secret-query");
    assert(summary.find("192.168.0.143:5000") != std::string::npos);
    assert(summary.find("password") == std::string::npos && summary.find("secret") == std::string::npos);
    assert(summary.find("url_fingerprint=") != std::string::npos);
    assert(std::strcmp(diagnostic_error_name(static_cast<int>(0x80B2116F)), "SCE_PLAYGO_ERROR_CORE_INVALID_SLOT") == 0);
    errno = EACCES;
    diagnostic_log("event=test line1\nline2 %s", summary.c_str());
    assert(errno == EACCES && diagnostic_write_errno() == 0);
    std::string tail; int error;
    const char* path = SINGLEDPI_LOG_DIR "/install-helper.log";
    assert(diagnostic_tail(path, 8192, tail, error));
    assert(tail.find("line1 line2") != std::string::npos && tail.find("mono_ms=") != std::string::npos);
    assert(diagnostic_tail(path, 64, tail, error) && tail.size() <= 64);
    assert(!diagnostic_tail(SINGLEDPI_LOG_DIR "/missing", 64, tail, error) && error == ENOENT);
    const std::string large(1400, 'x');
    for (int i = 0; i < 800; ++i) diagnostic_log("event=rotation_test %s", large.c_str());
    struct stat info{};
    assert(stat(SINGLEDPI_LOG_DIR "/install-helper.log.1", &info) == 0);
    assert(info.st_size <= 1024 * 1024);
    // Force an actual open failure without relying on root-sensitive modes.
    assert(rename(path, SINGLEDPI_LOG_DIR "/saved.log") == 0);
    assert(mkdir(path, 0755) == 0);
    diagnostic_log("event=expected_write_failure");
    assert(diagnostic_write_errno() == EISDIR);
    assert(rmdir(path) == 0);
    assert(rename(SINGLEDPI_LOG_DIR "/saved.log", path) == 0);
    diagnostic_log("event=write_recovered");
    assert(diagnostic_write_errno() == 0);
    puts("PASS: URL redaction, single-line logs, errno preservation, bounded tails, rotation, write failure and recovery");
}
