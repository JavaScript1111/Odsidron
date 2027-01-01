#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "guardian/session.h"
#include "ui/layout.h"

namespace {

void printBanner() {
    std::printf("Guardian PC - memory scanner for games\n");
    std::printf("type 'help' for commands; 'list' shows processes; 'quit' exits\n\n");
}

}  // namespace

int main(int argc, char** argv) {
    guardian::Session session;

    // --exec "cmd" lets scripts and the tests drive the same command pipeline.
    // --ui-dump prints the overlay layout, so the widget tree can be checked
    // (and rendered) without Windows.
    bool ranCommands = false;
    bool dumpUi = false;
    bool collapsedBar = false;
    std::string lastMessage;
    for (int i = 1; i < argc; ++i) {
        const std::string argument = argv[i];
        if (argument == "--exec" && i + 1 < argc) {
            const std::string output = session.execute(argv[++i]);
            if (!output.empty()) std::printf("%s\n", output.c_str());
            lastMessage = output.substr(0, output.find('\n'));
            ranCommands = true;
        } else if (argument == "--ui-dump") {
            dumpUi = true;
        } else if (argument == "--ui-bar") {
            dumpUi = true;
            collapsedBar = true;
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
    if (dumpUi) {
        std::vector<guardian::ProcessEntry> processes = guardian::Target::list(nullptr);
        guardian::ui::UiState state;
        state.valueText = "987654321";
        state.replaceText = "99999";
        state.collapsed = collapsedBar;
        if (session.scanner().hasResults()) state.selectedHit = 0;
        const int width = collapsedBar ? guardian::ui::kBarWidth : guardian::ui::kDefaultWidth;
        const int height = collapsedBar ? guardian::ui::kBarHeight : guardian::ui::kDefaultHeight;
        const guardian::ui::UiModel model =
            guardian::ui::buildUi(session, state, processes, lastMessage, width, height);
        for (const guardian::ui::Widget& widget : model.widgets) {
            std::printf("%d %d %d %d %d %d\t%s\t%s\n", widget.rect.x, widget.rect.y,
                        widget.rect.w, widget.rect.h, static_cast<int>(widget.kind),
                        widget.selected ? 1 : 0, widget.label.c_str(), widget.action.c_str());
        }
        return 0;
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
