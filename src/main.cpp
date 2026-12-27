#include "app.hpp"
#include "startup.hpp"
#include <filesystem>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <clocale>

namespace {
#if defined(_WIN32) || defined(__APPLE__)
void configureBundle() {
    namespace fs = std::filesystem;
    auto root = fs::u8path(ql::binDir());
#ifdef __APPLE__
    root = root.parent_path() / "Resources";
#endif
    auto share = root / "share";
    auto schemas = share / "glib-2.0/schemas";
    if (!fs::is_regular_file(schemas / "gschemas.compiled")) return;
    auto use = [](const char* name, const fs::path& path) {
        if (fs::exists(path)) g_setenv(name, path.u8string().c_str(), TRUE);
    };
    use("XDG_DATA_DIRS", share);
    use("GSETTINGS_SCHEMA_DIR", schemas);
    g_setenv("GSETTINGS_BACKEND", "memory", TRUE);
    use("FONTCONFIG_FILE", root / "etc/fonts/fonts.conf");
    use("FONTCONFIG_PATH", root / "etc/fonts");
#ifdef __APPLE__
    g_setenv("GDK_BACKEND", "quartz", TRUE);
    use("GIO_MODULE_DIR", share / "glib-2.0");
    use("GDK_PIXBUF_MODULE_FILE", share / "gdk-pixbuf-2.0/loaders.cache");
    use("GTK_IM_MODULE_FILE", share / "gtk-3.0/immodules.cache");
#else
    use("GDK_PIXBUF_MODULE_FILE", root / "lib/gdk-pixbuf-2.0/2.10.0/loaders.cache");
#endif
    auto resources = share / "opencascade/resources";
    use("CSF_OCCTResourcePath", resources);
    use("CSF_SHMessage", resources / "SHMessage");
    use("CSF_XSMessage", resources / "XSMessage");
    use("CSF_STEPDefaults", resources / "XSTEPResource");
    use("CSF_IGESDefaults", resources / "XSTEPResource");
    use("CSF_StandardDefaults", resources / "StdResource");
    use("CSF_PluginDefaults", resources / "StdResource");
    use("CSF_XCAFDefaults", resources / "StdResource");
}
#endif

std::string json(const std::string& input) {
    std::string result="\"";
    for (unsigned char c:input) {
        if (c=='"' || c=='\\') result+='\\';
        if (c<32) {
            char buf[8]; std::snprintf(buf,sizeof buf,"\\u%04x",c); result+=buf;
        } else result+=char(c);
    }
    return result+'"';
}
void describe(const ql::Document& d,bool details) {
    auto xyz=[](glm::vec3 p){ std::cout << '[' << p.x << ',' << p.y << ',' << p.z << ']'; };
    std::cout << std::setprecision(8) << "{\"format\":" << json(d.scene.format) << ",\"unit\":" << json(d.scene.unit)
        << ",\"parts\":" << d.scene.parts.size() << ",\"meshes\":" << d.scene.meshes.size()
        << ",\"triangles\":" << d.triangleCount << ",\"lines\":" << d.lineCount << ",\"size\":";
    xyz(d.bounds.size());
    std::cout << ",\"cached\":" << (d.cached?"true":"false") << ",\"load_ms\":" << d.seconds * 1000
              << ",\"note\":" << json(d.scene.note);
    if (details) {
        std::cout << ",\"instances\":[";
        for (size_t i=0;i<d.scene.parts.size();++i) {
            const auto& p=d.scene.parts[i];
            if (i) std::cout<<',';
            std::cout << "{\"name\":" << json(p.name) << ",\"group\":" << json(p.group) << ",\"mesh\":" << p.mesh << ",\"center\":";
            xyz(d.boxes[i].center());std::cout << ",\"size\":"; xyz(d.boxes[i].size());std::cout<<'}';
        }
        std::cout<<']';
    }
    std::cout << "}\n";
}
} // namespace

