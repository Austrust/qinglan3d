#include "app.hpp"
#include "hud.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace ql {
using namespace ui;

void App::connectWindow() {
    on(window,"destroy",[this]{quit();});
    g_signal_connect(window,"key-press-event",G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,App* a)->gboolean{
        bool used=false;a->key(event,used);return used;
    }),this);
    g_signal_connect(window,"key-release-event",G_CALLBACK(+[](GtkWidget*,GdkEventKey* event,App* a)->gboolean{
        if ((event->keyval==GDK_KEY_Shift_L || event->keyval==GDK_KEY_Shift_R) && a->mode==Measure::Distance
            && (a->view.hover.part>=0 || a->hoverTimer)) a->queueHover(a->hoverPos,false);
        return FALSE;
    }),this);
    GtkTargetEntry entry{const_cast<char*>("text/uri-list"),0,0};
    gtk_drag_dest_set(window,GtkDestDefaults(GTK_DEST_DEFAULT_MOTION|GTK_DEST_DEFAULT_DROP),&entry,1,GDK_ACTION_COPY);
    g_signal_connect(window,"drag-motion",G_CALLBACK(+[](GtkWidget*,GdkDragContext*,gint,gint,guint,App* a)->gboolean{
        show(a->drop,true);return FALSE;
    }),this);
    g_signal_connect(window,"drag-leave",G_CALLBACK(+[](GtkWidget*,GdkDragContext*,guint,App* a){show(a->drop,false);}),this);
    g_signal_connect(window,"drag-data-received",G_CALLBACK(+[](GtkWidget*,GdkDragContext*,gint,gint,GtkSelectionData* data,guint,guint,App* a){
        show(a->drop,false);
        auto uris=gtk_selection_data_get_uris(data);
        if (!uris) return;
        auto* path=uris[0]?g_filename_from_uri(uris[0],nullptr,nullptr):nullptr;
        if (path) {a->load(path);g_free(path);}
        else a->toast("请拖入本地模型文件");
        g_strfreev(uris);
    }),this);
}

