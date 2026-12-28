#include "app.hpp"
#include "formats.hpp"
#include "split.hpp"

#include <algorithm>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace fs=std::filesystem;
namespace ql {
using namespace ui;
namespace {
// GTask owns the cancellation token until the result is delivered to GTK.
// A newer open request can supersede an older result without racing its UI.
template<class T> struct Job {
    std::function<T()> work;
    std::function<void(T&&,std::string)> done;
    T result{};
    std::string error;
};
template<class T>
void start(GCancellable* cancel,std::function<T()> work,std::function<void(T&&,std::string)> done) {
    auto* job=new Job<T>{std::move(work),std::move(done),{}, {}};
    auto* task=g_task_new(nullptr,cancel,[](GObject*,GAsyncResult* res,gpointer){
        auto* task=G_TASK(res);
        auto* job=static_cast<Job<T>*>(g_task_get_task_data(task));
        if (!g_cancellable_is_cancelled(g_task_get_cancellable(task))) job->done(std::move(job->result),job->error);
    },nullptr);
    g_task_set_task_data(task,job,[](gpointer data){delete static_cast<Job<T>*>(data);});
    g_task_run_in_thread(task,[](GTask* t,gpointer,gpointer data,GCancellable*){
        auto& job=*static_cast<Job<T>*>(data);
        try { job.result=job.work(); }
        catch (const std::exception& e) {job.error=utf8(e.what());}
        catch (...) {job.error="处理模型失败。";}
        g_task_return_boolean(t,job.error.empty());
    });
    g_object_unref(task);
}
std::string basename(const std::string& path) { return utf8(fs::u8path(path).filename().u8string()); }
std::string safeName(std::string name) {
    for (auto& c:name) if (c=='/' || c=='\\' || (unsigned char)c<32) c='_';
#ifdef _WIN32
    for (auto& c:name) if (std::string_view("<>:\"|?*").find(c)!=std::string_view::npos) c='_';
    while (!name.empty() && (name.back()==' ' || name.back()=='.')) name.pop_back();
    // DOS device names remain reserved even with an extension.
    auto stem=name.substr(0,name.find('.'));
    std::transform(stem.begin(),stem.end(),stem.begin(),[](char c){return g_ascii_toupper(c);});
    if (stem=="CON" || stem=="PRN" || stem=="AUX" || stem=="NUL" ||
        (stem.size()==4 && (stem.compare(0,3,"COM")==0 || stem.compare(0,3,"LPT")==0) && g_ascii_isdigit(stem.back())))
        name.insert(0,"_");
#endif
    if (name.empty() || name.size()>160) name="part";
    return name;
}

// Native panels accept extension patterns. Keep the custom case-insensitive
// filter on Linux, including files with mixed-case extensions.
struct FileDialog {
#if defined(_WIN32) || defined(__APPLE__)
    static constexpr bool native=true;
#else
    static constexpr bool native=false;
#endif
    GtkFileChooser* chooser;
    FileDialog(GtkWidget* parent,const char* title,GtkFileChooserAction action) {
        auto accept=action==GTK_FILE_CHOOSER_ACTION_OPEN?"打开":"保存";
        if constexpr (native) {
            chooser=GTK_FILE_CHOOSER(gtk_file_chooser_native_new(title,GTK_WINDOW(parent),action,accept,"取消"));
            if (action==GTK_FILE_CHOOSER_ACTION_SAVE) gtk_file_chooser_set_do_overwrite_confirmation(chooser,TRUE);
        } else {
            chooser=GTK_FILE_CHOOSER(gtk_file_chooser_dialog_new(title,GTK_WINDOW(parent),action,
                "取消",GTK_RESPONSE_CANCEL,accept,GTK_RESPONSE_ACCEPT,nullptr));
            gtk_dialog_set_default_response(GTK_DIALOG(chooser),GTK_RESPONSE_ACCEPT);
        }
        gtk_file_chooser_set_local_only(chooser,TRUE);
    }
    FileDialog(const FileDialog&)=delete;
    FileDialog& operator=(const FileDialog&)=delete;
    ~FileDialog() {
        if constexpr (native) g_object_unref(chooser);
        else gtk_widget_destroy(GTK_WIDGET(chooser));
    }
    std::string choose() const {
        int response=native?gtk_native_dialog_run(GTK_NATIVE_DIALOG(chooser)):gtk_dialog_run(GTK_DIALOG(chooser));
        if (response!=GTK_RESPONSE_ACCEPT) return {};
        auto* path=gtk_file_chooser_get_filename(chooser);
        std::string result=path?path:"";g_free(path);
        return result;
    }
};
} // namespace

void App::message(const std::string& title,const std::string& reason,bool error) {
    if (!opt.snapshot.empty()) {
        std::cerr<<title<<"  "<<reason<<'\n';status=1;
        g_idle_add(+[](gpointer p)->gboolean{gtk_widget_destroy(GTK_WIDGET(p));return G_SOURCE_REMOVE;},window);
        return;
    }
    auto* dialog=gtk_message_dialog_new(GTK_WINDOW(window),GTK_DIALOG_MODAL,
        error?GTK_MESSAGE_ERROR:GTK_MESSAGE_INFO,GTK_BUTTONS_NONE,"%s",title.c_str());
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(dialog),"%s",reason.c_str());
    gtk_dialog_add_button(GTK_DIALOG(dialog),"关闭",GTK_RESPONSE_CLOSE);
    gtk_window_set_title(GTK_WINDOW(dialog),"轻览 3D");
    gtk_dialog_run(GTK_DIALOG(dialog));gtk_widget_destroy(dialog);
}

