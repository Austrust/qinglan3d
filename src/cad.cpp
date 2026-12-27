#include "model.hpp"

#include <BRepAdaptor_Curve.hxx>
#include <BRepAdaptor_Surface.hxx>
#include <BRepBndLib.hxx>
#include <BRepGProp.hxx>
#include <BRepMesh_IncrementalMesh.hxx>
#include <BRepTools.hxx>
#include <BRep_Builder.hxx>
#include <BRep_Tool.hxx>
#include <Bnd_Box.hxx>
#include <GProp_GProps.hxx>
#include <IGESCAFControl_Reader.hxx>
#include <NCollection_DataMap.hxx>
#include <NCollection_Map.hxx>
#include <NCollection_Sequence.hxx>
#include <OSD_ThreadPool.hxx>
#include <Poly_PolygonOnTriangulation.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Reader.hxx>
#include <StdPrs_ToolTriangulatedShape.hxx>
#include <TDataStd_Name.hxx>
#include <TDF_Tool.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp_Explorer.hxx>
#include <TopTools_ShapeMapHasher.hxx>
#include <TopoDS.hxx>
#include <TopoDS_Edge.hxx>
#include <TopoDS_Face.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <archive.h>
#include <archive_entry.h>
#include <glm/gtc/quaternion.hpp>
#include <pugixml.hpp>
#include <tbb/global_control.h>
#include "file_access.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <unordered_map>
#include <unordered_set>

namespace ql {
namespace {
namespace fs=std::filesystem;
using ShapeTool = XCAFDoc_ShapeTool;
using Error = std::runtime_error;
using Labels=NCollection_Sequence<TDF_Label>;
using ShapeSet=NCollection_Map<TopoDS_Shape,TopTools_ShapeMapHasher>;

std::string labelName(const TDF_Label& l) {
    Handle(TDataStd_Name) n;
    if(!l.FindAttribute(TDataStd_Name::GetID(),n)) return {};
    std::string s(n->Get().LengthOfCString()+1,'\0');
    auto p=s.data();
    s.resize(n->Get().ToUTF8CString(p));
    if(s.compare(0,2,"=>")==0 || s.find_first_not_of("0123456789 \t")==std::string::npos) return {};
    return s;
}

glm::mat4 matrix(const TopLoc_Location& loc) {
    glm::mat4 m(1.f);
    for(int r=1;r<=3;++r) for(int c=1;c<=4;++c) m[c-1][r-1]=loc.Transformation().Value(r,c);
    return m;
}

glm::vec3 point(const gp_Pnt& p) {return {p.X(),p.Y(),p.Z()};}

// Preserve analytic circles independently of tessellation density and seams.
void addRound(std::vector<RoundGeometry>& out,uint32_t first,const gp_Ax1& axis,double radius,bool cylinder) {
    const auto p=point(axis.Location());const auto& n=axis.Direction();
    if (!(radius>0 && radius<1e16) || !glm::all(glm::lessThan(glm::abs(p),glm::vec3(1e16f)))) return;
    out.push_back({first,uint32_t(cylinder),p,{n.X(),n.Y(),n.Z()},radius});
}

void roundEdge(std::vector<RoundGeometry>& out,uint32_t first,const TopoDS_Edge& edge,bool disk=false) {
    try {
        BRepAdaptor_Curve curve(edge);
        if (curve.GetType()!=GeomAbs_Circle || (disk && !curve.IsClosed())) return;
        const auto circle=curve.Circle();
        addRound(out,first,circle.Axis(),circle.Radius(),false);
    } catch (const Standard_Failure&) {}
}

void roundFace(Mesh& mesh,const TopoDS_Face& face) {
    try {
        const auto first=mesh.faces.back().first;
        BRepAdaptor_Surface surface(face,false);
        if (surface.GetType()==GeomAbs_Cylinder) {
            const auto cylinder=surface.Cylinder();
            addRound(mesh.roundFaces,first,cylinder.Axis(),cylinder.Radius(),true);
        } else if (surface.GetType()==GeomAbs_Plane) {
            // A flat disk is unambiguous. An annulus has two candidate radii.
            TopExp_Explorer e(face,TopAbs_EDGE);
            if (!e.More()) return;
            auto edge=TopoDS::Edge(e.Current());e.Next();
            if (!e.More()) roundEdge(mesh.roundFaces,first,edge,true);
        }
    } catch (const Standard_Failure&) {}
}

// Measure each trimmed face or unique edge once per mesh definition. A missing
// or invalid geometric representation still leaves the mesh range usable.
template<class Shape> FeatureRange feature(size_t first,size_t end,const Shape& shape) {
    if(end>UINT32_MAX) throw Error("零件网格超出索引范围");
    FeatureRange range{uint32_t(first),uint32_t(end-first),0};
    try {
        if(!BRep_Tool::IsGeometric(shape)) return range;
        GProp_GProps props;
        if(shape.ShapeType()==TopAbs_FACE) BRepGProp::SurfaceProperties(shape,props,1.e-6);
        else BRepGProp::LinearProperties(shape,props);
        double value=props.Mass();
        if(value>0 && std::isfinite(value)) range.value=value;
    } catch(const Standard_Failure&) {}
    return range;
}

bool readColor(const Handle(XCAFDoc_ColorTool)& tool,const TDF_Label& l,glm::vec3& color) {
    Quantity_Color q;
    if(!tool->GetColor(l,XCAFDoc_ColorSurf,q) && !tool->GetColor(l,XCAFDoc_ColorGen,q)) return false;
    double r,g,b;
    q.Values(r,g,b,Quantity_TOC_sRGB);
    color=glm::clamp(glm::vec3(r,g,b),0.f,1.f);
    return true;
}

using Colors=NCollection_DataMap<TopoDS_Shape,glm::u8vec4,TopTools_ShapeMapHasher>;
void subColors(const Handle(XCAFDoc_ColorTool)& tool,const TDF_Label& def,Colors& colors) {
    Labels subs;
    ShapeTool::GetSubShapes(def,subs);
    // A face style takes precedence over its enclosing solid's style.
    for(int pass=0;pass<2;++pass) for(int i=1;i<=subs.Length();++i) {
        auto shape=ShapeTool::GetShape(subs.Value(i));
        if(shape.IsNull() || (shape.ShapeType()==TopAbs_FACE)!=(pass==1)) continue;
        glm::vec3 c;
        if(!readColor(tool,subs.Value(i),c)) continue;
        glm::u8vec4 rgba(glm::round(c*255.f),255);
        for(TopExp_Explorer f(shape,TopAbs_FACE);f.More();f.Next()) colors.Bind(f.Current(),rgba);
    }
}

struct Builder {
    Scene scene;
    Handle(XCAFDoc_ColorTool) tool;
    bool fine,partial=false;
    std::unordered_map<std::string,int> definitions;
    size_t visits=0;
    explicit Builder(bool high):fine(high) {}

