// Takes the place of cadmpeg in tests: `test_cadmpeg convert|dump --force <file> -o <output>`. The
// file holds the STEP text and the CADIR text that the test wants, with this line between them.

#include <fstream>
#include <iterator>
#include <string>

int main(int argc, char** argv) {
    constexpr const char* kBetween = "\n==== history ====\n";
    if (argc != 6) {
        return 2;
    }
    std::ifstream in(argv[3], std::ios::binary);
    const std::string all{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    const auto between = all.find(kBetween);
    if (between == std::string::npos) {
        return 1;
    }
    const bool shape = std::string(argv[1]) == "convert";
    std::ofstream out(argv[5], std::ios::binary);
    out << (shape ? all.substr(0, between) : all.substr(between + std::string(kBetween).size()));
    return out ? 0 : 2;
}
