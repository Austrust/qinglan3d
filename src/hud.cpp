#include "hud.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <pango/pangocairo.h>

using namespace glm;
namespace ql {
namespace {
constexpr double tau = 6.283185307179586;
struct Axis {
    Direction look;
    const char *face, *name;
    unsigned color;
    vec3 normal{};
    vec2 tip{},center{},u{},v{};

    bool visible() const { return normal.z>1e-4f; }
    // At a standard view the far endpoint coincides with the near one.
    bool tipVisible() const { return normal.z>-.975f; }
    bool contains(vec2 p) const {
        // Express the pointer in the same projected half-edges used to paint the face.
        auto det=[](vec2 a,vec2 b){ return a.x*b.y-a.y*b.x; };
        // Allow for float rounding at shared edges, including the central isometric corner.
        const float area=std::abs(det(u,v))+.01f;
        return visible() && std::abs(det(p-center,v))<=area && std::abs(det(u,p-center))<=area;
    }
};

struct Navigation {
    int width;
    float size;
    vec2 cube,home,origin;
    std::array<Axis,6> axes{{
        {Direction::Right,"右","X",0xd34150}, {Direction::Back,"后","Y",0x078557}, {Direction::Top,"顶","Z",0x226ad1},
        {Direction::Left,"左","",0xd34150}, {Direction::Front,"前","",0x078557}, {Direction::Bottom,"底","",0x226ad1}
    }};

