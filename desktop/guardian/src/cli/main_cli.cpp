#include <cstdio>
#include <iostream>
#include <string>

#include "guardian/session.h"

namespace {

void printBanner() {
    std::printf("Guardian PC - memory scanner for games\n");
    std::printf("type 'help' for commands; 'list' shows processes; 'quit' exits\n\n");
}

}  // namespace

int main(int argc, char** argv) {
    guardian::Session session;

    // --exec "cmd" lets scripts and the tests drive the same command pipeline.
    bool ranCommands = false;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--exec" && i + 1 < argc) {
            const std::string output = session.execute(argv[++i]);
            if (!output.empty()) std::printf("%s\n", output.c_str());
            ranCommands = true;
        } else if (argument == "--help" || argument == "-h") {
            printBanner();
            std::printf("%s\n", session.execute("help").c_str());
            return 0;
        } else {
            std::printf("unknown argument: %s\n", argument.c_str());
            std::printf("usage: guardian_cli [--exec \"command\"] ...\n");
            return 2;
        }
    }
    if (ranCommands) return 0;

    printBanner();
    std::printf("%s\n\n", session.execute("status").c_str());
    std::string line;
    while (true) {
        std::printf("> ");
        std::fflush(stdout);
        if (!std::getline(std::cin, line)) break;
        const std::string output = session.execute(line);
        if (output == "[quit]") break;
        if (!output.empty()) std::printf("%s\n", output.c_str());
        if (session.wantsQuit()) break;
    }
    return 0;
}