void App::toast(const std::string& s) {
    if (toastTimer) g_source_remove(toastTimer);
    if (s.empty()) {toastTimer=0;show(toastBox,false);return;}
    text(toastText,s);show(toastBox,true);
    toastTimer=g_timeout_add(2900,+[](gpointer data)->gboolean{
        auto& a=*static_cast<App*>(data);a.toastTimer=0;show(a.toastBox,false);return G_SOURCE_REMOVE;
    },this);
}

void App::openDialog() {
    FileDialog dialog(window,"打开三维模型",GTK_FILE_CHOOSER_ACTION_OPEN);
    auto* chooser=dialog.chooser;
    if (doc) gtk_file_chooser_set_current_folder(chooser,fs::u8path(doc->path).parent_path().u8string().c_str());
    auto* formats=gtk_file_filter_new();gtk_file_filter_set_name(formats,"三维模型  ·  CAD、SOLIDWORKS、网格");
    if constexpr (FileDialog::native) {
        auto addFormats=[formats](const auto& extensions){
            for (auto ext:extensions) gtk_file_filter_add_pattern(formats,("*."+std::string(ext)).c_str());
        };
        addFormats(cadFormats);addFormats(meshFormats);addFormats(swFormats);
        gtk_file_filter_add_pattern(formats,"*.ep");
    } else {
        gtk_file_filter_add_custom(formats,GTK_FILE_FILTER_FILENAME,+[](const GtkFileFilterInfo* info,gpointer)->gboolean{
            if (!info->filename) return FALSE;
            auto ext=suffix(info->filename);
            return includes(cadFormats,ext)||includes(meshFormats,ext)||includes(swFormats,ext)||ext=="ep";
        },nullptr,nullptr);
    }
    gtk_file_chooser_add_filter(chooser,formats);
    auto any=gtk_file_filter_new();gtk_file_filter_set_name(any,"所有文件");gtk_file_filter_add_pattern(any,"*");
    gtk_file_chooser_add_filter(chooser,any);
    auto path=dialog.choose();
    if (ready && !path.empty()) load(std::move(path));
}

std::string App::saveDialog(const std::string& name,const std::string& ext) {
    auto source=doc;
    const auto original=fs::u8path(source->path);
    FileDialog dialog(window,ext=="png"?"保存视口截图":"导出选中零件",GTK_FILE_CHOOSER_ACTION_SAVE);
    auto* chooser=dialog.chooser;
    gtk_file_chooser_set_current_name(chooser,(safeName(name)+"."+ext).c_str());
    if constexpr (FileDialog::native) {
        auto* format=gtk_file_filter_new();
        gtk_file_filter_set_name(format,ext=="png"?"PNG 图片":"STL 网格");
        gtk_file_filter_add_pattern(format,("*."+ext).c_str());
        gtk_file_chooser_add_filter(chooser,format);
    }
    while (ready && doc==source) {
        auto output=dialog.choose();
        // A native open-document event can be delivered during a modal dialog.
        if (output.empty() || !ready || doc!=source) break;
        const bool append=suffix(output)!=ext;
        if (append) output+="."+ext;
        const auto target=fs::u8path(output);
        std::error_code ec;
        if (target==original || fs::equivalent(target,original,ec)) {
            message("请保留原始模型","另选一个名称或保存位置。",true);continue;
        }
        // The native overwrite prompt covers only the path accepted by the panel.
        if ((!FileDialog::native || append) && fs::exists(target,ec)) {
            auto* parent=FileDialog::native?GTK_WINDOW(window):GTK_WINDOW(chooser);
            auto* q=gtk_message_dialog_new(parent,GTK_DIALOG_MODAL,GTK_MESSAGE_QUESTION,
                GTK_BUTTONS_NONE,"要替换已有的“%s”吗？",basename(output).c_str());
            gtk_dialog_add_buttons(GTK_DIALOG(q),"取消",GTK_RESPONSE_CANCEL,"替换",GTK_RESPONSE_ACCEPT,nullptr);
            auto reply=gtk_dialog_run(GTK_DIALOG(q));gtk_widget_destroy(q);
            if (reply!=GTK_RESPONSE_ACCEPT || !ready || doc!=source) continue;
        }
        return output;
    }
    return {};
}

