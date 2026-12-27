#include "app.hpp"
#include "hud.hpp"
#include <algorithm>
#include <array>
#include <iostream>

namespace ql {
using namespace ui;
namespace {
const char* const modeNames[]={"两点 XYZ","选边","选面","直径/半径","边到面","三点角度","三点定圆","点到平面","圆心距"};
const char* const views[]={"等轴测","正视","右视","俯视","后视","左视","仰视","自由视角"};
const char* const styles[]={"着色带边","着色","线框","透视内部"};
const char* const axes[]={"X","Y","Z"};
GtkWidget* layer(GtkWidget* parent,GtkWidget* child,GtkAlign h=GTK_ALIGN_CENTER,GtkAlign v=GTK_ALIGN_CENTER) {
    gtk_widget_set_halign(child,h);gtk_widget_set_valign(child,v);
    gtk_overlay_add_overlay(GTK_OVERLAY(parent),child);return child;
}
}

#ifdef __APPLE__
void App::openFile(std::string path) {
    if (path.empty() || !opt.snapshot.empty()) return;
    if (opt.trace) std::cerr<<"open_document="<<(ready?"running":"launch")<<'\n';
    if (!ready) {opt.path=std::move(path);return;}
    gtk_window_present(GTK_WINDOW(window));
    load(std::move(path));
}
#endif

int App::run() {
    prefs(false);
    build();
    gtk_widget_show_all(gtk_bin_get_child(GTK_BIN(window)));
    ready = true;
    sync();
    gtk_widget_show(window);
    gtk_widget_grab_focus(gl);
    if (!opt.path.empty()) load(opt.path,opt.refresh);
    gtk_main();
    for (auto* surface:{eyeOn,eyeOff,folder,cube}) if (surface) cairo_surface_destroy(surface);
    return status;
}

void App::build() {
    auto* css=gtk_css_provider_new();
    GError* error=nullptr;
    if (!gtk_css_provider_load_from_path(css,asset("theme.css").c_str(),&error)) {
        std::cerr<<"无法加载样式  "<<error->message<<'\n';g_clear_error(&error);
    }
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(),GTK_STYLE_PROVIDER(css),GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);
    window=gtk_window_new(GTK_WINDOW_TOPLEVEL);style(window,"ql");
    gtk_window_set_title(GTK_WINDOW(window),"轻览 3D");
    if (auto* image=logo(asset("qinglan3d.svg"),128)) {
        gtk_window_set_icon(GTK_WINDOW(window),image);
        g_object_unref(image);
    }
    auto display=gtk_widget_get_display(window);
    auto monitor=gdk_display_get_primary_monitor(display);
    if (!monitor) monitor=gdk_display_get_monitor(display,0);
    GdkRectangle area{0,0,1440,900};
    if (monitor) gdk_monitor_get_workarea(monitor,&area);
    gtk_window_set_default_size(GTK_WINDOW(window),std::min(1320,int(area.width*.90)),std::min(850,int(area.height*.88)));
    gtk_window_set_position(GTK_WINDOW(window),GTK_WIN_POS_CENTER);
    gtk_widget_set_size_request(window,std::min(830,int(area.width*.95)),std::min(530,int(area.height*.90)));
    auto* root=box(true);gtk_container_add(GTK_CONTAINER(window),root);
    buildHeader(root);
    buildRibbon(root);
    notice=add(root,box(false,8,"notice"));
    noticeText=add(notice,label("",nullptr,true),true);
    add(notice,button("close","","关闭提示",[this]{show(notice,false);},false,"sm"));
    auto* body=add(root,box(),true);
    buildSidebar(body);
    buildViewport(body);
    auto* footer=add(root,box(false,14,"footer"));
    timing=add(footer,label("","ok"));
    footerInfo=add(footer,label("",nullptr,true),true);
    footerHint=add(footer,label("左键旋转    中键平移    滚轮缩放    双击聚焦"));
    connectWindow();
    connectCanvas();
}

