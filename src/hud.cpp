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
void text(cairo_t* cr, vec2 p, const std::string& label, unsigned color, double px, int viewport=0) {
    auto layout=pango_cairo_create_layout(cr);
#if defined(_WIN32)
    auto font=pango_font_description_from_string("Segoe UI, Microsoft YaHei UI, Microsoft YaHei, Sans Bold");
#elif defined(__APPLE__)
    auto font=pango_font_description_from_string("Helvetica Neue, PingFang SC, Sans Bold");
#else
    auto font=pango_font_description_from_string("Ubuntu, Noto Sans CJK SC, Droid Sans Fallback, Sans Bold");
#endif
    pango_font_description_set_absolute_size(font,px*PANGO_SCALE);
    pango_layout_set_font_description(layout,font);
    pango_layout_set_text(layout,label.c_str(),-1);
    int w,h; pango_layout_get_pixel_size(layout,&w,&h);
    cairo_new_path(cr);
    if (viewport) {
        if (w+50>viewport) {
            pango_layout_set_width(layout,std::max(1,viewport-50)*PANGO_SCALE);
            pango_layout_set_alignment(layout,PANGO_ALIGN_CENTER);
            pango_layout_get_pixel_size(layout,&w,&h);
        }
        float margin=std::min(viewport*.5f,w*.5f+24.f);
        p.x=clamp(p.x,margin,viewport-margin);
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

void circlePath(cairo_t* cr,const View& view,const Hit& hit) {
    vec3 ref=std::abs(hit.normal.z)<.9f ? vec3(0,0,1) : vec3(0,1,0);
    auto u=normalize(cross(hit.normal,ref))*float(hit.radius),w=cross(hit.normal,u);
    for (int i=0;i<=128;++i) {
        float angle=float(tau*i/128.);
        auto p=view.project(hit.point+u*std::cos(angle)+w*std::sin(angle));
        if (!i) cairo_move_to(cr,p.x,p.y);else cairo_line_to(cr,p.x,p.y);
    }
}

void edgeHighlight(cairo_t* cr,const View& view,const Hit& hit,unsigned color,double width) {
    if (!hit.feature || hit.feature->stride!=2) return;
    const auto& points=hit.feature->vertices;
    auto plane=view.plane();
    cairo_new_path(cr);
    for (size_t i=0;i<points.size();i+=2) {
        vec3 a=points[i],b=points[i+1];
        if (view.section>=0) {
            float x=dot(plane,vec4(a,1)),y=dot(plane,vec4(b,1));
            if (x<0 && y<0) continue;
            if (x<0) a=mix(a,b,x/(x-y));
            else if (y<0) b=mix(a,b,x/(x-y));
        }
        auto p=view.project(a),q=view.project(b);
        cairo_move_to(cr,p.x,p.y);cairo_line_to(cr,q.x,q.y);
    }
    ink(cr,0xffffff,.88);cairo_set_line_width(cr,width+2);cairo_stroke_preserve(cr);
    ink(cr,color);cairo_set_line_width(cr,width);cairo_stroke(cr);
}

void deltaLines(cairo_t* cr,const View& view,const Reading& read) {
    const unsigned colors[]={0xdc465b,0x0b9a6a,0x3475df};
    vec3 p=read.line.front();
    for (int i=0;i<3;++i) {
        auto start=view.project(p);
        p[i]=read.line.back()[i];
        auto end=view.project(p);
        if (distance(start,end)<.5f) continue;
        stroke(cr,start,end,0xffffff,4,.9);
        stroke(cr,start,end,colors[i],2.4f);
    }
}
} // namespace

std::optional<Direction> axisAt(const View& view, vec2 p) {
    auto a = axes(view);
    for (auto i = a.rbegin(); i!=a.rend(); ++i)
        if (distance(i->point,p) < (*i->name ? 12 : 7)) return i->look;
    return {};
}

void drawHud(cairo_t* cr,const View& view,Measure mode,const Units& units,const Reading& read) {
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
    if (view.measure && mode==Measure::Distance && view.hover.snapped) {
        auto p=view.project(view.hover.point);
        dotAt(cr,p,6,0xffffff);
        dotAt(cr,p,4.5,0x177eca);
        dotAt(cr,p,2,0xffffff);
    }
    if (view.measure && (mode==Measure::Circle || mode==Measure::Centers) && view.hover.radius>0) {
        cairo_new_path(cr);circlePath(cr,view,view.hover);
        ink(cr,0xffffff,.85);cairo_set_line_width(cr,4);cairo_stroke_preserve(cr);
        ink(cr,0x177eca);cairo_set_line_width(cr,2);cairo_stroke(cr);
    }
    if (view.measure && featureMode(mode)) {
        edgeHighlight(cr,view,view.hover,0x249ce3,2.5);
        for (size_t i=0;i<view.points.size();++i)
            edgeHighlight(cr,view,view.points[i],i?0xf97621:0x009784,3.5);
    }
    if (view.measure && !view.points.empty()) {
        bool xyz=read.valid && mode==Measure::Distance;
        if (xyz) deltaLines(cr,view,read);
        cairo_new_path(cr);
        for (int layer=0; !xyz && layer<=1; ++layer) {
            for (auto& hit:view.points) if (!hit.feature && hit.radius>0) circlePath(cr,view,hit);
            for (size_t i=0; i<read.line.size(); ++i) {
                auto p=view.project(read.line[i]);
                if (i==0) cairo_move_to(cr,p.x,p.y); else cairo_line_to(cr,p.x,p.y);
            }
            ink(cr,layer?0xf97621:0xffffff,layer?1:.9);
            cairo_set_line_width(cr,layer?2:4); cairo_stroke(cr);
        }
        for (size_t i=0;i<view.points.size();++i) {
            auto& h=view.points[i];
            auto p=view.project(h.feature && read.line.size()==2?read.line[i]:h.point);
            dotAt(cr,p,6,0xffffff);
            dotAt(cr,p,4,(h.feature?i==0:h.snapped)?0x048b85:0xf97621);
            if (!h.feature && mode!=Measure::Circle) text(cr,p+vec2(0,17),std::to_string(i+1),label,12);
        }
        if (read.valid) {
            vec2 p = view.project(read.anchor) - vec2(0,27);
            if (mode==Measure::Circle) {
                float shift=std::min(105.f,float(view.points[0].radius)/view.pixel()+22.f);
                auto center=view.project(read.anchor);
                p=center+vec2(0,center.y>shift+18?-shift:shift);
            }
            if (featureMode(mode) && read.line.empty()) {
                auto point=view.project(read.anchor);
                float minY=point.y,maxY=point.y;
                for (vec3 v:view.points.front().feature->vertices) {
                    float y=view.project(v).y;
                    minY=std::min(minY,y);maxY=std::max(maxY,y);
                }
                // Keep the callout outside small features such as hole rims.
                if (minY>=50 && point.y-minY<=100) p.y=minY-27;
                else if (maxY<view.height-100 && maxY-point.y<=100) p.y=maxY+27;
                if (std::abs(p.y-point.y)>35) {
                    auto start=point+vec2(0,p.y<point.y?-6.f:6.f);
                    stroke(cr,start,p,0xffffff,3,.85);
                    stroke(cr,start,p,0x087b77,1.5);
                }
            } else if (xyz) {
                vec3 q=read.line.front();
                float top=view.project(q).y,bottom=top;
                for (int i=0;i<3;++i) {
                    q[i]=read.line.back()[i];
                    auto y=view.project(q).y;
                    top=std::min(top,y);bottom=std::max(bottom,y);
                }
                if (top>52) p.y=top-28;
                else if (bottom<view.height-120) p.y=bottom+38;
            } else if (read.line.size()==2) {
                auto d = abs(view.project(read.line.back())-view.project(read.line.front()));
                if (d.y>d.x*.65f) {
                    p=view.project(read.anchor)+vec2(p.x<view.width*.5f?105.f:-105.f,0);
                }
            }
            p.x = clamp(p.x,88.f,float(std::max(88,view.width-88)));
            p.y = clamp(p.y,25.f,float(std::max(25,view.height-70)));
            text(cr,p,read.text,0xffffff,14,view.width);
        }
    }
    cairo_restore(cr);
}
} // namespace ql
