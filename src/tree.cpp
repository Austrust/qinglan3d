#include "app.hpp"
#include <algorithm>
#include <filesystem>
#include <unordered_map>

namespace ql {
using namespace ui;
namespace {
enum Column { Name, Index, Visible, Foreground, Tooltip, Weight, NColumns };
std::string fold(const std::string& s) {
    auto data=g_utf8_casefold(s.c_str(),s.size());std::string text(data);g_free(data);return text;
}
std::string bytes(uint64_t n) {
    if (n>=1048576) return number(double(n)/1048576,2)+" MiB";
    if (n>=1024) return number(double(n)/1024,1)+" KiB";
    return std::to_string(n)+" B";
}
std::string grouped(uint64_t n) {
    auto s=std::to_string(n);
    for (int i=int(s.size())-3;i>0;i-=3) s.insert(i,",");
    return s;
}
} // namespace

void App::buildSidebar(Widget body) {
    side=box(true,0,"side");gtk_widget_set_size_request(side,224,-1);
    gtk_paned_pack1(GTK_PANED(body),side,FALSE,FALSE);
    auto* search=add(side,box(true,6,"filter"));
    auto* row=add(search,box(false,8));add(row,label("模型结构","strong"));
    count=add(row,label("","count"));space(row);
    add(row,button("expand","","折叠或展开所有层级",[this]{
        auto* view=GTK_TREE_VIEW(tree);auto* path=gtk_tree_path_new_first();
        if (gtk_tree_view_row_expanded(view,path)) gtk_tree_view_collapse_all(view);else gtk_tree_view_expand_all(view);
        gtk_tree_path_free(path);
    },false,"sm"));
    add(row,button("close","","隐藏结构树  Tab",[this]{check(sideToggle,false);},false,"sm"));
    filter=add(search,gtk_search_entry_new());
    gtk_entry_set_placeholder_text(GTK_ENTRY(filter),("搜索零件或装配   "+shortcut("F")).c_str());
    on(filter,"search-changed",[this]{if (doc && !updating) populate();});
    on(filter,"stop-search",[this]{gtk_entry_set_text(GTK_ENTRY(filter),"");gtk_widget_grab_focus(gl);});
    auto* scroll=add(side,gtk_scrolled_window_new(nullptr,nullptr),true);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    gtk_widget_set_margin_start(scroll,7);gtk_widget_set_margin_end(scroll,5);
    store=gtk_tree_store_new(NColumns,G_TYPE_STRING,G_TYPE_INT,G_TYPE_BOOLEAN,
                             G_TYPE_STRING,G_TYPE_STRING,G_TYPE_INT);
    tree=gtk_tree_view_new_with_model(GTK_TREE_MODEL(store));g_object_unref(store);
    auto* tv=GTK_TREE_VIEW(tree);
    gtk_container_add(GTK_CONTAINER(scroll),tree);
    gtk_tree_view_set_headers_visible(tv,FALSE);gtk_tree_view_set_enable_search(tv,FALSE);
    gtk_tree_view_set_enable_tree_lines(tv,TRUE);
    gtk_tree_view_set_tooltip_column(tv,Tooltip);
    auto* col=gtk_tree_view_column_new();
    auto* image=gtk_cell_renderer_pixbuf_new();auto* title=gtk_cell_renderer_text_new();
    // Each scale needs just four shared surfaces, even for very large assemblies.
    onScale(tree,[this](int scale){
        for (auto* surface:{eyeOn,eyeOff,folder,cube}) if (surface) cairo_surface_destroy(surface);
        eyeOn=icon("eye",16,"#607d96",scale);eyeOff=icon("hidden",16,"#96a8b7",scale);
        folder=icon("assembly",16,"#946019",scale);cube=icon("cube",16,"#366a96",scale);
        gtk_widget_queue_draw(tree);
    });
    auto setIcon=+[](GtkTreeViewColumn* column,GtkCellRenderer* cell,GtkTreeModel* model,GtkTreeIter* row,gpointer data){
        auto& a=*static_cast<App*>(data);
        int index=-2;gboolean visible=FALSE;
        gtk_tree_model_get(model,row,Index,&index,Visible,&visible,-1);
        auto* surface=column==a.eyeColumn?(visible?a.eyeOn:a.eyeOff):(index<0?a.folder:a.cube);
        g_object_set(cell,"surface",index==-2?nullptr:surface,nullptr);
    };
    g_object_set(title,"ellipsize",PANGO_ELLIPSIZE_END,"ypad",1,"xpad",5,nullptr);
    gtk_tree_view_column_pack_start(col,image,FALSE);gtk_tree_view_column_pack_start(col,title,TRUE);
    gtk_tree_view_column_set_cell_data_func(col,image,setIcon,this,nullptr);
    gtk_tree_view_column_set_attributes(col,title,"text",Name,"foreground",Foreground,"weight",Weight,nullptr);
    gtk_tree_view_column_set_sizing(col,GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(col,172);gtk_tree_view_column_set_expand(col,TRUE);
    gtk_tree_view_append_column(tv,col);
    auto* eye=gtk_cell_renderer_pixbuf_new();
    eyeColumn=gtk_tree_view_column_new_with_attributes("显示",eye,nullptr);
    gtk_tree_view_column_set_cell_data_func(eyeColumn,eye,setIcon,this,nullptr);
    gtk_tree_view_column_set_sizing(eyeColumn,GTK_TREE_VIEW_COLUMN_FIXED);
    gtk_tree_view_column_set_fixed_width(eyeColumn,32);gtk_tree_view_append_column(tv,eyeColumn);
    gtk_tree_view_set_fixed_height_mode(tv,TRUE);
    g_signal_connect(gtk_tree_view_get_selection(tv),"changed",G_CALLBACK(+[](GtkTreeSelection* selection,App* a){
        if (a->updating || !a->doc) return;
        GtkTreeIter iter;int index=-1;
        if (gtk_tree_selection_get_selected(selection,nullptr,&iter))
            gtk_tree_model_get(GTK_TREE_MODEL(a->store),&iter,Index,&index,-1);
        a->select(index,true);
    }),this);
    g_signal_connect(tree,"button-press-event",G_CALLBACK(+[](GtkWidget* w,GdkEventButton* event,App* a)->gboolean{
        GtkTreePath* path=nullptr;GtkTreeViewColumn* column=nullptr;
        if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w),int(event->x),int(event->y),&path,&column,nullptr,nullptr)) return FALSE;
        GtkTreeIter iter;
        auto ok=gtk_tree_model_get_iter(GTK_TREE_MODEL(a->store),&iter,path);
        gtk_tree_path_free(path);
        if (!ok || !a->doc) return FALSE;
        auto button=pointerButton(event);
        if (column==a->eyeColumn && button==GDK_BUTTON_PRIMARY) {
            if (event->type==GDK_BUTTON_PRESS) a->toggleRow(iter);
            return TRUE;
        }
        int index=-1;gtk_tree_model_get(GTK_TREE_MODEL(a->store),&iter,Index,&index,-1);
        if (button==GDK_BUTTON_SECONDARY && index>=0) {
            a->select(index);
            popup(w,{{"聚焦选中零件",[a]{a->fit(a->view.selected);}}, {"只看此件    I",[a]{a->isolateSelected();}},
                     {"隐藏    H",[a]{a->hideSelected();}}, {"全部显示    A",[a]{a->showAll();}}, {"",{}},
                     {"沿剖面分割",[a]{a->setTool(Tool::Section);}}, {"按连通体拆分",[a]{a->doSplit(false);}},
                     {"导出零件 STL…",[a]{a->exportSelected();}}});
            return TRUE;
        }
        return FALSE;
    }),this);
    g_signal_connect(tree,"row-activated",G_CALLBACK(+[](GtkTreeView* w,GtkTreePath* path,GtkTreeViewColumn*,App* a){
        if (!a->doc) return;
        if (a->view.hasSelection()) { a->fit(a->view.selected);return; }
        if (gtk_tree_view_row_expanded(w,path)) gtk_tree_view_collapse_row(w,path);
        else gtk_tree_view_expand_row(w,path,FALSE);
    }),this);
    auto* bar=add(side,box(false,1,"partactions"));gtk_box_set_homogeneous(GTK_BOX(bar),TRUE);
    focusPart=add(bar,button("focus","聚焦","聚焦选中零件  Shift+F",[this]{fit(view.selected);},false,"sm"),true);
    hide=add(bar,button("hidden","隐藏","隐藏选中零件  H",[this]{hideSelected();},false,"sm"),true);
    isolate=add(bar,button("isolate","隔离","只看选中零件  I",[this]{isolateSelected();},false,"sm"),true);
    reveal=add(bar,button("eye","全部","恢复全部零件  A",[this]{showAll();},false,"sm"),true);
    auto* props=add(side,box(true,0,"props"));
    row=add(props,box(false,4,"prophead"));
    sizeTitle=add(row,label("整体尺寸","strong",true),true);
    unitMenu=add(row,button("","mm  ▾","长度单位",[this]{
        if (!doc) return;
        Items items;
        if (doc->scene.unit.empty()) items.push_back({"原始数值（未标单位）",[this]{updateUnits(-1);}});
        const char* unitNames[]={"毫米  mm","厘米  cm","米  m","英寸  in"};
        for (int i=0;i<4;++i) items.push_back({std::string(doc->scene.unit.empty()?"假定为":"")+unitNames[i],[this,i]{updateUnits(i);}});
        popup(unitMenu,items,true);
    },false,"sm"));
    subject=add(props,label("","subject",true));
    gtk_label_set_selectable(GTK_LABEL(subject),TRUE);
    const char* axisNames[]={"X","Y","Z"};const char* colors[]={"xaxis","yaxis","zaxis"};
    const char* axisTitle[]={"宽度","深度","高度"};
    for (int i=0;i<3;++i) {
        row=add(props,box(false,9,"dimension"));
        add(row,label(axisNames[i],colors[i]));add(row,label(axisTitle[i],"subtle"));space(row);
        sizeLabel[i]=add(row,label("","num",true),true);
        gtk_label_set_xalign(GTK_LABEL(sizeLabel[i]),1);
        gtk_label_set_selectable(GTK_LABEL(sizeLabel[i]),TRUE);
    }
    tip(props,"沿模型 X、Y、Z 轴的包围盒尺寸，由未爆炸的预览网格计算");
}

