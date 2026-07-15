#include "metadata_server.h"
#include "../common/portable_threads.h"
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    std::string config_file = "config.txt";
    if (argc > 1) {
        config_file = argv[1];
    }

    MetadataServer server;
    if (!server.init(config_file)) {
        std::cerr << "Failed to initialize Metadata Server." << std::endl;
        return 1;
    }

    server.start();

    std::cout << "==================================================" << std::endl;
    std::cout << "MiniDFS Metadata Server is Running." << std::endl;
    std::cout << "Type 'exit' to stop the server." << std::endl;
    std::cout << "==================================================" << std::endl;

    std::string cmd;
    while (true) {
        if (std::cin >> cmd) {
            if (cmd == "exit") {
                break;
            }
        } else {
            portable_sleep(1);
        }
    }

    server.stop();
    return 0;
}
