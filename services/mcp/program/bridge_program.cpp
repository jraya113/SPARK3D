// The small program that the Claude desktop app starts to reach the running SPARK3D. It is packed
// into Spark-Designer.mcpb, see manifest.json.in.
#include "spark3d/services/mcp/bridge.hpp"

#include <iostream>
#include <string>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#include <cstdio>
#endif

int main() {
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    spark3d::services::mcp::Bridge bridge(spark3d::services::mcp::ConnectionFile());
    for (std::string line; std::getline(std::cin, line);) {
        if (line.find_first_not_of(" \r") == std::string::npos) {
            continue;
        }
        if (const auto answer = bridge.Answer(line); !answer.empty()) {
            std::cout << answer << '\n' << std::flush;
        }
    }
    return 0;
}
