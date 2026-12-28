#include "measure.hpp"
#include "load.hpp"
#include <algorithm>
#include <cassert>
#include <cmath>
#include <iostream>

using namespace ql;
using namespace glm;
namespace {
Hit point(float x,float y,float z) {return {0,{x,y,z},false,{0,0,1}};}
void measureTest() {
    Units mm{"mm",1};
    auto a=point(0,0,0),b=point(3,4,0),c=point(0,4,3);
    assert(measure({a,b},Measure::Distance,mm).text=="ΔX 3 mm    ΔY 4 mm    ΔZ 0 mm");
    assert(measure({b,a},Measure::Distance,{"cm",.1}).text=="ΔX 0.3 cm    ΔY 0.4 cm    ΔZ 0 cm");
    assert(measure({point(-1,10,2),point(2,6,-10)},Measure::Distance,mm).text=="ΔX 3 mm    ΔY 4 mm    ΔZ 12 mm");
    assert(measure({a,a},Measure::Distance,mm).text=="ΔX 0 mm    ΔY 0 mm    ΔZ 0 mm");
    assert(measure({point(10000000,0,0),point(10000001,0,0)},Measure::Distance,mm).text=="ΔX 1 mm    ΔY 0 mm    ΔZ 0 mm");
    assert((Units{"in",1/25.4}.area(25.4*25.4)=="1 in²"));
    assert(measure({a,c},Measure::ToPlane,mm).text=="3 mm");
    assert(measure({a,point(0,4,0),b},Measure::Angle,mm).text=="90°");
    assert(!measure({a,a,a},Measure::Angle,mm).valid);
    assert(!measure({a,b,point(6,8,0)},Measure::Diameter,mm).valid);
    auto dia=measure({point(-4,0,0),point(0,0,4),point(4,0,0)},Measure::Diameter,mm);
    assert(dia.valid && dia.text=="≈ Ø 8 mm    R 4 mm" && length(dia.anchor)<.001);
}

void meshTest() {
    Document d;
    Mesh m;
    // Two coplanar triangles with duplicated STL vertices. A third triangle
    // touches at just one corner and must not become part of the face.
    for (vec3 p:std::vector<vec3>{{0,0,0},{4,0,0},{4,3,0},{0,0,0},{0,3,0},{4,3,0},
                                {4,3,0},{5,3,0},{5,4,0},{0,0,0},{4,0,0},{0,0,-1}}) {
        m.triangles.push_back(uint32_t(m.vertices.size()));
        m.vertices.push_back({p});
    }
    m.edges={{0,0,0},{1,0,0},{4,0,0},{1,0,0},{1,0,0},{0,0,0},{0,3,0},{4,3,0},
             {0,0,0},{0,3,0},{4.5f,0,0},{5,0,0}};
    d.scene.meshes.push_back(m);
    d.scene.parts.resize(2);
    d.scene.parts[1].transform[3]={8,0,3,1};
    d.boxes={{{0,0,-1},{5,4,0}},{{8,0,2},{13,4,3}}};
    for (const auto& box:d.boxes) d.bounds.add(box);
    View v;v.resize(1000,600);v.reset(&d);v.orient(Direction::Top);
    auto pick=[&](float x,float y,bool face) {
        auto h=pickFeature(v,v.project({x,y,0}),face);
        assert(h.feature);return h;
    };
    Units mm{"mm",1};
    auto a=pick(1,2,true),b=pick(10,2,true);
    assert(a.feature->vertices.size()==6 && sameFeature(a,pick(3,1,true)) && !sameFeature(a,b));
    assert(!measure({a,a},Measure::Face,mm).valid);
    assert(measure({a},Measure::Face,mm).text=="面积 ≈ 12 mm²");
    assert(measure({a},Measure::Face,{"cm",.1}).text=="面积 ≈ 0.12 cm²");
    auto distance=measure({a,b},Measure::Face,mm);
    assert(distance.text=="最短间距 ≈ 5 mm" && distance.details.find("平行")!=std::string::npos);
    auto e=pick(.5,0,false),f=pick(2,3,false),g=pick(0,1,false);
    assert(e.feature->vertices.size()==4 && sameFeature(e,pick(2,0,false)));
    assert(measure({e},Measure::Edge,mm).text=="边长 ≈ 4 mm");
    assert(measure({e,f},Measure::Edge,mm).text=="最短间距 ≈ 3 mm");
    assert(measure({e,g},Measure::Edge,mm).details.find("90°")!=std::string::npos);
    assert(measure({e,b},Measure::EdgeFace,mm).text=="最短间距 ≈ 5 mm");
    assert(!pickFeature(v,v.project({6,1,0}),true).feature);
    v.setVisible(0,false);
    assert(!pickFeature(v,v.project({1,2,0}),true).feature);
    assert(!pickFeature(v,v.project({1,0,0}),false).feature);
    v.showAll();
    auto& mesh=d.scene.meshes[0];
    // The front edge should remain selectable near a back edge hidden under
    // the face. Wireframe intentionally allows selecting the back edge.
    mesh.edges.insert(mesh.edges.end(),{{0,.05f,-1},{4,.05f,-1}});
    assert(sameFeature(e,pick(2,.05f,false)));
    v.style=Style::Wire;
    assert(pick(2,.05f,false).point.z==-1);
    v.style=Style::Edges;
    mesh.faces={{0,6,12}};mesh.curves={{6,2,4}};
    d.scene.parts[0].transform[0][0]=2;d.boxes[0].high.x=10;
    auto scaled=pick(2,1,true);
    assert(!scaled.feature->fromCad && scaled.feature->value==24);
    d.scene.parts[0].transform[1][1]=d.scene.parts[0].transform[2][2]=2;
    d.boxes[0].high.y=8;
    assert(measure({pick(2,1,true)},Measure::Face,mm).text=="面积 48 mm²");
    assert(measure({pick(2,6,false)},Measure::Edge,mm).text=="边长 8 mm");
}
void meshRims() {
    // A duplicated, ungrouped ring is a single measured polyline. Reversing
    // range order must neither double its length nor change its identity.
    Document d;
    auto& m=d.scene.meshes.emplace_back();
    d.scene.parts.emplace_back();
    d.boxes.push_back({{-5,-5,0},{25,5,0}});d.bounds=d.boxes.front();
    for (float x:{0.f,20.f}) {
        auto p=[&](int i) {
            float t=two_pi<float>()*(i%24)/24;
            return vec3(x+5*std::cos(t),5*std::sin(t),0);
        };
        for (int i=0;i<24;i++) m.edges.insert(m.edges.end(),{p(i),p(i+1),p(i+1),p(i)});
    }
    View v;v.resize(1000,600);v.reset(&d);v.orient(Direction::Top);
    auto rim=[&](float x){return pickFeature(v,v.project({x,0,0}),false);};
    auto a=rim(5),b=rim(15);
    assert(v.beginOrbit(v.project({5,0,0})).pivot==vec3(0)); // line-only model
    assert(a.feature && b.feature && sameFeature(a,rim(-5)) && !sameFeature(a,b));
    assert(a.feature->vertices.size()==48 && !a.feature->fromCad);
    assert(std::abs(a.feature->value-240*std::sin(pi<double>()/24))<.0001);
    assert(measure({a,b},Measure::Edge,{"mm",1}).text=="最短间距 ≈ 10 mm");
    // A broken loop has no unambiguous full edge.
    m.edges.resize(m.edges.size()-4);
    assert(rim(15).feature->vertices.size()==2);

    // The two display faces of a countersunk hole can split individual
    // chords at nonuniform fractions. Keep those segments in the selection.
    m.edges.clear();
    for (float x:{0.f,20.f}) {
        auto p=[&](int i) {
            float t=two_pi<float>()*(i%24)/24;
            return vec3(x+1.7f*std::cos(t),1.7f*std::sin(t),0);
        };
        for (int i=0;i<24;i++) {
            auto mid=mix(p(i),p(i+1),(i+1)/25.f);
            m.edges.insert(m.edges.end(),{p(i),mid,mid,p(i+1)});
        }
    }
    auto left=rim(1.7f),right=rim(21.7f);
    assert(left.feature && left.feature->vertices.size()==96 && sameFeature(left,rim(-1.7f)));
    assert(std::abs(left.feature->value-81.6*std::sin(pi<double>()/24))<.0001);
    assert(measure({left,right},Measure::Edge,{"mm",1}).text=="最短间距 ≈ 16.6 mm");
    auto circle=[&](float x){return pickCircle(v,v.project({x,0,0}));};
    assert(measure({circle(1.7f)},Measure::Circle,{"mm",1}).text=="≈ Ø 3.4 mm    R 1.7 mm");
    assert(measure({circle(1.7f),circle(21.7f)},Measure::Centers,{"mm",1}).text=="20 mm");
    // An actual kink in a chord must still fail the circle check.
    m.edges[1].x+=.1f;m.edges[2]=m.edges[1];
    assert(circle(-1.7f).part<0);
}

void wallTest() {
    Document d;
    auto& m=d.scene.meshes.emplace_back();d.scene.parts.emplace_back();
    d.boxes.push_back({{-3,-3,0},{3,3,10}});d.bounds=d.boxes.front();
    for (uint32_t i=0;i<=24;i++) {
        float t=two_pi<float>()*i/24;
        vec3 n{std::cos(t),std::sin(t),0};
        for (float z:{0.f,10.f}) m.vertices.push_back({3.f*n+vec3(0,0,z),-n});
        uint32_t j=2*i;
        if (i) m.triangles.insert(m.triangles.end(),{j-2,j-1,j,j,j-1,j+1});
    }
    m.faces={{0,uint32_t(m.triangles.size()),0}};
    View v;v.resize(800,600);v.reset(&d);v.orient(Direction::Front);
    auto pt=v.project({0,-3,6});
    auto h=pickCircle(v,pt);
    assert(!h.cadCircle && std::abs(h.radius-3)<.0001 && distance(h.point,vec3(0,0,6))<.001f);
    assert(pickCircle(v,pt,false).part<0);
    auto mid=normalize(m.vertices[1].normal+m.vertices[3].normal);
    m.vertices.push_back({-mid*2.98f+vec3(0,0,10),mid});
    m.triangles.insert(m.triangles.end(),{1,50,2});m.faces[0].count+=3;
    assert(std::abs(pickCircle(v,pt).radius-3)<.0001);
    m.vertices[3].position.x+=.2f;
    assert(pickCircle(v,pt).part<0);
}

void orbitTest(const Document& d) {
    View v;v.resize(1024,706);v.reset(&d);v.orient(Direction::Top);
    vec3 surface{73.2f,17,12};
    auto cursor=v.project(surface);
    v.zoom(3,cursor);v.pan(-40,25);cursor=v.project(surface);
    auto start=v.beginOrbit(cursor);
    assert(distance(start.pivot,surface)<.001f);
    v.orbit(start,{100,0});
    assert((v.camera*vec3(0,0,1)).x>.4f); // top view tilts, no spin around Z
    for (int i=0;i<300;++i) {
        v.orbit(start,{float(i-180),float(2*i-200)});
        assert(distance(v.project(surface),cursor)<.003f);
    }
    v.orbit(start,{});assert(v.camera==start.camera && v.target==start.target);
    auto empty=v.beginOrbit(v.project({65,17,0})); // clear through-hole
    assert(empty.pivot==vec3(0));
    auto origin=v.project({});v.orbit(empty,{131,23});
    assert(distance(origin,v.project({}))<.003f);
    v.orient(Direction::Top);v.setVisible(0,false);
    assert(v.beginOrbit(v.project(surface)).pivot==vec3(0));
    v.showAll();v.exploded=1;v.fit();
    auto moved=surface+v.offset(0);
    assert(distance(v.beginOrbit(v.project(moved)).pivot,moved)<.001f);
}

void viewerTest(const Document& d) {
    assert(d.scene.parts.size()==27 && d.scene.meshes.size()==13);
    assert(distance(d.bounds.size(),vec3(164,116,112))<.01f);
    View v; v.resize(1024,706);v.reset(&d);
    for (int i=0;i<7;++i) {
        v.orient(Direction(i));
        for (auto& b:d.boxes) {
            auto p=v.project(b.center());
            assert(p.x>0 && p.y>0 && p.x<v.width && p.y<v.height);
            assert(distance(v.project(v.unproject(p)),p)<.001f);
        }
    }
    auto before=v.unproject({220,130});
    v.zoom(2,{220,130});assert(distance(v.unproject({220,130}),before)<.001f);
    v.pan(30,-8);assert(distance(v.project(before),vec2(250,122))<.001f);
    orbitTest(d);
    v.orient(Direction::Top);
    const float fullExtent=v.extent;
    v.resize(596,390);
    assert(v.project({82,36,14}).x < v.width-100*v.navigationScale());
    assert(distance(v.project(d.bounds.center()),vec2(298,195))<.01f);
    v.resize(1024,706);
    assert(std::abs(v.extent-fullExtent)<.001f);
    v.zoom(1.5f,{300,220});
    const float manualExtent=v.extent;
    v.resize(700,560);
    assert(v.extent==manualExtent);
    v.resize(1024,706);
    v.fit();
    auto first=pickCircle(v,v.project({71,17,12}));
    auto second=pickCircle(v,v.project({71,-17,12}));
    assert(first.part==0 && second.part==0);
    assert(distance(first.point,vec3(65,17,12))<.001f);
    Units mm{"mm",1};
    assert(first.cadCircle && measure({first},Measure::Circle,mm).text=="Ø 12 mm    R 6 mm");
    assert(measure({first},Measure::Circle,{"cm",.1}).text=="Ø 1.2 cm    R 0.6 cm");
    auto outer=pickCircle(v,v.project({75,17,14}));
    assert(outer.cadCircle && std::abs(outer.radius-10)<1e-6);
    auto arc=pickCircle(v,v.project({80.82843f,31.82843f,14}));
    assert(arc.cadCircle && std::abs(arc.radius-4)<1e-6);
    auto wall=pickCircle(v,v.project({30,0,88}));
    assert(wall.cadCircle && std::abs(wall.radius-44)<1e-6 && distance(wall.point,vec3(0,0,57))<.001f);
    assert(pickCircle(v,v.project({30,0,88}),false).part<0);
    assert(measure({first,second},Measure::Centers,mm).text=="34 mm");
    auto rim=pickFeature(v,v.project({71,17,12}),false);
    auto ring=pickFeature(v,v.project({73,17,12}),true);
    auto ring2=pickFeature(v,v.project({73,-17,12}),true);
    assert(rim.feature && rim.feature->fromCad && ring.feature && ring.feature->fromCad && ring2.feature);
    assert(measure({rim},Measure::Edge,mm).text=="边长 37.699 mm");
    assert(measure({rim},Measure::Edge,mm).details=="Ø 12 mm    R 6 mm   ·   CAD 源几何");
    assert(measure({ring},Measure::Face,mm).text=="面积 201.062 mm²");
    auto gap=measure({ring,ring2},Measure::Face,mm);
    assert(gap.valid && gap.details.find("共面")!=std::string::npos && std::abs(distance(gap.line[0],gap.line[1])-14)<.04);
    assert(gap.sizes=="    ① 201.062 mm²    ② 201.062 mm²");
    assert(!pickFeature(v,v.project({65,17,12}),true).feature);
    // The apparent straight silhouette covers a cylindrical R4 fillet.
    assert(pickCircle(v,v.project({82,0,14}),false).part<0);
    assert(std::abs(pickCircle(v,v.project({81,0,14})).radius-4)<1e-6);
    assert(pickCircle(v,v.project({68,0,14})).part<0); // flat face
    v.orient(Direction::Right);v.section=0;
    auto p=v.pick(v.project({0,0,57}),false);
    assert(distance(v.beginOrbit(v.project({0,0,57})).pivot,p.point)<.001f);
    assert(p.part==5 && std::abs(p.point.x)<.0001f && p.normal.x>.999f);
    assert(!pickFeature(v,v.project({0,0,57}),true).feature);
    v.selected=p.part;v.isolate();
    assert(std::count(v.hidden.begin(),v.hidden.end(),false)==1);
    v.fill=false;
    assert(v.pick(v.project({0,0,57}),false).point.x<-15);
    v.setVisible(5,false);assert(!v.hasSelection() && v.pick({512,353},false).part<0);
    v.section=-1;v.showAll();v.exploded=1.5;v.fit();
    assert(v.visibleBounds().span()>d.bounds.span());
    v.reset(&d);assert(v.exploded==0 && v.section==-1);
}
} // namespace
int main() {
    measureTest();
    meshTest();
    meshRims();
    wallTest();
    auto d=loadDocument(asset("QL-32.step"),false,true,nullptr);
    viewerTest(d);
    std::cout<<"Picking, cameras, assembly controls and point, edge and face measurements passed\n";
}
