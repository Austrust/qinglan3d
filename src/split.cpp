#include "split.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <numeric>
#include <stdexcept>
#include <unordered_map>
#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cerrno>
#include <fcntl.h>
#include <io.h>
#include <random>
#include <share.h>
#include <sys/stat.h>
#define QL_GLU_CALLBACK CALLBACK
#else
#include <unistd.h>
#define QL_GLU_CALLBACK
#endif
#ifdef __APPLE__
#ifndef GL_SILENCE_DEPRECATION
#define GL_SILENCE_DEPRECATION
#endif
#include <OpenGL/glu.h>
#else
#include <GL/glu.h>
#endif

namespace ql {
namespace {
using Id = uint32_t;
using D = glm::dvec3;
using P = glm::vec3;
using Error = std::runtime_error;
using Edge = uint64_t;
Edge edge(Id a, Id b) { return (Edge(std::min(a,b)) << 32) | std::max(a,b); }
bool finite(D p) { return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z); }
D unit(D v) { return finite(v) && glm::length(v)>0 ? glm::normalize(v) : D(0); }
D cross(P a, P b, P c) { return glm::cross(D(b)-D(a),D(c)-D(a)); }

Mesh world(const Mesh& src, glm::mat4 t) {
    if (src.triangles.empty() || src.triangles.size()%3) throw Error("零件没有完整的三角网格");
    if (src.vertices.size()>=UINT32_MAX || src.triangles.size()/3>UINT32_MAX) throw Error("零件超出网格索引范围");
    glm::dmat3 linear(t);
    double det=glm::determinant(linear);
    if (!std::isfinite(det) || !det || t[0].w!=0 || t[1].w!=0 || t[2].w!=0 || t[3].w!=1)
        throw Error("零件变换无效或存在零缩放");
    auto normals=glm::transpose(glm::inverse(linear));
    Mesh m=src;
    for (auto& v:m.vertices) {
        v.position=linear*D(v.position)+D(t[3]);
        if (!finite(v.position)) throw Error("零件包含无效坐标或变换后坐标超出范围");
        v.normal=unit(normals*D(v.normal));
    }
    for (auto& p:m.edges) p=linear*D(p)+D(t[3]);
    auto& f=m.triangles;
    for (Id i:f) if (i>=m.vertices.size()) throw Error("三角面引用了不存在的顶点");
    if (det<0) for (size_t i=0;i<f.size();i+=3) std::swap(f[i+1],f[i+2]);
    return m;
}

// Keep smooth shading at shared vertices. Use area-weighted faces where
// normals were omitted, and repair reversed normals after winding changes.
void alignNormals(Mesh& m) {
    std::vector<D> sums(m.vertices.size(),D(0));
    const auto& f=m.triangles;
    for (size_t i=0;i<f.size();i+=3) {
        auto p=[&](int j){return m.vertices[f[i+j]].position;};
        D face=cross(p(0),p(1),p(2));
        for (int j=0;j<3;++j) sums[f[i+j]]+=face;
    }
    for (size_t i=0;i<m.vertices.size();++i) {
        auto& n=m.vertices[i].normal;
        if (n==P(0)) n=unit(sums[i]);
        else if (glm::dot(sums[i],D(n))<0) n=-n;
    }
}

struct Hash {
    size_t operator()(P p) const {
        std::hash<float> h;
        return (h(p.x)*1000003+h(p.y))*1000033+h(p.z);
    }
};
// Keep separate shading vertices at seams, but compare edges by geometry.
using Points=std::unordered_map<P,Id,Hash>;
// CAD triangulators may leave duplicate pole vertices and tiny roundoff
// differences between faces. Limit welding to one float epsilon at part scale.
double clean(Mesh& m) {
    P lo=m.vertices[m.triangles.front()].position,hi=lo;
    for (Id i:m.triangles) {
        lo=glm::min(lo,m.vertices[i].position); hi=glm::max(hi,m.vertices[i].position);
    }
    const double eps=glm::length(D(hi)-D(lo))*1e-7;
    if (!eps) throw Error("网格全部顶点重合");
    Points exact,cells;
    auto snap=[&](P p) {
        auto it=exact.find(p);
        return it==exact.end()?p:m.vertices[it->second].position;
    };
    for (Id i:m.triangles) {
        P& p=m.vertices[i].position;
        auto [it,fresh]=exact.emplace(p,i);
        if (fresh) {
            P cell=glm::round((D(p)-D(lo))/eps);
            it->second=cells.emplace(cell,i).first->second;
        }
        p=m.vertices[it->second].position;
    }
    for (P& p:m.edges) p=snap(p);
    auto& f=m.triangles;
    size_t size=0;
    for (size_t i=0;i<f.size();i+=3) {
        P a=m.vertices[f[i]].position,b=m.vertices[f[i+1]].position,c=m.vertices[f[i+2]].position;
        if (a==b || b==c || a==c) continue;
        for (int j=0;j<3;++j) f[size++]=f[i+j];
    }
    f.resize(size);
    if (!size) throw Error("零件只包含零面积三角面");
    return eps;
}
std::vector<Id> weld(const Mesh& m, Points& points) {
    std::vector<Id> ids;
    ids.reserve(m.vertices.size());
    for (Id i=0;i<m.vertices.size();++i) ids.push_back(points.emplace(m.vertices[i].position,i).first->second);
    return ids;
}
struct Use { Id first; int count=1; int balance; };
using Edges=std::unordered_map<Edge,Use>;
Edges topology(const Mesh& m,const std::vector<Id>& ids,bool closed) {
    Edges edges;
    const auto& f=m.triangles;
    for (size_t i=0;i<f.size();i+=3) {
        auto p=[&](int j){return m.vertices[f[i+j]].position;};
        if (cross(p(0),p(1),p(2))==D(0)) throw Error("网格含零面积三角面，请修复网格或调整剖切位置");
        for (int j=0;j<3;++j) {
            Id a=ids[f[i+j]],b=ids[f[i+(j+1)%3]];
            int sign=a<b?1:-1;
            auto [it,added]=edges.emplace(edge(a,b),Use{Id(i/3),1,sign});
            if (!added) { ++it->second.count; it->second.balance+=sign; }
        }
    }
    if (closed) for (auto& pair:edges) {
        auto& e=pair.second;
        if (e.count>2) throw Error("网格有多个面共用同一条边，无法可靠封口");
        if (e.count<2) throw Error("网格未闭合，存在开口或未对齐的边，无法可靠封口");
        if (e.balance) throw Error("相邻三角面朝向不一致，请先修复面方向");
    }
    return edges;
}
double volume6(const Mesh& m) {
    auto& f=m.triangles;
    D origin=m.vertices[f[0]].position;
    double sum=0;
    for (size_t i=0;i<f.size();i+=3) {
        auto p=[&](int k){return D(m.vertices[f[i+k]].position)-origin;};
        sum+=glm::dot(p(0),glm::cross(p(1),p(2)));
    }
    return sum;
}
struct Piece {
    Mesh m;
    std::unordered_map<Id,Id> remap;
    Id add(Id i,const Mesh& src) {
        auto [it,newVertex]=remap.emplace(i,Id(m.vertices.size()));
        if (newVertex) m.vertices.push_back(src.vertices[i]);
        return it->second;
    }
};

// Request individual triangles from GLU via the edge flag callback. Avoid
// allocating or throwing inside C callbacks. No combine callback: reject crossings.
struct Tess {
    std::vector<Id> indices;
    GLenum error=0;
    static void QL_GLU_CALLBACK flag(GLboolean) {}
    static void QL_GLU_CALLBACK vertex(void* ptr,void* data) {
        auto& t=*static_cast<Tess*>(data);
        if (t.indices.size()<t.indices.capacity()) t.indices.push_back(*static_cast<Id*>(ptr));
        else t.error=GLU_OUT_OF_MEMORY;
    }
    static void QL_GLU_CALLBACK fail(GLenum err,void* data) { static_cast<Tess*>(data)->error=err; }
};
using TessCallback=void (QL_GLU_CALLBACK*)();
using Next=std::unordered_map<Id,Id>;
void cap(Piece (&out)[2],const Mesh& src,Next next,D n) {
    std::unique_ptr<GLUtesselator,decltype(&gluDeleteTess)> owner(gluNewTess(),gluDeleteTess);
    auto t=owner.get();
    if (!t) throw Error("无法为剖面分配内存");
    gluTessCallback(t,GLU_TESS_EDGE_FLAG,reinterpret_cast<TessCallback>(Tess::flag));
    gluTessCallback(t,GLU_TESS_VERTEX_DATA,reinterpret_cast<TessCallback>(Tess::vertex));
    gluTessCallback(t,GLU_TESS_ERROR_DATA,reinterpret_cast<TessCallback>(Tess::fail));
    gluTessProperty(t,GLU_TESS_WINDING_RULE,GLU_TESS_WINDING_ODD);
    gluTessNormal(t,n.x,n.y,n.z);
    Tess tess;
    tess.indices.reserve(6*next.size());
    std::vector<Id> verts;
    verts.reserve(next.size());
    auto point=[&](Id i){return src.vertices[i].position;};
    gluTessBeginPolygon(t,&tess);
    while (!next.empty()) {
        Id start=next.begin()->first,i=start;
        gluTessBeginContour(t);
        do {
            auto it=next.find(i);
            if (it==next.end()) throw Error("截面轮廓断开或有分叉，请移动剖切面");
            D p=point(i);
            verts.push_back(i);
            gluTessVertex(t,&p.x,&verts.back());
            for (auto& part:out) part.m.edges.insert(part.m.edges.end(),{point(i),point(it->second)});
            i=it->second;
            next.erase(it);
        } while (i!=start);
        gluTessEndContour(t);
    }
    gluTessEndPolygon(t);
    auto& f=tess.indices;
    if (tess.error || f.empty() || f.size()%3) throw Error("截面轮廓相交或退化，无法封口，请移动剖切面");
    // GLU may emit zero-area ears along straight segments. Reinsert their
    // middle vertices in the adjacent triangles so the seam stays watertight.
    std::unordered_map<Edge,Id> middle;
    std::vector<std::array<Id,3>> todo;
    for (size_t i=0;i<f.size();i+=3) {
        Id a=f[i],b=f[i+1],c=f[i+2];
        double area=glm::dot(n,cross(point(a),point(b),point(c)));
        if (area==0) {
            auto len=[&](Id x,Id y){return glm::length(D(point(x))-D(point(y)));};
            if (len(a,c)>len(a,b)) std::swap(b,c);
            if (len(b,c)>len(a,b)) std::swap(a,c);
            middle.emplace(edge(a,b),c);
        } else {
            if (area<0) std::swap(b,c);
            todo.push_back({a,b,c});
        }
    }
    std::unordered_map<Id,Id> capIndex[2];
    while (!todo.empty()) {
        auto tri=todo.back(); todo.pop_back();
        bool split=false;
        for (int j=0;j<3;++j) {
            Id a=tri[j],b=tri[(j+1)%3],c=tri[(j+2)%3];
            auto it=middle.find(edge(a,b));
            if (it==middle.end()) continue;
            todo.push_back({a,it->second,c}); todo.push_back({it->second,b,c});
            middle.erase(it); split=true; break;
        }
        if (split) continue;
        for (int s:{0,1}) {
            auto& m=out[s].m;
            for (int j=0;j<3;++j) {
                Id id=tri[s?j:2-j];
                auto [it,fresh]=capIndex[s].emplace(id,Id(m.vertices.size()));
                if (fresh) m.vertices.push_back({point(id),P(s?n:-n)});
                m.triangles.push_back(it->second);
            }
        }
    }
}
} // namespace