void App::populate() {
    if (!doc) return;
    updating=true;
    auto search=fold(gtk_entry_get_text(GTK_ENTRY(filter)));
    gtk_tree_store_clear(store);
    rows.resize(view.hidden.size());listed.assign(rows.size(),false);
    std::unordered_map<std::string,GtkTreeIter> parents;
    size_t kept=0;
    for (size_t i=0;i<rows.size();++i) {
        const auto& part=doc->scene.parts[i];
        auto full=part.group.empty()?part.name:part.group+" / "+part.name;
        if (!search.empty() && fold(full).find(search)==std::string::npos) continue;
        GtkTreeIter* parent=nullptr;
        size_t start=0;
        for (unsigned depth=0; start<part.group.size() && depth<64; ++depth) {
            auto end=part.group.find(" / ",start);
            auto path=part.group.substr(0,end);
            auto [it,fresh]=parents.try_emplace(path);
            if (fresh) {
                auto name=part.group.substr(start,end-start);
                gtk_tree_store_append(store,&it->second,parent);
                gtk_tree_store_set(store,&it->second,Name,name.c_str(),Index,-1,Visible,TRUE,
                                   Tooltip,path.c_str(),Foreground,"#2f4c60",Weight,PANGO_WEIGHT_SEMIBOLD,-1);
            }
            parent=&it->second;
            if (end==std::string::npos) break;
            start=end+3;
        }
        gtk_tree_store_append(store,&rows[i],parent);
        gtk_tree_store_set(store,&rows[i],Name,part.name.c_str(),Index,int(i),Tooltip,full.c_str(),Weight,PANGO_WEIGHT_NORMAL,-1);
        listed[i]=true; ++kept;
    }
    text(count,std::to_string(kept)+(search.empty()?"":" / "+std::to_string(rows.size())));
    if (kept && kept<=500) gtk_tree_view_expand_all(GTK_TREE_VIEW(tree));
    else if (kept) {
        auto* path=gtk_tree_path_new_first();gtk_tree_view_expand_row(GTK_TREE_VIEW(tree),path,FALSE);gtk_tree_path_free(path);
    } else {
        GtkTreeIter row;gtk_tree_store_append(store,&row,nullptr);
        gtk_tree_store_set(store,&row,Name,"没有匹配的零件",Index,-2,Foreground,"#869bab",Weight,PANGO_WEIGHT_NORMAL,-1);
    }
    updating=false;refreshTree();
    if (view.hasSelection() && listed[view.selected]) select(view.selected);
}

