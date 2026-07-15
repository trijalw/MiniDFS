#include "storage_node.h"
#include "../common/portable_threads.h"
#include <iostream>
#include <string>

int main(int argc, char* argv[]) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <storage_node_id> [config_file]" << std::endl;
        std::cerr << "Example: " << argv[0] << " node1 config.txt" << std::endl;
        return 1;
    }

    std::string node_id = argv[1];
    std::string config_file = "config.txt";
    if (argc > 2) {
        config_file = argv[2];
    }

    StorageNode node;
    if (!node.init(node_id, config_file)) {
        std::cerr << "Failed to initialize Storage Node " << node_id << std::endl;
        return 1;
    }

    node.start();

    std::cout << "==================================================" << std::endl;
    std::cout << "MiniDFS Storage Node '" << node_id << "' is Running." << std::endl;
    std::cout << "Type 'exit' to stop the storage node." << std::endl;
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

    node.stop();
    return 0;
}
