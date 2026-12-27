#include "sw/assembly.hpp"
#include "sw/ole.hpp"
#include <filesystem>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace ql::sw {
namespace {
namespace fs=std::filesystem;
struct File {
    int fd;
    ~File() { if(fd>=0) close(fd); }
};
Streams load(int dir,const std::string& path,Budget& budget,bool external=false) {
    File f{openat(dir,path.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK|(external?O_NOFOLLOW:0))};
    struct stat st{};
    if(f.fd<0 || fstat(f.fd,&st) || !S_ISREG(st.st_mode) || st.st_size<8) throw BadRecord{};
    if(!budget.files || st.st_size>1024ll*1024*1024) limit();
    --budget.files;
    Bytes data(st.st_size);
    for(size_t pos=0;pos<data.size();) {
        auto count=read(f.fd,data.data()+pos,data.size()-pos);
        if(count<=0) throw BadRecord{};
        pos+=count;
    }
    if(view(data).substr(0,8)=="\xd0\xcf\x11\xe0\xa1\xb1\x1a\xe1") {
        auto out=oleStreams(data);
        for(auto& kv:out) {
            if(kv.second.size()>budget.bytes) limit();
            budget.bytes-=kv.second.size();
        }
        return out;
    }
    return modern(view(data),budget);
}
View stream(const Streams& entries,const std::string& key) {
    auto it=entries.find(key);
    return it==entries.end()?View{}:view(it->second);
}
std::string lower(std::string s) {
    for(char& c:s) if(c>='A' && c<='Z') c+=32;
    return s;
}
// Never pass stored paths to filesystem APIs. Even a Windows absolute
// reference is usable only as a basename under the open assembly directory.
std::string sibling(std::string s) {
    if(s.find('\0')!=s.npos || s.find("..")!=s.npos || s.find("://")!=s.npos || s.substr(0,2)=="\\\\" || s.substr(0,2)=="//") return {};
    s.erase(0,s.find_last_of("/\\")+1);
    if(s.size()>255 || s.find(':')!=s.npos || s.size()<8 || lower(s.substr(s.size()-7))!=".sldprt") return {};
    return s;
}
using Color=glm::u8vec4;
// A visual-properties reference carries a COLORREF followed by a reserved
// word, a second COLORREF and two MFC strings. Ignore unmatched material data.
Color appearance(View v,bool bodyOnly=false) {
    Color color(0);
    constexpr View marker("\1\0\0\0\xff\xff\xff\xff",8);
    for(size_t p=0;(p=v.find(marker,p))!=View::npos;p+=8) {
        if(p+25>v.size() || uint8_t(v[p+9])!=128 || v[p+13] || word(v,p+14) || v.substr(p+22,3)!="\xff\xfe\xff") continue;
        // Body records carry their UTF-16 body name four bytes before the marker.
        if(bodyOnly) {
            auto start=v.substr(0,p).rfind("\xff\xfe\xff");
            if(start==v.npos || start+8+2*uint8_t(v[start+3])!=p) continue;
        }
        color={uint8_t(v[p+10]),uint8_t(v[p+11]),uint8_t(v[p+12]),255};
    }
    return color;
}
struct Shape { uint32_t index; glm::vec3 color; };
struct Importer {
    Budget budget;
    Scene scene;
    size_t missing=0,external=0;
    bool incomplete=false;
    std::map<std::string,Shape> models;
    std::optional<Shape> build(View v,const std::vector<Table>& t,size_t first,size_t end,size_t stop,Color fallback={}) {
        if(first==end) return {};
        Mesh mesh;
        Color body=appearance(v.substr(t[end-1].end,stop-t[end-1].end),true);
        if(!body.a) body=fallback;
        for(size_t i=first;i<end;i++) {
            size_t begin=mesh.vertices.size();
            addFace(mesh,v,t[i]);
            auto next=i+1==end?stop:t[i+1].begin;
            auto color=appearance(v.substr(t[i].end,next-t[i].end));
            if(color.a && color!=body) for(size_t j=begin;j<mesh.vertices.size();j++) mesh.vertices[j].color=color;
        }
        if(mesh.triangles.empty()) return {};
        Shape shape{uint32_t(scene.meshes.size()),body.a?glm::vec3(body)/255.f:steel};
        scene.meshes.push_back(std::move(mesh));
        return shape;
    }
    std::optional<Shape> part(const Streams& data) {
        auto v=stream(data,"DisplayLists");
        auto faces=tables(v,budget);
        return build(v,faces,0,faces.size(),v.size());
    }
    void place(const Instance& item,Shape shape) {
        auto name=item.path;
        std::string group;
        size_t slash=name.rfind('/');
        if(slash!=name.npos) {
            for(size_t i=0;i<slash;i++) {
                if(name[i]=='/') group+=" / "; else group+=name[i];
            }
            name.erase(0,slash+1);
        }
        scene.parts.push_back({name,group,shape.index,glm::mat4(item.placement),shape.color});
    }
    void assembly(const Streams& data, const fs::path& source) {
        Tree tree(stream(data,"COMPINSTANCETREE"));
        missing=tree.missing;
        auto v=stream(data,"DisplayLists");
        auto rec=records(v);
        std::map<std::string,std::string> keys;
        if(!tree.available) {
            incomplete=true;
            for(auto& r:rec) if(!r.instance.model.empty() && !sibling(r.instance.file).empty()) tree.leaves.push_back(r.instance);
        }
        for(auto& item:tree.leaves) keys[item.path]=item.model;
        // A deleted or hidden occurrence may still own the only display
        // tables for a visible reference to the same file and configuration.
        std::map<std::string,std::string> aliases;
        for(auto& r:rec) if(!r.instance.model.empty() && keys.count(r.instance.path))
            aliases[r.instance.model]=keys[r.instance.path];
        for(auto& r:rec) if(aliases.count(r.instance.model))
            keys.emplace(r.instance.path,aliases[r.instance.model]);
        auto t=tables(v,budget);
        std::map<std::string,Color> colors;
        size_t face=0;
        for(size_t j=0;j<rec.size();j++) {
            auto stop=j+1==rec.size()?v.size():rec[j+1].offset;
            auto& name=rec[j].instance.path;
            auto key=keys.find(name);
            while(face<t.size() && t[face].begin<rec[j].offset) ++face;
            auto first=face;
            while(face<t.size() && t[face].end<=stop) ++face;
            if(key==keys.end()) continue;
            if(first==face) {
                auto section=v.substr(rec[j].offset,stop-rec[j].offset);
                Color c=appearance(section,true);
                if(c.a) colors[name]=c;
            } else if(auto shape=build(v,t,first,face,stop)) models[key->second]=*shape;
        }
        if(data.count("Directory")) try {
            Directory directory(stream(data,"Directory"));
            std::map<uint64_t,std::string> byId;
            std::map<uint64_t,Color> tint;
            for(auto& [path,id]:directory.ids) if(keys.count(path)) {
                byId[id]=keys[path];
                if(colors.count(path)) tint[id]=colors[path];
            }
            std::map<std::string,std::map<uint64_t,uint32_t>> expected;
            for(auto& section:directory.sections) expected[section.stream][section.id]=section.ordinal;
            for(auto& [key,owners]:expected) {
                auto chunk=stream(data,key);
                auto faces=tables(chunk,budget);
                for(size_t i=0;i<faces.size();i++) for(size_t delta:{56u,24u}) {
                    if(faces[i].begin<delta) continue;
                    auto start=faces[i].begin-delta;
                    auto owner=at<uint64_t>(chunk,start+4);
                    if(!owners.count(owner) || word(chunk,start)!=owners[owner]) continue;
                    size_t n=word(chunk,start+12);
                    if(!n || i+n>faces.size()) { incomplete=true; continue; }
                    if(byId.count(owner)) {
                        if(auto shape=build(chunk,faces,i,i+n,faces[i+n-1].end,tint[owner])) models[byId[owner]]=*shape;
                    }
                    i+=n-1;
                    break;
                }
            }
        } catch(BadRecord&) { incomplete=true; }
        File folder{open((source.has_parent_path()?source.parent_path():fs::path(".")).c_str(),O_DIRECTORY|O_RDONLY|O_CLOEXEC)};
        std::map<std::string,std::optional<Shape>> tried;
        for(auto& item:tree.leaves) {
            if(!models.count(item.model)) {
                auto local=sibling(item.file);
                if(!local.empty() && folder.fd>=0) {
                    if(!tried.count(local)) {
                        tried[local]={};
                        try { tried[local]=part(load(folder.fd,local,budget,true)); }
                        catch(BadRecord&) {} catch(const std::runtime_error&) {}
                    }
                    if(tried[local]) { models[item.model]=*tried[local]; ++external; }
                }
            }
            auto it=models.find(item.model);
            if(it==models.end()) ++missing;
            else place(item,it->second);
        }
    }
};
} // namespace
} // namespace ql::sw

