// QL-32 pedestal bearing. Dimensions in mm, shaft axis towards -Y.
#include <BRepAdaptor_Surface.hxx>
#include <BRepAlgoAPI_Cut.hxx>
#include <BRepAlgoAPI_Fuse.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepFilletAPI_MakeFillet.hxx>
#include <BRepPrimAPI_MakeBox.hxx>
#include <BRepPrimAPI_MakeCylinder.hxx>
#include <BRepPrimAPI_MakePrism.hxx>
#include <BRepPrimAPI_MakeRevol.hxx>
#include <BRepTools.hxx>
#include <IGESControl_Controller.hxx>
#include <IGESControl_Writer.hxx>
#include <Quantity_Color.hxx>
#include <STEPCAFControl_Writer.hxx>
#include <TDataStd_Name.hxx>
#include <TDocStd_Document.hxx>
#include <TopExp.hxx>
#include <TopExp_Explorer.hxx>
#include <TopoDS.hxx>
#include <TopTools_IndexedMapOfShape.hxx>
#include <XCAFDoc_DocumentTool.hxx>
#include <XCAFDoc_ColorTool.hxx>
#include <XCAFDoc_ShapeTool.hxx>
#include <cmath>
#include <iostream>
#include <utility>

namespace {
using Shape = TopoDS_Shape;
constexpr double pi = 3.141592653589793;
const gp_Dir front(0,-1,0), up(0,0,1);
Shape drill(Shape stock, double x,double y,double z, gp_Dir dir,double r,double length) {
    return BRepAlgoAPI_Cut(stock,BRepPrimAPI_MakeCylinder({{x,y,z},dir},r,length)).Shape();
}
Shape rounded(Shape s,double radius) {
    TopTools_IndexedMapOfShape edges;
    TopExp::MapShapes(s,TopAbs_EDGE,edges);
    BRepFilletAPI_MakeFillet f(s);
    for(int i=1;i<=edges.Extent();++i) f.Add(radius,TopoDS::Edge(edges(i)));
    return f.Shape();
}
// Turn an axial section specified by (distance towards viewer, radius).
Shape turn(std::initializer_list<std::pair<double,double>> section) {
    BRepBuilderAPI_MakePolygon path;
    for(auto [d,r]:section) path.Add({r,-d,0});
    path.Close();
    return BRepPrimAPI_MakeRevol(BRepBuilderAPI_MakeFace(path.Wire()),gp_Ax1({},front)).Shape();
}
Shape hex(double radius,double d,double length) {
    BRepBuilderAPI_MakePolygon path;
    for(int i=0;i<6;++i) path.Add({radius*cos(i*pi/3),-d,radius*sin(i*pi/3)});
    path.Close();
    return BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(path.Wire()),gp_Vec(0,-length,0)).Shape();
}
TopLoc_Location at(double x,double y,double z,bool vertical=false) {
    gp_Trsf t;
    if(vertical) t.SetRotation(gp_Ax1({},gp::DX()),-pi/2);
    t.SetTranslationPart({x,y,z});
    return TopLoc_Location(t);
}
void name(TDF_Label l,const char* text) { TDataStd_Name::Set(l,TCollection_ExtendedString(text,true)); }
}

