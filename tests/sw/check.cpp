#include "model.hpp"
#include "sw/assembly.hpp"
#include <fstream>
#include <filesystem>
#include <iostream>
#include <set>
#include <cmath>
#include <cassert>

int main(int argc,char** argv) {
    int failures=0;
    for(int i=1;i<argc;i++) {
        std::filesystem::path path=argv[i];
        auto ext=path.extension().string().substr(1);
        for(auto& c:ext) c=std::tolower((unsigned char)c);
        try {
            auto s=ql::importSolidWorks(path.string(),ext);
            glm::vec3 lo(1e30f),hi(-1e30f);
            std::set<unsigned> colors;
            size_t tris=0,edges=0,nested=0;
            for(auto& part:s.parts) {
                auto& m=s.meshes.at(part.mesh);
                assert(!m.triangles.empty() && m.triangles.size()%3==0 && m.edges.size()%2==0);
                tris+=m.triangles.size()/3;
                edges+=m.edges.size()/2;
                nested+=!part.group.empty();
                for(auto j:m.triangles) {
                    auto& w=m.vertices.at(j);
                    auto p=glm::vec3(part.transform*glm::vec4(w.position,1));
                    auto rgb=w.color.a ? glm::u8vec3(w.color) : glm::u8vec3(part.color*255.f);
                    colors.insert(rgb.x+256*rgb.y+65536*rgb.z);
                    assert(std::isfinite(glm::length(p)) && std::abs(glm::length(w.normal)-1)<1e-4);
                    lo=glm::min(lo,p); hi=glm::max(hi,p);
                }
            }
            auto size=hi-lo;
            std::cout<<"case "<<i<<" parts "<<s.parts.size()<<" meshes "<<s.meshes.size()<<" nested "<<nested<<" tris "<<tris<<" edges "<<edges<<" colors "<<colors.size()<<" extent "<<size.x<<' '<<size.y<<' '<<size.z<<" mm "<<s.note<<std::endl;
            assert(s.unit=="mm" && tris && edges);
            if(path.stem()=="cube10") assert(tris==12 && glm::length(size-glm::vec3(10))<0.001);
            // Check the composed XML placements against the independent
            // root-space binary instance records for the public fixtures.
            if(ext=="sldasm" && std::getenv("SW_CHECK_PLACEMENT")) {
                assert(s.note.empty());
                std::ifstream f(path,std::ios::binary);
                std::string bytes(std::istreambuf_iterator<char>(f),{});
                ql::sw::Budget budget;
                auto streams=ql::sw::modern(bytes,budget);
                auto records=ql::sw::records(ql::sw::view(streams.at("DisplayLists")));
                auto tree=ql::sw::Tree(ql::sw::view(streams.at("COMPINSTANCETREE")));
                assert(tree.available && tree.leaves.size()==s.parts.size());
                for(auto& part:s.parts) {
                    std::string name=part.group;
                    for(size_t j=0;(j=name.find(" / ",j))!=name.npos;) name.replace(j,3,"/");
                    if(!name.empty()) name+='/';
                    bool ok=false;
                    for(auto& r:records) if(r.instance.path==name+part.name) {
                        bool same=true;
                        for(int j=0;j<4;j++) if(glm::length(r.instance.placement[j]-glm::dvec4(part.transform[j]))>(j==3?0.003:1e-5)) same=false;
                        ok|=same;
                    }
                    if(!ok) { std::cerr<<"Unmatched placement "<<part.name<<std::endl; ++failures; }
                }
            }
        } catch(const std::exception& e) { ++failures; std::cerr<<e.what()<<'\n'; }
    }
    return failures?1:0;
}
