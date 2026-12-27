#include "closest.hpp"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

namespace ql {
namespace {
using std::size_t;
using D = glm::dvec3;
// Squared cross products span the fourth power of the input scale. Keep
// intermediates wide, including the subtraction of world-space coordinates.
using Real = long double;
using V = glm::vec<3,Real>;
using glm::cross;
using glm::dot;

struct Primitive {
    V p[3], edge[3];
    int count, edges;

    Primitive(const D* data, int n) : count(n), edges(n==2 ? 1 : 3) {
        for (int i=0;i<count;++i) p[i]=V(data[i]);
        for (int i=0;i<edges;++i) edge[i]=p[next(i)]-p[i];
    }
    int next(int i) const { return i+1==count ? 0 : i+1; }
};

struct Minimum {
    Real squared=std::numeric_limits<Real>::infinity();
    ClosestPair pair;

    void consider(const V& a, const V& b, bool reverse=false) {
        V delta=a-b;
        Real d=dot(delta,delta);
        if (d>=squared) return;
        squared=d;
        pair=reverse ? ClosestPair{D(b),D(a)} : ClosestPair{D(a),D(b)};
    }

    void againstFace(const Primitive& a, const Primitive& b, bool reverse) {
        if (b.count!=3) return;
        V n=cross(b.edge[0],-b.edge[2]);
        Real nn=dot(n,n);
        if (nn==0) return; // The edges cover the whole degenerate triangle.
        auto inside=[&](const V& q) {
            for (int j=0;j<3;++j)
                if (dot(cross(b.edge[j],q-b.p[j]),n)<0) return false;
            return true;
        };
        Real height[3]{};
        for (int i=0;i<a.count;++i) {
            const V& p=a.p[i];
            Real h=height[i]=dot(p-b.p[0],n);
            if (h*h>=squared*nn) continue;
            V q=p-n*(h/nn);
            if (inside(q)) consider(p,q,reverse);
        }
        // A crossing edge can pierce the face without touching its boundary.
        // Coplanar overlap is covered by vertex containment and edge pairs.
        for (int i=0;i<a.edges;++i) {
            Real x=height[i], y=height[a.next(i)];
            if (!((x<0 && y>0) || (x>0 && y<0))) continue;
            V q=a.p[i]+a.edge[i]*(x/(x-y));
            if (inside(q)) { consider(q,q); return; }
        }
    }

    void verticesToEdges(const Primitive& a, const Primitive& b, bool reverse) {
        for (int j=0;j<b.edges;++j) {
            const V& start=b.p[j];
            const V& end=b.p[b.next(j)];
            const V& u=b.edge[j];
            for (int i=0;i<a.count;++i) {
                const V& p=a.p[i];
                Real s=dot(p-start,u), t=dot(end-p,u);
                if (s<=0) consider(p,start,reverse); // Includes zero-length edges.
                else if (t<=0) consider(p,end,reverse);
                else if (s<t) consider(p,start+u*(s/(s+t)),reverse);
                else consider(p,end-u*(t/(s+t)),reverse);
            }
        }
    }

    void compare(const Primitive& a, const Primitive& b) {
        againstFace(a,b,false);
        if (squared==0) return;
        againstFace(b,a,true);
        if (squared==0) return;

        // Check interior pairs before endpoints. At shallow angles the two
        // distances can round to the same value. The cross product also avoids
        // cancellation in |u|² |v|² - (u·v)².
        for (int i=0;i<a.edges;++i) for (int j=0;j<b.edges;++j) {
            const V& u=a.edge[i];
            const V& v=b.edge[j];
            V n=cross(u,v);
            Real nn=dot(n,n);
            if (nn==0) continue; // Parallel edges have an endpoint minimum.
            V w=b.p[j]-a.p[i];
            Real s=dot(cross(w,v),n), t=dot(cross(w,u),n);
            if (s<=0 || s>=nn || t<=0 || t>=nn) continue;
            V p=a.p[i]+u*(s/nn);
            V q=b.p[j]+v*(t/nn);
            if (dot(w,n)==0) { consider(p,p); return; }
            consider(p,q);
        }
        verticesToEdges(a,b,false);
        verticesToEdges(b,a,true);
    }
};

struct Bounds {
    D lo, hi;
    D center() const { return lo*.5+hi*.5; }
    void include(const Bounds& b) {
        lo=glm::min(lo,b.lo);
        hi=glm::max(hi,b.hi);
    }
    Real distance2(const Bounds& b) const {
        Real d=0;
        for (int i=0;i<3;++i) {
            Real gap=Real(std::max(lo[i],b.lo[i]))-std::min(hi[i],b.hi[i]);
            if (gap>0) d+=gap*gap;
        }
        return d;
    }
};

struct Tree {
    struct Item { Bounds box; size_t offset; };
    struct Node {
        Bounds box;
        size_t begin, end, child=0; // Children are adjacent. Zero denotes a leaf.
    };
    const std::vector<D>& points;
    int stride;
    std::vector<Item> items;
    std::vector<Node> nodes;

