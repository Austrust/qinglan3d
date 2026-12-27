#pragma once
#include "../model.hpp"
#include <zlib.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <map>
#include <stdexcept>
#include <string_view>
#include <unordered_map>

namespace ql::sw {
using Bytes = std::vector<uint8_t>;
using Streams = std::map<std::string, Bytes>;
using View = std::string_view;
inline View view(const Bytes& b) { return {reinterpret_cast<const char*>(b.data()), b.size()}; }

// The targeted Linux platforms are little endian. Records may be unaligned.
struct BadRecord {};
template<typename T> T at(View v, size_t i) {
    if (i > v.size() || sizeof(T) > v.size()-i) throw BadRecord{};
    T x;
    std::memcpy(&x,v.data()+i,sizeof x);
    return x;
}
inline uint32_t word(View v, size_t i) { return at<uint32_t>(v,i); }
struct Reader {
    View v;
    size_t p;
    template<typename T> T get() { T result=at<T>(v,p); p+=sizeof(T); return result; }
    uint32_t u32() { return get<uint32_t>(); }
    std::string text() {
        if (get<uint8_t>()!=255 || get<uint16_t>()!=0xfffe) throw BadRecord{};
        size_t n=get<uint8_t>();
        if (n==255) n=get<uint16_t>();
        if (n==65535) n=u32();
        if (n>8192 || p+n*2>v.size()) throw BadRecord{};
        std::string result;
        for(size_t i=0;i<n;i++) {
            unsigned c=get<uint16_t>();
            if (c<32 || (c>=0xdc00 && c<0xe000)) throw BadRecord{};
            if (c>=0xd800 && c<0xdc00) {
                unsigned low=get<uint16_t>();
                if (++i>=n || low<0xdc00 || low>=0xe000) throw BadRecord{};
                c=65536+(c-0xd800)*1024+(low-0xdc00);
            }
            if(c<128) result+=char(c);
            else {
                if(c>=65536) result+=char(240|(c>>18));
                if(c>=2048) result+=char((c>=65536?128:224)|((c>>12)&63));
                result+=char((c>=2048?128:192)|((c>>6)&63));
                result+=char(128|(c&63));
            }
        }
        return result;
    }
};
inline void limit() { throw std::runtime_error("SOLIDWORKS 显示数据过大，超出读取限制"); }
struct Budget {
    size_t bytes=1024ull*1024*1024, vertices=12000000, faces=2000000, files=512;
};
inline Streams modern(View v,Budget& budget) {
    Streams out;
    // Some file fragments contain dummy local headers. Only accept streams
    // with matching size and checksum, and keep the latest saved version.
    for(size_t i=0;(i=v.find(View("\x14\0\x06\0\x08\0",6),i))!=View::npos;i++) {
        if(i+26>v.size()) break;
        size_t n=word(v,i+22), c=word(v,i+14), u=word(v,i+18);
        if(n>1024 || !u || !c || i+26+n+c>v.size()) continue;
        std::string key(v.substr(i+26,n));
        for(char& x:key) { unsigned a=uint8_t(x); x=char((a>>4)|(a<<4)); }
        if(key!="Contents/DisplayLists" && key!="swXmlContents/COMPINSTANCETREE" && key.compare(0,18,"FaceTessellations/")!=0) continue;
        if(u>budget.bytes || out.size()>100000) limit();
        budget.bytes-=u;
        Bytes dst(u);
        auto src=reinterpret_cast<const Bytef*>(v.data()+i+26+n);
        z_stream z{};
        if(inflateInit2(&z,-15)!=Z_OK) throw BadRecord{};
        z.next_in=const_cast<Bytef*>(src); z.avail_in=c;
        z.next_out=dst.data(); z.avail_out=u;
        int rc=inflate(&z,Z_FINISH);
        inflateEnd(&z);
        if(rc!=Z_STREAM_END || z.total_out!=u) {
            if(c!=u) continue;
            std::memcpy(dst.data(),src,c);
        }
        if(crc32(0,dst.data(),u)!=word(v,i+10)) continue;
        out[key.substr(key.rfind('/')+1)]=std::move(dst);
        i+=25+n+c;
    }
    return out;
}

struct Table {
    size_t begin,end;
    size_t data[6];
    uint32_t count[6];
    bool parse(View v, size_t start) {
        begin=end=start;
        constexpr size_t widths[]={4,12,12,4,4,1};
        for(int k=0;k<6;k++) {
            if(end+16>v.size() || word(v,end)!=widths[k] || word(v,end+4)!=(widths[k]==12?100u:8u) || word(v,end+8)!=2) return false;
            count[k]=word(v,end+12);
            data[k]=end+16;
            end=data[k]+widths[k]*count[k];
            if(end>v.size()) return false;
        }
        if(!count[0] || count[4]!=count[0] || (count[2] && count[2]!=count[1])) return false;
        size_t sum=0;
        for(size_t j=0;j<count[0];j++) {
            size_t n=word(v,data[0]+4*j);
            if(n<3 || word(v,data[4]+4*j)!=n*2-2) return false;
            sum+=n;
        }
        return sum==count[1];
    }
};
inline std::vector<Table> tables(View v,Budget& budget) {
    std::vector<Table> result;
    constexpr View start("\x04\0\0\0\x08\0\0\0\x02\0\0\0",12);
    for(size_t p=0;(p=v.find(start,p))!=View::npos;) {
        Table t;
        if(!t.parse(v,p)) { ++p; continue; }
        if(!budget.faces || t.count[1]>budget.vertices) limit();
        --budget.faces;
        budget.vertices-=t.count[1];
        result.push_back(t);
        p=t.end;
    }
    return result;
}
inline bool good(glm::vec3 v) { return glm::all(glm::lessThan(glm::abs(v),glm::vec3(1e9f))); }

// Weld positions only for edge counting within this face. Render vertices
// retain their own normals, including at seams and sharp creases.
inline void addFace(Mesh& m,View v,const Table& t) {
    uint32_t base=m.vertices.size();
    std::map<std::array<float,3>,uint32_t> weld;
    std::vector<uint32_t> ids;
    std::unordered_map<uint64_t,unsigned> edges;
    for(size_t i=0;i<t.count[1];i++) {
        Vertex w;
        w.position=at<glm::vec3>(v,t.data[1]+12*i)*1000.f;
        if(!good(w.position)) throw BadRecord{};
        if(t.count[2]) w.normal=at<glm::vec3>(v,t.data[2]+12*i);
        if(!good(w.normal)) throw BadRecord{};
        ids.push_back(weld.emplace(std::array<float,3>{w.position.x,w.position.y,w.position.z},base+i).first->second);
        m.vertices.push_back(w);
    }
    auto line=[&](uint32_t i,uint32_t j) {
        uint32_t a=ids[i-base], b=ids[j-base];
        ++edges[(uint64_t(std::min(a,b))<<32)|std::max(a,b)];
    };
    const auto start=m.triangles.size();
    uint32_t first=base;
    for(size_t j=0;j<t.count[0];j++) {
        uint32_t n=word(v,t.data[0]+4*j);
        for(uint32_t k=2;k<n;k++) {
            uint32_t c=first+k,a=c-2,b=c-1;
            if(k&1) std::swap(a,b);
            auto& va=m.vertices[a]; auto& vb=m.vertices[b]; auto& vc=m.vertices[c];
            auto normal=glm::cross(vb.position-va.position,vc.position-va.position);
            if(!(glm::dot(normal,normal)>0)) continue;
            if(!t.count[2]) { va.normal+=normal; vb.normal+=normal; vc.normal+=normal; }
            else if(glm::dot(normal,va.normal+vb.normal+vc.normal)<0) std::swap(a,b);
            m.triangles.insert(m.triangles.end(),{a,b,c});
            line(a,b); line(b,c); line(c,a);
        }
        first+=n;
    }
    // All strips in the display table belong to one tessellated face.
    if(m.triangles.size()>start) m.faces.push_back({uint32_t(start),uint32_t(m.triangles.size()-start),0});
    for(size_t i=base;i<m.vertices.size();i++) {
        auto& n=m.vertices[i].normal;
        n=glm::length(n)>0 ? glm::normalize(n) : glm::vec3(0,0,1);
    }
    for(auto [key,count]:edges) if(count==1) {
        m.edges.push_back(m.vertices[key>>32].position);
        m.edges.push_back(m.vertices[uint32_t(key)].position);
    }
}
} // namespace ql::sw