    void faceMesh(Mesh& mesh,const TopoDS_Face& face,ShapeSet& seen,const Colors& styles) {
        TopLoc_Location loc;
        const auto& tri=BRep_Tool::Triangulation(face,loc);
        if(tri.IsNull() || !tri->NbTriangles()) {partial=true;return;}
        // Surface derivatives must be taken in the same local frame as the nodes.
        if(!tri->HasNormals()) StdPrs_ToolTriangulatedShape::ComputeNormals(TopoDS::Face(face.Located({})),tri);
        const auto& tr=loc.Transformation();
        bool reversed=face.Orientation()==TopAbs_REVERSED;
        const auto color=styles.IsBound(face)?styles.Find(face):glm::u8vec4(0);
        if(mesh.vertices.size()+tri->NbNodes()>UINT32_MAX) throw Error("零件网格超出索引范围");
        auto base=static_cast<uint32_t>(mesh.vertices.size());
        for(int i=1;i<=tri->NbNodes();++i) {
            auto p=point(tri->Node(i).Transformed(tr));
            gp_Vec3f normal;
            tri->Normal(i,normal);
            gp_Vec n(normal.x(),normal.y(),normal.z());
            n.Transform(tr);
            if(n.SquareMagnitude()>1.e-24) n.Normalize();
            if(reversed) n.Reverse();
            mesh.vertices.push_back({p,{n.X(),n.Y(),n.Z()},color});
        }
        const auto start=mesh.triangles.size();
        bool rebuild=false;
        for(int i=1;i<=tri->NbTriangles();++i) {
            int a,b,c;tri->Triangle(i).Get(a,b,c);
            if(reversed!=tr.IsNegative()) std::swap(b,c);
            const auto& v=mesh.vertices.at(base+a-1);
            const auto& w=mesh.vertices.at(base+b-1);
            const auto& u=mesh.vertices.at(base+c-1);
            auto area=glm::cross(w.position-v.position,u.position-v.position);
            if(glm::dot(area,v.normal+w.normal+u.normal)<0.f) rebuild=true;
            mesh.triangles.insert(mesh.triangles.end(),{base+a-1,base+b-1,base+c-1});
        }
        // Some transferred IGES surfaces of revolution have inconsistent parametric
        // normals. Rebuild only affected faces, keeping creases between faces sharp.
        if(rebuild) {
            for(size_t i=base;i<mesh.vertices.size();++i) mesh.vertices[i].normal={};
            for(size_t j=start;j<mesh.triangles.size();j+=3) {
                auto& v=mesh.vertices[mesh.triangles[j]];
                auto& w=mesh.vertices[mesh.triangles[j+1]];
                auto& u=mesh.vertices[mesh.triangles[j+2]];
                auto n=glm::cross(w.position-v.position,u.position-v.position);
                v.normal+=n;w.normal+=n;u.normal+=n;
            }
            for(size_t i=base;i<mesh.vertices.size();++i) {
                auto& n=mesh.vertices[i].normal;
                if(glm::dot(n,n)>0) n=glm::normalize(n);
            }
        }
        mesh.faces.push_back(feature(start,mesh.triangles.size(),face));
        roundFace(mesh,face);
        // Use the face polygon to follow curved edges exactly at the mesh resolution.
        for(TopExp_Explorer e(face,TopAbs_EDGE);e.More();e.Next()) {
            const auto& edge=TopoDS::Edge(e.Current());
            if(seen.Contains(edge) || BRep_Tool::Degenerated(edge) || BRep_Tool::IsClosed(edge,face)) continue;
            const auto& p=BRep_Tool::PolygonOnTriangulation(edge,tri,loc);
            if(p.IsNull()) continue;
            const auto first=mesh.edges.size();
            for(int i=2;i<=p->NbNodes();++i) {
                auto a=mesh.vertices.at(base+p->Node(i-1)-1).position;
                auto b=mesh.vertices.at(base+p->Node(i)-1).position;
                if(a!=b) mesh.edges.insert(mesh.edges.end(),{a,b});
            }
            if(first==mesh.edges.size()) continue;
            mesh.curves.push_back(feature(first,mesh.edges.size(),edge));
            roundEdge(mesh.roundEdges,mesh.curves.back().first,edge);
            seen.Add(edge);
        }
    }

