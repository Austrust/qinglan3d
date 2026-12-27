#include "io.hpp"
#include "sw/display.hpp"

#include <algorithm>
#include <cassert>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>
#include <limits>
#include <unistd.h>

using namespace ql;
namespace {
using Ranges=std::vector<FeatureRange>;
constexpr double pi=3.141592653589793;

void coverage(const Ranges& ranges,size_t size,unsigned stride) {
    size_t end=0;
    for(const auto& r:ranges) {
        assert(r.first==end && r.count && !(r.count%stride));
        assert(std::isfinite(r.value) && r.value>=0);
        end+=r.count;
    }
    assert(end==size);
}

void cadTest(const Scene& scene) {
    for(const auto& m:scene.meshes) {
        coverage(m.faces,m.triangles.size(),3);
        coverage(m.curves,m.edges.size(),2);
    }
    auto mesh=[&](const char* name)->const Mesh& {
        auto p=std::find_if(scene.parts.begin(),scene.parts.end(),[&](const Part& x){return x.name==name;});
        assert(p!=scene.parts.end());
        return scene.meshes.at(p->mesh);
    };
    auto count=[](const Ranges& ranges,double value) {
        return std::count_if(ranges.begin(),ranges.end(),[&](const FeatureRange& r){
            return std::abs(r.value-value)<value*1.e-6;
        });
    };
    // The two annuli have holes. Each cylinder has a seam but only its rims are edges.
    const auto& sleeve=mesh("Bearing sleeve");
    assert(sleeve.faces.size()==4 && sleeve.curves.size()==4);
    assert(sleeve.roundFaces.size()==2 && sleeve.roundEdges.size()==4);
    for (auto& r:sleeve.roundFaces) assert(r.cylinder && std::abs(std::abs(r.axis.y)-1)<1.e-5);
    assert(count(sleeve.faces,pi*(26*26-16*16))==2);
    for(int r:{16,26}) {
        assert(count(sleeve.faces,2*pi*r*54)==1);
        assert(count(sleeve.curves,2*pi*r)==2);
    }
    for(const auto& edge:sleeve.curves) {
        double chords=0;
        for(size_t i=edge.first;i<edge.first+edge.count;i+=2)
            chords+=glm::distance(sleeve.edges[i],sleeve.edges[i+1]);
        assert(chords>edge.value*.99 && chords<edge.value);
    }
    // The housing has R4 quarter arcs. The hexagon is a 4 mm extrusion.
    assert(count(mesh("Ribbed cast housing").curves,4*pi/2)>0);
    assert(count(mesh("Hexagon base").curves,4)==6);
}

void roundTrip(const char* path,const Scene& scene) {
    saveScene(path,scene);
    auto doc=readScene(path);
    assert(doc.scene.meshes.size()==scene.meshes.size());
    auto check=[](const Ranges& a,const Ranges& b) {
        assert(a.size()==b.size());
        for(size_t i=0;i<a.size();++i)
            assert(a[i].first==b[i].first && a[i].count==b[i].count && a[i].value==b[i].value);
    };
    for(size_t i=0;i<scene.meshes.size();++i) {
        check(scene.meshes[i].faces,doc.scene.meshes[i].faces);
        check(scene.meshes[i].curves,doc.scene.meshes[i].curves);
        auto rounds=[](const auto& a,const auto& b) {
            assert(a.size()==b.size());
            for (size_t j=0;j<a.size();++j) assert(a[j].first==b[j].first && a[j].cylinder==b[j].cylinder &&
                a[j].center==b[j].center && a[j].axis==b[j].axis && a[j].radius==b[j].radius);
        };
        rounds(scene.meshes[i].roundFaces,doc.scene.meshes[i].roundFaces);
        rounds(scene.meshes[i].roundEdges,doc.scene.meshes[i].roundEdges);
    }
}

template<class F> void reject(F f) {
    try {f();}
    catch(const std::runtime_error&) {return;}
    assert(false);
}

void displayTest(const char* path) {
    // Two triangle strips in one display table, then an entirely degenerate table.
    Scene scene;
    scene.parts.emplace_back();
    auto& m=scene.meshes.emplace_back();
    sw::Table t{};
    uint32_t counts[]={3,3};
    glm::vec3 points[]={{0,0,0},{1,0,0},{0,1,0},{0,1,0},{1,0,0},{1,1,0}};
    t.count[0]=2; t.count[1]=6; t.data[1]=sizeof counts;
    std::string data(reinterpret_cast<const char*>(counts),sizeof counts);
    data.append(reinterpret_cast<const char*>(points),sizeof points);
    sw::addFace(m,data,t);
    data.replace(sizeof counts,sizeof points,sizeof points,'\0');
    sw::addFace(m,data,t);
    assert(m.faces.size()==1 && m.faces[0].first==0 && m.faces[0].count==6 && m.faces[0].value==0);
    assert(m.curves.empty() && m.edges.size()==8);
    roundTrip(path,scene);

    // Use two adjacent face ranges and two separated curve ranges for cache checks.
    m.faces={{0,3,0},{3,3,0}};
    m.curves={{0,2,1},{4,2,1}};
    roundTrip(path,scene);
    std::ifstream file(path,std::ios::binary);
    std::string bytes(std::istreambuf_iterator<char>(file),{});
    file.close();
    auto malformed=[&](Ranges& ranges,FeatureRange bad) {
        size_t pos=bytes.find(reinterpret_cast<const char*>(ranges.data()),0,2*sizeof(FeatureRange));
        assert(pos!=std::string::npos);
        std::swap(ranges[1],bad);
        reject([&]{saveScene(path,scene);});
        std::swap(ranges[1],bad);
        auto corrupt=bytes;
        corrupt.replace(pos+sizeof(FeatureRange),sizeof bad,reinterpret_cast<const char*>(&bad),sizeof bad);
        std::ofstream(path,std::ios::binary)<<corrupt;
        reject([&]{readScene(path);});
    };
    malformed(m.faces,{0,3,0});
    malformed(m.faces,{3,0,0});
    malformed(m.faces,{3,1,0});
    malformed(m.faces,{UINT32_MAX,3,0});
    malformed(m.faces,{3,3,-1});
    malformed(m.faces,{3,3,std::numeric_limits<double>::quiet_NaN()});
    malformed(m.curves,{3,2,0});
    malformed(m.curves,{4,1,0});
    malformed(m.curves,{8,2,0});
    malformed(m.curves,{4,2,std::numeric_limits<double>::infinity()});
    m.roundEdges={{0,0,{},{0,1,0},1}};
    roundTrip(path,scene);
    for (RoundGeometry r : std::vector<RoundGeometry>{{1,0,{},{0,1,0},1},{0,1,{},{0,1,0},1},
        {0,0,{},{},1},{0,0,{},{0,1,0},-1},{0,0,{},{0,1,0},std::numeric_limits<double>::quiet_NaN()}}) {
        m.roundEdges={r};reject([&]{saveScene(path,scene);});
    }
}
} // namespace

int main(int argc,char** argv) {
    if(argc!=2) return 2;
    char path[]="features-test-XXXXXX";
    int fd=mkstemp(path);
    if(fd<0) return 1;
    close(fd);
    for(bool fine:{false,true}) {
        auto scene=importCad(argv[1],"step",fine);
        cadTest(scene);
        roundTrip(path,scene);
    }
    displayTest(path);
    std::remove(path);
}