void App::connectCanvas() {
    gtk_widget_add_events(hud,GDK_BUTTON_PRESS_MASK|GDK_BUTTON_RELEASE_MASK|GDK_POINTER_MOTION_MASK|GDK_LEAVE_NOTIFY_MASK|
                           GDK_SCROLL_MASK|GDK_SMOOTH_SCROLL_MASK);
    on(gl,"unrealize",[this]{
        gtk_gl_area_make_current(GTK_GL_AREA(gl));
        if (!gtk_gl_area_get_error(GTK_GL_AREA(gl))) renderer.release();
    });
    on(gl,"realize",[this]{
        if (gtk_gl_area_get_error(GTK_GL_AREA(gl))) {
            g_idle_add(+[](gpointer p)->gboolean{
                auto& a=*static_cast<App*>(p);
                a.message("无法启动三维视口","需要 OpenGL 3.3。请检查显卡驱动，或在终端执行 qinglan3d --software。",true);
                return G_SOURCE_REMOVE;
            },this);
        }
    });
    g_signal_connect(gl,"render",G_CALLBACK(+[](GtkGLArea*,GdkGLContext*,App* a)->gboolean{
        a->render();return TRUE;
    }),this);
    g_signal_connect(gl,"size-allocate",G_CALLBACK(+[](GtkWidget*,GtkAllocation* allocation,App* a){
        a->view.resize(allocation->width,allocation->height);a->redraw();
    }),this);
    g_signal_connect(hud,"draw",G_CALLBACK(+[](GtkWidget*,cairo_t* cr,App* a)->gboolean{
        drawHud(cr,a->view,a->mode,a->units,a->reading);
        if (a->dragging && a->rotating) {
            auto p=a->view.project(a->orbitStart.pivot);
            cairo_new_path(cr);cairo_arc(cr,p.x,p.y,5,0,6.283185307);
            cairo_set_source_rgba(cr,1,1,1,.9);cairo_set_line_width(cr,4);cairo_stroke_preserve(cr);
            cairo_set_source_rgb(cr,.02,.5,.46);cairo_set_line_width(cr,2);cairo_stroke(cr);
        }
        return FALSE;
    }),this);
    g_signal_connect(hud,"button-press-event",G_CALLBACK(+[](GtkWidget* w,GdkEventButton* e,App* a)->gboolean{
        if (!a->doc || e->button>3) return FALSE;
        gtk_widget_grab_focus(w);
        a->dragButton=e->button;a->dragging=false;
        a->rotating=e->button==1 && !(e->state&GDK_SHIFT_MASK);
        a->last=a->down=glm::vec2(e->x,e->y);
        if (e->type==GDK_2BUTTON_PRESS && e->button==1) {
            a->dragButton=0;
            if (!a->view.measure) a->click(a->down,false,true);
        }
        return TRUE;
    }),this);
    g_signal_connect(hud,"leave-notify-event",G_CALLBACK(+[](GtkWidget*,GdkEventCrossing*,App* a)->gboolean{
        if (a->view.hover.part>=0 || a->hoverTimer) a->redraw();
        return FALSE;
    }),this);
    g_signal_connect(hud,"motion-notify-event",G_CALLBACK(+[](GtkWidget*,GdkEventMotion* e,App* a)->gboolean{
        if (!a->doc) return FALSE;
        glm::vec2 p(e->x,e->y);
        if (!a->dragButton) {a->queueHover(p,e->state&GDK_SHIFT_MASK);return FALSE;}
        if (!a->dragging && glm::distance(p,a->down)<3.5f) return TRUE;
        if (!a->dragging && a->rotating) a->orbitStart=a->view.beginOrbit(a->down);
        a->dragging=true;
        auto delta=p-a->last;a->last=p;
        if (a->rotating) {
            a->view.orbit(a->orbitStart,p-a->down);
            if (a->orient!=7) {a->orient=7;title(a->orientation,"自由视角  ▾");}
        } else a->view.pan(delta.x,delta.y);
        a->redraw();return TRUE;
    }),this);
    g_signal_connect(hud,"button-release-event",G_CALLBACK(+[](GtkWidget*,GdkEventButton* e,App* a)->gboolean{
        if (a->dragButton && !a->dragging && a->doc) {
            if (e->button==1) a->click(glm::vec2(e->x,e->y),e->state&GDK_SHIFT_MASK,false);
            if (e->button==2) a->fit();
            if (e->button==3) {
                auto h=a->view.pick(glm::vec2(e->x,e->y),false);
                if (h.part>=0) a->select(h.part);
                if (a->view.hasSelection()) {
                    popup(a->gl,{{"只看此件    I",[a]{a->isolateSelected();}}, {"隐藏    H",[a]{a->hideSelected();}},
                        {"显示全部    A",[a]{a->showAll();}}, {"",{}}, {"剖切    C",[a]{a->setTool(Tool::Section);}},
                        {"分割    P",[a]{a->setTool(Tool::Split);}}, {"导出零件 STL…",[a]{a->exportSelected();}}});
                } else a->showAll();
            }
        }
        if (a->dragging && a->rotating) gtk_widget_queue_draw(a->hud);
        a->dragButton=0;a->dragging=a->rotating=false;return TRUE;
    }),this);
    g_signal_connect(hud,"scroll-event",G_CALLBACK(+[](GtkWidget*,GdkEventScroll* e,App* a)->gboolean{
        double y=0;
        double x=0;
        if (!gdk_event_get_scroll_deltas(reinterpret_cast<GdkEvent*>(e),&x,&y)) {
            if (e->direction==GDK_SCROLL_UP) y=-1;
            else if (e->direction==GDK_SCROLL_DOWN) y=1;
        }
        if (y) a->scroll(float(std::pow(1.17,std::clamp(-y,-8.,8.))),glm::vec2(e->x,e->y));
        return TRUE;
    }),this);
}

bool App::selectingFace() const {
    return mode==Measure::Face || (mode==Measure::EdgeFace && view.points.size()==1);
}

void App::queueHover(glm::vec2 p,bool shift) {
    if (!view.measure || loading) return;
    if (!featureMode(mode) && mode!=Measure::Distance && mode!=Measure::Circle && mode!=Measure::Centers) return;
    // Coalesce motion events. Large models still support click picking without
    // running repeated ray casts or mesh connectivity searches while moving.
    if (doc->triangleCount+doc->lineCount>400000) return;
    hoverPos=p;hoverShift=shift;
    if (hoverTimer) return;
    hoverTimer=g_timeout_add(45,+[](gpointer data)->gboolean{
        auto& a=*static_cast<App*>(data);
        a.hoverTimer=0;
        if (a.dragButton || !a.ready || !a.view.measure || a.loading) return G_SOURCE_REMOVE;
        Hit hit;
        if (a.mode==Measure::Circle || a.mode==Measure::Centers) {
            if (!axisAt(a.view,a.hoverPos)) hit=pickCircle(a.view,a.hoverPos,a.mode==Measure::Circle);
            if (hit.part>=0 || a.view.hover.part>=0) {
                a.view.hover=hit;gtk_widget_queue_draw(a.hud);
            }
            return G_SOURCE_REMOVE;
        }
        if (a.mode==Measure::Distance) {
            if (!axisAt(a.view,a.hoverPos)) hit=a.view.pick(a.hoverPos,a.snap!=a.hoverShift);
            const auto& last=a.view.hover;
            bool changed=last.snapped!=hit.snapped || (hit.snapped && last.point!=hit.point);
            a.view.hover=std::move(hit);
            if (changed) gtk_widget_queue_draw(a.hud);
            return G_SOURCE_REMOVE;
        }
        if (!axisAt(a.view,a.hoverPos)) hit=pickFeature(a.view,a.hoverPos,a.selectingFace());
        for (auto& chosen:a.view.points) if (sameFeature(hit,chosen)) hit={};
        if (!sameFeature(hit,a.view.hover) && (a.view.hover.feature || hit.feature)) {
            a.view.hover=std::move(hit);a.redraw(true);
        }
        return G_SOURCE_REMOVE;
    },this);
}

