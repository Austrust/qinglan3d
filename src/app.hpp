#pragma once

#include "renderer.hpp"
#include "measure.hpp"
#include "ui.hpp"
#include "load.hpp"
#include <memory>
#include <chrono>
#include <optional>

namespace ql {
struct Options {
    std::string path, snapshot;
    bool fine = false, refresh = false, trace = false, sample = false;
    std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
};

class App {
    enum class Tool { None, Measure, Section, Explode, Split };
    using Widget = GtkWidget*;
    Options opt;
    std::shared_ptr<Document> doc;
    View view;
    Renderer renderer;
    Measure mode = Measure::Distance;
    Reading reading;
    Tool tool = Tool::None;
    Units units;
    int orient = 0, axis = 0, panelWidth = 282;
    std::optional<Direction> navigation;
    bool updating = false, snap = true, sidebar = true, ready = false, failed = false;
    bool fitNext = true, dragging = false, firstFrame = false, pendingSave = false;
    bool sectionOn = false, explodeOn = false;
    unsigned dragButton = 0;
    glm::vec2 down{}, last{};
    Orbit orbitStart;
    bool rotating = false;
    std::string shotPath;
    int status = 0;
    guint toastTimer = 0, hoverTimer = 0;
    glm::vec2 hoverPos{};
    bool hoverShift = false;
    GCancellable* loading = nullptr;
    std::vector<std::string> recent;
    struct Change { int index; Part part; size_t parts, meshes; };
    std::vector<Change> history;
    Widget window{}, gl{}, hud{}, workspace{}, side{}, overlay{}, welcome{}, drop{}, busy{}, busyText{}, spinner{};
    Widget toastBox{}, toastText{}, notice{}, noticeText{}, footerInfo{}, footerHint{}, timing{};
    Widget tree{}, filter{}, fileName{}, fileType{}, count{}, sizeTitle{}, subject{}, unitMenu{}, sizeLabel[3]{};
    Widget menu{}, viewMenu{}, measureMenu{}, partMenu{}, commands{}, exportButton{};
    Widget sideToggle{}, focusPart{}, hide{}, isolate{}, reveal{}, tools[4]{};
    Widget ribbon{}, pages[4]{}, orientation{}, styleButton{}, gridButton{}, darkButton{};
    Widget modes[4]{}, modeButton{}, snapButton{}, result{}, details{}, copy{}, sectionSlider{}, planeButtons[3]{}, reverse{}, sliceLabel{}, position{}, fill{};
    Widget explodeSlider{}, explodeLabel{}, splitByPlane{}, splitBodies{}, exportPart{}, undoButton{};
    GtkTreeStore* store = nullptr;
    GtkTreeViewColumn* eyeColumn = nullptr;
    cairo_surface_t *eyeOn = nullptr, *eyeOff = nullptr, *folder = nullptr, *cube = nullptr;
    std::vector<GtkTreeIter> rows;
    std::vector<bool> listed;

    void build();
    void buildHeader(Widget root);
    void buildSidebar(Widget body);
    void buildRibbon(Widget root);
    void buildViewport(Widget body);
    void buildWelcome();
    void connectCanvas();
    void connectWindow();
    void redraw(bool keepHover=false);
#ifdef __APPLE__
    void connectQuartz();
    void queueQuartz();
    void renderError(const char* reason);
#endif
    void queueHover(glm::vec2 p,bool shift);
    void hoverNavigation(std::optional<Direction> next);
    bool selectingFace() const;
    void setMeasure(Measure next);
    void render();
    void screenshot();
    void capture();
    void key(GdkEventKey* event, bool& consumed);
    void click(glm::vec2 p,bool shift,bool twice);
    void scroll(float factor,glm::vec2 p);
    void populate();
    void refreshTree();
    void toggleRow(GtkTreeIter iter);
    void select(int i,bool fromTree=false);
    void hideSelected();
    void isolateSelected();
    void showAll();
    void fit(int only=-1);
    void resetView();
    void direction(int target);
    void chooseStyle(int value);
    void updateLabels();
    void updateTools();
    void toggle(Tool next);
    void setTool(Tool next);
    void updatePlane();
    void centerPlane();
    void updateMeasure();
    void updateUnits(int choice);
    void doSplit(bool alongPlane);
    void applyPieces(int index,std::vector<Mesh>&& meshes);
    void undo();
    void afterSplit(int index);
    void exportSelected();
    void openDialog();
    std::string saveDialog(const std::string& name,const std::string& ext);
    void load(std::string path,bool refresh=false);
    void accept(std::shared_ptr<Document> incoming);
    void sample();
    void cancelLoad();
    void progress(const std::string& text);
    void sync();
    void message(const std::string& title,const std::string& reason,bool error=false);
    void toast(const std::string& text);
    void help();
    void prefs(bool save);
    void recentMenu(Widget anchor);
    void mainMenu();
    void quit();
public:
    explicit App(Options options):opt(std::move(options)){}
#ifdef __APPLE__
    // OS document-open events arrive on the GTK thread, sometimes before run().
    void listenForDocuments();
    void openFile(std::string path);
#endif
    int run();
};
} // namespace ql