    int mesh(const TopoDS_Shape& shape,const TDF_Label& def={}) {
        if(shape.IsNull()) return -1;
        Bnd_Box box;
        BRepBndLib::Add(shape,box,false);
        if(box.IsVoid()||box.IsOpen()) return -1;
        double size=std::sqrt(box.SquareExtent());
        double tolerance=std::max(1.e-6,size*(fine?.00015:.0007));
        BRepMesh_IncrementalMesh mesher(shape,tolerance,false,fine?.105:.225,true);
        Colors styles;
        if(!def.IsNull()) subColors(tool,def,styles);
        ShapeSet seen;
        Mesh m;
        for(TopExp_Explorer f(shape,TopAbs_FACE);f.More();f.Next()) {
            try {faceMesh(m,TopoDS::Face(f.Current()),seen,styles);}
            catch(const Standard_Failure&) {partial=true;}
        }
        if(m.triangles.empty()) return -1;
        scene.meshes.push_back(std::move(m));
        return int(scene.meshes.size()-1);
    }

    void visit(const TDF_Label& node,const TopLoc_Location& parent,std::string group,
               glm::vec3 color=steel,int depth=0) {
        if(depth>128 || ++visits>1000000) throw Error("装配层级过深或组件过多");
        TDF_Label def=node;
        auto loc=parent;
        // The definition already owns its geometric location. Only references add placement.
        if(ShapeTool::GetReferredShape(node,def)) loc=parent*ShapeTool::GetLocation(node);
        else def=node;
        auto name=labelName(node);
        if(name.empty()) name=labelName(def);
        if(name.empty()) name=(ShapeTool::IsAssembly(def)?"装配 ":"零件 ")+std::to_string(def.Tag());
        readColor(tool,def,color);
        if(def!=node) readColor(tool,node,color);
        Labels children;
        if(ShapeTool::GetComponents(def,children)) {
            if(!group.empty()) group+=" / ";
            group+=name;
            for(int i=1;i<=children.Length();++i) visit(children.Value(i),loc,group,color,depth+1);
            return;
        }
        TCollection_AsciiString key;
        TDF_Tool::Entry(def,key);
        auto [it,fresh]=definitions.emplace(key.ToCString(),-1);
        if(fresh) it->second=mesh(ShapeTool::GetShape(def),def);
        if(it->second>=0) scene.parts.push_back({name,group,uint32_t(it->second),matrix(loc),color});
        else partial=true;
    }