void App::progress(const std::string& s) {
    if (loading) {g_cancellable_cancel(loading);g_clear_object(&loading);}
    if (s.empty()) {show(busy,false);gtk_spinner_stop(GTK_SPINNER(spinner));return;}
    loading=g_cancellable_new();text(busyText,s);show(busy,true);gtk_spinner_start(GTK_SPINNER(spinner));
}
void App::cancelLoad() {
    if (!loading) return;
    progress({});
    if (!opt.snapshot.empty()) {status=1;gtk_widget_destroy(window);return;}
    toast("已取消");mainMenu();sync();
}

void App::load(std::string path,bool refresh) {
    if (path.empty()) return;
    // Include application startup only for a model requested on the command line.
    if (opt.path.empty()) opt.start=std::chrono::steady_clock::now();
    opt.path.clear();
    progress("正在打开  "+basename(path));
    bool fine=opt.fine;
    auto* cancel=loading;
    start<std::shared_ptr<Document>>(cancel,[path,fine,refresh,cancel]{
        return std::make_shared<Document>(loadDocument(path,fine,refresh,cancel));
    },[this,path](auto&& document,std::string error){
        progress({});
        if (!error.empty() || !document) {
            if (opt.trace) std::cerr<<"load_error="<<error<<'\n';
            mainMenu();sync();message("无法打开“"+basename(path)+"”",error,true);return;
        }
        accept(std::move(document));
    });
}

void App::accept(std::shared_ptr<Document> incoming) {
    doc=std::move(incoming);history.clear();
    renderer.dirty=true;fitNext=firstFrame=true;
    dragButton=0;dragging=rotating=false;
    hoverNavigation({});
    view.reset(doc.get());
    axis=orient=0;sectionOn=explodeOn=false;tool=Tool::None;
    updating=true;
    gtk_range_set_value(GTK_RANGE(sectionSlider),50);
    gtk_range_set_value(GTK_RANGE(explodeSlider),54);text(explodeLabel,"54 %");
    check(reverse,false);gtk_entry_set_text(GTK_ENTRY(filter),"");
    updating=false;
    gtk_window_set_title(GTK_WINDOW(window),(basename(doc->path)+"  ·  "+appTitle).c_str());
    text(noticeText,doc->scene.note);tip(noticeText,doc->scene.note);
    text(footerHint,"左键旋转    中键平移    滚轮缩放    双击聚焦");
    pendingSave=!opt.snapshot.empty();shotPath=opt.snapshot;
    if (doc->path!=asset("QL-32.step") && opt.snapshot.empty()) {
        recent.erase(std::remove(recent.begin(),recent.end(),doc->path),recent.end());
        recent.insert(recent.begin(),doc->path);
        if (recent.size()>10) recent.resize(10);
        prefs(true);
    }
    if (!doc->triangleCount) view.style=Style::Edges;
    populate();updateUnits(doc->scene.unit.empty()?-1:0);mainMenu();sync();
#ifdef __APPLE__
    // Quartz can paint before the next GTK layout pass after the sidebar appears.
    gtk_container_check_resize(GTK_CONTAINER(window));
#endif
    gtk_widget_grab_focus(gl);redraw();
}

void App::sample() {
    auto path=asset("QL-32.step");
    if (path.empty()) message("找不到示例","请检查轻览 3D 的资源目录。",true);else load(path);
}

