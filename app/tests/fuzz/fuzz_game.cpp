// libFuzzer: a game file of any console. The first byte picks the extension (so the core
// that reads it); the rest is the file. If it opens, a few frames run, a state is saved
// and loaded back.
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

#include "mcp/session.h"

namespace {
const char* const kExtensions[] = {".nes", ".sfc", ".gb", ".gbc", ".gba", ".md", ".sms", ".gg", ".pce", ".ws", ".wsc",
                                   ".a26", ".a78", ".lnk", ".ngp", ".ngc", ".col", ".mx1", ".vb", ".vec", ".bin",
                                   ".zip", ".32x", ".sg"};
}

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    if (size < 2) return 0;
    static const std::filesystem::path dir = [] {
        std::filesystem::path d = std::filesystem::temp_directory_path() / ("plumemu_fuzz_" + std::to_string(getpid()));
        std::filesystem::create_directories(d);
        return d;
    }();
    const size_t n = sizeof kExtensions / sizeof *kExtensions;
    const std::filesystem::path file = dir / (std::string("game") + kExtensions[data[0] % n]);
    {
        std::ofstream out(file, std::ios::binary);
        out.write(reinterpret_cast<const char*>(data + 1), static_cast<std::streamsize>(size - 1));
    }
    plumemu::mcp::Session session;
    std::string error;
    if (session.load(file.string(), &error)) {
        session.step(3);
        if (session.saveState("f", &error)) session.loadState("f", &error);
    }
    return 0;
}
