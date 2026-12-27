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
    uint32_t first=UINT32_MAX;
    int next[2]{-1,-1};
    bool branch=false;
    void add(int i) {
        if (i==next[0] || i==next[1]) return;
        if (next[0]<0) next[0]=i;
        else if (next[1]<0) next[1]=i;
        else branch=true;
    }
};

Hit fitCircle(int part,const std::vector<dvec3>& loop) {
    if (loop.size()<12) return {};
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

// Trace the edge the user pointed at, never a collection of nearby points
// from different rims. Merged positions remove duplicated CAD face boundaries.
Hit trace(const View& v,int part,size_t seed,Feature* edge=nullptr) {
    auto& m=v.doc->scene.meshes[v.doc->scene.parts[part].mesh];
    if (m.edges.size()<24 || m.edges.size()>2000000) return {};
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
        auto& first=nodes[it->second].first;
        first=std::min(first,uint32_t(j)&~1u);
        return it->second;
    };
    int start=endpoint(seed),next=endpoint(seed+1);
    if (start==next) return {};
    for (size_t i=0;i<m.edges.size();i+=2) {
        int a=endpoint(i),b=endpoint(i+1);
        if (a!=b) { nodes[a].add(b);nodes[b].add(a); }
    }
    std::vector<dvec3> loop{nodes[start].point};
    auto first=nodes[start].first;
    int prev=start;
    while (next!=start) {
        if (next<0 || loop.size()>16384) return {};
        auto& n=nodes[next];
        if (n.branch) return {};
        first=std::min(first,n.first);
        loop.push_back(n.point);
        int other=n.next[0]==prev?n.next[1]:n.next[0];
        prev=next;next=other;
    }
    if (loop.size()<12 || nodes[start].branch) return {};
    auto circle=fitCircle(part,loop);
    if (circle.part<0) {
        // Adjacent display faces can subdivide the same chord. Interior points
        // lie inside the circle. Skip only straight continuations for fitting,
        // retaining every original segment for length and distance queries.
        std::vector<dvec3> corners;
        for (size_t i=0;i<loop.size();++i) {
            const auto u=loop[i]-loop[(i+loop.size()-1)%loop.size()];
            const auto w=loop[(i+1)%loop.size()]-loop[i];
            const double tol=std::min(double(eps),.001*std::min(length(u),length(w)));
            if (dot(u,w)<=0 || length(cross(u,w))>tol*length(u+w)) corners.push_back(loop[i]);
        }
        if (corners.size()==loop.size()) return {};
        circle=fitCircle(part,corners);
        if (circle.part<0) return {};
    }
    if (edge) {
        // The file only contains display chords. Use them for both perimeter
        // and closest-point queries, preserving one identity around the rim.
        edge->first=first;
        edge->vertices.reserve(2*loop.size());
        for (size_t i=0;i<loop.size();++i) {
            const auto& p=loop[i];const auto& q=loop[(i+1)%loop.size()];
            edge->vertices.insert(edge->vertices.end(),{p,q});
            edge->value+=distance(p,q);
        }
    }
    return circle;
}
} // namespace

EdgePick nearestEdge(const View& v,vec2 cursor) {
    if (!v.doc) return {};
    const auto forward=conjugate(v.camera)*vec3(0,0,1);
    // A hidden edge may be slightly closer to the cursor than a visible one.
    // Bound the number of visibility rays, even in very dense assemblies.
    struct Candidate { EdgePick hit; int distance; float depth; };
    std::array<Candidate,8> nearest;
    size_t count=0;
    const auto plane=v.plane();
    for (size_t i=0;i<v.hidden.size();++i) {
        if (v.hidden[i]) continue;
        auto matrix=v.transform(i);
        auto& lines=v.doc->scene.meshes[v.doc->scene.parts[i].mesh].edges;
        for (size_t j=0;j<lines.size();j+=2) {
            vec3 a=matrix*vec4(lines[j],1),b=matrix*vec4(lines[j+1],1);
            if (v.section>=0) {
                float x=dot(plane,vec4(a,1)),y=dot(plane,vec4(b,1));
                if (x<0 && y<0) continue;
                if (x<0) a=mix(a,b,x/(x-y));
                else if (y<0) b=mix(a,b,x/(x-y));
            }
            vec2 start=v.project(a),delta=v.project(b)-start;
            float projected=dot(delta,delta);
            float t=projected>1e-9f ? clamp(dot(cursor-start,delta)/projected,0.f,1.f)
                                    : (dot(b-a,forward)>0?1.f:0.f);
            float d=distance(cursor,start+t*delta);
            if (!(d<=10)) continue;
            auto p=mix(a,b,t);
            float z=dot(p,forward);
            int rank=int(d*20+.5f);
            size_t k=0;
            while (k<count && (nearest[k].distance<rank ||
                   (nearest[k].distance==rank && nearest[k].depth>=z))) ++k;
            if (k==nearest.size()) continue;
            if (k && nearest[k-1].hit.point==p) continue;
            count=std::min(count+1,nearest.size());
            for (size_t n=count-1;n>k;--n) nearest[n]=nearest[n-1];
            nearest[k]={{int(i),uint32_t(j),p},rank,z};
        }
    }
    for (size_t k=0;k<count;++k) {
        const auto& hit=nearest[k].hit;
        if (v.style==Style::Xray || v.style==Style::Wire) return hit;
        auto front=v.pick(v.project(hit.point),false);
        if (front.part<0 || dot(front.point-hit.point,forward)<=v.pixel()*1.5f) return hit;
    }
    return {};
}

Hit pickCircle(const View& v,vec2 cursor,bool allowFace) {
    const auto edge=nearestEdge(v,cursor);
    Hit circle;
    if (edge.part>=0) {
        circle=roundAt(v,edge.part,edge.first,edge.point,false);
        if (circle.part<0) circle=trace(v,edge.part,edge.first);
        if (circle.part>=0 && distance(v.project(edge.point),cursor)<=3) return circle;
    }
    // A wall has a well-defined diameter but no unique axial center for B.
    if (allowFace) {
        const auto face=v.pick(cursor,false,true);
        if (face.triangle!=UINT32_MAX) {
            auto surface=roundAt(v,face.part,face.triangle,face.point,true);
            if (surface.part>=0) return surface;
        }
    }
    return circle;
}
Hit meshCircleEdge(const View& view,int part,uint32_t seed,Feature& feature) {
    return trace(view,part,seed,&feature);
}
} // namespace ql
