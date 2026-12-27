#include "closest.hpp"

#include <cassert>
#include <cmath>
#include <iostream>

namespace {
using D = glm::dvec3;
using Points = std::vector<D>;
using ql::closestPair;

void near(D p, D expected, double tolerance=1e-12) {
    for (int i=0;i<3;++i) {
        if (!(std::abs(p[i]-expected[i])<=tolerance)) {
            std::cerr.precision(17);
            std::cerr<<"Coordinate "<<i<<" is "<<p[i]<<", expected "<<expected[i]<<" within "<<tolerance<<'\n';
            assert(false);
        }
    }
}

// For a unique minimum, check both witnesses in both argument orders.
void check(const Points& a, const Points& b, int stride, D p, D q, double tolerance=1e-12) {
    auto forward=closestPair(a,b,stride), backward=closestPair(b,a,stride);
    near(forward.a,p,tolerance);
    near(forward.b,q,tolerance);
    near(backward.a,q,tolerance);
    near(backward.b,p,tolerance);
}

const D o(10,-3,4), u(1,2,2), v(2,1,-2), n(-2,2,-1); // Orthogonal, length 3.
const Points base{{0,0,0},{6,0,0},{0,6,0}};

void segments() {
    check({o-u,o+u},{o+n-2.*v,o+n+v},2,o,o+n);
    check({{0,0,0},{1,0,0}},{{3,-1,0},{3,1,0}},2,{1,0,0},{3,0,0});
    check({{0,0,0},{1,0,0}},{{1,0,0},{3,1,0}},2,{1,0,0},{1,0,0});
    check({{0,0,0},{1,0,0}},{{5,0,0},{3,0,0}},2,{1,0,0},{3,0,0});
    check({{2,3,0},{2,3,0}},{{0,0,0},{4,0,0}},2,{2,3,0},{2,0,0});
    check({o,o},{u,u},2,o,u);
    // At a shallow angle even a large gap still has a unique interior pair.
    for (double z:{0.,1e-15,1.})
        check({{0,0,0},{4,0,0}},{{0,-1e-13,z},{4,1e-13,z}},2,{2,0,0},{2,0,z},1e-17);

    for (double y:{0.,2.}) {
        auto p=closestPair({{0,0,0},{4,0,0}},{{5,y,0},{2,y,0}},2);
        assert(p.a.x>=2 && p.a.x<=4);
        near(p.a,{p.a.x,0,0});
        near(p.b,{p.a.x,y,0});
    }
    // Joining consecutive pairs would introduce a spurious crossing.
    check({{0,0,0},{0,1,0},{4,0,0},{4,1,0}},{{1,.75,-1},{1,.75,1}},2,{0,.75,0},{1,.75,0});
}

void triangles() {
    const D p=o+u+v;
    check({o,o+4.*u,o+4.*v},{p+n,p+v+2.*n,p+u+2.*n},3,p,p+n);
    // The closest point on the infinite plane would be outside the face.
    check(base,{{4,4,2},{6,4,3},{4,6,3}},3,{3,3,0},{4,4,2});
    check({{-2,0,0},{2,0,0},{0,0,-2}},{{0,-3,1},{0,3,1},{0,0,3}},3,{0,0,0},{0,0,1});
    check(base,{{6,0,0},{8,0,0},{7,-2,1}},3,{6,0,0},{6,0,0});

    for (double z:{0.,3.}) {
        auto pair=closestPair(base,{{1,1,z},{1,2,z},{2,1,z}},3);
        assert(pair.a.x>=1 && pair.a.y>=1 && pair.a.x+pair.a.y<=3);
        near(pair.a,{pair.b.x,pair.b.y,0});
        near(pair.b,{pair.a.x,pair.a.y,z});
    }
    // The entire line of intersection lies strictly inside the base.
    auto cut=closestPair(base,{{1,1,-1},{1,1,1},{3,1,1}},3);
    assert(cut.a.x>=1 && cut.a.x<=2);
    near(cut.a,{cut.a.x,1,0});
    near(cut.b,cut.a);

    // Coplanar crossing with no vertex contained in the opposite triangle.
    auto star=closestPair({{-3,-1,0},{3,-1,0},{0,2,0}},{{-3,1,0},{3,1,0},{0,-2,0}},3);
    near(star.a,star.b);
    assert(star.a.z==0 && std::abs(star.a.y)<=1 && std::abs(star.a.x)+std::abs(star.a.y)<=2);
}

void mixedAndDegenerate() {
    Points edge{{1,1,-3},{1,1,2}};
    auto cut=closestPair(edge,base,2,3);
    near(cut.a,{1,1,0});
    near(cut.b,cut.a);
    auto parallel=closestPair(base,{{-1,1,2},{7,1,2}},3,2);
    assert(parallel.a.x>=0 && parallel.a.x<=5);
    near(parallel.a,{parallel.a.x,1,0});
    near(parallel.b,{parallel.a.x,1,2});
    auto outside=closestPair({{5,5,-2},{5,5,2}},base,2,3);
    near(outside.a,{5,5,0});
    near(outside.b,{3,3,0});

    check(base,{{1,1,2},{1,1,2},{1,1,2}},3,{1,1,0},{1,1,2});
    check(base,{{1,1,-3},{1,1,2},{1,1,-1}},3,{1,1,0},{1,1,0});
    check({{0,0,0},{4,0,0},{1,0,0}},{{2,-1,3},{2,1,3},{2,1,3}},3,{2,0,0},{2,0,3});
    check({o,o,o},{v,v,v},3,o,v);
}

void scales() {
    for (double s:{1e-120,1e120}) {
        check({{0,0,0},{6*s,0,0},{0,6*s,0}},{{s,s,s},{2*s,s,2*s},{s,2*s,2*s}},
              3,{s,s,0},{s,s,s},s*1e-12);
        check({{-s,0,0},{s,0,0}},{{0,-s,s},{0,s,s}},2,{0,0,0},{0,0,s},s*1e-12);
    }
    D p(8,2e-16,1e-18);
    check({{0,0,0},{10,0,0},{10,1e-15,0}},{p,p,p},3,{8,2e-16,0},p,1e-25);
    D shift(1e12,-1e12,1e12);
    check({shift-u,shift+u},{shift+n-v,shift+n+v},2,shift,shift+n);
}

void manyFaces() {
    // Opposite input orders, one unique closest pair away from both ends.
    Points a,b;
    constexpr int count=4097, nearest=1337;
    for (int i=0;i<count;++i) {
        double x=i*10., y=(count-1-i)*10., z=i==nearest ? .125 : 4.;
        a.insert(a.end(),{{x,0,0},{x+4,0,0},{x,4,0}});
        b.insert(b.end(),{{y+1,1,z},{y+2,1,z+1},{y+1,2,z+1}});
    }
    double x=(count-1-nearest)*10.+1;
    check(a,b,3,{x,1,0},{x,1,.125});
}
} // namespace

int main() {
    segments();
    triangles();
    mixedAndDegenerate();
    scales();
    manyFaces();
    std::cout<<"Finite segment and triangle closest pairs passed\n";
}
