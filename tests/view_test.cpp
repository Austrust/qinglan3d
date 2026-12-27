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
    assert(measure({a,b},Measure::Distance,mm).text=="5 mm");
    assert(measure({a,b},Measure::Distance,{"cm",.1}).text=="0.5 cm");
    assert(measure({a,c},Measure::ToPlane,mm).text=="3 mm");
    assert(measure({a,point(0,4,0),b},Measure::Angle,mm).text=="90°");
    assert(!measure({a,a,a},Measure::Angle,mm).valid);
    assert(!measure({a,b,point(6,8,0)},Measure::Diameter,mm).valid);
    auto dia=measure({point(-4,0,0),point(0,0,4),point(4,0,0)},Measure::Diameter,mm);
    assert(dia.valid && dia.text=="Ø 8 mm" && length(dia.anchor)<.001);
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
    auto cam=v.camera;v.orbit(10,20);assert(cam!=v.camera);
    v.orient(Direction::Top);
    auto first=pickCircle(v,v.project({71,17,12}));
    auto second=pickCircle(v,v.project({71,-17,12}));
    assert(first.part==0 && second.part==0);
    assert(distance(first.point,vec3(65,17,12))<.001f);
    Units mm{"mm",1};
    assert(measure({first},Measure::Circle,mm).text=="Ø 12 mm");
    assert(measure({first,second},Measure::Centers,mm).text=="34 mm");
    assert(pickCircle(v,v.project({82,0,14})).part<0);
    v.orient(Direction::Right);v.section=0;
    auto p=v.pick(v.project({0,0,57}),false);
    assert(p.part==5 && std::abs(p.point.x)<.0001f && p.normal.x>.999f);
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
    auto d=loadDocument(asset("QL-32.step"),false,true,nullptr);
    viewerTest(d);
    std::cout<<"Picking, cameras, assembly controls and 6 measurements passed\n";
}
