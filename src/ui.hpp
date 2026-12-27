#pragma once

#include <gtk/gtk.h>
#include <functional>
#include <string>
#include <vector>

namespace ql::ui {
using Callback = std::function<void()>;
using Items = std::vector<std::pair<std::string,Callback>>;
void style(GtkWidget* w,const char* name);
void on(GtkWidget* w,const char* signal,Callback fn);
GtkWidget* box(bool vertical=false,int spacing=0,const char* css=nullptr);
GtkWidget* add(GtkWidget* parent,GtkWidget* w,bool expand=false);
GtkWidget* space(GtkWidget* parent);
GtkWidget* label(const std::string& text,const char* css=nullptr,bool truncate=false);
void text(GtkWidget* label,const std::string& value);
void title(GtkWidget* button,const std::string& value);
void tip(GtkWidget* w,const std::string& text);
GtkWidget* divider(GtkWidget* parent);
GdkPixbuf* icon(const std::string& key,int size=18,const std::string& color="#324f63");
GdkPixbuf* logo(const std::string& file,int size);
GtkWidget* picture(const std::string& file,int size);
GtkWidget* button(const std::string& shape,const std::string& text,const std::string& tooltip,
                  Callback fn,bool toggle=false,const char* css=nullptr);
void popup(GtkWidget* anchor,const Items& items,bool above=false);
void show(GtkWidget* w,bool visible);
bool active(GtkWidget* w);
void check(GtkWidget* w,bool checked);
GtkWidget* slider(double value,Callback fn);
} // namespace ql::ui