    Tree(const std::vector<D>& data, int n) : points(data), stride(n) {
        items.reserve(data.size()/n);
        for (size_t i=0;i<data.size();i+=n) {
            Bounds box{data[i],data[i]};
            for (int j=1;j<n;++j) box.include({data[i+j],data[i+j]});
            items.push_back({box,i});
        }
        nodes.reserve(items.size());
        nodes.resize(1);
        build(0,0,items.size());
    }

    void build(size_t index, size_t begin, size_t end) {
        Bounds box=items[begin].box;
        Bounds centers{box.center(),box.center()};
        for (size_t i=begin+1;i<end;++i) {
            box.include(items[i].box);
            D center=items[i].box.center();
            centers.include({center,center});
        }
        nodes[index]={box,begin,end};
        if (end-begin<=4) return;
        // Long, thin facets may all span the same axis. Split where their
        // centers are most spread out so the child bounds separate.
        V span=V(centers.hi)-V(centers.lo);
        int axis=span.y>span.x ? 1 : 0;
        if (span.z>span[axis]) axis=2;
        size_t mid=begin+(end-begin)/2;
        std::nth_element(items.begin()+begin,items.begin()+mid,items.begin()+end,
            [axis](const Item& a,const Item& b) {
                return Real(a.box.lo[axis])+a.box.hi[axis] < Real(b.box.lo[axis])+b.box.hi[axis];
            });
        size_t child=nodes.size();
        nodes[index].child=child;
        nodes.resize(child+2);
        build(child,begin,mid);
        build(child+1,mid,end);
    }

    Primitive primitive(size_t i) const { return {points.data()+items[i].offset,stride}; }
};

void search(const Tree& a, size_t i, const Tree& b, size_t j, Minimum& best) {
    const auto& x=a.nodes[i];
    const auto& y=b.nodes[j];
    if (!x.child && !y.child) {
        for (size_t p=x.begin;p<x.end;++p) for (size_t q=y.begin;q<y.end;++q) {
            if (a.items[p].box.distance2(b.items[q].box)>=best.squared) continue;
            best.compare(a.primitive(p),b.primitive(q));
            if (best.squared==0) return;
        }
        return;
    }
    // Split the larger range, visiting the closer child first so its result
    // can bound the other subtree before descending into it.
    bool splitA=x.child && (!y.child || x.end-x.begin>=y.end-y.begin);
    struct Branch { size_t a, b; Real bound; };
    auto branch=[&](size_t side) {
        size_t p=splitA ? x.child+side : i;
        size_t q=splitA ? j : y.child+side;
        return Branch{p,q,a.nodes[p].box.distance2(b.nodes[q].box)};
    };
    auto first=branch(0), second=branch(1);
    if (second.bound<first.bound) std::swap(first,second);
    if (first.bound<best.squared) search(a,first.a,b,first.b,best);
    if (second.bound<best.squared) search(a,second.a,b,second.b,best);
}
} // namespace

ClosestPair closestPair(const std::vector<D>& a, const std::vector<D>& b, int strideA, int strideB) {
    Minimum best;
    // Apple Silicon long double has the exponent range of double. The face
    // test squares a triple product, so extreme units can overflow or underflow
    // even when every coordinate is finite. Scale both sets by the same exact
    // power of two and restore the witness points in the original units.
    if constexpr (std::numeric_limits<Real>::max_exponent <= 1024) {
        double largest=0;
        for (auto points:{&a,&b}) for (const D& p:*points)
            largest=std::max({largest,std::abs(p.x),std::abs(p.y),std::abs(p.z)});
        if (largest>0 && (largest<0x1p-120 || largest>0x1p120)) {
            const int exponent=std::ilogb(largest);
            auto scale=[](D p,int shift) {
                for (int i=0;i<3;++i) p[i]=std::scalbn(p[i],shift);
                return p;
            };
            auto normalized=[&](std::vector<D> points) {
                for (D& p:points) p=scale(p,-exponent);
                return points;
            };
            search(Tree(normalized(a),strideA),0,Tree(normalized(b),strideB),0,best);
            return {scale(best.pair.a,exponent),scale(best.pair.b,exponent)};
        }
    }
    search(Tree(a,strideA),0,Tree(b,strideB),0,best);
    return best.pair;
}

ClosestPair closestPair(const std::vector<D>& a, const std::vector<D>& b, int stride) {
    return closestPair(a,b,stride,stride);
}
} // namespace ql
