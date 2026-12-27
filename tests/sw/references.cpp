// Run from a disposable build directory. All fixtures are synthetic.
#include "model.hpp"
#include <zlib.h>
#include <filesystem>
#include <fstream>
#include <cassert>
#include <iostream>
#include <cstdlib>
#include <stdexcept>
#ifdef _WIN32
#include <windows.h>
#endif

namespace fs=std::filesystem;
using std::string;
void word(string& out,uint32_t v) { out.append(reinterpret_cast<const char*>(&v),4); }
string block(string name,const string& data) {
    string out("\x14\0\x06\0\x08\0",6);
    word(out,0);
    word(out,crc32(0,reinterpret_cast<const Bytef*>(data.data()),data.size()));
    word(out,data.size()); word(out,data.size()); word(out,name.size());
    for(unsigned char c:name) out+=char((c>>4)|(c<<4));
    return out+data;
}
string triangle() {
    string data;
    auto header=[&](int width,int count) {
        word(data,width); word(data,width==12?100:8); word(data,2); word(data,count);
    };
    word(data,1); word(data,1);
    header(4,1); word(data,3);
    header(12,3);
    float xyz[]={0,0,0,.001f,0,0,0,.001f,0};
    data.append(reinterpret_cast<const char*>(xyz),sizeof xyz);
    header(12,0); header(4,0); header(4,1); word(data,4); header(1,0);
    return block("Contents/DisplayLists",data);
}
void save(const fs::path& path,const string& bytes) {
    std::ofstream f(path,std::ios::binary); f<<bytes; assert(f.good());
}
int main() {
    char pattern[]="sw-test-XXXXXX";
    if(!mkdtemp(pattern)) return 1;
    fs::path root(pattern),dir=root/fs::u8path("中文 装配");
    fs::create_directory(dir);
    auto data=triangle();
    save(dir/"part.SLDPRT",data);
    save(dir/fs::u8path("侧板 甲.SLDPRT"),data);
    save(root/"outside.SLDPRT",data);
#ifdef _WIN32
    // MinGW's std::filesystem::create_symlink can be a stub. The native API
    // works in developer mode or with the symlink privilege.
    const bool linked=CreateSymbolicLinkW((dir/"link.SLDPRT").c_str(),L"..\\outside.SLDPRT",
                                          SYMBOLIC_LINK_FLAG_ALLOW_UNPRIVILEGED_CREATE);
    if(!linked && GetLastError()!=ERROR_PRIVILEGE_NOT_HELD) return 1;
    if(!linked) std::cout<<"File symlink unavailable for this Windows account\n";
#else
    fs::create_symlink("../outside.SLDPRT",dir/"link.SLDPRT");
    constexpr bool linked=true;
#endif
    auto run=[&](string file,string transform) {
        string xml="<root><swHeader><swFile id='1' swDocType='PART' swPath='"+file+"'/></swHeader>"
            "<swModelList><swModel id='1'><swReference swModelRef='2' swName='A' swReferenceNumber='1' swTransform='"+transform+"'/>"
            "<swReference swModelRef='3' swName='B' swReferenceNumber='2' swTransform='1 0 0 0 0 1 0 0 0 0 1 0 0 0 0 1'/></swModel>"
            "<swModel id='2' swFileRef='1'/><swModel id='3'/></swModelList>"
            "<swConfigurationList><swConfiguration swModelRef='1'/></swConfigurationList></root>";
        auto path=dir/"assembly.SLDASM";
        save(path,block("swXmlContents/COMPINSTANCETREE",xml));
        return ql::importSolidWorks(path.u8string(),"sldasm");
    };
    string valid="1 0 0 0 0 1 0 0 0 0 1 0 0.1 0 0 1";
    auto s=run("C:\\folder\\part.SLDPRT",valid);
    assert(s.parts.size()==1 && s.parts[0].transform[3].x==100 && s.meshes[0].triangles.size()==3);
    assert(s.note.find("跳过 1")!=string::npos);
    assert(run("侧板 甲.SLDPRT",valid).parts.size()==1);
    auto reject=[&](string name,string t) {
        try { run(name,t); } catch(const std::runtime_error&) { return; }
        throw std::logic_error("unexpected external file or placement accepted");
    };
    if(linked) reject("link.SLDPRT",valid);
    for(auto name:{"../outside.SLDPRT","../part.SLDPRT","https://test/part.SLDPRT","\\\\server\\part.SLDPRT","missing.SLDPRT"}) reject(name,valid);
    reject("part.SLDPRT","");
    reject("part.SLDPRT","1 0 0 0 0 1 0 0 0 0 2 0 0 0 0 1");
    data.back()^=1;
    save(dir/"part.SLDPRT",data);
    reject("part.SLDPRT",valid);
    std::cout<<"External file and transform checks passed\n";
}