void App::refreshTree() {
    if (!doc) return;
    auto* model=GTK_TREE_MODEL(store);
    auto update=[&](auto&& self,GtkTreeIter* parent)->bool {
        GtkTreeIter it;bool any=false;
        if (gtk_tree_model_iter_children(model,&it,parent)) do {
            int index=-1;gtk_tree_model_get(model,&it,Index,&index,-1);
            if (index==-2) continue;
            bool visible=index<0?self(self,&it):!view.hidden[index];
            gtk_tree_store_set(store,&it,Visible,visible,Foreground,visible?(index<0?"#294357":"#405769"):"#9aabb5",-1);
            any|=visible;
        } while (gtk_tree_model_iter_next(model,&it));
        return any;
    };
    update(update,nullptr);updateLabels();updateTools();redraw();
}

void App::toggleRow(GtkTreeIter it) {
    std::vector<int> indexes;
    auto* model=GTK_TREE_MODEL(store);
    auto collect=[&](auto&& self,GtkTreeIter& row)->void {
        int index=-1;gtk_tree_model_get(model,&row,Index,&index,-1);
        if (index>=0) {indexes.push_back(index);return;}
        GtkTreeIter child;
        if (gtk_tree_model_iter_children(model,&child,&row))
            do { self(self,child); } while (gtk_tree_model_iter_next(model,&child));
    };
    collect(collect,it);
    bool visible=std::any_of(indexes.begin(),indexes.end(),[&](int i){return !view.hidden[i];});
    for (int i:indexes) view.setVisible(i,!visible);
    if (!view.hasSelection()) select(-1);
    refreshTree();updateMeasure();
}

