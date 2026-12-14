#pragma once

// A ZIP entry's uncompressed size comes from its header, which a hostile file sets to
// whatever it likes: miniz would try to allocate all of it. A game, a track or a firmware
// is never this big, so an entry above the cap is refused instead of extracted.

#include "miniz.h"

namespace plum {

constexpr mz_uint64 kMaxZipEntryBytes = 512ull * 1024 * 1024;

// Like mz_zip_reader_extract_to_heap(zip, index, size, 0), but nullptr when the entry
// declares more than kMaxZipEntryBytes. Free the result with mz_free.
inline void* extractZipEntry(mz_zip_archive* zip, mz_uint index, size_t* size) {
    mz_zip_archive_file_stat st;
    if (!mz_zip_reader_file_stat(zip, index, &st) || st.m_uncomp_size > kMaxZipEntryBytes) return nullptr;
    return mz_zip_reader_extract_to_heap(zip, index, size, 0);
}

}  // namespace plum
