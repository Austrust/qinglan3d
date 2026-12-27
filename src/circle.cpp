#include "measure.hpp"
#include <algorithm>
#include <cmath>
#include <unordered_map>

namespace ql {
using namespace glm;
namespace {
struct Hash {
    size_t operator()(ivec3 p) const {
        return uint32_t(p.x)*73856093u ^ uint32_t(p.y)*19349663u ^ uint32_t(p.z)*83492791u;
    }
};
struct Node {
    vec3 point;
    int next[2]{-1,-1};
    bool branch=false;
    void add(int i) {
        if (i==next[0] || i==next[1]) return;
        if (next[0]<0) next[0]=i;
        else if (next[1]<0) next[1]=i;
        else branch=true;
    }
};

// Trace the edge the user pointed at, never a collection of nearby points
// from different rims. Merged positions remove duplicated CAD face boundaries.
Hit trace(const View& v,int part,size_t seed) {
    auto& m=v.doc->scene.meshes[v.doc->scene.parts[part].mesh];
    if (m.edges.size()>2000000) return {};
    auto matrix=v.transform(part);
    auto box=v.doc->boxes[part].shifted(v.offset(part));
    float eps=box.span()*1.e-6f;
    if (!(eps>0)) return {};
    std::unordered_map<ivec3,int,Hash> pool;
    std::vector<Node> nodes;
    auto endpoint=[&](size_t j) {
        vec3 p=matrix*vec4(m.edges[j],1);
        auto [it,added]=pool.emplace(ivec3(round((p-box.low)/eps)),int(nodes.size()));
        if (added) nodes.push_back({p});
        return it->second;
    };
    int start=endpoint(seed),next=endpoint(seed+1);
    if (start==next) return {};
    for (size_t i=0;i<m.edges.size();i+=2) {
        int a=endpoint(i),b=endpoint(i+1);
        if (a!=b) { nodes[a].add(b);nodes[b].add(a); }
    }
    std::vector<dvec3> loop{nodes[start].point};
    int prev=start;
    while (next!=start) {
        if (next<0 || loop.size()>16384) return {};
        auto& n=nodes[next];
        if (n.branch) return {};
        loop.push_back(n.point);
        int other=n.next[0]==prev?n.next[1]:n.next[0];
        prev=next;next=other;
    }
    if (loop.size()<12 || nodes[start].branch) return {};
    // Fit three well-separated points, then validate the entire loop in 3D.
    auto o=loop[0],a=loop[loop.size()/3]-o,b=loop[2*loop.size()/3]-o;
    auto c=cross(a,b);
    if (!(length(c)>1e-5*length(a)*length(b))) return {};
    auto center=o+(dot(a,a)*cross(b,c)+dot(b,b)*cross(c,a))/(2.*dot(c,c));
    auto normal=normalize(c);
    double radius=distance(center,o),tolerance=radius*.0005;
    if (!(radius>0) || !std::isfinite(radius)) return {};
    double winding=0;
    for (size_t i=0;i<loop.size();++i) {
        auto u=loop[i]-center,w=loop[(i+1)%loop.size()]-center;
        if (std::abs(dot(u,normal))>tolerance || std::abs(length(u)-radius)>tolerance) return {};
        double angle=std::atan2(dot(cross(u,w),normal),dot(u,w));
        if (angle<=0 || angle>.62) return {};
        winding+=angle;
    }
    if (std::abs(winding-two_pi<double>())>1.e-4) return {};
    return {part,vec3(center),true,vec3(normal),radius};
}
} // namespace

Hit pickCircle(const View& v,vec2 cursor) {
    if (!v.doc) return {};
    const auto forward=conjugate(v.camera)*vec3(0,0,1);
    float best=10,depth=-std::numeric_limits<float>::max();
    int index=-1;
    size_t seed=0;
    vec3 edgePoint{};
    for (size_t i=0;i<v.hidden.size();++i) {
        if (v.hidden[i]) continue;
        auto matrix=v.transform(i);
        auto& lines=v.doc->scene.meshes[v.doc->scene.parts[i].mesh].edges;
        for (size_t j=0;j<lines.size();j+=2) {
            vec3 a=matrix*vec4(lines[j],1),b=matrix*vec4(lines[j+1],1);
            vec2 start=v.project(a),delta=v.project(b)-start;
            float t=clamp(dot(cursor-start,delta)/std::max(dot(delta,delta),1e-9f),0.f,1.f);
            float d=distance(cursor,start+t*delta);
            if (d>best+.05f) continue;
            auto p=mix(a,b,t);
            float z=dot(p,forward);
            if ((d>=best-.05f && z<=depth) || dot(v.plane(),vec4(p,1))<0) continue;
            best=d;depth=z;index=int(i);seed=j;edgePoint=p;
        }
    }
    if (index<0) return {};
    auto front=v.pick(v.project(edgePoint),false);
    if (front.part>=0 && dot(front.point-edgePoint,forward)>v.pixel()*1.5f && v.style!=Style::Xray && v.style!=Style::Wire) return {};
    return trace(v,index,seed);
}
} // namespace ql