void App::doSplit(bool alongPlane) {
    if (!doc || loading || doc.use_count()>1) return;
    if (!view.hasSelection() && view.hidden.size()==1) select(0);
    if (!view.hasSelection()) {toast("请先选中要分割的零件");return;}
    if (alongPlane && !sectionOn) {setTool(Tool::Section);return;}
    int i=view.selected;
    auto plane=view.plane();
    progress(alongPlane?"正在分割和封口…":"正在查找独立网格…");
    start<std::vector<Mesh>>(loading,[source=doc,i,plane,alongPlane]{
        auto& p=source->scene.parts[i];auto& mesh=source->scene.meshes[p.mesh];
        return alongPlane?splitPlane(mesh,p.transform,plane):splitShells(mesh,p.transform);
    },[this,i](auto&& pieces,std::string error){
        progress({});
        if (!error.empty()) {message("无法分割此零件",error,true);return;}
        if (pieces.size()<2 || pieces.size()>10000) {message("分割结果不可用","请检查模型是否包含过多离散小面。",true);return;}
        applyPieces(i,std::move(pieces));
    });
}

void App::applyPieces(int index,std::vector<Mesh>&& meshes) {
    auto& scene=doc->scene;
    auto original=scene.parts[index];
    history.push_back({index,original,scene.parts.size(),scene.meshes.size()});
    std::string group=original.group.empty()?original.name:original.group+" / "+original.name;
    for (size_t i=0;i<meshes.size();++i) {
        Part piece{"分件 "+std::to_string(i+1),group,uint32_t(scene.meshes.size()),glm::mat4(1),original.color};
        if (i==0) scene.parts[index]=piece;
        else {scene.parts.push_back(piece);view.hidden.push_back(false);}
        scene.meshes.push_back(std::move(meshes[i]));
    }
    view.hidden[index]=false;
    afterSplit(index);
    toast("已分成 "+std::to_string(meshes.size())+" 件，可以单独隐藏或导出。"+shortcut("Z")+" 撤销");
}

void App::undo() {
    if (!doc || history.empty() || loading || doc.use_count()>1) return;
    auto change=history.back();history.pop_back();
    doc->scene.parts.resize(change.parts);doc->scene.meshes.resize(change.meshes);
    doc->scene.parts[change.index]=change.part;view.hidden.resize(change.parts);
    view.hidden[change.index]=false;
    afterSplit(change.index);fit();toast("已撤销分割");
}

void App::afterSplit(int index) {
    doc->boxes.clear();doc->triangleCount=doc->lineCount=0;
    for (auto& p:doc->scene.parts) {
        Box b;auto& m=doc->scene.meshes[p.mesh];
        for (const auto& v:m.vertices) b.add(glm::vec3(p.transform*glm::vec4(v.position,1)));
        for (const auto& v:m.edges) b.add(glm::vec3(p.transform*glm::vec4(v,1)));
        doc->boxes.push_back(b);doc->triangleCount+=m.triangles.size()/3;doc->lineCount+=m.edges.size()/2;
    }
    renderer.dirty=true;sectionOn=explodeOn=view.measure=false;view.section=-1;view.exploded=0;
    tool=Tool::Split;view.points.clear();view.selected=index;
    updating=true;gtk_entry_set_text(GTK_ENTRY(filter),"");updating=false;
    populate();select(index);sync();redraw();
}

void App::exportSelected() {
    if (!doc || loading) return;
    if (!view.hasSelection() && view.hidden.size()==1) select(0);
    if (!view.hasSelection()) {toast("先选择要导出的零件");return;}
    int i=view.selected;
    auto path=saveDialog(doc->scene.parts[i].name,"stl");if (path.empty()) return;
    try {
        const auto& part=doc->scene.parts[i];
        writeStl(path,doc->scene.meshes[part.mesh],part.transform);
        toast("已导出  "+basename(path));
    } catch (const std::exception& e) {message("未能导出 STL",utf8(e.what()),true);}
}

void App::prefs(bool save) {
    if (!opt.snapshot.empty()) return;
    auto dir=fs::u8path(g_get_user_config_dir())/profile;
    auto path=(dir/"settings.ini").u8string();
    auto* config=g_key_file_new();
    if (save) {
        g_key_file_set_boolean(config,"View","dark",view.dark);
        g_key_file_set_boolean(config,"View","grid",view.grid);
        g_key_file_set_boolean(config,"View","sidebar",sidebar);
        g_key_file_set_integer(config,"View","panelWidth",panelWidth);
        int i=0;
        for (auto& s:recent) if (g_utf8_validate(s.data(),s.size(),nullptr))
            g_key_file_set_string(config,"Recent",std::to_string(i++).c_str(),s.c_str());
        if (!g_mkdir_with_parents(dir.u8string().c_str(),0700)) {
            gsize size=0;auto* data=g_key_file_to_data(config,&size,nullptr);
            g_file_set_contents_full(path.c_str(),data,size,G_FILE_SET_CONTENTS_CONSISTENT,0600,nullptr);
            g_free(data);
        }
    } else if (g_key_file_load_from_file(config,path.c_str(),G_KEY_FILE_NONE,nullptr)) {
        auto flag=[&](const char* name,bool& value){
            if (g_key_file_has_key(config,"View",name,nullptr)) value=g_key_file_get_boolean(config,"View",name,nullptr);
        };
        flag("dark",view.dark);flag("grid",view.grid);flag("sidebar",sidebar);
        if (g_key_file_has_key(config,"View","panelWidth",nullptr))
            panelWidth=std::clamp(g_key_file_get_integer(config,"View","panelWidth",nullptr),224,1200);
        for (int i=0;i<10;++i) {
            auto* s=g_key_file_get_string(config,"Recent",std::to_string(i).c_str(),nullptr);
            if (s) {recent.emplace_back(s);g_free(s);}
        }
    }
    g_key_file_free(config);
}