    void single(const TopoDS_Shape& s,const std::string& name) {
        int index=mesh(s);
        if(index>=0) scene.parts.push_back({name,"",uint32_t(index)});
        else partial=true;
    }
};

// No member is extracted to disk. Count actual bytes, including ignored entries.
using Files=std::unordered_map<std::string,std::string>;
Files unpack(const fs::path& path,bool fc) {
    files::ArchiveLocale locale;
    constexpr size_t limit=512ull<<20;
    unsigned char sig[2]{};
    std::ifstream input(path,std::ios::binary);
    if(!input.read(reinterpret_cast<char*>(sig),2)) throw Error("无法读取压缩文件");
    bool gzip=!fc && sig[0]==0x1f && sig[1]==0x8b;
    std::unique_ptr<archive,decltype(&archive_read_free)> ar(archive_read_new(),archive_read_free);
    auto a=ar.get();
    if(!a) throw std::bad_alloc{};
    if(gzip) {archive_read_support_filter_gzip(a);archive_read_support_format_raw(a);}
    else archive_read_support_format_zip(a);
#ifdef _WIN32
    int opened=archive_read_open_filename_w(a,path.c_str(),65536);
#else
    int opened=archive_read_open_filename(a,path.c_str(),65536);
#endif
    if(opened!=ARCHIVE_OK) throw Error("压缩格式无效");
    Files files;
    archive_entry* entry;
    size_t bytes=0,count=0;
    std::array<char,65536> block;
    for(;;) {
        int status=archive_read_next_header(a,&entry);
        if(status==ARCHIVE_EOF) break;
        auto* member=status==ARCHIVE_OK?archive_entry_pathname_utf8(entry):nullptr;
        if(!member) throw Error("压缩包目录损坏");
        std::string name=member;
        if(++count>32768 || name.empty() || name.size()>4096 || name.front()=='/' ||
           name.find_first_of(":\\")!=std::string::npos || ("/"+name+"/").find("/../")!=std::string::npos ||
           archive_entry_hardlink(entry) || archive_entry_symlink(entry) ||
           archive_entry_hardlink_w(entry) || archive_entry_symlink_w(entry)) throw Error("压缩包包含不安全的路径或条目过多");
        if(archive_entry_filetype(entry)==AE_IFDIR) continue;
        if(archive_entry_filetype(entry)!=AE_IFREG || archive_entry_is_encrypted(entry)) throw Error("不支持此压缩条目");
        auto ext=fs::u8path(name).extension().u8string();
        for(char& c:ext) if(c>='A'&&c<='Z') c+=32;
        bool keep=fc?(name=="Document.xml" || name=="GuiDocument.xml" || ext==".brp" || ext==".brep"):
                     (gzip || ext==".stp" || ext==".step" || name=="ISO10303.p21" || ext==".p21");
        if(keep && (!files.emplace(name,"").second || (!fc && files.size()>1))) throw Error("压缩包内有多个候选模型或重名条目");
        auto* data=keep?&files.at(name):nullptr;
        for(;;) {
            auto n=archive_read_data(a,block.data(),block.size());
            if(n<0) throw Error("解压失败，请检查文件完整性");
            if(n==0) break;
            if((bytes+=n)>limit) throw Error("解压后数据超过 512 MiB 上限");
            if(data) data->append(block.data(),n);
        }
    }
    if(files.empty()) throw Error("压缩包中没有可读取的模型");
    return files;
}

struct Buffer : std::streambuf {
    explicit Buffer(std::string& s) {setg(s.data(),s.data(),s.data()+s.size());}
};

pugi::xml_node property(pugi::xml_node obj,const char* name) {
    return obj.child("Properties").find_child_by_attribute("Property","name",name);
}

void freeCad(Builder& b,Files files) {
    pugi::xml_document doc,gui;
    auto parse=[&](pugi::xml_document& d,const char* file) {
        auto& data=files.at(file);
        if(data.size()>(64u<<20) || !d.load_buffer_inplace(data.data(),data.size())) throw Error("FreeCAD 对象信息损坏或过大");
    };
    if(!files.count("Document.xml")) throw Error("缺少 FreeCAD 对象信息");
    parse(doc,"Document.xml");
    std::unordered_set<std::string> hidden,history,used;
    auto visibility=[&](pugi::xml_node obj) {
        auto value=property(obj,"Visibility").child("Bool").attribute("value");
        if(value && !value.as_bool()) hidden.insert(obj.attribute("name").value());
    };
    if(files.count("GuiDocument.xml")) {
        parse(gui,"GuiDocument.xml");
        for(auto v:gui.document_element().child("ViewProviderData").children()) visibility(v);
    }
    std::unordered_map<std::string,pugi::xml_node> parents;
    std::unordered_set<std::string> containers;
    for(auto item:doc.document_element().child("Objects").children("Object")) {
        if(std::string(item.attribute("type").value())=="App::Part") containers.insert(item.attribute("name").value());
    }
    auto objects=doc.document_element().child("ObjectData");
    for(auto o:objects.children("Object")) {
        visibility(o);
        for(auto member:property(o,"Group").child("LinkList").children("Link"))
            parents.emplace(member.attribute("value").value(),o);
        auto tip=property(o,"Tip").child("Link").attribute("value");
        bool bodyShape=property(o,"Shape").child("Part").attribute("file");
        if(tip && *tip.value()) {
            for(auto member:property(o,"Group").child("LinkList").children("Link")) {
                std::string id=member.attribute("value").value();
                if(bodyShape || id!=tip.value()) history.insert(id);
            }
            if(bodyShape) history.insert(tip.value());
        }
        if(bodyShape) for(auto key:{"Base","Tool","BaseFeature","Shapes"}) {
            auto rel=property(o,key);
            for(auto link:rel.child("LinkList").children("Link")) history.insert(link.attribute("value").value());
            history.insert(rel.child("Link").attribute("value").value());
        }
    }
    for(auto o:objects.children("Object")) {
        std::string id=o.attribute("name").value();
        if(hidden.count(id)||history.count(id)) continue;
        auto file=property(o,"Shape").child("Part").attribute("file").value();
        if(!*file) continue;
        std::string group;
        glm::mat4 transform(1.f);
        unsigned depth=0;
        // The saved BREP owns the object's own placement. Apply only outer App::Part frames.
        for(auto parent=parents.find(id);parent!=parents.end();parent=parents.find(id)) {
            auto node=parent->second;
            id=node.attribute("name").value();
            if(++depth>128 || hidden.count(id)) break;
            std::string label=property(node,"Label").child("String").attribute("value").as_string(id.c_str());
            group=group.empty()?label:label+" / "+group;
            if(!containers.count(id)) continue;
            auto p=property(node,"Placement").child("PropertyPlacement");
            glm::quat q(p.attribute("Q3").as_float(1),p.attribute("Q0").as_float(),
                        p.attribute("Q1").as_float(),p.attribute("Q2").as_float());
            glm::mat4 frame=glm::dot(q,q)>0?glm::mat4_cast(glm::normalize(q)):glm::mat4(1.f);
            frame[3]={p.attribute("Px").as_float(),p.attribute("Py").as_float(),p.attribute("Pz").as_float(),1.f};
            transform=frame*transform;
        }
        if(depth>128 || hidden.count(id) || !used.insert(file).second) continue;
        if(!files.count(file)) {b.partial=true;continue;}
        Buffer data(files.at(file));std::istream in(&data);
        TopoDS_Shape s;
        try {
            BRepTools::Read(s,in,BRep_Builder());
            auto name=property(o,"Label").child("String").attribute("value").as_string(o.attribute("name").value());
            int index=b.mesh(s);
            if(index>=0) b.scene.parts.push_back({name,group,uint32_t(index),transform});
            else b.partial=true;
        } catch(const Standard_Failure&) {b.partial=true;}
    }
    b.scene.note="仅预览 FreeCAD 保存的可见 BREP，历史特征筛选和装配位置可能不完整";
    if(b.scene.parts.empty()) throw Error("未找到可显示的 FreeCAD 实体，请从 FreeCAD 导出 STEP");
}
} // namespace

Scene importCad(const std::string& path,const std::string& ext,bool fine) try {
    // The exchange controllers use process-wide OCCT settings.
    static std::mutex mutex;
    std::lock_guard<std::mutex> lock(mutex);
    tbb::global_control control(tbb::global_control::max_allowed_parallelism,6);
    OSD_ThreadPool::DefaultPool(6);
    Builder b(fine);
    auto source=fs::u8path(path);
    b.scene.unit="mm";
    if(ext=="brep" || ext=="brp") {
        b.scene.format="BREP";
        b.scene.unit.clear();
        TopoDS_Shape s;
#ifdef _WIN32
        std::ifstream in(source,std::ios::binary);
        if(!in) throw Error("无法读取 BREP 形状");
        BRepTools::Read(s,in,BRep_Builder());
        if(in.fail() || s.IsNull()) throw Error("无法读取 BREP 形状");
#else
        if(!BRepTools::Read(s,path.c_str(),BRep_Builder()) || s.IsNull()) throw Error("无法读取 BREP 形状");
#endif
        b.single(s,source.stem().u8string());
    } else if(ext=="fcstd") {
        b.scene.format="FCStd";
        freeCad(b,unpack(source,true));
    } else {
        Handle(TDocStd_Document) doc=new TDocStd_Document("BinXCAF");
        if(ext=="iges" || ext=="igs") {
            b.scene.format="IGES";
            IGESCAFControl_Reader reader;
            // OCCT's IGES filename API takes UTF-8, including on Windows.
            if(reader.ReadFile(path.c_str())!=IFSelect_RetDone || !reader.Transfer(doc)) throw Error("无法解析 IGES 几何");
        } else {
            bool zip=ext=="stpz" || ext=="stepz";
            if(!zip && ext!="stp" && ext!="step") throw Error("不支持此 CAD 格式");
            b.scene.format=zip?"STPZ":"STEP";
            STEPCAFControl_Reader reader;
            IFSelect_ReturnStatus status;
            if(zip) {
                auto files=unpack(source,false);
                Buffer data(files.begin()->second);std::istream in(&data);
                status=reader.ChangeReader().ReadStream("model.step",in);
            } else {
#ifdef _WIN32
                std::ifstream in(source,std::ios::binary);
                if(!in) throw Error("无法读取 STEP 文件");
                status=reader.ChangeReader().ReadStream(path.c_str(),in);
#else
                status=reader.ReadFile(path.c_str());
#endif
            }
            if(status!=IFSelect_RetDone || !reader.Transfer(doc)) throw Error("无法解析 STEP 几何");
        }
        b.tool=XCAFDoc_DocumentTool::ColorTool(doc->Main());
        Labels roots;
        XCAFDoc_DocumentTool::ShapeTool(doc->Main())->GetFreeShapes(roots);
        for(int i=1;i<=roots.Length();++i) b.visit(roots.Value(i),{},{});
    }
    if(b.scene.parts.empty()) throw Error("模型没有可显示的曲面或实体");
    if(b.partial && b.scene.note.empty()) b.scene.note="部分几何无法三角化，已跳过";
    return std::move(b.scene);
} catch(const Standard_Failure&) {throw Error("CAD 内核无法处理此模型，请检查文件完整性");}
  catch(const Error&) {throw;}
  catch(const std::exception&) {throw Error("CAD 导入失败，文件异常或内存不足");}
} // namespace ql
