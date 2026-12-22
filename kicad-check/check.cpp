#include "kicad_test_board.hpp"
#include "spark3d/electronics/kicad.hpp"
#include "spark3d/process/process_runner.hpp"

#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>

using namespace spark3d;
namespace fs = std::filesystem;

int Try(const fs::path& board, const fs::path& step) {
    const auto read = electronics::ReadKicadBoard(board);
    if (!read) {
        std::printf("read failed: %s\n", read.error.c_str());
        return 1;
    }
    const auto start = std::chrono::steady_clock::now();
    const auto done = electronics::ExportKicadBoardToStep({}, board, read.value.origin, step);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    if (!done) {
        std::printf("export failed after %.1f s: %s\n", seconds, done.error.c_str());
        return 1;
    }
    std::ifstream in(step, std::ios::binary);
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    int products = 0;
    int solids = 0;
    for (std::size_t at = 0; (at = text.find("=PRODUCT(", at)) != std::string::npos; ++at) ++products;
    for (std::size_t at = 0; (at = text.find(" = PRODUCT(", at)) != std::string::npos; ++at) ++products;
    for (std::size_t at = 0; (at = text.find("MANIFOLD_SOLID_BREP(", at)) != std::string::npos; ++at) ++solids;
    std::printf("OK %.1f s, %zu bytes, %d products, %d solids, %zu components\n", seconds, text.size(), products, solids,
                read.value.device.components.size());
    return 0;
}

int main(int argc, char** argv) {
    std::printf("program: %s\n", process::PathToUtf8(electronics::FindKicadCli()).c_str());
    const fs::path folder = fs::temp_directory_path() / u8"Ger\u00e4te \u30c6\u30b9\u30c8 & co";
    fs::create_directories(folder);
    const fs::path board = folder / u8"Pr\u00fcf \u57fa\u677f.kicad_pcb";
    std::ofstream(board, std::ios::binary) << TestBoard();
    int bad = Try(board, folder / u8"\u00fc.step");
    std::fflush(stdout);
    if (argc > 1) bad += Try(argv[1], folder / "demo.step");
    return bad;
}
