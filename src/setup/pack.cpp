// Build tool: packs the program files into the blob that the setup carries as a resource.
//   arc-pack <out.bin> <name>=<file> ...
// Layout: "ARCP", u32 count, then per file: u16 name length, name, u64 size, u64 packed size, zstd frame.
#include <zstd.h>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

template <class T>
static void put(std::ofstream& out, T v) { out.write(reinterpret_cast<const char*>(&v), sizeof v); }

int main(int argc, char** argv) {
    if (argc < 3) return 2;
    std::ofstream out(argv[1], std::ios::binary);
    out.write("ARCP", 4);
    put(out, static_cast<uint32_t>(argc - 2));
    ZSTD_CCtx* context = ZSTD_createCCtx();
    ZSTD_CCtx_setParameter(context, ZSTD_c_compressionLevel, 19);
    ZSTD_CCtx_setParameter(context, ZSTD_c_checksumFlag, 1);
    for (int i = 2; i < argc; ++i) {
        const std::string arg = argv[i];
        const size_t equals = arg.find('=');
        if (equals == std::string::npos) return 2;
        const std::string name = arg.substr(0, equals);
        std::ifstream in(arg.substr(equals + 1), std::ios::binary);
        if (!in) {
            std::fprintf(stderr, "arc-pack: cannot read %s\n", arg.c_str());
            return 1;
        }
        const std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        std::vector<char> packed(ZSTD_compressBound(data.size()));
        const size_t n = ZSTD_compress2(context, packed.data(), packed.size(), data.data(), data.size());
        if (ZSTD_isError(n)) return 1;
        put(out, static_cast<uint16_t>(name.size()));
        out.write(name.data(), static_cast<std::streamsize>(name.size()));
        put(out, static_cast<uint64_t>(data.size()));
        put(out, static_cast<uint64_t>(n));
        out.write(packed.data(), static_cast<std::streamsize>(n));
    }
    ZSTD_freeCCtx(context);
    return out ? 0 : 1;
}
