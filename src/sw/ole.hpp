#pragma once

#include <zlib.h>
#include <algorithm>
#include <cstdint>
#include <map>
#include <stdexcept>
#include <string>
#include <vector>

namespace ql::sw {
namespace ole_detail {
using Bytes = std::vector<uint8_t>;
using Streams = std::map<std::string, Bytes>;
constexpr uint32_t end = 0xfffffffeu, none = 0xffffffffu;
constexpr size_t limit = 512ull << 20;

inline void require(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}

// All integers are little endian. Callers first validate the containing
// structure (header, sector, 128-byte directory record or block header).
inline uint16_t u16(const uint8_t* p) {
    return uint16_t(p[0]) | (uint16_t(p[1]) << 8);
}
inline uint32_t u32(const uint8_t* p) {
    return u16(p) | (uint32_t(u16(p+2)) << 16);
}

inline void inflateBlock(Bytes& out, const uint8_t* data, size_t count, size_t expected,
                         size_t budget, bool raw = false) {
    require(expected <= budget - out.size(), "SOLIDWORKS 解压数据超过安全上限");
    z_stream z{};
    require(inflateInit2(&z, raw ? -MAX_WBITS : MAX_WBITS) == Z_OK, "无法初始化解压器");
    struct Cleanup { z_stream* z; ~Cleanup() { inflateEnd(z); } } cleanup{&z};
    z.next_in = const_cast<Bytef*>(data);
    z.avail_in = static_cast<uInt>(count);
    auto offset = out.size();
    out.resize(offset + expected + 1); // detect lengths smaller than the actual data
    z.next_out = out.data() + offset;
    z.avail_out = static_cast<uInt>(expected + 1);
    require(inflate(&z, Z_FINISH) == Z_STREAM_END && z.total_out == expected && !z.avail_in,
            "SOLIDWORKS 压缩块校验失败或长度不符");
    out.resize(offset + expected);
}

// Block framing documented at https://github.com/OpenAEC-Foundation/solidworks-dll/blob/main/docs/FORMAT.md
inline Bytes zlb(const Bytes& src, size_t budget) {
    constexpr uint8_t signature[] = {0x23,0x1d,0xd5,0x71,0xda,0x81,0x48,0xa2,
                                     0xa8,0x58,0x98,0xb2,0x1b,0x89,0xef,0x99};
    require(src.size() >= 24 && std::equal(signature, signature+16, src.begin()),
            "无法识别 SOLIDWORKS ZLB 数据头");
    Bytes out;
    size_t pos = 16;
    while (pos < src.size()) {
        require(src.size()-pos >= 8, "SOLIDWORKS ZLB 压缩块头不完整");
        auto size = u32(&src[pos]), packed = u32(&src[pos+4]);
        pos += 8;
        if (!size && !packed && pos == src.size()) break;
        require(size && size <= (1u << 20) && packed && packed <= src.size()-pos,
                "SOLIDWORKS ZLB 压缩块大小异常");
        inflateBlock(out, src.data()+pos, packed, size, budget);
        pos += packed;
    }
    return out;
}

// Accept only a self-contained ZIP local record. Never extract to disk.
inline Bytes zip(const Bytes& src, size_t budget) {
    auto* p = src.data();
    require(src.size() >= 30 && u32(p) == 0x04034b50 && !(u16(p+6) & 9),
            "暂不支持此版本的 SOLIDWORKS __Zip 数据");
    const size_t pos = 30 + u16(p+26) + u16(p+28);
    const auto packed = u32(p+18), size = u32(p+22);
    require(pos <= src.size() && packed <= src.size()-pos && size <= budget,
            "SOLIDWORKS ZIP 流长度异常");
    Bytes out;
    if (u16(p+8) == 8) inflateBlock(out, p+pos, packed, size, budget, true);
    else if (u16(p+8) == 0 && size == packed) out.assign(p+pos, p+pos+packed);
    else throw std::runtime_error("暂不支持此 SOLIDWORKS ZIP 压缩方法");
    require(crc32(0, out.data(), size) == u32(p+14), "SOLIDWORKS ZIP 校验失败");
    return out;
}

// MS-CFB v3/v4. Keep sector IDs instead of copying the entire mini stream.
class Compound {
    const Bytes& file;
    size_t block = 0, sectors = 0, miniSize = 0;
    std::vector<uint32_t> fat, miniFat, miniPool, directory;
    std::vector<bool> used, miniUsed;
    struct Stream { uint32_t first; size_t size; int encoding; size_t depth; };
    std::map<std::string, Stream> selected;

