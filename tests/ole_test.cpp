// g++ -std=c++17 -Isrc tests/ole_test.cpp -lz -o ole_test
// Optional arguments are read-only part/assembly files. Print sizes, never contents.
#include "sw/ole.hpp"
#include <algorithm>
#include <fstream>
#include <iostream>
#include <iterator>

namespace {
using Bytes = std::vector<uint8_t>;
constexpr uint32_t last = 0xfffffffeu, freeId = 0xffffffffu;

void check(bool ok) {
    if (!ok) throw std::runtime_error("OLE fixture assertion failed");
}
void put(Bytes& data, size_t offset, uint32_t n, size_t width = 4) {
    for (size_t i = 0; i < width; ++i) data.at(offset+i) = uint8_t(n >> (8*i));
}
Bytes compressed() {
    Bytes data{0x23,0x1d,0xd5,0x71,0xda,0x81,0x48,0xa2,0xa8,0x58,0x98,0xb2,0x1b,0x89,0xef,0x99};
    for (auto n : {2000, 1000}) {
        Bytes body(n, 42);
        uLongf size = compressBound(n);
        auto pos = data.size();
        data.resize(pos+8+size);
        check(compress(data.data()+pos+8, &size, body.data(), n) == Z_OK);
        put(data, pos, n);
        put(data, pos+4, size);
        data.resize(pos+8+size);
    }
    data.resize(data.size()+8);
    return data;
}

// Synthetic v3/v4 storage: FAT, directory, miniFAT, mini stream and a
// regular stream. A small two-member ZLB crosses mini sector boundaries.
Bytes fixture(size_t block) {
    Bytes file(5*block+4096);
    put(file, 0, 0xe011cfd0); put(file, 4, 0xe11ab1a1);
    put(file, 24, 62, 2); put(file, 26, block == 512 ? 3 : 4, 2);
    put(file, 28, 0xfffe, 2); put(file, 30, block == 512 ? 9 : 12, 2);
    put(file, 32, 6, 2); put(file, 40, block == 512 ? 0 : 1);
    put(file, 44, 1); put(file, 48, 1); put(file, 56, 4096);
    put(file, 60, 2); put(file, 64, 1); put(file, 68, last);
    std::fill(file.begin()+80, file.begin()+512, 255);
    std::fill(file.begin()+block, file.begin()+2*block, 255);
    put(file, block, 0xfffffffdu);
    for (int id : {1,2,3}) put(file, block+4*id, last);
    for (size_t i = 0; i < 4096/block; ++i)
        put(file, block+4*(4+i), i+1 == 4096/block ? last : 5+i);
    auto entry = [&](int id, std::string name, uint32_t first, size_t bytes) {
        auto p = 2*block+id*128;
        for (size_t j = 0; j < name.size(); ++j) file[p+j*2] = name[j];
        put(file, p+64, 2*name.size()+2, 2);
        file[p+66] = id ? 2 : 5;
        file[p+67] = 1;
        put(file, p+68, freeId); put(file, p+72, id == 1 || id == 2 ? id+1 : freeId);
        put(file, p+76, id ? freeId : 1);
        put(file, p+116, first); put(file, p+120, bytes);
    };
    auto zlb = compressed();
    check(zlb.size() > 64 && zlb.size() <= 128);
    entry(0, "Root Entry", 3, 192);
    entry(1, "DisplayLists__ZLB", 1, zlb.size());
    entry(2, "COMPINSTANCETREE", 4, 4096);
    entry(3, "VisualStates__Zip", 2, 33);
    put(file, 3*block, last); put(file, 3*block+4, 0); put(file, 3*block+8, last);
    std::copy_n(zlb.begin(), 64, file.begin()+4*block+64);
    std::copy(zlb.begin()+64, zlb.end(), file.begin()+4*block);
    auto zip = 4*block+128;
    put(file, zip, 0x04034b50); put(file, zip+18, 3); put(file, zip+22, 3);
    put(file, zip+30, 0x030201, 3); put(file, zip+14, crc32(0, file.data()+zip+30, 3));
    file[5*block] = '<'; file.back() = '>';
    return file;
}
void reject(Bytes file, size_t offset, uint32_t value) {
    put(file, offset, value);
    try { (void)ql::sw::oleStreams(file); }
    catch (const std::runtime_error&) { return; }
    throw std::runtime_error("Damaged fixture accepted at offset " + std::to_string(offset));
}
void test(size_t b) {
    auto file = fixture(b);
    auto streams = ql::sw::oleStreams(file);
    check(streams.size() == 3 && streams.at("DisplayLists") == Bytes(3000,42));
    const auto& tree = streams.at("COMPINSTANCETREE");
    check(tree.size() == 4096 && tree.front() == '<' && tree.back() == '>');
    check(streams.at("VisualStates") == Bytes({1,2,3}));
    reject(file, 0, 0);                  // bad signature
    reject(file, 76, freeId);            // missing FAT
    reject(file, b+4, 1);                // directory cycle
    reject(file, 2*b+128+72, 1);         // sibling cycle
    reject(file, 2*b+256+120, freeId);   // oversized regular stream
    reject(file, 3*b+4, 1);              // miniFAT cycle
    reject(file, 4*b+64+16, 1u << 30);   // invalid output bound
    reject(file, 4*b+64+20, 0);          // invalid compressed length
    reject(file, 4*b+64+24, 0);          // corrupt compressed bytes
    reject(file, 4*b+128+14, 0);         // invalid ZIP CRC
}
} // namespace

int main(int argc, char** argv) try {
    test(512);
    test(4096);
    std::cout << "OLE v3/v4 fixtures passed\n";
    for (int i = 1; i < argc; ++i) {
        std::ifstream f(argv[i], std::ios::binary);
        check(bool(f));
        Bytes src{std::istreambuf_iterator<char>(f), {}};
        auto streams = ql::sw::oleStreams(src);
        check(!streams.empty());
        for (const auto& [name, data] : streams) std::cout << name << ' ' << data.size() << '\n';
    }
    return 0;
} catch (const std::exception& e) {
    std::cerr << e.what() << '\n';
    return 1;
}