void App::recentMenu(Widget anchor) {
    Items items;
    for (const auto& s:recent) {
        auto f=fs::u8path(s);
        items.push_back({basename(s)+"      "+utf8(f.parent_path().filename().u8string()),[this,s]{load(s);}});
    }
    if (items.empty()) items.push_back({"还没有打开过模型",{}});
    else {
        items.push_back({"",{}});
        items.push_back({"清空最近记录",[this]{recent.clear();prefs(true);}});
    }
    popup(anchor,items);
}

void App::mainMenu() {
    Items items{{"打开模型…    "+shortcut("O"),[this]{openDialog();}},{"打开示例装配",[this]{sample();}}};
    if (doc) {
        items.push_back({"重新读取    "+shortcut("R"),[this]{load(doc->path,true);}});
        if (includes(cadFormats,suffix(doc->path))) items.push_back({opt.fine?"切换到快速精度":"切换到精细曲面",[this]{opt.fine=!opt.fine;load(doc->path);}});
        items.push_back({"导出选中件为 STL…    "+shortcut("S"),[this]{exportSelected();}});
        items.push_back({"保存视口截图…    "+shortcut("Shift+S"),[this]{screenshot();}});
    }
    items.push_back({"",{}});
    items.push_back({"清除预览缓存",[this]{clearCache();toast("已清理本地预览缓存");}});
    items.push_back({"操作和快捷键    F1",[this]{help();}});
    items.push_back({"退出    "+shortcut("Q"),[this]{gtk_widget_destroy(window);}});
    auto* files=menuItems(items);
    gtk_widget_show_all(files);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(menu),files);
}

void App::help() {
    message(std::string(appTitle)+"  ·  " QL_VERSION,
        "打开    "+shortcut("O")+" 或拖入文件，"+shortcut("R")+" 重新读取\n"
        "视图    左键旋转，中键、右键或 Shift+左键平移，滚轮缩放\n"
        "选取    单击选中，双击聚焦，F 适合窗口，Home 复位\n"
        "方向    点立方体切换方向，点小房子返回等轴测\n"
        "视图    0 等轴测，1 正视，2 右视，3 俯视，4 后视，5 左视，6 仰视\n"
        "零件    H 隐藏，I 隔离，A 全部显示，Tab 切换结构树\n"
        "检查    M 测量，C 剖切，X 爆炸，P 分割，"+shortcut("Z")+" 撤销分割\n"
        "测量    M 两点 XYZ，E 边长与边间距，S 面积与面间距\n"
        "圆孔    R 直径和半径，B 圆心距，Backspace 撤销最后一次选择\n"
        "旋转    左键拖动绕按下处的表面点旋转，空白处绕模型原点旋转\n"
        "显示    W 切换样式，D 深色视口，G 网格，"+shortcut("Shift+S")+" 截图\n"
        "退出    Esc 清空选点、关闭工具或取消打开\n\n"
        "边长和面积优先使用 CAD 源几何，最短间距按完整预览网格计算。\n"
        "未标注单位的模型可在尺寸栏指定单位。\n"
        "SOLIDWORKS 使用保存的三维显示数据。缺少时请重新保存或导出 STEP。\n"
        "分割只改变当前视图，重新打开会复原。需要保留时请逐件导出 STL。");
}
void App::quit() {
    ready=false;
    if (loading) {g_cancellable_cancel(loading);g_clear_object(&loading);}
    if (toastTimer) g_source_remove(toastTimer);
    if (hoverTimer) {g_source_remove(hoverTimer);hoverTimer=0;}
    prefs(true);
    if (gtk_main_level()) gtk_main_quit();
}
} // namespace ql
