// SPDX-License-Identifier: GPL-3.0-or-later
#include "diagnostics.hpp"
#include <cassert>
#include <cerrno>
#include <sys/stat.h>
#include <cstdio>

int main() {
    struct stat info{};
    assert(stat(SINGLEDPI_LOG_DIR, &info) != 0 && errno == ENOENT);
    errno = EACCES;
    diagnostic_log("must not write anything");
    assert(errno == EACCES && diagnostic_write_errno() == 0);
    assert(diagnostic_file_info("/unused") == "{\"enabled\":false}");
    std::string output; int error = 0;
    assert(!diagnostic_tail("/unused", 8192, output, error) && error == ENOTSUP);
    assert(stat(SINGLEDPI_LOG_DIR, &info) != 0 && errno == ENOENT);
    puts("PASS: ordinary build neither creates nor reads diagnostic files");
}
