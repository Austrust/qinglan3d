#pragma once

#include <gtk/gtk.h>
#include <functional>
#include <string>
#include <vector>

namespace ql::ui {
using Callback = std::function<void()>;
using Items = std::vector<std::pair<std::string,Callback>>;
inline std::string shortcut(const char* keys) {
#ifdef __APPLE__
    return std::string("Command+")+keys;
#else
    return std::string("Ctrl+")+keys;
#endif
}
inline guint pointerButton(const GdkEventButton* event) {
    // Includes Control-click on Quartz. Remember this mapping through a drag.
    return gdk_event_triggers_context_menu(reinterpret_cast<const GdkEvent*>(event))
        ? GDK_BUTTON_SECONDARY : event->button;
}
void style(GtkWidget* w,const char* name);
void on(GtkWidget* w,const char* signal,Callback fn);
void onScale(GtkWidget* w,std::function<void(int)> fn);
GtkWidget* box(bool vertical=false,int spacing=0,const char* css=nullptr);
GtkWidget* add(GtkWidget* parent,GtkWidget* w,bool expand=false);
GtkWidget* space(GtkWidget* parent);
GtkWidget* label(const std::string& text,const char* css=nullptr,bool truncate=false);
void text(GtkWidget* label,const std::string& value);
void title(GtkWidget* button,const std::string& value);
void tip(GtkWidget* w,const std::string& text);
GtkWidget* divider(GtkWidget* parent);
cairo_surface_t* icon(const std::string& key,int size,const std::string& color,int scale);
GdkPixbuf* logo(const std::string& file,int size);
GtkWidget* picture(const std::string& file,int size);
GtkWidget* button(const std::string& shape,const std::string& text,const std::string& tooltip,
                  Callback fn,bool toggle=false,const char* css=nullptr);
GtkWidget* menuItems(const Items& items);
void popup(GtkWidget* anchor,const Items& items,bool above=false);
void show(GtkWidget* w,bool visible);
bool active(GtkWidget* w);
void check(GtkWidget* w,bool checked);
GtkWidget* slider(double value,Callback fn);
} // namespace ql::ui