std::vector<Mesh> splitPlane(const Mesh& mesh,glm::mat4 transform,glm::vec4 plane) {
    D n=unit(D(plane));
    if (n==D(0) || !std::isfinite(plane.w)) throw Error("剖切面法向或位置无效");
    double w=plane.w/glm::length(D(plane));
    Mesh m=world(mesh,transform);
    double eps=clean(m);
    Points points;
    auto ids=weld(m,points);
    points.clear();
    topology(m,ids,true);
    double volume=volume6(m);
    if (!volume) throw Error("网格有向体积为零，请检查面方向或重叠面");
    auto& f=m.triangles;
    if (volume<0) {
        for (size_t i=0;i<f.size();i+=3) std::swap(f[i+1],f[i+2]);
    }
    alignNormals(m);
    auto distance=[&](P p){return glm::dot(n,D(p))+w;};
    std::vector<double> d;
    for (auto& v:m.vertices) {
        double x=distance(v.position);
        if (std::abs(x)<=eps) {v.position=P(D(v.position)-x*n); x=0;}
        d.push_back(x);
    }
    Piece out[2];
    std::unordered_map<Edge,Id> cuts,geometric;
    auto hit=[&](Id a,Id b) {
        if (a>b) std::swap(a,b);
        auto [it,fresh]=cuts.emplace(edge(a,b),Id(m.vertices.size()));
        if (fresh) {
            if (m.vertices.size()>=UINT32_MAX) throw Error("分割后顶点过多");
            auto v=m.vertices[a],u=m.vertices[b];
            double t=d[a]/(d[a]-d[b]);
            auto id=geometric.emplace(edge(ids[a],ids[b]),it->second).first->second;
            D p=glm::mix(D(v.position),D(u.position),t);
            v.position=id==it->second?P(p-n*(glm::dot(n,p)+w)):m.vertices[id].position;
            v.normal=unit(glm::mix(D(v.normal),D(u.normal),t));
            if (v.color.a && u.color.a) v.color=glm::u8vec4(glm::round(glm::mix(glm::dvec4(v.color),glm::dvec4(u.color),t)));
            else if (t>0.5) v.color=u.color;
            m.vertices.push_back(v); ids.push_back(id); d.push_back(0);
        }
        return it->second;
    };
    std::unordered_map<Edge,std::pair<Id,Id>> boundary;
    for (size_t i=0;i<f.size();i+=3) {
        Id a=f[i],b=f[i+1],c=f[i+2];
        bool flat=!d[a] && !d[b] && !d[c];
        for (int s:{0,1}) {
            if (flat && (glm::dot(n,cross(m.vertices[a].position,m.vertices[b].position,m.vertices[c].position))>0)!=bool(s)) continue;
            Id poly[4]; int count=0;
            for (int j=0;j<3;++j) {
                Id x=f[i+j],y=f[i+(j+1)%3];
                if (s?d[x]<=0:d[x]>=0) poly[count++]=x;
                if (d[x]*d[y]<0) poly[count++]=hit(x,y);
            }
            if (count<3) continue;
            if (!s) for (int j=0;j<count;++j) {
                Id x=poly[j],y=poly[(j+1)%count];
                if (d[x] || d[y]) continue;
                Edge k=edge(ids[x],ids[y]);
                if (!boundary.erase(k)) boundary.emplace(k,std::make_pair(ids[x],ids[y]));
            }
            for (int j=2;j<count;++j) for (Id x:{poly[0],poly[j-1],poly[j]})
                out[s].m.triangles.push_back(out[s].add(x,m));
        }
    }
    if (out[0].m.triangles.empty() || out[1].m.triangles.empty()) throw Error("剖切面没有穿过零件内部，请调整位置");
    if (boundary.empty()) throw Error("剖切面位于独立网格之间，请使用按连通体拆分");
    Next next;
    for (auto& pair:boundary) if (!next.insert(pair.second).second) throw Error("剖面轮廓在顶点分叉，请稍微移动剖切面");
    cap(out,m,std::move(next),n);
    for (size_t j=1;j<m.edges.size();j+=2) {
        P a=m.edges[j-1],b=m.edges[j];
        double x=distance(a),y=distance(b);
        if (!finite(a)||!finite(b)||(!x&&!y)) continue;
        for (int s:{0,1}) {
            bool first=s?x<0:x>0,second=s?y<0:y>0;
            if (!first && !second) continue;
            P p=first&&second?a:P(glm::mix(D(a),D(b),x/(x-y)));
            out[s].m.edges.insert(out[s].m.edges.end(),{first?a:p,second?b:p});
        }
    }
    std::vector<Mesh> result;
    for (auto& part:out) {
        points.clear();
        topology(part.m,weld(part.m,points),true);
        if (volume6(part.m)<=0) throw Error("分割后体积异常，请检查重叠面或面方向");
        result.push_back(std::move(part.m));
    }
    return result;
}

