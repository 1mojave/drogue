#pragma once

#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <string>
#include <string_view>

#include "session_js.h"

namespace host {

constexpr int Patience = 20;

inline bool isLocal(std::string_view site)
{
    constexpr std::string_view start = "http://127.0.0.1:";
    if (site.substr(0, start.size()) != start || site.size() == start.size() || site.size() > start.size() + 5)
        return false;
    for (char letter : site.substr(start.size()))
        if (letter < '0' || letter > '9')
            return false;
    return true;
}

inline bool within(std::string_view site, std::string_view page)
{
    return page.substr(0, site.size()) == site && (page.size() == site.size() || page[site.size()] == '/');
}

inline std::string site()
{
    const char *wanted = std::getenv("PULLCORD_SITE");
    return wanted && isLocal(wanted) ? wanted : "https://discord.com";
}

inline std::string script(const std::string &site)
{
    std::string text(sessionScript);
    const auto at = text.find("SITE");
    return text.replace(at, 4, "\"" + site + "\"");
}

inline bool say(std::string_view text)
{
    static std::mutex lock;
    std::lock_guard guard(lock);
    return std::fwrite(text.data(), 1, text.size(), stdout) == text.size() && std::fputc('\n', stdout) != EOF && std::fflush(stdout) == 0;
}

template <typename Line>
void listen(Line line)
{
    std::string held;
    char part[65536];
    while (std::fgets(part, sizeof part, stdin)) {
        held += part;
        if (held.back() != '\n')
            continue;
        while (!held.empty() && (held.back() == '\n' || held.back() == '\r'))
            held.pop_back();
        line(std::move(held));
        held.clear();
    }
}

}