void App::buildHeader(Widget root) {
    auto* bar=add(root,box(false,4,"top"));
    add(bar,picture(asset("qinglan3d.svg"),35));
    auto* name=add(bar,label("轻览 3D","brand"));gtk_widget_set_margin_start(name,4);
    add(bar,button("open","打开","打开模型  "+shortcut("O"),[this]{openDialog();},false,"solid"));
    openRecent=add(bar,button("time","","最近打开",[this]{recentMenu();}));
    divider(bar);
    sideToggle=add(bar,button("tree","","模型结构  Tab",[this]{
        if (!updating) {sidebar=active(sideToggle);fitNext=true;sync();}
    },true));
    const std::array<const char*,4> icons{"ruler","cut","explode","split"};
    const std::array<const char*,4> names{"测量","剖切","爆炸","分割"};
    const std::array<const char*,4> hints{"测量三轴间距、边长、面积、角度或孔径  M","打开或关闭剖切  C","展开或收拢装配  X","沿平面或按连通体拆分零件  P"};
    for (int i=0;i<4;++i) {
        tools[i]=add(bar,button(icons[i],names[i],hints[i],[this,i]{
            if (!updating) toggle(Tool(i+1));
        },true));
    }
    space(bar);
    shot=add(bar,button("capture","截图","保存带标注的视口截图  "+shortcut("Shift+S"),[this]{screenshot();}));
    divider(bar);
    menu=add(bar,button("menu","","打开菜单和快捷键说明",[this]{mainMenu();}));
}