std::vector<Mesh> splitShells(const Mesh& mesh,glm::mat4 transform) {
    Mesh m=world(mesh,transform);
    clean(m);
    alignNormals(m);
    Points points;
    auto ids=weld(m,points);
    auto edges=topology(m,ids,false);
    const auto& f=m.triangles;
    std::vector<Id> parent(f.size()/3);
    std::iota(parent.begin(),parent.end(),0u);
    auto root=[&](Id x) {
        while (parent[x]!=x) {parent[x]=parent[parent[x]]; x=parent[x];}
        return x;
    };
    for (size_t i=0;i<f.size();i+=3) for (int j=0;j<3;++j) {
        auto key=edge(ids[f[i+j]],ids[f[i+(j+1)%3]]);
        parent[root(Id(i/3))]=root(edges.at(key).first);
    }
    std::unordered_map<Id,size_t> part;
    std::vector<Piece> pieces;
    for (size_t i=0;i<f.size();i+=3) {
        auto [it,fresh]=part.emplace(root(Id(i/3)),pieces.size());
        if (fresh) pieces.emplace_back();
        auto& p=pieces[it->second];
        for (int j=0;j<3;++j) p.m.triangles.push_back(p.add(f[i+j],m));
    }
    if (pieces.size()==1) throw Error("选中的零件只有一个按边相连的网格，无法继续拆分");
    for (size_t i=1;i<m.edges.size();i+=2) {
        P a=m.edges[i-1],b=m.edges[i];
        auto x=points.find(a),y=points.find(b);
        if (x==points.end() || y==points.end()) continue;
        auto it=edges.find(edge(x->second,y->second));
        if (it==edges.end()) continue;
        auto& lines=pieces[part.at(root(it->second.first))].m.edges;
        lines.insert(lines.end(),{a,b});
    }
    std::vector<Mesh> result;
    for (auto& p:pieces) result.push_back(std::move(p.m));
    return result;
}