int main(int argc,char** argv) try {
    if(argc<2) {std::cerr<<"sample output.step [output.igs] [output.brep]\n";return 2;}
    Handle(TDocStd_Document) doc = new TDocStd_Document("BinXCAF");
    auto shapes=XCAFDoc_DocumentTool::ShapeTool(doc->Main());
    auto colors=XCAFDoc_DocumentTool::ColorTool(doc->Main());
    auto group=[&](const char* text) {auto l=shapes->NewShape();name(l,text);return l;};
    auto part=[&](const char* text,Shape s,unsigned rgb) {
        auto l=shapes->AddShape(s,false);name(l,text);
        colors->SetColor(l,Quantity_Color((rgb>>16)/255.,((rgb>>8)&255)/255.,(rgb&255)/255.,Quantity_TOC_sRGB),XCAFDoc_ColorGen);
        return l;
    };
    auto add=[&](TDF_Label parent,TDF_Label item,TopLoc_Location loc=TopLoc_Location()) {
        return shapes->AddComponent(parent,item,loc);
    };
    auto root=group("QL-32 Pedestal Bearing"), body=group("Pedestal"), hub=group("Drive cartridge"),
         cap=group("Front cover"), fixing=group("Socket screw M6"), oil=group("Grease nipple");
    constexpr unsigned blue=0x197b98, dark=0x174867, silver=0xc4d1dc, steel=0x869caf,
                       graphite=0x354759, rubber=0x202d39, brass=0xe7a34c;
    auto base=rounded(BRepPrimAPI_MakeBox({-82,-33,0},164,66,14),4);
    for(int side:{-1,1}) for(int j:{-1,1}) {
        base=drill(base,side*65,j*17,-1,up,6,17);
        base=drill(base,side*65,j*17,12,up,10,4);
    }
    auto barrel=rounded(BRepPrimAPI_MakeCylinder({{0,27,57},front},44,54),3);
    auto support=rounded(BRepPrimAPI_MakeBox({-34,-23,10},68,46,43),4);
    auto casting=BRepAlgoAPI_Fuse(barrel,support).Shape();
    for(int side:{-1,1}) {
        BRepBuilderAPI_MakePolygon rib;
        rib.Add({side*26.,-7,11});rib.Add({side*59.,-7,11});rib.Add({side*30.,-7,67});rib.Close();
        auto web=rounded(BRepPrimAPI_MakePrism(BRepBuilderAPI_MakeFace(rib.Wire()),gp_Vec(0,14,0)),2);
        casting=BRepAlgoAPI_Fuse(casting,web).Shape();
    }
    casting=drill(BRepAlgoAPI_Fuse(casting,base),0,30,57,front,26,60);
    Shape flange=turn({{0,25},{0,40},{1,41},{7,41},{8,40},{8,29},{10,27},{10,21},{2,21},{2,25}});
    for(int i=0;i<8;++i) {
        double x=34*cos((i+.5)*pi/4),z=34*sin((i+.5)*pi/4);
        flange=drill(flange,x,1,z,front,3.3,12);
        casting=drill(casting,x,-10,57+z,front,3,20);
        name(add(cap,fixing,at(x,-8,z)),("Socket screw M6 #"+std::to_string(i+1)).c_str());
    }
    auto housing=part("Ribbed cast housing",casting,blue);
    // Spot faces on the mounting feet are machined after coating.
    for(TopExp_Explorer f(casting,TopAbs_FACE);f.More();f.Next()) {
        BRepAdaptor_Surface surface(TopoDS::Face(f.Current()));
        if(surface.GetType()!=GeomAbs_Plane) continue;
        auto plane=surface.Plane();
        if(std::abs(plane.Location().Z()-12)<1.e-6 && plane.Axis().Direction().IsParallel(up,1.e-6))
            colors->SetColor(shapes->AddSubShape(housing,f.Current()),Quantity_Color(.68,.76,.82,Quantity_TOC_sRGB),XCAFDoc_ColorSurf);
    }
    add(body,housing);
    add(body,part("Rear retainer",turn({{-31,17},{-31,37},{-30,38},{-27,38},{-27,17}}),dark),at(0,0,57));
    auto screw=turn({{-19,0},{-19,2.6},{-18.6,3},{1,3},{1,5},{6.5,5},{7,4.5},{7,0}});
    add(fixing,part("Hex socket cap screw",BRepAlgoAPI_Cut(screw,hex(2.85,3.5,5)),graphite));
    add(fixing,part("Ground washer",turn({{0,3.2},{0,6},{.8,6},{1,5.8},{1,3.2}}),silver));
    add(cap,part("Stepped flange",flange,steel));
    add(cap,part("Seal bezel",turn({{10,21},{10,27},{11,27},{11.5,26.5},{11.5,21}}),dark));
    add(cap,part("Labyrinth seal",turn({{6,16},{6,21},{12,21},{12,19},{11,18},{12,17},{12,16}}),rubber));
    add(cap,part("Bronze wiper",turn({{11.5,22},{11.5,24},{12,24},{12,22}}),brass));
    add(hub,part("Bearing sleeve",turn({{-27,16},{-27,26},{27,26},{27,16}}),graphite));
    Shape shaft=turn({{-39,0},{-39,15},{-38,16},{47,16},{48,15},{48,13},{76,13},{77,12},{77,6},{75,4},{56,4},{54,0}});
    shaft=BRepAlgoAPI_Cut(shaft,BRepPrimAPI_MakeBox({-3,-73,10},6,22,5));
    add(hub,part("Bored spindle",shaft,silver));
    add(hub,part("Parallel key",rounded(BRepPrimAPI_MakeBox({-3,-73,10},6,22,6),.6),graphite));
    add(oil,part("Hexagon base",hex(6,0,4),brass));
    add(oil,part("Lubricator",turn({{4,0},{4,4},{6,4},{8,2.8},{10,4},{11,4},{12,3},{12,0}}),brass));
    add(body,oil,at(0,0,100,true));
    add(root,body);add(root,hub,at(0,0,57));add(root,cap,at(0,-27,57));
    shapes->UpdateAssemblies();
    STEPCAFControl_Writer writer;
    if(!writer.Transfer(doc,STEPControl_AsIs)||writer.Write(argv[1])!=IFSelect_RetDone) return 1;
    auto assembly=shapes->GetShape(root);
    if(argc>=3) {
        IGESControl_Controller::Init();IGESControl_Writer iges("MM",0);
        if(!iges.AddShape(assembly)||!iges.Write(argv[2])) return 1;
    }
    if(argc>=4&&!BRepTools::Write(assembly,argv[3])) return 1;
    return 0;
} catch(const Standard_Failure& e) {std::cerr<<e.GetMessageString()<<'\n';return 1;}