void App::buildRibbon(Widget root) {
    ribbon=add(root,box(false,6,"ribbon"));
    for (auto& p:pages) p=add(ribbon,box(false,6),true);
    add(ribbon,button("close","","关闭工具  Esc",[this]{setTool(Tool::None);},false,"sm"));
    auto* p=pages[0];
    const char* hints[]={"两点沿模型 X、Y、Z 轴的间距  M","选一条边看长度，选两条边看最短间距  E","选一个面看面积，选两个面看最短间距  S","点圆边、圆弧、孔壁或圆柱面，同时看直径和半径  R"};
    for (size_t i=0;i<std::size(modes);++i) {
        modes[i]=add(p,button("",modeNames[i],hints[i],[this,i]{
            if (updating) return;
            if (mode!=Measure(i)) setMeasure(Measure(i));
            else check(modes[i],true);
        },true,"sm"));
    }
    modeButton=add(p,button("","更多  ▾","边到面、三点角度、三点定圆、点到平面和圆心距",[this]{
        Items items;
        for (size_t i=std::size(modes);i<std::size(modeNames);++i)
            items.push_back({modeNames[i],[this,i]{setMeasure(Measure(i));}});
        popup(modeButton,items);
    },false,"outline"));
    snapButton=add(p,button("snap","吸附","吸附最近的三角面顶点，按住 Shift 临时反转",[this]{snap=active(snapButton);},true,"sm"));
    check(snapButton,snap);
    divider(p);
    auto* values=add(p,box(true,1),true);
    result=add(values,label("","result",true));details=add(values,label("","subtle",true));
    copy=add(p,button("copy","","复制测量结果",[this]{
        if (!reading.valid) return;
        auto data=reading.text+(reading.details.empty()?"":"  "+reading.details)+reading.sizes;
        gtk_clipboard_set_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD),data.c_str(),-1);toast("已复制测量值");
    },false,"sm"));
    add(p,button("reset","重选","清空测量选择  Esc",[this]{view.points.clear();updateMeasure();redraw();},false,"sm"));

    p=pages[1];
    add(p,label("剖切","strong"));
    for (int i=0;i<3;++i) planeButtons[i]=add(p,button("",axes[i],std::string("垂直于 ")+axes[i]+" 轴",[this,i]{
        if (updating) return;
        axis=i;updatePlane();updateTools();
    },true,"sm"));
    sectionSlider=add(p,slider(50,[this]{if (!updating) updatePlane();}),true);
    position=add(p,gtk_spin_button_new_with_range(-1,1,.1));
    gtk_spin_button_set_digits(GTK_SPIN_BUTTON(position),3);
    gtk_spin_button_set_numeric(GTK_SPIN_BUTTON(position),TRUE);
    gtk_spin_button_set_update_policy(GTK_SPIN_BUTTON(position),GTK_UPDATE_IF_VALID);
    gtk_entry_set_width_chars(GTK_ENTRY(position),8);
    tip(position,"沿所选轴的模型坐标，输入数值后按回车");
    on(position,"value-changed",[this]{
        if (!doc || updating) return;
        auto span=doc->bounds.size()[axis];
        if (span<=0) return;
        double p=gtk_spin_button_get_value(GTK_SPIN_BUTTON(position))/units.factor;
        gtk_range_set_value(GTK_RANGE(sectionSlider),100*(p-doc->bounds.low[axis])/span);
    });
    sliceLabel=add(p,label("","subtle"));
    add(p,button("fit","居中","移到选中件中心，未选中时移到整体中心",[this]{centerPlane();},false,"sm"));
    reverse=add(p,button("reverse","反向","切换保留的一侧",[this]{if (!updating) updatePlane();},true,"sm"));
    fill=add(p,button("","填充","显示闭合实体的剖面斜线，开放曲面可关闭此选项",[this]{
        if (!updating) {view.fill=active(fill);redraw();}
    },true,"sm"));
    add(p,button("split","沿面分割","将选中零件切成两个可独立查看的网格",[this]{doSplit(true);},false,"outline"));

    p=pages[2];
    add(p,label("爆炸距离","strong"));
    explodeSlider=add(p,slider(54,[this]{
        if (updating || !doc) return;
        double value=gtk_range_get_value(GTK_RANGE(explodeSlider));
        view.exploded=float(value*.022);
        text(explodeLabel,number(value,1)+" %");fit();
    }),true);
    explodeLabel=add(p,label("54 %","result"));
    add(p,button("reset","收拢","恢复原始装配位置",[this]{setTool(Tool::None);},false,"outline"));

    p=pages[3];
    add(p,button("cut","调整剖面","设置当前剖切平面",[this]{setTool(Tool::Section);},false,"sm"));
    splitByPlane=add(p,button("split","沿面分割","按当前剖面切开并封口",[this]{doSplit(true);},false,"outline"));
    splitBodies=add(p,button("assembly","按连通体拆分","分离未通过边相连接的网格",[this]{doSplit(false);},false,"outline"));
    divider(p);
    exportPart=add(p,button("save","导出零件 STL","仅导出选中件的网格，保留装配原位置",[this]{exportSelected();},false,"sm"));
    undoButton=add(p,button("undo","撤销","撤销最近一次分割  "+shortcut("Z"),[this]{undo();},false,"sm"));
    space(p);
}