namespace ql {
Scene importSolidWorks(const std::string& path,const std::string& ext) try {
    sw::Importer importer;
    auto data=sw::load(AT_FDCWD,path,importer.budget);
    auto& scene=importer.scene;
    scene.format=ext=="sldasm"?"SOLIDWORKS SLDASM":"SOLIDWORKS SLDPRT";
    scene.unit="mm";
    if(ext=="sldasm") importer.assembly(data,path);
    else if(auto shape=importer.part(data)) importer.place({std::filesystem::path(path).stem().string(),"",""},*shape);
    if(scene.parts.empty()) throw std::runtime_error(ext=="sldasm"?"未找到可定位的装配组件。请将引用零件放到装配同目录，或在 SOLIDWORKS 中保存显示数据。":"未找到有效的 SOLIDWORKS 零件显示网格，请重新保存显示数据或导出 STEP。");
    if(importer.missing) scene.note="缺少网格或有效位置，已跳过 "+std::to_string(importer.missing)+" 个组件。";
    if(importer.incomplete) scene.note+="装配记录不完整，部分组件可能未显示。";
    if(importer.external) scene.note+="已读取同目录零件，其保存配置可能与装配不同。";
    return std::move(scene);
} catch(sw::BadRecord&) { throw std::runtime_error("SOLIDWORKS 数据不完整或无法读取"); }
} // namespace ql
