// .7z archives, read: the names of their files and the bytes of each. plumemu's own
// reader (no library): the 7z container, with its header packed or not, and the LZMA,
// LZMA2 and Copy methods, which are what 7-Zip and the other archivers use for game files.
// Not read: encrypted archives, and the filters for programs (BCJ, BCJ2, Delta) and other
// methods (PPMd, BZip2, Deflate); open() or extract() says so.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace plum {

class SevenZip {
public:
    struct Entry {
        std::string name;  // UTF-8, with '/' between folders as 7-Zip stores it
        uint64_t size = 0;
        bool directory = false;
    };

    // True if the bytes start as a .7z does.
    static bool isSevenZip(const uint8_t* data, size_t size);

    // Reads the archive's list of files. False, with why, if it is not a .7z or uses what
    // this reader does not read.
    bool open(std::vector<uint8_t> data, std::string* error = nullptr);
    const std::vector<Entry>& entries() const { return entries_; }
    // The bytes of entry `index`.
    bool extract(size_t index, std::vector<uint8_t>& out, std::string* error = nullptr);

    struct Coder {
        std::vector<uint8_t> id;
        std::vector<uint8_t> props;
        uint32_t inStreams = 1, outStreams = 1;
    };
    struct Folder {
        std::vector<Coder> coders;
        std::vector<std::pair<uint32_t, uint32_t>> bindPairs;  // (in index, out index)
        std::vector<uint32_t> packedStreams;                     // in indexes fed by packed streams
        std::vector<uint64_t> unpackSizes;                       // one per out stream
        uint32_t firstPackStream = 0;
        uint64_t unpackSize() const;
    };
    struct StreamsInfo {
        uint64_t packPos = 0;
        std::vector<uint64_t> packSizes;
        std::vector<Folder> folders;
        std::vector<bool> folderCrcs;            // the folders whose CRC the header has
        std::vector<uint32_t> streamsPerFolder;  // files in each folder
        std::vector<uint64_t> streamSizes;       // each file's size, folder by folder
    };

private:
    bool decodeFolder(const StreamsInfo& info, size_t folder, std::vector<uint8_t>& out, std::string* error);

    std::vector<uint8_t> data_;
    StreamsInfo streams_;
    std::vector<Entry> entries_;
    // Where each entry is: its folder (-1: an empty file) and its offset in it.
    std::vector<int64_t> entryFolder_;
    std::vector<uint64_t> entryOffset_;
    // The last folder unpacked, kept for the next file of the same folder.
    int64_t cachedFolder_ = -1;
    std::vector<uint8_t> cached_;
};

// LZMA and LZMA2 on their own (SevenZip uses them; tests too). `props` as 7z stores them:
// LZMA's 5 bytes (lc, lp, pb and the dictionary size), LZMA2's 1. Writes `size` bytes.
bool lzmaDecode(const uint8_t* props, size_t propsSize, const uint8_t* in, size_t inSize, uint64_t size,
                std::vector<uint8_t>& out);
bool lzma2Decode(const uint8_t* in, size_t inSize, uint64_t size, std::vector<uint8_t>& out);

}  // namespace plum
