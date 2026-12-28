#include "ui.hpp"
#include <librsvg/rsvg.h>
#include <map>

namespace ql::ui {
void style(GtkWidget* w,const char* name) {
    if (name) gtk_style_context_add_class(gtk_widget_get_style_context(w),name);
}
void on(GtkWidget* w,const char* signal,Callback fn) {
    g_signal_connect_data(w,signal,G_CALLBACK(+[](GtkWidget*, gpointer p) {
        auto action = *static_cast<Callback*>(p);
        action();
    }),new Callback(std::move(fn)),+[](gpointer p,GClosure*){delete static_cast<Callback*>(p);},GConnectFlags(0));
}
void onScale(GtkWidget* w,std::function<void(int)> fn) {
    using Draw = std::function<void(int)>;
    fn(gtk_widget_get_scale_factor(w));
    g_signal_connect_data(w,"notify::scale-factor",G_CALLBACK(+[](GtkWidget* widget,GParamSpec*,gpointer p){
        (*static_cast<Draw*>(p))(gtk_widget_get_scale_factor(widget));
    }),new Draw(std::move(fn)),+[](gpointer p,GClosure*){delete static_cast<Draw*>(p);},GConnectFlags(0));
}
GtkWidget* box(bool vertical,int spacing,const char* css) {
    auto* w=gtk_box_new(vertical?GTK_ORIENTATION_VERTICAL:GTK_ORIENTATION_HORIZONTAL,spacing);
    style(w,css);return w;
}
GtkWidget* add(GtkWidget* parent,GtkWidget* w,bool expand) {
    gtk_box_pack_start(GTK_BOX(parent),w,expand,TRUE,0);return w;
}
GtkWidget* space(GtkWidget* parent) { return add(parent,box(),true); }
void tip(GtkWidget* w,const std::string& text) { gtk_widget_set_tooltip_text(w,text.empty()?nullptr:text.c_str()); }
GtkWidget* label(const std::string& text,const char* css,bool truncate) {
    auto* w=gtk_label_new(text.c_str());
    gtk_label_set_xalign(GTK_LABEL(w),0);
    if (truncate) {
        gtk_label_set_ellipsize(GTK_LABEL(w),PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(w),1);
    }
    style(w,css);return w;
}
void text(GtkWidget* w,const std::string& s) { gtk_label_set_text(GTK_LABEL(w),s.c_str()); }
void title(GtkWidget* w,const std::string& s) {
    auto* l=GTK_WIDGET(g_object_get_data(G_OBJECT(w),"title")); if (l) text(l,s);
}
GtkWidget* divider(GtkWidget* parent) {
    auto* w=gtk_separator_new(GTK_ORIENTATION_VERTICAL);style(w,"sep");return add(parent,w);
}

// Render the application's own artwork directly. On newer GTK stacks a
// generic image stream can otherwise start an external decoder for each icon.
static cairo_surface_t* rasterize(RsvgHandle* handle,int size,int scale) {
    if (!handle) return nullptr;
    auto* surface=cairo_image_surface_create(CAIRO_FORMAT_ARGB32,size*scale,size*scale);
    cairo_surface_set_device_scale(surface,scale,scale);
    auto* cr=cairo_create(surface);
    const RsvgRectangle viewport{0,0,double(size),double(size)};
    bool ok=rsvg_handle_render_document(handle,cr,&viewport,nullptr);
    cairo_destroy(cr);
    g_object_unref(handle);
    if (!ok) {cairo_surface_destroy(surface);return nullptr;}
    return surface;
}

cairo_surface_t* icon(const std::string& key,int size,const std::string& color,int scale) {
    static const std::map<std::string,std::string> shapes{
        {"open","M3 18V5a1 1 0 0 1 1-1h6l2 3h7a1 1 0 0 1 1 1v2 M2.8 19l2.5-8H22l-2.5 8a1 1 0 0 1-1 1H4Z"},
        {"time","M3 11a9 9 0 1 1 2 7 M2 5v6h6 M12 7v5l4 2"},
        {"cube","M12 2 21 7v10l-9 5-9-5V7Z M3 7l9 5 9-5 M12 12v10"},
        {"shaded","M12 2 21 7v10l-9 5-9-5V7Z M3 7l9 5 9-5 M12 12v10"},
        {"assembly","M12 2 22 7 12 12 2 7Z M2 12l10 5 10-5 M2 17l10 5 10-5"},
        {"tree","M3 4h18v16H3Z M10 4v16 M6 8h1 M6 12h1 M6 16h1"},
        {"ruler","M3 15 15 3l6 6L9 21Z M6 12l2 2 M9 9l3 3 M12 6l2 2"},
        {"cut","M5 10V5l7-3 7 3v5 M5 15v4l7 3 7-3v-4 M12 17v5 M2 12l10-4 10 4-10 4Z"},
        {"explode","M8 10l4-2 4 2v5l-4 2-4-2Z M3 8V3h5 M3 3l4 4 M16 3h5v5 M21 3l-4 4 M3 16v5h5 M3 21l4-4 M16 21h5v-5 M21 21l-4-4"},
        {"split","M12 2v3 M12 8v3 M12 14v3 M12 20v2 M9 8H3v9h6 M15 8h6v9h-6 M6 12H1m2-2-2 2 2 2 M18 12h5m-2-2 2 2-2 2"},
        {"capture","M3 7h5l2-3h4l2 3h5a1 1 0 0 1 1 1v11a1 1 0 0 1-1 1H3a1 1 0 0 1-1-1V8a1 1 0 0 1 1-1 M16 13a4 4 0 1 1-8 0 4 4 0 1 1 8 0"},
        {"help","M2 5h20v14H2Z M5 9h1m3 0h1m3 0h1m3 0h1 M5 12h1m3 0h1m3 0h1m3 0h1 M8 15h8"},
        {"expand","M6 8l6-5 6 5 M6 16l6 5 6-5"},
        {"focus","M18 10a8 8 0 1 1-16 0 8 8 0 1 1 16 0 M16 16l6 6 M6 10h8 M10 6v8"},
        {"eye","M2 12C7 3 17 3 22 12 17 21 7 21 2 12Z M15 12a3 3 0 1 1-6 0 3 3 0 1 1 6 0"},
        {"hidden","M3 3l18 18 M10 6Q17 4 22 12l-3 4 M5 8l-3 4Q7 21 16 18"},
        {"isolate","M3 9V3h6 M15 3h6v6 M21 15v6h-6 M9 21H3v-6 M8 8h8v8H8Z"},
        {"fit","M3 9V3h6 M15 3h6v6 M21 15v6h-6 M9 21H3v-6 M3 3l6 6 M21 3l-6 6 M3 21l6-6 M21 21l-6-6"},
        {"grid","M3 3h18v18H3Z M3 9h18 M3 15h18 M9 3v18 M15 3v18"},
        {"dark","M20 15A9 9 0 0 1 9 3a9.2 9.2 0 1 0 11 12Z"},
        {"down","M6 9l6 6 6-6"},
        {"close","M6 6l12 12 M18 6 6 18"},
        {"undo","M8 4 3 9l5 5 M4 9h10a6 6 0 1 1 0 12h-3"},
        {"save","M12 3v12 M7 10l5 5 5-5 M4 16v5h16v-5"},
        {"reverse","M3 8h17l-5-5 M21 16H4l5 5"},
        {"snap","M3 4v10a9 9 0 0 0 18 0V4h-5v10a4 4 0 0 1-8 0V4Z M3 9h5 M16 9h5"},
        {"file","M5 2h9l5 5v15H5Z M14 2v6h5 M9 13l3-2 3 2v3l-3 2-3-2Z"},
        {"reset","M4 5v6h6 M4 11a8 8 0 1 1 2 7"},
        {"copy","M8 8h13v13H8Z M4 15H3V3h12v2"}
    };
    auto found=shapes.find(key);
    if (found==shapes.end()) return nullptr;
    // Use the same outlines at all pixel densities. Filled facets separate
    // assemblies from leaf parts and make the main tools distinct at a glance.
    static const std::map<std::string,std::string> facets{
        {"open","<path fill='#ffe1a0' d='M3 19V4h7l2 3h8v5Z'/><path fill='#ffbe56' d='M3 20l2-9h17l-3 9Z'/>"},
        {"time","<circle fill='#deedfc' cx='12' cy='12' r='8.6'/>"},
        {"cube","<path fill='#dfedfb' d='M12 2 21 7 12 12 3 7Z'/><path fill='#afcff1' d='M3 7l9 5v10l-9-5Z'/><path fill='#77a6d4' d='M21 7v10l-9 5V12Z'/>"},
        {"shaded","<path fill='#86e0db' d='M12 2 21 7 12 12 3 7Z'/><path fill='#32b3b0' d='M3 7l9 5v10l-9-5Z'/><path fill='#157980' d='M21 7v10l-9 5V12Z'/>"},
        {"assembly","<path fill='#ffcb67' d='M2 7l10-5 10 5v10l-10 5-10-5Z'/><path fill='#fff0bc' d='M2 7l10-5 10 5-10 5Z'/>"},
        {"tree","<path fill='#95c4ed' d='M3 4h7v16H3Z'/><path stroke='#6699bf' d='M12 8h6m-6 4h4m-4 4h7'/>"},
        {"fit","<rect x='6.5' y='6.5' width='11' height='11' fill='#a5d3ef'/>"},
        {"reset","<path fill='#cae7ff' d='M9 11l4-2 4 2v5l-4 2-4-2Z'/><path fill='#528ebd' d='M13 13l4-2v5l-4 2Z'/>"},
        {"ruler","<path fill='#ffca6f' d='M3 15 15 3l6 6L9 21Z'/>"},
        {"cut","<path fill='#acd1ef' d='M5 5l7-3 7 3v14l-7 3-7-3Z'/><path fill='#5492c2' d='M12 8l7-3v14l-7 3Z'/><path fill='#ffaa58' d='M2 12l10-4 10 4-10 4Z'/>"},
        {"explode","<path fill='#ffb752' d='M8 10l4-2 4 2v5l-4 2-4-2Z'/>"},
        {"split","<path fill='#8ebee7' d='M3 8h6v9H3Z'/><path fill='#7cd1c3' d='M15 8h6v9h-6Z'/>"},
        {"capture","<path fill='#b0d4f4' d='M2 7h6l2-3h4l2 3h6v13H2Z'/><circle fill='white' cx='12' cy='13' r='4'/>"},
        {"dark","<path fill='#8fa7c9' d='M20 15A9 9 0 0 1 9 3a9.2 9.2 0 1 0 11 12Z'/>"},
        {"grid","<path fill='#e5f4ff' d='M3 3h18v18H3Z'/>"},
        {"save","<path fill='#82cfbd' d='M4 16h16v5H4Z'/>"}
    };
    const bool large=size>=22;
    const auto facet=facets.find(key);
    const bool filled=facet!=facets.end() && (large || key=="cube" || key=="assembly");
    std::string xml="<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 24 24' width='"+std::to_string(size)+
        "' height='"+std::to_string(size)+"'>"+(filled?facet->second:"")+"<path d='"+found->second+"' fill='none' stroke='"+color+
        "' stroke-width='"+(large?"1.45":"1.8")+"' stroke-linecap='round' stroke-linejoin='round'/></svg>";
    auto* data=reinterpret_cast<const guint8*>(xml.data());
    return rasterize(rsvg_handle_new_from_data(data,xml.size(),nullptr),size,scale);
}
GdkPixbuf* logo(const std::string& file,int size) {
    auto* surface=rasterize(rsvg_handle_new_from_file(file.c_str(),nullptr),size,1);
    if (!surface) return nullptr;
    auto* image=gdk_pixbuf_get_from_surface(surface,0,0,size,size);
    cairo_surface_destroy(surface);return image;
}
static GtkWidget* scaledImage(std::function<cairo_surface_t*(int)> draw) {
    auto* image=gtk_image_new();
    onScale(image,[image,draw=std::move(draw)](int scale){
        auto* surface=draw(scale);
        gtk_image_set_from_surface(GTK_IMAGE(image),surface);
        if (surface) cairo_surface_destroy(surface);
    });
    return image;
}
GtkWidget* picture(const std::string& file,int size) {
    return scaledImage([file,size](int scale){return rasterize(rsvg_handle_new_from_file(file.c_str(),nullptr),size,scale);});
}
GtkWidget* button(const std::string& shape,const std::string& name,const std::string& tooltip,
                  Callback action,bool toggle,const char* css) {
    auto* w=toggle?gtk_toggle_button_new():gtk_button_new();
    gtk_widget_set_focus_on_click(w,FALSE);
    const std::string kind=css?css:"";
    const bool command=kind=="command";
    auto* inner=box(command,command?3:kind=="sm"?4:6);
    gtk_widget_set_halign(inner,GTK_ALIGN_CENTER);
    gtk_widget_set_valign(inner,GTK_ALIGN_CENTER);
    gtk_container_add(GTK_CONTAINER(w),inner);
    if (!shape.empty()) {
        int size=command?24:kind=="sm"?16:18;
        const char* color=kind=="solid"?"#ffffff":kind=="help"?"#c5d5e5":
            command && (shape=="open" || shape=="ruler")?"#905618":command?"#254e72":"#355269";
        add(inner,scaledImage([shape,size,color](int scale){return icon(shape,size,color,scale);}));
    }
    if (!name.empty()) {
        auto* title=add(inner,label(name));
        if (command) {
            gtk_label_set_xalign(GTK_LABEL(title),.5);
            if (shape=="cube" || shape=="shaded") gtk_widget_set_size_request(title,72,-1);
        }
        g_object_set_data(G_OBJECT(w),"title",title);
    }
    style(w,css);tip(w,tooltip);
    if (action) on(w,toggle?"toggled":"clicked",std::move(action));
    return w;
}
GtkWidget* menuItems(const Items& items) {
    auto* menu=gtk_menu_new();
    for (auto& [name,call]:items) {
        auto* item=name.empty()?gtk_separator_menu_item_new():gtk_menu_item_new_with_label(name.c_str());
        if (call) on(item,"activate",call);else gtk_widget_set_sensitive(item,FALSE);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu),item);
    }
    return menu;
}
void popup(GtkWidget* anchor,const Items& items,bool above) {
    auto* menu=menuItems(items);
    gtk_menu_attach_to_widget(GTK_MENU(menu),anchor,nullptr);
    on(menu,"selection-done",[menu]{gtk_widget_destroy(menu);});
    gtk_widget_show_all(menu);
    if (GTK_IS_GL_AREA(anchor) || GTK_IS_DRAWING_AREA(anchor) || GTK_IS_TREE_VIEW(anchor)) gtk_menu_popup_at_pointer(GTK_MENU(menu),nullptr);
    else gtk_menu_popup_at_widget(GTK_MENU(menu),anchor,above?GDK_GRAVITY_NORTH_WEST:GDK_GRAVITY_SOUTH_WEST,
                                  above?GDK_GRAVITY_SOUTH_WEST:GDK_GRAVITY_NORTH_WEST,nullptr);
}
void show(GtkWidget* w,bool visible) { gtk_widget_set_visible(w,visible); }
bool active(GtkWidget* w) {return gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(w));}
void check(GtkWidget* w,bool checked) {gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(w),checked);}
GtkWidget* slider(double value,Callback fn) {
    auto* w=gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL,0,100,.1);
    gtk_scale_set_draw_value(GTK_SCALE(w),FALSE);gtk_range_set_value(GTK_RANGE(w),value);
    gtk_widget_set_size_request(w,145,-1);
    on(w,"value-changed",std::move(fn));return w;
}
} // namespace ql::ui
