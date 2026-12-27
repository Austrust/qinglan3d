#include "app.hpp"
#include <filesystem>
#include <iostream>
#include <iomanip>
#include <cstring>
#include <clocale>

namespace {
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
    bool inspect=false,details=false,files=false;
    for (int i=1;i<argc;++i) {
        std::string a=argv[i];
        if (!files && a=="--") { files=true; continue; }
        if (!files && (a=="-h" || a=="--help")) {
            std::cout << "轻览 3D " QL_VERSION "\n用法  qinglan3d [选项] [模型文件]\n"
                         "  --sample            打开内置装配模型\n  --fine              精细三角化 CAD 曲面\n"
                         "  --software          使用 Mesa 软件渲染\n  --refresh           忽略原缓存并重新读取\n"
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
        else if (!files && a=="--software") g_setenv("LIBGL_ALWAYS_SOFTWARE","1",TRUE);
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
        if (std::filesystem::exists(options.snapshot)) throw std::runtime_error("截图目标已存在，请指定新文件名。");
        if (std::filesystem::path(options.snapshot).extension()!=".png") throw std::runtime_error("请使用 .png 扩展名。");
    }
    g_set_prgname("qinglan3d");g_set_application_name("轻览 3D");
    if (!gtk_init_check(nullptr,nullptr)) throw std::runtime_error("无法连接图形桌面。可用 --inspect 在终端读取模型信息。");
    std::setlocale(LC_NUMERIC,"C");
    return ql::App(std::move(options)).run();
} catch (const std::exception& e) {
    std::cerr<<"轻览 3D  "<<ql::utf8(e.what())<<'\n';return 1;
}
