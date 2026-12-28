#include "view.hpp"

#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>

using namespace glm;
namespace ql {
void View::reset(const Document* document) {
    doc = document;
    hidden.assign(doc ? doc->scene.parts.size() : 0, false);
    selected = section = -1;
    exploded = 0;
    slice = 0.5f;
    reverse = measure = false;
    points.clear();
    hover = {};
    fittedSize={};
    orient(Direction::Iso);
}

void View::orient(Direction where) {
    vec3 eye{1.0f,-1.0f,1.0f}, up{0,0,1};
    switch (where) {
        case Direction::Front:  eye = {0,-1,0}; break;
        case Direction::Right:  eye = {1,0,0}; break;
        case Direction::Top:    eye = {0,0,1}; up = {0,1,0}; break;
        case Direction::Back:   eye = {0,1,0}; break;
        case Direction::Left:   eye = {-1,0,0}; break;
        case Direction::Bottom: eye = {0,0,-1}; up = {0,-1,0}; break;
        case Direction::Iso: break;
    }
    camera = normalize(quat_cast(lookAt(eye, vec3(0), up)));
    fit();
}

void View::resize(int w, int h) {
    width = std::max(1,w);
    height = std::max(1,h);
    if (!doc || fittedSize==vec2(0)) return;
    // Fit between the corner controls, either horizontally or vertically.
    // Reuse the last projection while dragging the panel instead of scanning the mesh.
    const float corners=2*112*navigationScale();
    const float fx=1.095f*fittedSize.x/std::max(1,width-60);
    const float fy=1.095f*fittedSize.y/std::max(1,height-52);
    const float narrow=std::max(fy,fittedSize.x/std::max(1.f,width-corners));
    const float wide=std::max(fx,fittedSize.y/std::max(1.f,height-corners));
    extent=std::max(doc->bounds.span()*1e-5f,height*std::min(narrow,wide));
}

float View::navigationScale() const {
    return std::clamp(std::min(width/810.f,height/540.f),.72f,1.f);
}

vec3 View::offset(size_t i) const {
    if (exploded == 0 || hidden.size() <= 1) return {};
    vec3 delta = doc->boxes[i].center() - doc->bounds.center();
    float r = length(delta), span = doc->bounds.span();
    if (r < span * 0.001f) return {};
    return exploded * (0.74f + span * 0.11f / r) * delta;
}

mat4 View::transform(size_t i) const {
    auto matrix = doc->scene.parts[i].transform;
    matrix[3] += vec4(offset(i),0);
    return matrix;
}

Box View::visibleBounds(int only) const {
    Box out;
    for (size_t i = 0; i < hidden.size(); ++i) {
        if (hidden[i] || (only >= 0 && only != int(i))) continue;
        out.add(doc->boxes[i].shifted(offset(i)));
    }
    return out;
}

void View::fit(int only) {
    if (!doc) return;
    auto visible = visibleBounds(only);
    if (!visible.valid()) return;
    target = visible.center();
    Box projected;
    const bool tight = doc->triangleCount + doc->lineCount < 500000 && !exploded;
    for (size_t i = 0; i < hidden.size(); ++i) {
        if (hidden[i] || (only >= 0 && only != int(i))) continue;
        if (tight) {
            const auto& m=doc->scene.meshes[doc->scene.parts[i].mesh];
            auto toView=mat4_cast(camera)*translate(mat4(1),-target)*transform(i);
            for (auto& v:m.vertices) projected.add(vec3(toView*vec4(v.position,1)));
            for (auto p:m.edges) projected.add(vec3(toView*vec4(p,1)));
            continue;
        }
        auto b = doc->boxes[i].shifted(offset(i) - target);
        for (unsigned j=0; j<8; ++j) {
            projected.add(camera * vec3(j & 1 ? b.high.x : b.low.x,
                                        j & 2 ? b.high.y : b.low.y,
                                        j & 4 ? b.high.z : b.low.z));
        }
    }
    target += conjugate(camera) * vec3(vec2(projected.center()), 0);
    fittedSize=vec2(projected.size());
    resize(width,height);
}

Orbit View::beginOrbit(vec2 cursor) const {
    const auto hit=pick(cursor,false,true);
    return {hit.part>=0?hit.point:vec3(0),target,camera};
}

void View::orbit(const Orbit& start, vec2 drag) {
    fittedSize={};
    // Use total displacement so event coalescing and a return to the press
    // position cannot accumulate roll or drift. Both axes are screen-relative.
    const float pixels=length(drag);
    if (!pixels) {camera=start.camera;target=start.target;return;}
    const float step=pi<float>()/std::max(280,std::min(width,height));
    const auto turn=angleAxis(pixels*step,vec3(drag.y,drag.x,0)/pixels);
    camera=normalize(turn*start.camera);
    // Keep the pivot's camera coordinates unchanged, including its depth.
    const dvec3 base=dvec3(start.pivot)-dvec3(start.target);
    target=dvec3(start.pivot)-inverse(dquat(camera))*(dquat(start.camera)*base);
}

void View::pan(float dx, float dy) {
    fittedSize={};
    target -= conjugate(camera) * vec3(dx * pixel(), -dy * pixel(), 0);
}

void View::zoom(float factor, vec2 cursor) {
    if (!doc) return;
    fittedSize={};
    auto world = unproject(cursor);
    auto span = doc->bounds.span();
    extent = std::clamp(extent / factor, span * 1e-5f, span * 100.f);
    target += world - unproject(cursor);
}

mat4 View::matrix() const {
    const float x = pixel() * width * 0.5f, y = extent * 0.5f;
    const float depth = doc ? doc->bounds.span() * (1.25f + exploded) + distance(doc->bounds.center(),target) : 1;
    return ortho(-x, x, -y, y, -depth, depth) * mat4_cast(camera) * translate(mat4(1),-target);
}

vec2 View::project(vec3 p) const {
    auto c = camera * (p-target);
    return vec2(width,height) * 0.5f + vec2(c.x, -c.y) / pixel();
}

vec3 View::unproject(vec2 p) const {
    auto delta = (p - vec2(width,height) * 0.5f) * pixel();
    return target + conjugate(camera) * vec3(delta.x, -delta.y, 0);
}

vec4 View::plane() const {
    if (section < 0 || !doc) return {0,0,0,1};
    auto b = doc->bounds;
    vec4 eq(0);
    eq[section] = reverse ? 1 : -1;
    eq.w = -eq[section] * mix(b.low[section], b.high[section], slice);
    return eq;
}

bool View::crosses(size_t i) const {
    if (section<0 || !fill || style==Style::Wire || style==Style::Xray) return false;
    auto b=doc->boxes[i];
    float x=mix(doc->bounds.low[section],doc->bounds.high[section],slice);
    return b.low[section]<x && x<b.high[section];
}

namespace {
bool intersects(Box box, vec3 origin, vec3 direction, float nearest) {
    float far = nearest, near = 0;
    for (int axis = 0; axis < 3; ++axis) {
        float a = box.low[axis] - origin[axis], b = box.high[axis] - origin[axis];
        if (std::abs(direction[axis]) < 1e-9f) {
            if (a > 0 || b < 0) return false;
        } else {
            a /= direction[axis]; b /= direction[axis];
            near = std::max(near, std::min(a,b));
            far = std::min(far, std::max(a,b));
            if (far < near) return false;
        }
    }
    return true;
}
} // namespace

Hit View::pick(vec2 cursor, bool snap, bool surfacesOnly) const {
    Hit hit;
    if (!doc) return hit;
    vec3 ray = conjugate(camera) * vec3(0,0,-1);
    vec3 origin = unproject(cursor) - ray * (doc->bounds.span() * (2.f + exploded) + distance(target,doc->bounds.center()));
    float nearest = std::numeric_limits<float>::max();
    auto clip = plane();
    float facing=dot(ray,vec3(clip));
    float atPlane=facing>1e-6f?-dot(clip,vec4(origin,1))/facing:-1;
    bool onCap=false;
    std::array<vec3,3> face{};
    for (size_t i = 0; i < hidden.size(); ++i) {
        if (hidden[i]) continue;
        const auto& m = doc->scene.meshes[doc->scene.parts[i].mesh];
        Box box = doc->boxes[i].shifted(offset(i));
        bool linesOnly = m.triangles.empty();
        if (linesOnly && surfacesOnly) continue;
        if (linesOnly) { box.low -= pixel()*5; box.high += pixel()*5; }
        if (!intersects(box,origin,ray,nearest)) continue;
        auto world = transform(i);
        if (linesOnly) {
            for (size_t j = 0; j < m.edges.size(); j += 2) {
                vec3 a = world * vec4(m.edges[j],1), b = world * vec4(m.edges[j+1],1);
                vec2 ab = project(b) - project(a);
                float t = clamp(dot(cursor - project(a),ab) / std::max(1e-9f,dot(ab,ab)),0.f,1.f);
                auto p = mix(a,b,t);
                float d = dot(p - origin,ray);
                if (d < nearest && distance(project(p),cursor) < 5 && dot(clip,vec4(p,1)) >= 0) {
                    hit = {int(i),p,false}; nearest = d; face = {a,b,b};onCap=false;
                }
            }
            continue;
        }
        // Transform the ray once per instance. Keep its parameter in world units.
        auto inv = inverse(world);
        const vec3 ro = inv * vec4(origin,1), rd = inv * vec4(ray,0);
        bool checkCap=atPlane>0 && atPlane<nearest && crosses(i);
        std::vector<float> cuts;
        auto vertex = [&](size_t k) { return m.vertices[m.triangles[k]].position; };
        for (size_t j = 0; j < m.triangles.size(); j += 3) {
            vec3 a = vertex(j), b = vertex(j+1), c = vertex(j+2);
            vec3 e1 = b-a, e2 = c-a, h = cross(rd,e2);
            float det = dot(e1,h);
            if (std::abs(det) < 1e-25f) continue;
            vec3 s = ro-a;
            float u = dot(s,h)/det;
            if (!(u >= -1e-5f && u <= 1.00001f)) continue;
            vec3 q = cross(s,e1);
            float v = dot(rd,q)/det;
            if (v < -1e-5f || u+v > 1.00001f) continue;
            float d = dot(e2,q)/det;
            if (!(d >= 0)) continue;
            if (checkCap && d>atPlane) cuts.push_back(d);
            if (d>=nearest) continue;
            // Interpolate in the hit triangle to retain exact coordinates on
            // axis-aligned faces, even when the ray origin is far away.
            vec3 p = world * vec4(a + u*e1 + v*e2,1);
            if (dot(clip,vec4(p,1)) < 0) continue;
            hit = {int(i),p,false}; nearest = d;onCap=false;
            hit.triangle = uint32_t(j);
            face = {world * vec4(a,1), world * vec4(b,1), world * vec4(c,1)};
        }
        // Shared edges can produce two intersections at the same depth.
        if (checkCap && atPlane<nearest && !cuts.empty()) {
            std::sort(cuts.begin(),cuts.end());
            float eps=doc->bounds.span()*1.e-6f;
            auto end=std::unique(cuts.begin(),cuts.end(),[=](float a,float b){return std::abs(a-b)<eps;});
            if ((end-cuts.begin())%2) {
                hit={int(i),origin+atPlane*ray,false,-vec3(clip)};
                hit.point[section]=-clip.w/clip[section];nearest=atPlane;onCap=true;
            }
        }
    }
    if (onCap) return hit;
    if (hit.part >= 0) {
        auto normal = cross(face[1]-face[0],face[2]-face[0]);
        if (length(normal) > 0) hit.normal = normalize(normal);
    }
    if (snap && hit.part >= 0) {
        float best = 14;
        for (auto p : face) {
            auto dist = distance(project(p),cursor);
            if (dist < best && dot(clip,vec4(p,1)) >= 0) {
                hit.point = p; hit.snapped = true; best = dist;
            }
        }
    }
    return hit;
}

void View::setVisible(int part, bool show) {
    if (part < 0 || size_t(part) >= hidden.size()) return;
    hidden[part] = !show;
    if (!show && selected == part) selected = -1;
    if (!show) { points.clear(); hover={}; }
}

void View::showAll() { std::fill(hidden.begin(),hidden.end(),false); }
void View::isolate() {
    if (!hasSelection()) return;
    std::fill(hidden.begin(),hidden.end(),true);
    hidden[selected] = false;
    points.clear();
    hover = {};
    fit(selected);
}
} // namespace ql
