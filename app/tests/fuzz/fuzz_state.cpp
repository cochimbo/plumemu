// libFuzzer: a savestate file fed to a running console (a small NES program is loaded once).
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>
#include <vector>

#include "mcp/session.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    static plumemu::mcp::Session* session = [] {
        const std::filesystem::path file =
            std::filesystem::temp_directory_path() / ("plumemu_fuzz_state_" + std::to_string(getpid()) + ".nes");
        std::vector<uint8_t> rom = {'N', 'E', 'S', 0x1A, 1, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};
        std::vector<uint8_t> prg(16384, 0xEA);
        prg[0x3FFC] = 0x00, prg[0x3FFD] = 0x80;
        rom.insert(rom.end(), prg.begin(), prg.end());
        rom.insert(rom.end(), 8192, 0);
        std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(rom.data()), static_cast<std::streamsize>(rom.size()));
        auto* s = new plumemu::mcp::Session;
        std::string error;
        s->load(file.string(), &error);
        s->step(2);
        return s;
    }();
    if (!session->loaded()) return 0;
    const std::filesystem::path file = std::filesystem::temp_directory_path() / ("plumemu_fuzz_state_" + std::to_string(getpid()) + ".state");
    std::ofstream(file, std::ios::binary).write(reinterpret_cast<const char*>(data), static_cast<std::streamsize>(size));
    std::string error;
    if (session->loadStateFile(file.string(), &error)) session->step(1);
    return 0;
}
