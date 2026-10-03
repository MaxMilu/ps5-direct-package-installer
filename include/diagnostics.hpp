// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "appinst.hpp"
#include <cstdint>
#include <string>
#ifndef SINGLEDPI_LOG_DIR
#define SINGLEDPI_LOG_DIR "/data/singleDPI"
#endif

constexpr const char* kDiagnosticVersion = "0.2.3-experimental";
constexpr const char* kInstallLogPath = "/data/singleDPI/install-helper.log";
constexpr const char* kStartupLogPath = "/data/singleDPI/singleDPI-debug.log";
#ifndef SINGLEDPI_BUILD_ID
#define SINGLEDPI_BUILD_ID "unidentified"
#endif
long long diagnostic_now_ms();
void diagnostic_log(const char* format, ...);
int diagnostic_write_errno();
std::string diagnostic_url_summary(const char* url);
const char* diagnostic_error_name(int result);
void diagnostic_status(const char* backend, const char* content_id, int result,
                       const SceAppInstallStatusInstalled& status, std::uint64_t request_id = 0);
std::string diagnostic_file_info(const char* path);
bool diagnostic_tail(const char* path, std::size_t limit, std::string& output, int& error);
