#include "split.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <map>
#include <stdexcept>
#include <unistd.h>

using namespace ql;
using P=glm::vec3;
using D=glm::dvec3;
using Plane=glm::vec4;
static const glm::mat4 I(1);
static const Plane Z(0,0,1,0);
#define check(ok) do {if (!(ok)) throw std::runtime_error("assertion failed at line "+std::to_string(__LINE__)+" " #ok);} while(false)
static void near(double a,double b) {
    if (!(std::abs(a-b)<1e-5*std::max(1.,std::abs(b)))) throw std::runtime_error(std::to_string(a)+" expected "+std::to_string(b));
}
template<class F> void fails(F f,const std::string& reason) {
    try { f(); } catch (const std::runtime_error& ex) {
        if (std::string(ex.what()).find(reason)==std::string::npos) throw;
        return;
    }
    throw std::runtime_error("expected error: "+reason);
}
static void quad(Mesh& m,P a,P b,P c,P d) {
    P n=glm::normalize(glm::cross(b-a,c-a));
    // Duplicate every vertex as in a triangle soup STL.
    for (auto p:{a,b,c,a,c,d}) {
        m.triangles.push_back(m.vertices.size());
        m.vertices.push_back({p,n,{32,80,160,255}});
    }
    m.edges.insert(m.edges.end(),{a,b});
}
static Mesh box(bool hole=false,P origin=P(0)) {
    Mesh m;
    P ring[]={{-1,-1,0},{1,-1,0},{1,1,0},{-1,1,0}};
    P z(0,0,1);
    for (int i=0;i<4;++i) {
        auto x=ring[i],y=ring[(i+1)%4];
        P a=origin+x,b=origin+y,c=origin+y*0.5f,d=origin+x*0.5f;
        quad(m,a-z,b-z,b+z,a+z);
        if (hole) {
            quad(m,a+z,b+z,c+z,d+z);
            quad(m,a-z,d-z,c-z,b-z);
            quad(m,c-z,d-z,d+z,c+z);
        }
    }
    if (!hole) {
        quad(m,origin+ring[0]+z,origin+ring[1]+z,origin+ring[2]+z,origin+ring[3]+z);
        quad(m,origin+ring[0]-z,origin+ring[3]-z,origin+ring[2]-z,origin+ring[1]-z);
    }
    return m;
}
static Mesh join(Mesh a,const Mesh& b) {
    for (auto i:b.triangles) a.triangles.push_back(i+a.vertices.size());
    a.vertices.insert(a.vertices.end(),b.vertices.begin(),b.vertices.end());
    a.edges.insert(a.edges.end(),b.edges.begin(),b.edges.end());
    return a;
}
static double volume(const Mesh& m,glm::mat4 t=I) {
    double v=0;
    auto point=[&](size_t i) {return D(glm::dmat4(t)*glm::dvec4(m.vertices.at(m.triangles.at(i)).position,1));};
    D o=point(0);
    for (size_t i=0;i<m.triangles.size();i+=3) v+=glm::dot(point(i)-o,glm::cross(point(i+1)-o,point(i+2)-o));
    return v/6;
}
static void verify(const Mesh& m,Plane plane,double expected=-1) {
    using Key=std::array<float,3>;
    std::map<std::pair<Key,Key>,int> edges;
    double cap=0;
    for (size_t i=0;i<m.triangles.size();i+=3) {
        auto vertex=[&](int k){return m.vertices.at(m.triangles.at(i+k));};
        D a=vertex(0).position,b=vertex(1).position,c=vertex(2).position;
        D normal=glm::cross(b-a,c-a);
        check(glm::length(normal)>0);
        for (int j=0;j<3;++j) {
            auto p=vertex(j).position,q=vertex((j+1)%3).position;
            check(glm::dot(plane,Plane(p,1))>=-1e-4);
            ++edges[{{p.x,p.y,p.z},{q.x,q.y,q.z}}];
        }
        if (expected>=0 && glm::dot(Plane(a,1),plane)==0 && glm::dot(Plane(b,1),plane)==0 && glm::dot(Plane(c,1),plane)==0) {
            check(glm::dot(normal,D(plane))<0);
            for (int j=0;j<3;++j) near(glm::dot(D(vertex(j).normal),glm::normalize(normal)),1);
            cap+=glm::length(normal)/2;
        }
    }
    for (auto& [key,num]:edges) check(num==1 && edges.at({key.second,key.first})==1);
    if (expected>=0) near(cap,expected);
}
#ifdef SPLIT_TEST_CAD
static void cadTest(const char* path,bool fine) {
    auto scene=importCad(path,"step",fine);
    int count=0,errors=0;
    for (auto& p:scene.parts) {
        const Mesh& m=scene.meshes.at(p.mesh);
        auto stlPath="cad-split-test-"+std::to_string(getpid())+".stl";
        writeStl(stlPath,m,p.transform);
        std::ifstream stl(stlPath,std::ios::binary|std::ios::ate);
        auto bytes=stl.tellg(); stl.seekg(80);
        uint32_t faces=0; stl.read(reinterpret_cast<char*>(&faces),4);
        check(faces && bytes==std::streamoff(84+50*faces));
        stl.close();
        check(std::remove(stlPath.c_str())==0);
        P lo(INFINITY),hi(-INFINITY);
        for (auto& v:m.vertices) {
            P q=p.transform*Plane(v.position,1);
            lo=glm::min(lo,q); hi=glm::max(hi,q);
        }
        for (int j=0;j<3;++j) for (float t:{0.5f,0.427f}) {
            Plane plane(0); plane[j]=1; plane.w=-glm::mix(lo[j],hi[j],t);
            try {
                auto halves=splitPlane(m,p.transform,plane);
                near(volume(halves[0])+volume(halves[1]),std::abs(volume(m,p.transform)));
                verify(halves[0],plane); verify(halves[1],-plane); ++count;
            } catch (const std::exception& e) {
                std::cerr<<p.name<<" axis "<<j<<" @ "<<t<<" "<<e.what()<<'\n'; ++errors;
            }
        }
    }
    std::cout<<"CAD fine="<<fine<<" passed "<<count<<", rejected "<<errors<<", STL "<<scene.parts.size()<<std::endl;
    check(count>0 && !errors);
}
#endif
int main(int argc,char** argv) {
    Mesh cube=box(),tube=box(true);
    for (int axis=0;axis<3;++axis) for (int sign:{1,-1}) {
        Plane plane(0); plane[axis]=sign*2;
        auto m=splitPlane(tube,I,plane);
        check(m.size()==2);
        for (int j=0;j<2;++j) {
            verify(m[j],j?-plane:plane,axis==2?3:2);
            near(volume(m[j]),3);
        }
    }
    auto cut=splitPlane(cube,I,Z);
    verify(cut[0],Z,4); verify(cut[1],-Z,4);
    near(volume(splitPlane(cut[1],I,{1,0,0,0})[0]),2);
    near(volume(splitPlane(cube,I,{1,1,0,0})[0]),4);
    near(volume(splitPlane(cube,I,{1,1,1,0})[0]),4);
    Mesh reversed=cube;
    std::reverse(reversed.triangles.begin(),reversed.triangles.end());
    auto corrected=splitPlane(reversed,I,Z);
    near(volume(corrected[0]),4);
    for (auto& v:corrected[0].vertices) check(glm::dot(v.position,v.normal)>=0);
    auto noNormals=cube;
    for (auto& v:noNormals.vertices) v.normal=P(0);
    auto repaired=splitPlane(noNormals,I,Z);
    for (auto& v:repaired[1].vertices) near(glm::length(v.normal),1);
    glm::mat4 mirror=I; mirror[0][0]=-2; mirror[3][0]=3;
    auto parts=splitPlane(cube,mirror,{1,0,0,-4});
    near(volume(parts[0]),4); near(volume(parts[1]),12);
    verify(parts[0],{1,0,0,-4},4);
    check(parts[0].vertices[0].color.a==255);
    auto pair=join(cube,box(false,P(2)));
    auto shells=splitShells(pair,mirror);
    check(shells.size()==2);
    for (auto& m:shells) {near(volume(m),16);check(m.edges.size()==cube.edges.size());}
    auto open=cube; open.triangles.resize(30);
    check(splitShells(join(open,box(false,P(4))),I).size()==2);
    fails([&]{splitShells(cube,I);},"一个");
    fails([&]{splitPlane(open,I,Z);},"未闭合");
    fails([&]{splitPlane(cube,I,{0,0,1,-1});},"没有穿过");
    fails([&]{splitPlane(join(cube,box(false,P(4))),I,{0,0,1,-2});},"之间");
    fails([&]{splitPlane(cube,I,Plane(0));},"法向");
    fails([&]{splitPlane(join(cube,cube),I,Z);},"共用");
    fails([&]{splitPlane(Mesh{},I,Z);},"完整");
    fails([&]{splitPlane(cube,glm::mat4(0),Z);},"变换");
    Mesh bad=cube; bad.triangles[0]=999;
    fails([&]{splitShells(bad,I);},"不存在");
    bad=cube; bad.vertices[1].position.y=NAN;
    fails([&]{splitPlane(bad,I,Z);},"坐标");
    bad=cube; std::swap(bad.triangles[0],bad.triangles[1]);
    fails([&]{splitPlane(bad,I,Z);},"朝向");
    auto path="导出 测试-"+std::to_string(getpid())+".stl";
    writeStl(path,cube,I);
    writeStl(path,cube,mirror);
    fails([&]{writeStl(path+"/invalid.stl",cube,I);},"无法创建");
    bad=cube; bad.triangles={0,0,1};
    fails([&]{writeStl(path,bad,I);},"零面积");
    std::ifstream stl(std::filesystem::u8path(path),std::ios::binary|std::ios::ate);
    check(stl.tellg()==684); stl.seekg(80);
    uint32_t count=0; stl.read(reinterpret_cast<char*>(&count),4); check(count==12);
    double v=0;
    for (int i=0;i<12;++i) {
        P data[4]; stl.read(reinterpret_cast<char*>(data),48); stl.ignore(2); check(bool(stl));
        auto [n,a,b,c]=data;
        near(glm::dot(n,glm::normalize(glm::cross(b-a,c-a))),1);
        v+=glm::dot(a,glm::cross(b,c));
    }
    near(v/6,16); stl.close();
    check(std::filesystem::remove(std::filesystem::u8path(path)));
    std::cout<<"split tests passed\n";
#ifdef SPLIT_TEST_CAD
    if (argc>1) for (bool fine:{false,true}) cadTest(argv[1],fine);
#else
    (void)argc; (void)argv;
#endif
}