void App::select(int i,bool fromTree) {
    if (!doc) return;
    if (i<0 || size_t(i)>=view.hidden.size()) i=-1;
    view.selected=i;
    if (i>=0 && view.hidden[i]) {view.setVisible(i,true);refreshTree();}
    if (!fromTree) {
        updating=true;
        auto* tv=GTK_TREE_VIEW(tree);auto* sel=gtk_tree_view_get_selection(tv);
        if (i>=0 && listed[i]) {
            auto* path=gtk_tree_model_get_path(GTK_TREE_MODEL(store),&rows[i]);
            gtk_tree_view_expand_to_path(tv,path);
            gtk_tree_selection_select_iter(sel,&rows[i]);
            gtk_tree_view_scroll_to_cell(tv,path,nullptr,FALSE,0,0);gtk_tree_path_free(path);
        } else gtk_tree_selection_unselect_all(sel);
        updating=false;
    }
    updateLabels();updateTools();redraw();
}
void App::hideSelected() {
    if (!view.hasSelection()) return;
    view.setVisible(view.selected,false);select(-1);refreshTree();updateMeasure();
}
void App::isolateSelected() {if (view.hasSelection()) {view.isolate();refreshTree();updateMeasure();}}
void App::showAll() {if (doc) {view.showAll();refreshTree();fit();}}

void App::updateUnits(int choice) {
    const char* names[]={"mm","cm","m","in"};const double scale[]={1,.1,.001,1/25.4};
    bool unknown=doc->scene.unit.empty();
    units=choice<0?Units{"",1}:Units{names[choice],unknown?1:scale[choice]};
    title(unitMenu,(choice<0?"原单位":(unknown?"假定 ":std::string())+units.label)+std::string("  ▾"));
    updateLabels();updatePlane();updateMeasure();redraw();
}

void App::updateLabels() {
    if (!doc) return;
    bool part=view.hasSelection();
    auto bound=part?doc->boxes[view.selected]:doc->bounds;
    text(sizeTitle,part?"选中件尺寸":"整体尺寸");
    for (int i=0;i<3;++i) text(sizeLabel[i],number(bound.size()[i]*units.factor,3));
    const auto name=utf8(std::filesystem::u8path(doc->path).filename().u8string());
    const auto& owner=part?doc->scene.parts[view.selected].name:name;
    text(subject,owner);tip(subject,owner);
    auto n=std::count(view.hidden.begin(),view.hidden.end(),false);
    std::string prefix=part?doc->scene.parts[view.selected].name+"   ·   ":"";
    auto geometry=doc->triangleCount?grouped(doc->triangleCount)+" 三角面":grouped(doc->lineCount)+" 线段";
    text(footerInfo,prefix+std::to_string(n)+" / "+std::to_string(view.hidden.size())+" 个零件可见   ·   "+geometry+
         (doc->scene.unit.empty() && units.label.empty()?"   ·   未注明单位":""));
    tip(footerInfo,gtk_label_get_text(GTK_LABEL(footerInfo)));
    text(fileName,name);tip(fileName,utf8(doc->path));
    text(fileType,doc->scene.format+"   ·   "+bytes(doc->bytes)+(history.empty()?"":"   ·   已分割"));
    text(timing,(doc->cached?std::string("缓存 "):std::string("读取 "))+std::to_string(std::lround(doc->seconds*1000))+" ms");
    tip(timing,"模型读取用时，未计入界面启动和首帧绘制");
}
} // namespace ql
