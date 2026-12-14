#include <iostream>
#include <string>

namespace {

void print_help()
{
    std::cout << "Usage: pi98 [--help | --version]\n"
              << "A Pi-inspired coding agent for legacy Linux.\n"
              << "Model requests and project tools are not implemented yet.\n";
}

} // namespace

int main(int argc, char* argv[])
{
    if (argc == 1) {
        print_help();
        return 0;
    }

    if (argc == 2) {
        const std::string option(argv[1]);
        if (option == "--help") {
            print_help();
            return 0;
        }
        if (option == "--version") {
            std::cout << "pi98 0.1.0-dev\n";
            return 0;
        }
    }

    std::cerr << "pi98: invalid arguments; see --help\n";
    return 2;
}
