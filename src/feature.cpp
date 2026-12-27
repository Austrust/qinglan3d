#include "measure.hpp"

#include <algorithm>
#include <cmath>
#include <unordered_map>
#include <unordered_set>

namespace ql {
using namespace glm;
namespace {
const FeatureRange* rangeAt(const std::vector<FeatureRange>& ranges, uint32_t seed) {
    auto it=std::upper_bound(ranges.begin(),ranges.end(),seed,
        [](uint32_t at,const FeatureRange& r){return at<r.first;});
    if (it==ranges.begin()) return nullptr;
    --it;
    return seed-it->first<it->count ? &*it : nullptr;
}

struct PositionHash {
    size_t operator()(vec3 p) const {
        std::hash<float> h;
        return h(p.x) ^ (h(p.y)*0x9e3779b1u) ^ (h(p.z)*0x85ebca6bu);
    }
};
uint64_t key(uint32_t a,uint32_t b) {
    return (uint64_t(std::min(a,b))<<32) | std::max(a,b);
}

// Without CAD topology, merge only coplanar facets sharing a complete edge or
// collinear segments sharing an endpoint. STL often repeats every vertex.
std::vector<uint32_t> connected(const Mesh& mesh,uint32_t seed,bool face) {
    auto pos=[&](uint32_t i) {
        return face ? mesh.vertices[mesh.triangles[i]].position : mesh.edges[i];
    };
    const dvec3 o=pos(seed),u=dvec3(pos(seed+1))-o;
    const auto axis=face?cross(u,dvec3(pos(seed+2))-o):u;
    if (length(axis)==0) return {};
    const auto direction=normalize(axis);
    std::unordered_map<vec3,uint32_t,PositionHash> ids;
    std::unordered_map<uint64_t,uint32_t> neighbors;
    std::unordered_set<uint64_t> lines;
    std::vector<uint32_t> indices,parent;
    auto root=[&](uint32_t x) {
        while (parent[x]!=x) {parent[x]=parent[parent[x]];x=parent[x];}
        return x;
    };
    const uint32_t stride=face?3:2;
    const size_t end=face?mesh.triangles.size():mesh.edges.size();
    uint32_t target=UINT32_MAX;
    for (uint32_t i=0;i<end;i+=stride) {
        dvec3 a=pos(i),b=pos(i+1),n=b-a;
        if (face) n=cross(n,dvec3(pos(i+2))-a);
        if (length(n)==0 || length(cross(normalize(n),direction))>1e-5) continue;
        uint32_t id[3];
        for (uint32_t j=0;j<stride;++j) id[j]=ids.emplace(pos(i+j),uint32_t(ids.size())).first->second;
        const uint32_t current=indices.size();
        if (!face && !lines.insert(key(id[0],id[1])).second) {
            if (i==seed) target=neighbors.at(id[0]);
            continue;
        }
        if (i==seed) target=current;
        indices.push_back(i);parent.push_back(current);
        for (uint32_t j=0;j<stride;++j) {
            auto [it,added]=neighbors.emplace(face?key(id[j],id[(j+1)%3]):id[j],current);
            if (!added) parent[root(current)]=root(it->second);
        }
    }
    if (target==UINT32_MAX) return {};
    target=root(target);
    size_t count=0;
    for (uint32_t i=0;i<indices.size();++i) if (root(i)==target) indices[count++]=indices[i];
    indices.resize(count);
    return indices;
}

// CAD scalar properties survive rigid placement and uniform scaling. For a
// general affine transform, integrate the transformed display geometry instead.
double uniformScale(const dmat4& world) {
    const dmat3 linear(world),g=transpose(linear)*linear;
    double mean=(g[0][0]+g[1][1]+g[2][2])/3;
    for (int i=0;i<3;++i) for (int j=0;j<3;++j)
        if (std::abs(g[i][j]-(i==j?mean:0))>mean*1e-6) return 0;
    return std::sqrt(mean);
}

// SOLIDWORKS display faces may have no traceable closed rim. For a cylinder,
// the normal lines all intersect one axis. Subdivision vertices on a chord
// point towards that axis too, but slightly underestimate the radius.
Hit meshCylinder(const Mesh& mesh,const FeatureRange& range,const dmat4& world,
                 int part,vec3 point,double scale) {
    if (range.count<24) return {};
    auto vertex=[&](uint32_t i)->const Vertex& {return mesh.vertices[mesh.triangles[range.first+i]];};
    const dvec3 n=vertex(0).normal,p=vertex(0).position;
    dvec3 axis{},other{},q{};
    for (uint32_t i=1;i<range.count;++i) {
        auto a=cross(n,dvec3(vertex(i).normal));
        if (dot(a,a)>dot(axis,axis)) {axis=a;other=vertex(i).normal;q=vertex(i).position;}
    }
    if (length(axis)<.55) return {};
    // Intersect the two best-separated normal lines in the transverse plane.
    const auto origin=p+n*(dot(cross(q-p,other),axis)/dot(axis,axis));
    axis=normalize(axis);
    double radius=0,depth=0;
    for (uint32_t i=0;i<range.count;++i) {
        const auto delta=dvec3(vertex(i).position)-origin;
        radius=std::max(radius,length(cross(delta,axis)));
        depth=std::max(depth,std::abs(dot(delta,axis)));
    }
    const double tol=radius*.0005;
    if (!(tol>0 && depth>tol)) return {};
    unsigned directions=0;
    const auto tangent=cross(axis,n);
    for (uint32_t i=0;i<range.count;++i) {
        const auto& v=vertex(i);
        const dvec3 normal=v.normal;
        if (std::abs(dot(normal,axis))>1.e-4 || std::abs(length(normal)-1)>1e-4) return {};
        auto delta=dvec3(v.position)-origin;
        delta-=axis*dot(axis,delta);
        if (length(cross(delta,normal))>tol || length(delta)<.99*radius) return {};
        if (radius-length(delta)>tol) continue;
        double angle=std::atan2(dot(normal,tangent),dot(normal,n));
        directions|=1u<<(unsigned((angle+pi<double>())*32/two_pi<double>())%32);
    }
    int count=0;
    for (;directions;directions&=directions-1) ++count;
    if (count<6) return {};
    dvec3 center=world*dvec4(origin,1);
    axis=normalize(dmat3(world)*axis);
    center+=axis*dot(dvec3(point)-center,axis);
    return {part,vec3(center),true,vec3(axis),radius*scale};
}
} // namespace

Hit roundAt(const View& view,int part,uint32_t seed,vec3 point,bool face) {
    const auto& m=view.doc->scene.meshes[view.doc->scene.parts[part].mesh];
    const auto* range=rangeAt(face?m.faces:m.curves,seed);
    if (!range) return {};
    const auto& rounds=face?m.roundFaces:m.roundEdges;
    auto it=std::lower_bound(rounds.begin(),rounds.end(),range->first,
        [](const RoundGeometry& r,uint32_t first){return r.first<first;});
    const dmat4 world(view.transform(part));
    double scale=uniformScale(world);
    if (!(scale>0)) return {};
    if (it==rounds.end() || it->first!=range->first) {
        if (face && !range->value) return meshCylinder(m,*range,world,part,point,scale);
        return {};
    }
    const auto axis=normalize(dmat3(world)*dvec3(it->axis));
    dvec3 center=world*dvec4(it->center,1);
    if (it->cylinder) center+=axis*dot(dvec3(point)-center,axis);
    Hit h{part,vec3(center),true,vec3(axis),it->radius*scale};
    h.cadCircle=true;
    return h;
}

bool sameFeature(const Hit& a,const Hit& b) {
    return a.feature && b.feature && a.part==b.part && a.feature->stride==b.feature->stride
        && a.feature->first==b.feature->first;
}

Hit pickFeature(const View& v,vec2 cursor,bool face) {
    Hit hit;
    uint32_t seed;
    if (face) {
        hit=v.pick(cursor,false);
        if (hit.triangle==UINT32_MAX) return {}; // a filled section cap has no model face
        seed=hit.triangle;
    } else {
        auto edge=nearestEdge(v,cursor);
        if (edge.part<0) return {};
        hit.part=edge.part;hit.point=edge.point;seed=edge.first;
    }
    const auto& m=v.doc->scene.meshes[v.doc->scene.parts[hit.part].mesh];
    const auto* range=rangeAt(face?m.faces:m.curves,seed);
    const dmat4 world(v.transform(hit.part));
    auto feature=std::make_shared<Feature>();
    feature->stride=face?3:2;
    bool curved=false;
    auto append=[&](uint32_t i) {
        auto& points=feature->vertices;
        const size_t start=points.size();
        for (int j=0;j<feature->stride;++j) {
            vec3 p=face?m.vertices[m.triangles[i+j]].position:m.edges[i+j];
            points.emplace_back(world*dvec4(p,1));
        }
        dvec3 n=points[start+1]-points[start];
        if (face) n=cross(n,points[start+2]-points[start]);
        double size=length(n);
        if (size==0) {points.resize(start);return;}
        feature->value+=face?.5*size:size;
        if (!start) feature->axis=n/size;
        else if (length(cross(feature->axis,n/size))>1e-5) curved=true;
    };
    Hit circle;
    if (range) {
        circle=roundAt(v,hit.part,seed,hit.point,face);
        feature->first=range->first;
        feature->vertices.reserve(range->count);
        for (uint32_t i=range->first;i<range->first+range->count;i+=feature->stride) append(i);
        double scale=uniformScale(world);
        if (range->value>0 && scale>0) {
            feature->value=range->value*scale*(face?scale:1);
            feature->fromCad=true;
        }
    } else if (!face && (circle=meshCircleEdge(v,hit.part,seed,*feature)).part>=0) {
        curved=true;
    } else {
        auto indices=connected(m,seed,face);
        if (indices.empty()) return {};
        feature->first=indices.front();
        feature->vertices.reserve(indices.size()*feature->stride);
        for (auto i:indices) append(i);
    }
    if (feature->vertices.empty()) return {};
    if (curved) feature->axis={};
    hit.radius=circle.radius;hit.cadCircle=circle.cadCircle;
    hit.feature=std::move(feature);
    return hit;
}
} // namespace ql