int main(int argc,char** argv) try {
    ql::Options options;
#ifdef _WIN32
    ql::CommandLine command(argc, argv);
#endif
#if defined(_WIN32) || defined(__APPLE__)
    configureBundle();
#endif
    bool inspect=false,details=false,files=false;
    for (int i=1;i<argc;++i) {
        std::string a=argv[i];
#ifdef __APPLE__
        if (i == 1 && a.rfind("-psn_", 0) == 0) continue;
#endif
        if (!files && a=="--") { files=true; continue; }
        if (!files && (a=="-h" || a=="--help")) {
            std::cout << "轻览 3D " QL_VERSION "\n用法  qinglan3d [选项] [模型文件]\n"
                         "  --sample            打开内置装配模型\n  --fine              精细三角化 CAD 曲面\n"
#ifdef __linux__
                         "  --software          使用 Mesa 软件渲染\n"
#endif
                         "  --refresh           忽略原缓存并重新读取\n"
                         "  --no-cache          禁用本次磁盘缓存\n  --inspect           输出 JSON 模型摘要，无需图形会话\n"
                         "  --parts             在摘要中列出各零件\n  --snapshot 文件.png  渲染并保存视口，需要图形会话\n"
                         "  --trace             报告导入与首帧时间\n";
            return 0;
        }
        if (!files && a=="--version") { std::cout<<"qinglan3d " QL_VERSION "\n";return 0; }
        if (!files && a=="--fine") options.fine=true;
        else if (!files && a=="--refresh") options.refresh=true;
        else if (!files && a=="--sample") options.sample=true;
        else if (!files && a=="--trace") options.trace=true;
        else if (!files && a=="--inspect") inspect=true;
        else if (!files && a=="--parts") inspect=details=true;
#ifdef __linux__
        else if (!files && a=="--software") g_setenv("LIBGL_ALWAYS_SOFTWARE","1",TRUE);
#endif
        else if (!files && a=="--no-cache") g_setenv("QINGLAN3D_NO_CACHE","1",TRUE);
        else if (!files && a=="--snapshot" && i+1<argc) options.snapshot=argv[++i];
        else if (!files && !a.empty() && a.front()=='-') throw std::runtime_error("无法识别的选项，请查看 --help。");
        else if (options.path.empty()) options.path=a;
        else throw std::runtime_error("每个窗口可打开一个文件。");
    }
    if (options.sample) options.path=ql::asset("QL-32.step");
    if (options.path.rfind("file://",0)==0) {
        auto local=g_filename_from_uri(options.path.c_str(),nullptr,nullptr);
        if (!local) throw std::runtime_error("无法识别文件位置。");
        options.path=local;g_free(local);
    }
    if ((inspect || !options.snapshot.empty()) && options.path.empty()) throw std::runtime_error("请指定模型文件或 --sample。");
    if (inspect) {
        describe(ql::loadDocument(options.path,options.fine,options.refresh,nullptr),details);
        return 0;
    }
    if (!options.snapshot.empty()) {
        const auto destination = std::filesystem::u8path(options.snapshot);
        if (std::filesystem::exists(destination)) throw std::runtime_error("截图目标已存在，请指定新文件名。");
        if (destination.extension()!=".png") throw std::runtime_error("请使用 .png 扩展名。");
    }
    g_set_prgname("qinglan3d");g_set_application_name("轻览 3D");
#ifdef __APPLE__
    ql::listenForDocuments(nullptr);
#endif
    if (!gtk_init_check(nullptr,nullptr)) throw std::runtime_error("无法连接图形桌面。可用 --inspect 在终端读取模型信息。");
    std::setlocale(LC_NUMERIC,"C");
    ql::App app(std::move(options));
#ifdef __APPLE__
    ql::listenForDocuments(&app);
#endif
    return app.run();
} catch (const std::exception& e) {
    std::cerr<<"轻览 3D  "<<ql::utf8(e.what())<<'\n';return 1;
}
