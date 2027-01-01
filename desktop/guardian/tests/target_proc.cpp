// A tiny "game" the tests attach to: it holds a few known values and prints
// them on request, so the scanner can be checked against the real thing.

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <string>

#ifndef _WIN32
#include <unistd.h>
#endif

namespace {
volatile int32_t g_health = 987654321;
volatile double g_mana = 1234.5;
volatile int64_t g_gold = 1234567890123LL;
volatile int32_t g_counter = 0;
}  // namespace

int main() {
    std::printf("ready %ld\n", static_cast<long>(
#ifdef _WIN32
                                    0
#else
                                    getpid()
#endif
                                    ));
    std::fflush(stdout);

    std::string line;
    while (std::getline(std::cin, line)) {
        if (line == "check") {
            std::printf("health %d mana %.3f gold %lld counter %d\n", static_cast<int>(g_health),
                        static_cast<double>(g_mana), static_cast<long long>(g_gold),
                        static_cast<int>(g_counter));
            std::fflush(stdout);
        } else if (line == "damage") {
            g_health = 1;
            std::printf("damaged\n");
            std::fflush(stdout);
        } else if (line == "increment") {
            for (int i = 0; i < 50; ++i) {
                g_counter = static_cast<int32_t>(g_counter + 1);
#ifndef _WIN32
                usleep(1000);
#endif
            }
            std::printf("counter %d\n", static_cast<int>(g_counter));
            std::fflush(stdout);
        } else if (line == "quit") {
            break;
        }
    }
    return 0;
}
