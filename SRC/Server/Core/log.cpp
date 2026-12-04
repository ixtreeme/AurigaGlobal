#define __LIBTHECORE__
#include "stdafx.h"
#include "Logging.hpp"
#include "server_config.h"
#include <cstdarg>
#include <cstdio>
#include <vector>

namespace {
std::shared_ptr<spdlog::logger> profileLog;
}

void log_set_level(unsigned int) {}
// Retained for old configuration readers. All sinks rotate by size now.
void log_set_expiration_days(unsigned int) {}

int log_init(void)
{
    try {
        logging::Init(auriga::config::LogPath("syslog").parent_path().string(), auriga::config::InstanceName());
        auto sink = std::make_shared<spdlog::sinks::rotating_file_sink_mt>(
            auriga::config::LogPath("profile").string(), 50u * 1024u * 1024u, 10u);
        profileLog = std::make_shared<spdlog::logger>("profile", sink);
        profileLog->set_pattern("%Y-%m-%d %H:%M:%S.%e %v");
        profileLog->flush_on(spdlog::level::info);
        return true;
    } catch (const std::exception&) { return false; }
}

void log_destroy(void) { profileLog.reset(); logging::Shutdown(); }
void log_rotate(void) { if (profileLog) profileLog->flush(); }

void pt_log(const char* format, ...)
{
    if (!profileLog) return;
    va_list args, copy;
    va_start(args, format);
    va_copy(copy, args);
    const int size = std::vsnprintf(nullptr, 0, format, copy);
    va_end(copy);
    if (size >= 0 && size <= 1024 * 1024) {
        std::vector<char> buffer(static_cast<size_t>(size) + 1);
        std::vsnprintf(buffer.data(), buffer.size(), format, args);
        profileLog->info("{}", buffer.data());
    }
    va_end(args);
}