    const uint8_t* sector(uint32_t id) const {
        require(id < sectors, "OLE 扇区编号越界");
        return file.data() + (size_t(id)+1)*block;
    }
    static void claim(std::vector<bool>& taken, uint32_t id) {
        require(id < taken.size() && !taken[id], "OLE 扇区链越界、重复或成环");
        taken[id] = true;
    }
    void readFat() {
        auto* header = file.data();
        auto count = u32(header+44), dif = u32(header+68), extra = u32(header+72);
        const auto per = block/4;
        require(count && count <= sectors && size_t(count)*per >= sectors && extra <= sectors,
                "OLE 扇区分配表大小异常");
        auto add = [&](uint32_t id) {
            claim(used, id);
            fat.push_back(id);
        };
        for (size_t i = 0; i < 109 && fat.size() < count; ++i) add(u32(header+76+4*i));
        for (uint32_t i = 0; i < extra; ++i) {
            claim(used, dif);
            const auto* p = sector(dif);
            for (size_t j = 0; j < per-1 && fat.size() < count; ++j) add(u32(p+4*j));
            dif = u32(p+block-4);
        }
        // Some legacy writers leave FREESECT in the final DIFAT link.
        require(fat.size() == count && (!extra || dif == end || dif == none), "OLE 扩展分配表不完整");
    }
    std::vector<uint32_t> chain(uint32_t first, size_t bound, bool mini = false) {
        const auto& table = mini ? miniFat : fat;
        auto& taken = mini ? miniUsed : used;
        std::vector<uint32_t> ids;
        for (auto id = first; id != end; ) {
            require(ids.size() < bound, "OLE 扇区链超出声明长度");
            claim(taken, id);
            ids.push_back(id);
            const size_t n = id / (block/4);
            require(n < table.size(), "OLE 分配表缺少扇区索引");
            id = u32(sector(table[n]) + (id % (block/4))*4);
        }
        return ids;
    }
    const uint8_t* record(uint32_t id) const {
        auto n = id / (block/128);
        require(n < directory.size(), "OLE 目录编号越界");
        return sector(directory[n]) + (id % (block/128))*128;
    }
    size_t sizeOf(const uint8_t* p) const {
        return u32(p+120) + (block == 4096 ? uint64_t(u32(p+124)) << 32 : 0);
    }
    void select(const uint8_t* p, size_t depth) {
        auto length = u16(p+64);
        require(length >= 2 && length <= 64 && length%2 == 0 && !u16(p+length-2),
                "OLE 流名称长度异常");
        std::string name;
        for (int i = 0; i < length-2; i += 2) {
            auto ch = u16(p+i);
            if (ch > 127) return;
            name += char(ch);
        }
        int encoding = 0;
        if (name.size() >= 5) {
            auto suffix = name.substr(name.size()-5);
            if (suffix == "__ZLB") encoding = 2;
            if (suffix == "__Zip") encoding = 1;
            if (encoding) name.resize(name.size()-5);
        }
        if (name != "DisplayLists" && name != "COMPINSTANCETREE" && name != "VisualStates") return;
        Stream candidate{u32(p+116), sizeOf(p), encoding, depth};
        // Prefer the parent document over embedded parts, and current data
        // over empty compatibility streams when two encodings coexist.
        auto it = selected.find(name);
        if (it == selected.end() || depth < it->second.depth ||
            (depth == it->second.depth && candidate.size &&
             (!it->second.size || encoding > it->second.encoding))) selected[name] = candidate;
    }
    void readDirectory() {
        const auto* root = record(0);
        require(root[66] == 5, "OLE 缺少根目录");
        miniSize = sizeOf(root);
        require(miniSize <= file.size(), "OLE 小流容器大小异常");
        if (miniSize) {
            size_t n = (miniSize + block-1)/block;
            miniPool = chain(u32(root+116), n);
            require(miniPool.size() == n, "OLE 小流容器不完整");
            miniUsed.resize(miniSize/64);
        }
        // Follow only live storage children and their red-black tree siblings.
        std::vector<bool> seen(directory.size()*(block/128));
        seen[0] = true;
        std::vector<std::pair<uint32_t, size_t>> pending{{u32(root+76), 1}};
        while (!pending.empty()) {
            auto [id, depth] = pending.back();
            pending.pop_back();
            if (id == none) continue;
            require(id < seen.size() && !seen[id], "OLE 目录树越界或成环");
            seen[id] = true;
            auto* p = record(id);
            if (p[66] == 2) select(p, depth);
            else if (p[66] == 1) pending.emplace_back(u32(p+76), depth+1);
            else throw std::runtime_error("OLE 目录项类型异常");
            pending.emplace_back(u32(p+68), depth);
            pending.emplace_back(u32(p+72), depth);
        }
    }
    Bytes read(const Stream& stream) {
        if (!stream.size) return {};
        bool small = stream.size < 4096;
        const size_t unit = small ? 64 : block;
        require(stream.size <= limit && stream.size <= file.size(), "OLE 显示流大小异常或超过安全上限");
        size_t n = (stream.size+unit-1)/unit;
        auto ids = chain(stream.first, n, small);
        require(ids.size() == n, "OLE 数据流不完整");
        Bytes bytes;
        bytes.reserve(stream.size);
        for (auto id : ids) {
            const auto* p = small ? sector(miniPool[id/(block/64)]) + (id%(block/64))*64 : sector(id);
            bytes.insert(bytes.end(), p, p+std::min(unit, stream.size-bytes.size()));
        }
        return bytes;
    }
public:
    explicit Compound(const Bytes& input) : file(input) {
        constexpr uint8_t magic[] = {0xd0,0xcf,0x11,0xe0,0xa1,0xb1,0x1a,0xe1};
        auto* h = file.data();
        require(file.size() >= 512 && std::equal(magic, magic+8, h), "不是有效的 OLE 复合文件");
        const auto version = u16(h+26), shift = u16(h+30);
        require(((version == 3 && shift == 9) || (version == 4 && shift == 12)) &&
                u16(h+28) == 0xfffe && u16(h+32) == 6 && u32(h+56) == 4096,
                "OLE 文件版本或扇区参数异常");
        block = size_t(1) << shift;
        require(file.size() >= 2*block && file.size()%block == 0, "OLE 文件被截断");
        sectors = file.size()/block - 1;
        used.resize(sectors);
        readFat();
        directory = chain(u32(h+48), (64ull << 20)/block);
        if (version == 4) require(directory.size() == u32(h+40), "OLE 目录长度不符");
        auto n = u32(h+64);
        if (n) {
            miniFat = chain(u32(h+60), n);
            require(miniFat.size() == n, "OLE 小扇区分配表不完整");
        }
        readDirectory();
    }
    Streams streams() {
        Streams out;
        size_t budget = limit;
        for (const auto& [name, stream] : selected) {
            auto data = read(stream);
            if (stream.encoding == 2) data = zlb(data, budget);
            if (stream.encoding == 1) data = zip(data, budget);
            require(data.size() <= budget, "SOLIDWORKS 流总大小超过安全上限");
            budget -= data.size();
            out.emplace(name, std::move(data));
        }
        return out;
    }
};
} // namespace ole_detail

inline std::map<std::string, std::vector<uint8_t>> oleStreams(const std::vector<uint8_t>& file) {
    return ole_detail::Compound(file).streams();
}
} // namespace ql::sw
