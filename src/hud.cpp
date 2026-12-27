#include "hud.hpp"

#include <algorithm>
#include <cmath>
#include <pango/pangocairo.h>

using namespace glm;
namespace ql {
namespace {
constexpr double tau = 6.283185307179586;
struct Axis { vec2 point; float z; unsigned color; const char* name; Direction look; };
std::array<Axis,6> axes(const View& v) {
    std::array<Axis,6> a{{
        {{},0,0xdc5360,"X",Direction::Right}, {{},0,0x1e996c,"Y",Direction::Back}, {{},0,0x417ede,"Z",Direction::Top},
        {{},0,0xdc5360,"",Direction::Left}, {{},0,0x1e996c,"",Direction::Front}, {{},0,0x417ede,"",Direction::Bottom}
    }};
    for (int i=0; i<6; ++i) {
        vec3 basis(0);
        basis[i%3] = i < 3 ? 1 : -1;
        vec3 p = v.camera * basis;
        a[i].point = vec2(v.width-70,70) + vec2(p.x,-p.y)*41.f;
        a[i].z = p.z;
    }
    std::sort(a.begin(),a.end(),[](const auto& a,const auto& b){return a.z<b.z;});
    return a;
}

void ink(cairo_t* cr,unsigned rgb,double alpha=1) {
    cairo_set_source_rgba(cr,(rgb>>16)/255.,((rgb>>8)&255)/255.,(rgb&255)/255.,alpha);
}
void dotAt(cairo_t* cr, vec2 p, double r, unsigned color,double alpha=1) {
    cairo_new_path(cr);
    ink(cr,color,alpha);
    cairo_arc(cr,p.x,p.y,r,0,tau); cairo_fill(cr);
}
void stroke(cairo_t* cr,vec2 a,vec2 b,unsigned color,float width=1.5f,double alpha=1) {
    cairo_new_path(cr);
    ink(cr,color,alpha);
    cairo_set_line_width(cr,width);
    cairo_move_to(cr,a.x,a.y); cairo_line_to(cr,b.x,b.y); cairo_stroke(cr);
}
void text(cairo_t* cr, vec2 p, const std::string& label, unsigned color, double px, bool pill=false) {
    auto layout=pango_cairo_create_layout(cr);
    auto font=pango_font_description_from_string("Ubuntu, Noto Sans CJK SC, Droid Sans Fallback, Sans Bold");
    pango_font_description_set_absolute_size(font,px*PANGO_SCALE);
    pango_layout_set_font_description(layout,font);
    pango_layout_set_text(layout,label.c_str(),-1);
    int w,h; pango_layout_get_pixel_size(layout,&w,&h);
    cairo_new_path(cr);
    if (pill) {
        double r=h*.5+5;
        cairo_arc(cr,p.x+w*.5,p.y,r,-tau/4,tau/4);
        cairo_arc(cr,p.x-w*.5,p.y,r,tau/4,3*tau/4);
        cairo_close_path(cr); ink(cr,0x083f4a,.96); cairo_fill(cr);
    }
    ink(cr,color);
    cairo_move_to(cr,std::round(p.x-w*.5),std::round(p.y-h*.5));
    pango_cairo_show_layout(cr,layout);
    g_object_unref(layout); pango_font_description_free(font);
}
} // namespace

std::optional<Direction> axisAt(const View& view, vec2 p) {
    auto a = axes(view);
    for (auto i = a.rbegin(); i!=a.rend(); ++i)
        if (distance(i->point,p) < (*i->name ? 12 : 7)) return i->look;
    return {};
}

void drawHud(cairo_t* cr,const View& view,Measure mode,Units units) {
    if (!view.doc) return;
    cairo_save(cr);
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
    const vec2 center(view.width-70,70);
    unsigned label = view.dark ? 0xd2e0e8 : 0x495f73;
    for (auto& a : axes(view)) {
        stroke(cr,center,a.point,a.color,*a.name?2.f:1.2f,*a.name?.95:.48);
        dotAt(cr,a.point,*a.name?10:4,a.color,*a.name?1:.62);
        if (*a.name) text(cr,a.point,a.name,0xffffff,11);
    }
    if (view.width>580) {
        const double ideal = 98. * view.pixel() * units.factor;
        double scale = std::pow(10.,std::floor(std::log10(ideal)));
        if (ideal >= scale*5) scale *= 5; else if (ideal >= scale*2) scale *= 2;
        float len = float(scale / units.factor / view.pixel());
        const float y = view.height-23;
        stroke(cr,{23,y},{23+len,y},label);
        for (float x : {23.f,23+len}) stroke(cr,{x,y},{x,y-5},label);
        text(cr,{23+len/2,y-16},units.length(scale/units.factor,4),label,11);
    }
    if (view.measure && !view.points.empty()) {
        auto read = measure(view.points,mode,units);
        cairo_new_path(cr);
        for (int layer=0; layer<=1; ++layer) {
            for (auto& hit:view.points) if (hit.radius>0) {
                vec3 ref=std::abs(hit.normal.z)<.9f ? vec3(0,0,1) : vec3(0,1,0);
                auto u=normalize(cross(hit.normal,ref))*float(hit.radius),w=cross(hit.normal,u);
                for (int i=0;i<=128;++i) {
                    float angle=float(tau*i/128.);
                    auto p=view.project(hit.point+u*std::cos(angle)+w*std::sin(angle));
                    if (!i) cairo_move_to(cr,p.x,p.y);else cairo_line_to(cr,p.x,p.y);
                }
            }
            for (size_t i=0; i<read.line.size(); ++i) {
                auto p=view.project(read.line[i]);
                if (i==0) cairo_move_to(cr,p.x,p.y); else cairo_line_to(cr,p.x,p.y);
            }
            ink(cr,layer?0xf97621:0xffffff,layer?1:.9);
            cairo_set_line_width(cr,layer?2:4); cairo_stroke(cr);
        }
        int index=0;
        for (auto& h : view.points) {
            auto p=view.project(h.point);
            dotAt(cr,p,6,0xffffff);
            dotAt(cr,p,4,h.snapped?0x048b85:0xf97621);
            text(cr,p+vec2(0,17),std::to_string(++index),label,12);
        }
        if (read.valid) {
            vec2 p = view.project(read.anchor) - vec2(0,27);
            if (mode==Measure::Circle) {
                float shift=std::min(105.f,float(view.points[0].radius)/view.pixel()+22.f);
                auto center=view.project(read.anchor);
                p=center+vec2(0,center.y>shift+18?-shift:shift);
            }
            if (read.line.size()==2) {
                auto d = abs(view.project(read.line.back())-view.project(read.line.front()));
                if (d.y>d.x*.65f) p = view.project(read.anchor) + vec2(p.x<view.width*.65f?80:-80,0);
            }
            p.x = clamp(p.x,88.f,float(std::max(88,view.width-88)));
            p.y = clamp(p.y,25.f,float(std::max(25,view.height-70)));
            text(cr,p,read.text,0xffffff,14,true);
        }
    }
    cairo_restore(cr);
}
} // namespace ql
