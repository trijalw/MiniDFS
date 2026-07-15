#include "client.h"
#include <iostream>
#include <string>
#include <vector>

std::vector<std::string> parse_line(const std::string& line) {
    std::vector<std::string> tokens;
    std::string current = "";
    bool in_quotes = false;
    
    for (char c : line) {
        if (c == '"') {
            in_quotes = !in_quotes;
        } else if (c == ' ' && !in_quotes) {
            if (!current.empty()) {
                tokens.push_back(current);
                current.clear();
            }
        } else {
            current.push_back(c);
        }
    }
    if (!current.empty()) {
        tokens.push_back(current);
    }
    return tokens;
}

int main(int argc, char* argv[]) {
    std::string config_file = "config.txt";
    if (argc > 1) {
        config_file = argv[1];
    }

    Client client;
    if (!client.init(config_file)) {
        std::cerr << "Failed to initialize Client." << std::endl;
        return 1;
    }

    std::cout << "==================================================" << std::endl;
    std::cout << "          Welcome to MiniDFS CLI Client           " << std::endl;
    std::cout << "==================================================" << std::endl;
    std::cout << "Available Commands:" << std::endl;
    std::cout << "  upload <local_file>             Upload a file" << std::endl;
    std::cout << "  download <dfs_file> [local_dst] Download a file" << std::endl;
    std::cout << "  list                            List files on MiniDFS" << std::endl;
    std::cout << "  info <dfs_file>                 Print file chunk layout" << std::endl;
    std::cout << "  storage                         Show storage node status" << std::endl;
    std::cout << "  exit                            Close client" << std::endl;
    std::cout << "==================================================" << std::endl;

    std::string line;
    while (true) {
        std::cout << "\nminidfs> " << std::flush;
        if (!std::getline(std::cin, line)) {
            break;
        }

        std::vector<std::string> tokens = parse_line(line);
        if (tokens.empty()) {
            continue;
        }

        std::string cmd = tokens[0];
        if (cmd == "exit") {
            break;
        } else if (cmd == "upload") {
            if (tokens.size() < 2) {
                std::cout << "Usage: upload <local_file>" << std::endl;
            } else {
                client.upload_file(tokens[1]);
            }
        } else if (cmd == "download") {
            if (tokens.size() < 2) {
                std::cout << "Usage: download <dfs_file> [local_dest]" << std::endl;
            } else {
                std::string dest = (tokens.size() > 2) ? tokens[2] : "";
                client.download_file(tokens[1], dest);
            }
        } else if (cmd == "list") {
            client.list_files();
        } else if (cmd == "info") {
            if (tokens.size() < 2) {
                std::cout << "Usage: info <dfs_file>" << std::endl;
            } else {
                client.file_info(tokens[1]);
            }
        } else if (cmd == "storage") {
            client.storage_info();
        } else {
            std::cout << "Unknown command: " << cmd << std::endl;
            std::cout << "Type 'help' or check instructions." << std::endl;
        }
    }

    cleanup_network();
    return 0;
}