void App::click(glm::vec2 p,bool shift,bool twice) {
    if (auto dir=axisAt(view,p)) {direction(int(*dir));return;}
    if (view.measure && featureMode(mode)) {
        bool face=selectingFace();
        auto hit=pickFeature(view,p,face);
        if (!hit.feature) {
            toast(face?(view.section>=0?"请点选模型原有表面，剖切填充面不能测面积":"请点选可见的模型表面"):
                "请靠近模型轮廓边，必要时放大或切换到着色带边");
            return;
        }
        if (view.points.size()>=2) view.points.clear();
        if (!view.points.empty() && sameFeature(view.points.front(),hit)) {
            toast(face?"请再选另一个面":"请再选另一条边");return;
        }
        view.points.push_back(std::move(hit));updateMeasure();redraw();return;
    }
    bool circle=view.measure && (mode==Measure::Circle || mode==Measure::Centers);
    auto h=circle?pickCircle(view,p,mode==Measure::Circle):view.pick(p,view.measure && (snap!=shift));
    if (view.measure) {
        if (circle && h.part<0) {
            toast(mode==Measure::Circle?"未识别到圆，请点圆边或孔壁，或用「更多 › 三点定圆」":"请点圆形轮廓线来确定圆心");return;
        }
        if (h.part<0) {toast("请在可见的模型表面选点");return;}
        if (circle && toastTimer) toast({});
        if (view.points.size()>=pointCount(mode)) view.points.clear();
        view.points.push_back(h);updateMeasure();redraw();
    } else {
        select(h.part);
        if (twice) fit(h.part);
    }
}
void App::scroll(float factor,glm::vec2 p) {
    if (!doc) return;
    view.zoom(factor,p);
    if (dragging && rotating) {
        orbitStart={orbitStart.pivot,view.target,view.camera};down=last;
    }
    redraw();
}

