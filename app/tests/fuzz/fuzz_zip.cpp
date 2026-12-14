// libFuzzer: ZIP archives as the cores open them (miniz and the size cap).
#include <cstddef>
#include <cstdint>

#include "core/zip_limits.h"

extern "C" int LLVMFuzzerTestOneInput(const uint8_t* data, size_t size) {
    mz_zip_archive zip{};
    if (!mz_zip_reader_init_mem(&zip, data, size, 0)) return 0;
    const mz_uint count = mz_zip_reader_get_num_files(&zip);
    for (mz_uint i = 0; i < count && i < 64; ++i) {
        mz_zip_archive_file_stat st;
        if (!mz_zip_reader_file_stat(&zip, i, &st) || st.m_is_directory || st.m_uncomp_size > (1u << 20)) continue;
        size_t out = 0;
        if (void* bytes = plum::extractZipEntry(&zip, i, &out)) mz_free(bytes);
    }
    mz_zip_reader_end(&zip);
    return 0;
}
