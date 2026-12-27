#pragma once
#include "display.hpp"
#include <pugixml.hpp>
#include <optional>
#include <sstream>
#include <locale>

namespace ql::sw {
using Matrix=glm::dmat4;
struct Instance {
    std::string path,model,file;
    Matrix placement{1};
};
inline bool rigid(const Matrix& m) {
    for(int i=0;i<4;i++) {
        for(int j=0;j<4;j++) if(!std::isfinite(m[i][j]) || std::abs(m[i][j])>1e9) return false;
        if(std::abs(m[i][3]-(i==3))>1e-6) return false;
        for(int j=0;j<3 && i<3;j++) if(std::abs(glm::dot(m[i],m[j])-(i==j))>1e-4) return false;
    }
    return true;
}
inline Matrix placement(const char* value) {
    std::istringstream s(value);
    s.imbue(std::locale::classic());
    Matrix t(1);
    for(int i=0;i<4;i++) for(int j=0;j<4;j++) if(!(s>>t[i][j])) throw BadRecord{};
    t[3]=glm::dvec4(glm::dvec3(t[3])*1000.,t[3].w);
    if(!rigid(t)) throw BadRecord{};
    return t;
}
inline View local(pugi::xml_node node) {
    View n=node.name(); return n.substr(n.rfind(':')+1);
}
inline std::string attr(pugi::xml_node x,const char* n) { return x.attribute(n).value(); }
struct Tree {
    using Node=pugi::xml_node;
    std::map<std::string,Node> models,files;
    std::vector<Instance> leaves;
    size_t missing=0,visits=0,pathBytes=0;
    bool available=false;
    void walk(Node node,const std::string& prefix,const Matrix& world,int depth) {
        if(depth>48) { ++missing; return; }
        for(auto ref:node.children()) {
            if(++visits>200000) limit();
            if(local(ref)!="swReference" || attr(ref,"swSuppressed")=="YES" || attr(ref,"swHidden")=="YES") continue;
            auto id=attr(ref,"swModelRef");
            auto child=models[id];
            if(!child) { ++missing; continue; }
            auto file=files[attr(child,"swFileRef")];
            auto path=prefix+attr(ref,"swName")+"-"+attr(ref,"swReferenceNumber");
            if(path.size()>8192 || (pathBytes+=path.size())>64*1024*1024) limit();
            try {
                Matrix matrix=world*placement(ref.attribute("swTransform").value());
                if(!rigid(matrix)) throw BadRecord{};
                if(attr(file,"swDocType")=="ASSEMBLY") {
                    if(!child.first_child()) ++missing;
                    else walk(child,path+"/",matrix,depth+1);
                } else leaves.push_back({path,id,attr(file,"swPath"),matrix});
            } catch(BadRecord&) { ++missing; }
        }
    }
    explicit Tree(View data) {
        if(data.empty()) return;
        pugi::xml_document doc;
        if(!doc.load_buffer(data.data(),data.size())) return;
        Node active;
        for(auto group:doc.document_element().children()) for(auto n:group.children()) {
            auto key=local(n);
            if(key=="swFile") files[attr(n,"id")]=n;
            if(key=="swModel") models[attr(n,"id")]=n;
            if(key=="swConfiguration" && (!active || attr(n,"swMostRecentConfiguration")=="YES")) active=n;
        }
        Node root=models[attr(active,"swModelRef")];
        if(!root) return;
        available=true;
        walk(root,"",Matrix(1),0);
        files.clear(); models.clear();
    }
};
// Parent names after '@' may refer to an earlier Save As name. Keep all
// instance numbers and ancestor occurrences, but discard those parent names.
inline std::string instancePath(View name) {
    std::string path;
    while(!name.empty()) {
        auto slash=name.find('/');
        auto step=name.substr(0,slash);
        auto at=step.rfind('@');
        if(at==View::npos) return {};
        step=step.substr(0,at);
        auto dash=step.rfind('-');
        if(dash==View::npos || dash+1==step.size() || step.find_first_not_of("0123456789",dash+1)!=View::npos) return {};
        if(!path.empty()) path+='/';
        path+=step;
        if(slash==View::npos) break;
        name.remove_prefix(slash+1);
    }
    return path;
}
struct Record { size_t offset; Instance instance; };
inline std::vector<Record> records(View v) {
    std::vector<Record> result;
    auto offset=v.find("uoTempAssemblySHDData_c");
    if(offset==View::npos) return result;
    while((offset=v.find("\xff\xfe\xff",offset))!=View::npos) {
        Reader r{v,offset++};
        try {
            auto name=instancePath(r.text());
            if(name.empty()) continue;
            Matrix t(1);
            auto rotate=r.get<uint8_t>();
            if(rotate>1) continue;
            if(rotate) for(int c=0;c<3;c++) for(int j=0;j<3;j++) t[c][j]=r.get<double>();
            for(int j=0;j<3;j++) t[3][j]=r.get<double>()*1000.;
            if(std::abs(r.get<double>()-1)>1e-6 || !rigid(t)) continue;
            if(result.size()>100000) limit();
            result.push_back({offset-1,{name,"","",t}});
            // Old documents lacking XML identify each model by file and configuration.
            auto pos=v.find("\xff\xfe\xff",r.p);
            if(pos==View::npos || pos>r.p+160) continue;
            Reader meta{v,pos};
            auto config=meta.text();
            meta.p+=12;
            meta.text();
            auto file=meta.text();
            if(!file.empty()) {
                result.back().instance.file=file;
                result.back().instance.model=file+"\n"+config;
            }
        } catch(BadRecord&) {}
    }
    return result;
}
struct Section { std::string stream; uint32_t ordinal; uint64_t id; };
struct Directory {
    std::map<std::string,uint64_t> ids;
    std::vector<Section> sections;
    explicit Directory(View v) {
        Reader r{v,8};
        size_t n=r.u32();
        if(n>200000) limit();
        for(size_t j=0;j<n;j++) {
            r.p+=4;
            auto name=instancePath(r.text());
            r.p+=12;
            auto owner=r.get<uint64_t>(),self=r.get<uint64_t>();
            auto stream=r.text();
            auto ordinal=r.u32();
            size_t bodies=r.u32();
            r.p+=12*bodies;
            if(r.p>v.size()) throw BadRecord{};
            if(!name.empty()) ids[name]=owner?owner:self;
            if(!stream.empty() && ordinal!=UINT32_MAX) sections.push_back({stream,ordinal,self});
        }
    }
};
} // namespace ql::sw