void App::key(GdkEventKey* event,bool& used) {
    auto code=gdk_keyval_to_lower(event->keyval);
    bool ctrl=event->state&GDK_CONTROL_MASK;
    bool shift=event->state&GDK_SHIFT_MASK;
    if (event->state&GDK_MOD1_MASK) return;
    used=true;
    if (code==GDK_KEY_Escape && loading) {cancelLoad();return;}
    if (ctrl && code==GDK_KEY_o) {openDialog();return;}
    if (ctrl && code==GDK_KEY_q) {gtk_widget_destroy(window);return;}
    if (code==GDK_KEY_F1) {help();return;}
    if (!doc) {used=false;return;}
    if ((code==GDK_KEY_Shift_L || code==GDK_KEY_Shift_R) && mode==Measure::Distance &&
        (view.hover.part>=0 || hoverTimer)) queueHover(hoverPos,true);
    if (gtk_widget_is_focus(position)) {
        if (code==GDK_KEY_Escape) {updatePlane();gtk_widget_grab_focus(gl);}
        else if (code==GDK_KEY_Return || code==GDK_KEY_KP_Enter) {
            gtk_spin_button_update(GTK_SPIN_BUTTON(position));gtk_widget_grab_focus(gl);
        } else used=false;
        return;
    }
    if (gtk_widget_is_focus(filter)) {
        if (code==GDK_KEY_Escape) {gtk_entry_set_text(GTK_ENTRY(filter),"");gtk_widget_grab_focus(gl);}
        else used=false;
        return;
    }
    if (ctrl) {
        switch (code) {
            case GDK_KEY_r:load(doc->path,true);return;
            case GDK_KEY_z:undo();return;
            case GDK_KEY_s:if (shift) screenshot();else exportSelected();return;
            case GDK_KEY_f:if (!sidebar) check(sideToggle,true);gtk_widget_grab_focus(filter);return;
            default:used=false;return;
        }
    }
    if (code>=GDK_KEY_0 && code<=GDK_KEY_6) {direction(int(code-GDK_KEY_0));return;}
    if (code>=GDK_KEY_KP_0 && code<=GDK_KEY_KP_6) {direction(int(code-GDK_KEY_KP_0));return;}
    switch (code) {
        case GDK_KEY_BackSpace:
            if (!view.points.empty()) {view.points.pop_back();updateMeasure();redraw();}
            break;
        case GDK_KEY_b:case GDK_KEY_r:
            setMeasure(code==GDK_KEY_b?Measure::Centers:Measure::Circle);break;
        case GDK_KEY_e:setMeasure(Measure::Edge);break;
        case GDK_KEY_s:setMeasure(Measure::Face);break;
        case GDK_KEY_Escape:
            if (!view.points.empty()) {view.points.clear();updateMeasure();redraw();}
            else if (tool!=Tool::None) setTool(Tool::None);
            else select(-1);
            break;
        case GDK_KEY_Tab:check(sideToggle,!sidebar);break;
        case GDK_KEY_Home:setTool(Tool::None);showAll();select(-1);direction(0);break;
        case GDK_KEY_f:fit(shift?view.selected:-1);break;
        case GDK_KEY_a:showAll();break;
        case GDK_KEY_h:case GDK_KEY_Delete:hideSelected();break;
        case GDK_KEY_i:isolateSelected();break;
        case GDK_KEY_c:toggle(Tool::Section);break;
        case GDK_KEY_x:toggle(Tool::Explode);break;
        case GDK_KEY_m:
            if (view.measure && mode==Measure::Distance) setTool(Tool::None);
            else setMeasure(Measure::Distance);
            break;
        case GDK_KEY_p:toggle(Tool::Split);break;
        case GDK_KEY_d:check(darkButton,!view.dark);break;
        case GDK_KEY_g:check(gridButton,!view.grid);break;
        case GDK_KEY_w:chooseStyle((int(view.style)+1)%4);break;
        case GDK_KEY_plus:case GDK_KEY_equal:case GDK_KEY_KP_Add:
            scroll(1.22f,{view.width*.5f,view.height*.5f});break;
        case GDK_KEY_minus:case GDK_KEY_KP_Subtract:
            scroll(1/1.22f,{view.width*.5f,view.height*.5f});break;
        default:used=false;
    }
}

void App::render() {
    if (!ready || failed) return;
    try {
        view.resize(gtk_widget_get_allocated_width(gl),gtk_widget_get_allocated_height(gl));
        if (fitNext && doc) { view.fit();fitNext=false;gtk_widget_queue_draw(hud); }
        renderer.render(view,gtk_widget_get_scale_factor(gl));
        if (firstFrame && doc) {
            firstFrame=false;
            if (opt.trace) {
                glFinish();
                auto elapsed=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-opt.start).count();
                std::cerr<<"format="<<doc->scene.format<<" load_ms="<<doc->seconds*1000<<" first_frame_ms="<<elapsed
                         <<" cached="<<int(doc->cached)<<" gpu="<<glGetString(GL_RENDERER)<<'\n';
            }
        }
        if (pendingSave && doc) capture();
    } catch (const std::exception& ex) {
        failed=true;
        std::cerr<<ex.what()<<'\n';
        auto* e=g_error_new_literal(g_quark_from_static_string("qinglan3d-render-error"),1,ex.what());
        gtk_gl_area_set_error(GTK_GL_AREA(gl),e);g_error_free(e);
        if (!opt.snapshot.empty()) message("绘制失败",ex.what(),true);
    }
}

void App::screenshot() {
    if (!doc || failed) return;
    shotPath=saveDialog(utf8(std::filesystem::path(doc->path).stem().string()),"png");
    if (!shotPath.empty()) {pendingSave=true;redraw();}
}

void App::capture() {
    pendingSave=false;
    auto* pixels=renderer.capture();
    if (!pixels) throw std::runtime_error("无法为截图分配内存。");
    int scale=gtk_widget_get_scale_factor(gl);
    auto* surface=gdk_cairo_surface_create_from_pixbuf(pixels,scale,nullptr);
    g_object_unref(pixels);
    auto* cr=cairo_create(surface);
    drawHud(cr,view,mode,units,reading);cairo_destroy(cr);
    auto code=cairo_surface_write_to_png(surface,shotPath.c_str());
    cairo_surface_destroy(surface);
    if (code!=CAIRO_STATUS_SUCCESS) {
        message("截图保存失败",cairo_status_to_string(code),true);return;
    }
    if (opt.snapshot.empty()) toast("已保存视口截图");
    else g_idle_add(+[](gpointer p)->gboolean {gtk_widget_destroy(GTK_WIDGET(p));return G_SOURCE_REMOVE;},window);
}
} // namespace ql