    explicit Navigation(const View& view) : width(view.width) {
        size=view.navigationScale();
        cube=vec2(view.width,0)+vec2(-66,64)*size;
        home=vec2(view.width,0)+vec2(-112,24)*size;
        origin=vec2(0,view.height)+vec2(58,-58)*size;
        const auto rotation=mat3_cast(view.camera);
        const unsigned bright[]={0xff7980,0x51d8a3,0x77b2ff};
        for (int i=0;i<6;++i) {
            Axis& a=axes[i];
            if (view.dark) a.color=bright[i%3];
            a.normal=i<3 ? rotation[i] : -rotation[i-3];
            const vec2 d(a.normal.x,-a.normal.y);
            a.tip=origin+d*((*a.name?45.f:29.f)*size);
            a.center=cube+d*(25.f*size);
            a.u=vec2(rotation[(i+1)%3])*vec2(1,-1)*(25.f*size);
            a.v=vec2(rotation[(i+2)%3])*vec2(1,-1)*(25.f*size);
        }
        std::sort(axes.begin(),axes.end(),[](const Axis& a,const Axis& b){return a.normal.z<b.normal.z;});
    }
};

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
void text(cairo_t* cr, vec2 p, const std::string& label, unsigned color, double px,
          unsigned halo=0,const Navigation* nav=nullptr,std::optional<vec2> leader={}) {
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
    if (nav) {
        const int viewport=nav->width;
        if (w+50>viewport) {
            pango_layout_set_width(layout,std::max(1,viewport-50)*PANGO_SCALE);
            pango_layout_set_alignment(layout,PANGO_ALIGN_CENTER);
            pango_layout_get_pixel_size(layout,&w,&h);
        }
        float margin=std::min(viewport*.5f,w*.5f+24.f);
        p.x=clamp(p.x,margin,viewport-margin);
        double r=h*.5+5;
        const float pad=float(r)+5;
        const float top=nav->cube.y+46*nav->size+pad;
        const float bottom=nav->origin.y-52*nav->size-pad;
        // Keep the original vertical offset from the selection when possible.
        // Moving a callout down past the cube can put it directly over a hole.
        const float left=nav->home.x-14*nav->size-margin;
        const float right=nav->origin.x+52*nav->size+margin;
        if (p.y<top && p.x>left) {
            if (left>=margin) p.x=left; else p.y=top;
        }
        if (p.y>bottom && p.x<right && bottom>top) {
            if (right<=viewport-margin) p.x=right; else p.y=bottom;
        }
        if (leader && distance(*leader,p)>35) {
            const auto start=*leader+normalize(p-*leader)*6.f;
            stroke(cr,start,p,0xffffff,3,.85);
            stroke(cr,start,p,0x087b77,1.5);
        }
        cairo_arc(cr,p.x+w*.5,p.y,r,-tau/4,tau/4);
        cairo_arc(cr,p.x-w*.5,p.y,r,tau/4,3*tau/4);
        cairo_close_path(cr); ink(cr,0x133249,.96); cairo_fill(cr);
    }
    if (halo) {
        cairo_move_to(cr,std::round(p.x-w*.5),std::round(p.y-h*.5));
        pango_cairo_layout_path(cr,layout);
        ink(cr,halo,.85);cairo_set_line_width(cr,2.5);cairo_stroke(cr);
    }
    ink(cr,color);
    cairo_move_to(cr,std::round(p.x-w*.5),std::round(p.y-h*.5));
    pango_cairo_show_layout(cr,layout);
    g_object_unref(layout); pango_font_description_free(font);
}

void facePath(cairo_t* cr,const Axis& a) {
    cairo_new_path(cr);
    const auto start=a.center-a.u-a.v;
    cairo_move_to(cr,start.x,start.y);
    for (auto p:{a.center+a.u-a.v,a.center+a.u+a.v,a.center-a.u+a.v}) cairo_line_to(cr,p.x,p.y);
    cairo_close_path(cr);
}

void drawCube(cairo_t* cr,const Navigation& nav,bool dark,std::optional<Direction> hovered) {
    cairo_save(cr);
    cairo_translate(cr,0,2*nav.size);
    for (const auto& a:nav.axes) if (a.visible()) {
        facePath(cr,a);
        ink(cr,0x102638,.14);cairo_fill_preserve(cr);
        ink(cr,0x102638,.06);cairo_set_line_width(cr,4);cairo_stroke(cr);
    }
    cairo_restore(cr);
    for (const auto& a:nav.axes) if (a.visible()) {
        const bool hot=hovered==a.look;
        const vec2 p=a.center;
        const float r=25.f*nav.size;
        const auto n=a.normal;
        // A light fixed above and left of the viewport keeps the facets distinct during orbit.
        const double light=std::clamp(.46+.35*n.z-.32*n.x+.42*n.y,0.,1.);
        auto* paint=cairo_pattern_create_linear(p.x-r*.3,p.y-r,p.x+r*.3,p.y+r);
        if (hot) {
            cairo_pattern_add_color_stop_rgb(paint,0,.86,.96,1);
            cairo_pattern_add_color_stop_rgb(paint,1,.46,.78,.98);
        } else {
            cairo_pattern_add_color_stop_rgb(paint,0,.62+.38*light,.71+.29*light,.79+.21*light);
            cairo_pattern_add_color_stop_rgb(paint,1,.45+.43*light,.55+.37*light,.66+.31*light);
        }
        facePath(cr,a);
        cairo_set_source(cr,paint);cairo_fill_preserve(cr);cairo_pattern_destroy(paint);
        cairo_save(cr);cairo_clip_preserve(cr);
        ink(cr,0xffffff,.55);cairo_set_line_width(cr,3.5);cairo_stroke_preserve(cr);
        cairo_restore(cr);
        ink(cr,dark?0x40566b:0x657e95);cairo_set_line_width(cr,1);cairo_stroke(cr);
        // Keep labels upright and omit them on faces too oblique to fit a glyph.
        if (n.z>.37f) text(cr,p,a.face,hot?0x003e71:0x1b364d,std::max(11.f,(n.z>.8f?15:13)*nav.size));
    }
    for (const auto& a:nav.axes) if (a.visible() && hovered==a.look) {
        facePath(cr,a);ink(cr,0x147dcc);cairo_set_line_width(cr,1.8);cairo_stroke(cr);
    }
    const bool hot=hovered==Direction::Iso;
    cairo_save(cr);
    cairo_translate(cr,nav.home.x,nav.home.y);cairo_scale(cr,nav.size,nav.size);
    cairo_new_path(cr);cairo_arc(cr,0,0,12,0,tau);
    ink(cr,hot?0x157ac3:(dark?0x233c50:0xffffff),.92);cairo_fill_preserve(cr);
    ink(cr,hot?0x126cb4:(dark?0x577187:0xb5c4d1));cairo_set_line_width(cr,1);cairo_stroke(cr);
    ink(cr,hot||dark?0xffffff:0x3a556f);cairo_set_line_width(cr,1.55);
    cairo_move_to(cr,-6,-.5);cairo_line_to(cr,0,-5.8);cairo_line_to(cr,6,-.5);
    cairo_move_to(cr,-4.5,-1.5);cairo_line_to(cr,-4.5,5);cairo_line_to(cr,-1.5,5);
    cairo_line_to(cr,-1.5,1);cairo_line_to(cr,1.5,1);cairo_line_to(cr,1.5,5);
    cairo_line_to(cr,4.5,5);cairo_line_to(cr,4.5,-1.5);cairo_stroke(cr);
    cairo_restore(cr);
}

void drawAxes(cairo_t* cr,const Navigation& nav,bool dark,std::optional<Direction> hovered) {
    const unsigned halo=dark?0x172b3a:0xffffff;
    for (const auto& a:nav.axes) {
        const auto delta=a.tip-nav.origin;
        if (!a.tipVisible() || length(delta)<16*nav.size) continue;
        if (!*a.name) {
            stroke(cr,nav.origin,a.tip,a.color,1,.52);
            continue;
        }
        const auto unit=normalize(delta);
        const auto head=a.tip-unit*(8.f*nav.size);
        const auto base=head-unit*(7.f*nav.size);
        const auto wing=vec2(-unit.y,unit.x)*(2.8f*nav.size);
        stroke(cr,nav.origin,base,a.color,hovered==a.look?2.6f:1.8f);
        cairo_move_to(cr,head.x,head.y);
        cairo_line_to(cr,base.x-wing.x,base.y-wing.y);
        cairo_line_to(cr,base.x+wing.x,base.y+wing.y);
        cairo_close_path(cr);ink(cr,a.color);cairo_fill(cr);
    }
    dotAt(cr,nav.origin,3.4,halo);dotAt(cr,nav.origin,2.4,dark?0xc7d8e6:0x486276);
    for (const auto& a:nav.axes) {
        if (!a.tipVisible()) continue;
        if (hovered==a.look) {
            dotAt(cr,a.tip,*a.name?10:7,halo);
            dotAt(cr,a.tip,*a.name?9:6,0x147dcc);
        }
        if (*a.name) {
            if (hovered==a.look) text(cr,a.tip,a.name,0xffffff,11);
            else text(cr,a.tip,a.name,a.color,12*nav.size,halo);
        } else {
            dotAt(cr,a.tip,3.3,a.color);dotAt(cr,a.tip,2,halo);
        }
    }
}

void drawScale(cairo_t* cr,const View& view,const Units& units,unsigned label) {
    if (view.width<240 || view.height<170) return;
    const double step=view.pixel()*units.factor;
    const double ideal=std::min(122.,view.width*.26)*step;
    if (!(ideal>0) || !std::isfinite(ideal)) return;
    double scale=std::pow(10.,std::floor(std::log10(ideal)));
    if (ideal>=scale*5) scale*=5; else if (ideal>=scale*2) scale*=2;
    const float len=float(scale/step);
    const float end=view.width-22.5f, y=view.height-20.5f;
    const unsigned halo=view.dark?0x172b3a:0xffffff;
    for (int i=0;i<2;++i) {
        cairo_new_path(cr);
        cairo_move_to(cr,end-len,y);cairo_line_to(cr,end,y);
        for (int j=0;j<=10;++j) {
            const double x=end-len*j/10.;
            cairo_move_to(cr,x,y);cairo_line_to(cr,x,y-(j%5?3:6));
        }
        ink(cr,i?label:halo,i?1.:.72);cairo_set_line_width(cr,i?1.3:3);cairo_stroke(cr);
    }
    text(cr,{end-len*.5f,y-16},units.length(scale/units.factor,4),label,11,halo);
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
    if (!view.doc) return {};
    if ((p.x<view.width-126 || p.y>112) && (p.x>116 || p.y<view.height-116)) return {};
    const Navigation nav(view);
    if (distance(nav.home,p)<=12*nav.size) return Direction::Iso;
    for (auto i=nav.axes.rbegin();i!=nav.axes.rend();++i) {
        if (i->contains(p)) return i->look;
        if (i->tipVisible() && distance(i->tip,p)<=(*i->name?11.f:7.f)) return i->look;
    }
    return {};
}

void drawHud(cairo_t* cr,const View& view,Measure mode,const Units& units,const Reading& read,
             std::optional<Direction> hovered) {
    if (!view.doc) return;
    cairo_save(cr);
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr,CAIRO_LINE_JOIN_ROUND);
    const Navigation nav(view);
    unsigned label = view.dark ? 0xd2e0e8 : 0x495f73;
    drawScale(cr,view,units,label);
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
            if (!h.feature && mode!=Measure::Circle)
                text(cr,p+vec2(13,13),std::to_string(i+1),label,12,view.dark?0x172b3a:0xffffff);
        }
        if (read.valid) {
            vec2 p = view.project(read.anchor) - vec2(0,27);
            std::optional<vec2> leader;
            if (mode==Measure::Circle) {
                float shift=std::min(120.f,float(view.points[0].radius)/view.pixel()+29.f);
                auto center=view.project(read.anchor);
                p=center+vec2(0,center.y>shift+18?-shift:shift);
                leader=center;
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
                leader=point;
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
            text(cr,p,read.text,0xffffff,14,0,&nav,leader);
        }
    }
    drawAxes(cr,nav,view.dark,hovered);
    drawCube(cr,nav,view.dark,hovered);
    cairo_restore(cr);
}
} // namespace ql