void App::buildViewport(Widget body) {
    overlay=add(body,gtk_overlay_new(),true);
#ifdef __APPLE__
    gl=gtk_drawing_area_new();
    gtk_widget_set_has_window(gl,FALSE);
#else
    gl=gtk_gl_area_new();
    gtk_gl_area_set_use_es(GTK_GL_AREA(gl),FALSE);
    gtk_gl_area_set_required_version(GTK_GL_AREA(gl),Renderer::requiredGL/10,Renderer::requiredGL%10);
#ifdef _WIN32
    // Ask GTK for RGBA8 to match the multisample resolve target on strict drivers.
    gtk_gl_area_set_has_alpha(GTK_GL_AREA(gl),TRUE);
#endif
    gtk_gl_area_set_auto_render(GTK_GL_AREA(gl),FALSE);
#endif
    gtk_widget_set_can_focus(gl,TRUE);
    gtk_container_add(GTK_CONTAINER(overlay),gl);
    hud=layer(overlay,gtk_drawing_area_new(),GTK_ALIGN_FILL,GTK_ALIGN_FILL);
    // Keep HUD events in logical coordinates. Only the framebuffer uses device pixels.
    gtk_widget_set_can_focus(hud,TRUE);
    floating=layer(overlay,box(false,1,"floating"),GTK_ALIGN_CENTER,GTK_ALIGN_END);
    gtk_widget_set_margin_bottom(floating,20);
    add(floating,button("fit","","适合窗口  F",[this]{fit();}));
    orientation=add(floating,button("cube","等轴测  ▾","标准视图  0–6",[this]{
        Items items;
        for (int i=0;i<7;++i) items.push_back({std::string(views[i])+"       "+std::to_string(i),[this,i]{direction(i);}});
        popup(orientation,items,true);
    }));
    divider(floating);
    styleButton=add(floating,button("assembly","着色带边  ▾","显示样式  W",[this]{
        Items items;
        for (int i=0;i<4;++i) items.push_back({styles[i],[this,i]{chooseStyle(i);}});
        popup(styleButton,items,true);
    }));
    divider(floating);
    gridButton=add(floating,button("grid","","底面网格  G",[this]{if (!updating) { view.grid=active(gridButton);redraw(); }},true));
    darkButton=add(floating,button("dark","","深色视口  D",[this]{if (!updating) { view.dark=active(darkButton);redraw(); }},true));

    welcome=layer(overlay,box(true),GTK_ALIGN_FILL,GTK_ALIGN_FILL);style(welcome,"welcome");
    space(welcome);
    auto* intro=add(welcome,box(true,13));gtk_widget_set_halign(intro,GTK_ALIGN_CENTER);
    add(intro,picture(asset("qinglan3d.svg"),90));
    auto* heading=add(intro,label("拖入三维模型","title"));
    gtk_widget_set_halign(heading,GTK_ALIGN_CENTER);gtk_widget_set_margin_top(heading,8);
    auto* hint=add(intro,label("STEP  ·  STL  ·  SOLIDWORKS 零件与装配  ·  IGES  ·  3MF  ·  OBJ  ·  GLB","hint"));
    gtk_widget_set_halign(hint,GTK_ALIGN_CENTER);
    auto* buttons=add(intro,box(false,12));gtk_widget_set_halign(buttons,GTK_ALIGN_CENTER);gtk_widget_set_margin_top(buttons,14);
    add(buttons,button("open","打开模型",shortcut("O"),[this]{openDialog();},false,"solid"));
    add(buttons,button("cube","查看示例装配","打开 QL-32 轴承座",[this]{sample();},false,"outline"));
    space(welcome);

    toastBox=layer(overlay,box(false,0,"toast"),GTK_ALIGN_CENTER,GTK_ALIGN_START);
    gtk_widget_set_margin_top(toastBox,18);toastText=add(toastBox,label(""));
    busy=layer(overlay,box(false,12,"glass"));
    spinner=add(busy,gtk_spinner_new());gtk_widget_set_size_request(spinner,22,22);
    busyText=add(busy,label("正在读取模型…","strong"));
    gtk_label_set_ellipsize(GTK_LABEL(busyText),PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars(GTK_LABEL(busyText),30);
    add(busy,button("close","取消","取消  Esc",[this]{cancelLoad();},false,"sm"));
    drop=layer(overlay,box(true,0,"dropzone"),GTK_ALIGN_FILL,GTK_ALIGN_FILL);
    g_object_set(drop,"margin",20,nullptr);
    auto* target=add(drop,label("松开以打开模型"),true);gtk_widget_set_halign(target,GTK_ALIGN_CENTER);
    gtk_overlay_set_overlay_pass_through(GTK_OVERLAY(overlay),drop,TRUE);
}

void App::sync() {
    if (!ready) return;
    updating=true;
    bool open=bool(doc);
    show(side,open && sidebar);show(floating,open);
    show(welcome,!open);show(busy,loading!=nullptr);show(drop,false);
    show(toastBox,toastTimer!=0);show(notice,open && !doc->scene.note.empty());
    show(footerHint,open);
    gtk_widget_set_sensitive(shot,open);
    gtk_widget_set_sensitive(sideToggle,open);check(sideToggle,sidebar && open);
    check(gridButton,view.grid);check(darkButton,view.dark);
    if (!open) {
        text(footerInfo,"模型仅在本机读取，按 F1 查看快捷键");text(timing,"离线可用");
    }
    updating=false;
    updateTools();
}

void App::updateTools() {
    if (!ready) return;
    updating=true;
    show(ribbon,tool!=Tool::None);
    for (int i=0;i<4;++i) {
        bool enabled=doc && (i!=2 || doc->scene.parts.size()>1);
        gtk_widget_set_sensitive(tools[i],enabled);
        bool visible=tool==Tool(i+1);
        show(pages[i],visible);check(tools[i],i==1?sectionOn:visible);
    }
    check(reverse,view.reverse);check(fill,view.fill);
    for (int i=0;i<3;++i) check(planeButtons[i],axis==i);
    gtk_widget_set_sensitive(undoButton,!history.empty());
    gtk_widget_set_sensitive(splitByPlane,sectionOn);
    gtk_widget_set_sensitive(hide,view.hasSelection());gtk_widget_set_sensitive(isolate,view.hasSelection());
    gtk_widget_set_sensitive(reveal,std::find(view.hidden.begin(),view.hidden.end(),true)!=view.hidden.end());
    title(styleButton,std::string(styles[int(view.style)])+"  ▾");
    title(orientation,std::string(views[orient])+"  ▾");
    updating=false;
}

void App::toggle(Tool next) {
    if (!doc || (next==Tool::Explode && doc->scene.parts.size()<2)) return;
    if (next==Tool::Measure && tool!=Tool::Measure) mode=Measure::Distance;
    setTool(tool==next?Tool::None:next);
}

void App::setMeasure(Measure next) {
    mode=next;
    if (tool!=Tool::Measure) {setTool(Tool::Measure);return;}
    view.points.clear();updateMeasure();redraw();
}

void App::setTool(Tool next) {
    if (!doc) return;
    bool wasExploded=explodeOn;
    explodeOn=next==Tool::Explode;
    bool newlyCut=!sectionOn && (next==Tool::Section || next==Tool::Split);
    if (next==Tool::Section) sectionOn=true;
    if (next==Tool::None || explodeOn) sectionOn=false;
    if (next==Tool::Split && !sectionOn) sectionOn=true;
    view.measure=next==Tool::Measure;
    view.points.clear();
    view.exploded=explodeOn?float(gtk_range_get_value(GTK_RANGE(explodeSlider))*.022):0;
    tool=next;
    if (newlyCut && view.hasSelection()) centerPlane();
    updatePlane();updateTools();updateMeasure();
    if (wasExploded || explodeOn) {fitNext=true;fit();}
    if (tool==Tool::Split && !view.hasSelection() && doc->scene.parts.size()==1) select(0);
    if (tool==Tool::Split && !view.hasSelection()) toast("先在模型或结构树中选择一个零件");
    if (tool==Tool::Measure && doc->scene.unit.empty() && units.label.empty()) toast("文件未注明长度单位，结果使用模型原始数值");
    if (tool!=Tool::Measure) text(footerHint,"左键旋转    中键平移    滚轮缩放    双击聚焦");
    gtk_widget_grab_focus(gl);redraw();
}

void App::updatePlane() {
    if (!doc) return;
    view.section=sectionOn?axis:-1;
    view.slice=float(gtk_range_get_value(GTK_RANGE(sectionSlider))*.01);
    view.reverse=active(reverse);
    if (sectionOn) {
        double lo=doc->bounds.low[axis]*units.factor,hi=doc->bounds.high[axis]*units.factor;
        auto* spin=GTK_SPIN_BUTTON(position);
        updating=true;
        gtk_spin_button_set_range(spin,lo,hi);
        double step=std::clamp((hi-lo)/500,0.001,1.);
        gtk_spin_button_set_increments(spin,step,step*10);
        gtk_spin_button_set_value(spin,lo+(hi-lo)*view.slice);
        gtk_widget_set_sensitive(position,hi>lo);
        text(sliceLabel,units.label);
        updating=false;
    }
    if (tool==Tool::Section) view.points.clear();
    redraw();
}

void App::centerPlane() {
    if (!doc) return;
    float t=.5f;
    if (view.hasSelection() && doc->bounds.size()[axis]>0)
        t=(doc->boxes[view.selected].center()[axis]-doc->bounds.low[axis])/doc->bounds.size()[axis];
    gtk_range_set_value(GTK_RANGE(sectionSlider),100.*t);
}

void App::updateMeasure() {
    // Keep the closest-point search out of the render loop during orbit and zoom.
    reading=measure(view.points,mode,units);
    updating=true;
    for (size_t i=0;i<std::size(modes);++i) check(modes[i],size_t(mode)==i);
    updating=false;
    title(modeButton,std::string(size_t(mode)<std::size(modes)?"更多":modeNames[int(mode)])+"  ▾");
    bool circle=mode==Measure::Circle || mode==Measure::Centers;
    show(snapButton,!circle && !featureMode(mode));
    if (tool==Tool::Measure) {
        if (featureMode(mode)) text(footerHint,sectionOn?"测量整条边或整个面，包含剖切隐藏的部分":"间距取网格最近点    Backspace 撤回    Esc 重选");
        else text(footerHint,circle?"Ø 直径    R 半径    更多 › 三点定圆":"按住 Shift 反转吸附    测量值基于预览网格");
    }
    auto note=reading.hint.empty()?reading.details:reading.hint;
    if (note.empty()) note=mode==Measure::Distance?"分别显示 X、Y、Z 三轴间距":"基于预览网格，结果为近似值";
    // Keep the two selected sizes on the first row and XYZ on the second.
    // Pango ranges are byte offsets in the original UTF-8 label.
    const auto primary=reading.text+reading.sizes;
    text(result,primary);tip(result,primary);
    auto* attrs=pango_attr_list_new();
    auto colorRange=[&](size_t at,size_t end,unsigned color) {
        if (at==std::string::npos) return;
        auto* attr=pango_attr_foreground_new((color>>16)*257,((color>>8)&255)*257,(color&255)*257);
        attr->start_index=at;attr->end_index=end;
        pango_attr_list_insert(attrs,attr);
    };
    if (mode==Measure::Distance && reading.valid) {
        const unsigned rgb[]={0xc53850,0x087957,0x2c66c5};
        for (int i=0;i<3;++i) {
            auto at=primary.find(std::string("Δ")+axes[i]);
            colorRange(at,at+3,rgb[i]);
        }
    } else if (!reading.sizes.empty()) {
        auto* scale=pango_attr_scale_new(.90);
        scale->start_index=reading.text.size();
        pango_attr_list_insert(attrs,scale);
        auto second=primary.find("②");
        colorRange(primary.find("①"),second,0x00776b);
        colorRange(second,primary.size(),0xad4d0a);
    }
    gtk_label_set_attributes(GTK_LABEL(result),attrs);pango_attr_list_unref(attrs);
    text(details,note);tip(details,note);gtk_widget_set_sensitive(copy,reading.valid);
}
void App::fit(int only) { view.fit(only);redraw(); }
void App::direction(int target) {
    orient=target;view.orient(Direction(target));updateTools();redraw();
}
void App::chooseStyle(int value) {view.style=Style(value);updateTools();redraw();}
void App::redraw(bool keepHover) {
    if (!keepHover) {
        if (hoverTimer) {g_source_remove(hoverTimer);hoverTimer=0;}
        view.hover={};
    }
    if (!ready) return;
#ifdef __APPLE__
    queueQuartz();
#else
    gtk_gl_area_queue_render(GTK_GL_AREA(gl));
#endif
    gtk_widget_queue_draw(hud);
}
} // namespace ql