void writeStl(const std::string& path,const Mesh& mesh,glm::mat4 transform) {
    Mesh m=world(mesh,transform);
    if (path.empty() || path.find('\0')!=std::string::npos) throw Error("STL 文件路径无效");
    const auto target=std::filesystem::u8path(path);
    auto tmp=target.native();
#ifdef _WIN32
    // Reserve the temporary name exclusively in the destination directory.
    if (target.relative_path().native().find(L':')!=std::wstring::npos) throw Error("STL 文件路径无效");
    std::random_device random;
    int fd=-1;
    for (int i=0;i<32;++i) {
        tmp=target.native()+L"."+std::to_wstring(random());
        fd=_wsopen(tmp.c_str(),_O_CREAT|_O_EXCL|_O_WRONLY|_O_BINARY|_O_NOINHERIT,_SH_DENYRW,_S_IREAD|_S_IWRITE);
        if (fd>=0 || errno!=EEXIST) break;
    }
    if (fd<0) throw Error("无法创建 STL 文件，请检查保存目录和写入权限");
    FILE* file=_fdopen(fd,"wb");
    if (!file) _close(fd);
#else
    tmp+=".XXXXXX";
    int fd=mkstemp(tmp.data());
    if (fd<0) throw Error("无法创建 STL 文件，请检查保存目录和写入权限");
    FILE* file=fdopen(fd,"wb");
    if (!file) close(fd);
#endif
    try {
        if (!file) throw Error("无法打开 STL 输出文件");
        auto put=[](unsigned char* dest,uint32_t n) {
            for (int j=0;j<4;++j) dest[j]=static_cast<unsigned char>(n>>(8*j));
        };
        auto write=[&](const unsigned char* data,size_t n) {
            if (fwrite(data,1,n,file)!=n) throw Error("STL 写入失败，请检查磁盘剩余空间");
        };
        unsigned char header[84]="Qinglan3D";
        const auto& f=m.triangles;
        Id count=0;
        write(header,sizeof header);
        for (size_t i=0;i<f.size();i+=3) {
            P a=m.vertices[f[i]].position,b=m.vertices[f[i+1]].position,c=m.vertices[f[i+2]].position;
            P n=unit(cross(a,b,c));
            // CAD poles often repeat one point. Do not emit empty facets.
            if (n==P(0)) continue;
            ++count;
            unsigned char record[50]{};
            int offset=0;
            for (P v:{n,a,b,c}) for (int j=0;j<3;++j) {
                uint32_t bits;
                std::memcpy(&bits,&v[j],4);
                put(record+offset,bits); offset+=4;
            }
            write(record,sizeof record);
        }
        if (!count) throw Error("零件只包含零面积三角面，无法导出有效 STL");
        put(header+80,count);
        if (fseek(file,80,SEEK_SET)) throw Error("STL 文件头写入失败");
        write(header+80,4);
        int status=fclose(file);
        file=nullptr;
#ifdef _WIN32
        if (status || !MoveFileExW(tmp.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))
#else
        if (status || rename(tmp.c_str(),target.c_str()))
#endif
            throw Error("STL 保存失败，请检查磁盘空间和文件权限");
    } catch (...) {
        if (file) fclose(file);
#ifdef _WIN32
        DeleteFileW(tmp.c_str());
#else
        unlink(tmp.c_str());
#endif
        throw;
    }
}
} // namespace ql
